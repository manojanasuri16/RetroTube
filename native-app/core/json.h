// RetroYTM core: JSON DOM + parser. Portable C++98, namespace yt.
//
// DECISION (strings/containers): yt::Str and yt::Vec<T> (core/ytstr.h). The Belle/Open C++ STLport
// headers (symbian-sdk/s60_32/epoc32/include/belle/stdapis/stlportv5) do NOT compile with the S60 3.2
// SDK headers on gcce (redefinitions of std::nothrow_t, uncaught_exception, operator new, missing
// __e32_atomic_*), and symbian-s60v3-toolchain/s60_32 has no STL at all. So the Symbian build defines
// MACRO YT_OWN_CONTAINERS and uses tiny own classes (no STL, no exceptions, libc only). Host builds use
// std::string / std::vector underneath (Str == std::string), so ARCH.md's std::string signatures hold
// there. Rules for the old GCC: no in-class member initialisers, no C++11, no exceptions.
// One file-scope static (the shared Null node in json.cpp) means this must live in an EXE (writable
// static data), as the app does.
//
// UTF-8 in, UTF-8 out. \uXXXX escapes incl. surrogate pairs are decoded to UTF-8 (lone surrogate ->
// U+FFFD). Nesting is limited to Json::kMaxDepth (parse fails beyond it). Children are held by
// pointer so growing an array never deep-copies subtrees.
#ifndef YT_JSON_H
#define YT_JSON_H

#include "ytstr.h"
#include <stddef.h>

namespace yt {

class Json {
public:
    enum Type { Null, Bool, Num, Str, Arr, Obj };
    enum { kMaxDepth = 128 };

    Json();
    Json(const Json& o);
    Json& operator=(const Json& o);
    ~Json();

    Type type() const { return t_; }
    bool isNull() const { return t_ == Null; }
    bool isBool() const { return t_ == Bool; }
    bool isStr() const { return t_ == Str; }
    bool isNum() const { return t_ == Num; }
    bool isArr() const { return t_ == Arr; }
    bool isObj() const { return t_ == Obj; }
    double num() const { return t_ == Num ? n_ : 0.0; }
    int toInt() const;                 // Num truncated, 0 otherwise
    bool b() const { return t_ == Bool && b_; }
    const yt::Str& str() const;    // UTF-8; empty for non-strings
    size_t size() const;               // array/object member count, else 0
    const Json& at(size_t i) const;    // array/object member value; out of range -> shared Null
    const Json& get(const char* key) const;   // object member (last duplicate wins); missing -> Null
    bool has(const char* key) const;
    const Json& path(const char* dotted) const; // "a.b.0.c": digits index arrays
    const char* key(size_t i) const;   // object member name i ("" if out of range)

    // Truthiness like Python's `x or default`: non-empty string/array/object, non-zero number, true.
    bool truthy() const;

    static bool parse(const char* data, size_t len, Json& out);
    static bool parse(const yt::Str& s, Json& out) { return parse(s.data(), s.size(), out); }

private:
    friend class JsonParser;
    void clear();
    Type t_;
    double n_;
    bool b_;
    yt::Str s_;
    Vec<Json*> kids_;
    Vec<yt::Str> keys_;
};

// JSON string literal (with quotes) for UTF-8 text: escapes quote, backslash, control chars.
Str JsonQuote(const Str& s);

} // namespace yt

#endif
