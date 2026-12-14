// RetroYTM core: yt::Str (UTF-8 string) and yt::Vec<T> (dynamic array).
//
// Why: the Belle/Open C++ STL headers (STLport 5, in symbian-sdk/s60_32/epoc32/include/belle/stdapis)
// do NOT compile against the S60 3.2 SDK headers with the gcce compiler (redefinition of std::nothrow_t,
// uncaught_exception, operator new; missing __e32_atomic_*), and symbian-s60v3-toolchain/s60_32 ships no
// STL at all. So the Symbian build defines YT_OWN_CONTAINERS and gets the tiny classes below (C++98, no
// exceptions, no STL). Host builds (g++) default to std::string / std::vector so existing agents' code
// keeps interoperating: yt::Str IS std::string there, yt::Vec<T> derives from std::vector<T>.
// Both modes expose the same subset (below); the host tests also run with -DYT_OWN_CONTAINERS.
//
// Str subset: Str() Str(const char*) Str(const char*,size_t) Str(size_t,char) copy/assign; size length
//   empty c_str data operator[] clear reserve push_back append(const char*,size_t) append(const Str&)
//   +=(Str|const char*|char) substr(pos[,n]) find(char|const char*|Str[,pos]) erase(pos[,n]) back
//   ==,!=,< against Str and const char*; operator+ (Str|const char*|char combos); Str::npos.
// Vec<T> subset: size empty push_back operator[] back pop_back clear reserve begin/end (T*)
//   erase(T*) copy/assign. T needs a default constructor and assignment.
#ifndef YT_YTSTR_H
#define YT_YTSTR_H

#include <stddef.h>
#include <string.h>

#ifndef YT_OWN_CONTAINERS
#include <string>
#include <vector>
namespace yt {
typedef std::string Str;
template <class T> class Vec : public std::vector<T> {
public:
    Vec() {}
};
}
#else
namespace yt {

class Str {
public:
    static const size_t npos;
    Str() : p_(0), n_(0), cap_(0) {}
    Str(const char* s) : p_(0), n_(0), cap_(0) { if (s) assign(s, strlen(s)); }
    Str(const char* s, size_t n) : p_(0), n_(0), cap_(0) { assign(s, n); }
    Str(size_t n, char c) : p_(0), n_(0), cap_(0) { reserve(n); for (size_t i = 0; i < n; i++) p_[i] = c; n_ = n; term(); }
    Str(const Str& o) : p_(0), n_(0), cap_(0) { assign(o.data(), o.n_); }
    ~Str() { delete[] p_; }
    Str& operator=(const Str& o) { if (this != &o) assign(o.data(), o.n_); return *this; }
    Str& operator=(const char* s) { assign(s, strlen(s)); return *this; }

    size_t size() const { return n_; }
    size_t length() const { return n_; }
    bool empty() const { return n_ == 0; }
    const char* c_str() const { return p_ ? p_ : ""; }
    const char* data() const { return c_str(); }
    char& operator[](size_t i) { return p_[i]; }
    const char& operator[](size_t i) const { return p_[i]; }
    void clear() { n_ = 0; term(); }
    void reserve(size_t n) {
        if (n + 1 <= cap_) return;
        size_t nc = cap_ ? cap_ * 2 : 16;
        while (nc < n + 1) nc *= 2;
        char* np = new char[nc];
        if (n_) memcpy(np, p_, n_);
        delete[] p_;
        p_ = np; cap_ = nc;
        term();
    }
    void push_back(char c) { reserve(n_ + 1); p_[n_++] = c; term(); }
    Str& append(const char* s, size_t n) {
        if (n) {
            if (p_ && s >= p_ && s < p_ + n_) { Str t(s, n); return append(t.data(), n); }   // self-append
            reserve(n_ + n); memcpy(p_ + n_, s, n); n_ += n; term();
        }
        return *this;
    }
    Str& append(const Str& o) { return append(o.data(), o.n_); }
    Str& operator+=(const Str& o) { return append(o.data(), o.n_); }
    Str& operator+=(const char* s) { return append(s, strlen(s)); }
    Str& operator+=(char c) { push_back(c); return *this; }
    Str substr(size_t pos, size_t n = npos) const {
        if (pos >= n_) return Str();
        if (n > n_ - pos) n = n_ - pos;
        return Str(p_ + pos, n);
    }
    size_t find(const char* s, size_t from = 0) const { return findn(s, strlen(s), from); }
    size_t find(const Str& s, size_t from = 0) const { return findn(s.data(), s.n_, from); }
    size_t find(char c, size_t from = 0) const {
        for (size_t i = from; i < n_; i++) if (p_[i] == c) return i;
        return npos;
    }
    Str& erase(size_t pos, size_t n = npos) {
        if (pos >= n_) return *this;
        if (n > n_ - pos) n = n_ - pos;
        memmove(p_ + pos, p_ + pos + n, n_ - pos - n);
        n_ -= n; term();
        return *this;
    }
    char back() const { return p_[n_ - 1]; }
    int cmp(const char* s, size_t n) const {
        size_t m = n_ < n ? n_ : n;
        int r = m ? memcmp(c_str(), s, m) : 0;
        if (r) return r;
        return n_ == n ? 0 : (n_ < n ? -1 : 1);
    }
private:
    char* p_; size_t n_, cap_;
    void term() { if (p_) p_[n_] = 0; }
    void assign(const char* s, size_t n) {
        if (n && p_ && s >= p_ && s < p_ + n_) { Str t(s, n); assign(t.data(), n); return; }
        if (n >= ((size_t)-1) / 2) n = 0;     // absurd size: treat as empty
        n_ = 0;
        reserve(n);
        if (n) memcpy(p_, s, n);
        n_ = n; term();
    }
    size_t findn(const char* s, size_t m, size_t from) const {
        if (m == 0) return from <= n_ ? from : npos;
        for (size_t i = from; i + m <= n_; i++) if (memcmp(p_ + i, s, m) == 0) return i;
        return npos;
    }
};
inline bool operator==(const Str& a, const Str& b) { return a.cmp(b.data(), b.size()) == 0; }
inline bool operator==(const Str& a, const char* b) { return a.cmp(b, strlen(b)) == 0; }
inline bool operator==(const char* a, const Str& b) { return b == a; }
inline bool operator!=(const Str& a, const Str& b) { return !(a == b); }
inline bool operator!=(const Str& a, const char* b) { return !(a == b); }
inline bool operator!=(const char* a, const Str& b) { return !(b == a); }
inline bool operator<(const Str& a, const Str& b) { return a.cmp(b.data(), b.size()) < 0; }
inline Str operator+(const Str& a, const Str& b) { Str r(a); r += b; return r; }
inline Str operator+(const Str& a, const char* b) { Str r(a); r += b; return r; }
inline Str operator+(const char* a, const Str& b) { Str r(a); r += b; return r; }
inline Str operator+(const Str& a, char b) { Str r(a); r += b; return r; }

template <class T> class Vec {
public:
    Vec() : p_(0), n_(0), cap_(0) {}
    Vec(const Vec& o) : p_(0), n_(0), cap_(0) { *this = o; }
    ~Vec() { delete[] p_; }
    Vec& operator=(const Vec& o) {
        if (this == &o) return *this;
        T* np = o.n_ ? new T[o.n_] : 0;
        for (size_t i = 0; i < o.n_; i++) np[i] = o.p_[i];
        delete[] p_;
        p_ = np; n_ = o.n_; cap_ = o.n_;
        return *this;
    }
    size_t size() const { return n_; }
    bool empty() const { return n_ == 0; }
    void clear() { n_ = 0; }
    void reserve(size_t n) {
        if (n <= cap_) return;
        T* np = new T[n];
        for (size_t i = 0; i < n_; i++) np[i] = p_[i];
        delete[] p_;
        p_ = np; cap_ = n;
    }
    void push_back(const T& v) {
        if (n_ == cap_) {
            T copy(v);                        // v may live inside the buffer
            reserve(cap_ ? cap_ * 2 : 4);
            p_[n_++] = copy;
        } else p_[n_++] = v;
    }
    void pop_back() { n_--; }
    T& operator[](size_t i) { return p_[i]; }
    const T& operator[](size_t i) const { return p_[i]; }
    T& back() { return p_[n_ - 1]; }
    const T& back() const { return p_[n_ - 1]; }
    T* begin() { return p_; }
    T* end() { return p_ + n_; }
    const T* begin() const { return p_; }
    const T* end() const { return p_ + n_; }
    void erase(T* at) { for (T* q = at; q + 1 < p_ + n_; q++) *q = *(q + 1); n_--; }
private:
    T* p_; size_t n_, cap_;
};

} // namespace yt
#endif

#endif
