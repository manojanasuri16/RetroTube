#include "json.h"
#include <stdlib.h>
#include <string.h>

namespace yt {

#ifdef YT_OWN_CONTAINERS
const size_t Str::npos = (size_t)-1;
#endif

static Json g_null;

Json::Json() : t_(Null), n_(0.0), b_(false) {}

Json::Json(const Json& o) : t_(Null), n_(0.0), b_(false) { *this = o; }

Json& Json::operator=(const Json& o) {
    if (this == &o) return *this;
    clear();
    t_ = o.t_; n_ = o.n_; b_ = o.b_; s_ = o.s_; keys_ = o.keys_;
    kids_.reserve(o.kids_.size());
    for (size_t i = 0; i < o.kids_.size(); i++) kids_.push_back(new Json(*o.kids_[i]));
    return *this;
}

Json::~Json() { clear(); }

void Json::clear() {
    for (size_t i = 0; i < kids_.size(); i++) delete kids_[i];
    kids_.clear(); keys_.clear(); s_.clear();
    t_ = Null; n_ = 0.0; b_ = false;
}

int Json::toInt() const { return t_ == Num ? (int)n_ : 0; }

const yt::Str& Json::str() const {
    static const yt::Str empty;
    if (t_ == Str) return s_;
    
    return empty;
}

size_t Json::size() const { return (t_ == Arr || t_ == Obj) ? kids_.size() : 0; }

const Json& Json::at(size_t i) const {
    if ((t_ == Arr || t_ == Obj) && i < kids_.size()) return *kids_[i];
    return g_null;
}

const Json& Json::get(const char* k) const {
    if (t_ != Obj) return g_null;
    for (size_t i = keys_.size(); i > 0; i--)
        if (keys_[i - 1] == k) return *kids_[i - 1];
    return g_null;
}

bool Json::has(const char* k) const {
    if (t_ != Obj) return false;
    for (size_t i = 0; i < keys_.size(); i++) if (keys_[i] == k) return true;
    return false;
}

const char* Json::key(size_t i) const {
    if (t_ == Obj && i < keys_.size()) return keys_[i].c_str();
    return "";
}

const Json& Json::path(const char* p) const {
    const Json* cur = this;
    while (*p) {
        const char* e = strchr(p, '.');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        yt::Str seg(p, n);
        if (cur->t_ == Arr) {
            bool digits = n > 0;
            for (size_t i = 0; i < n; i++) if (seg[i] < '0' || seg[i] > '9') digits = false;
            if (!digits) return g_null;
            cur = &cur->at((size_t)atol(seg.c_str()));
        } else if (cur->t_ == Obj) {
            cur = &cur->get(seg.c_str());
        } else {
            return g_null;
        }
        if (cur->t_ == Null) return g_null;
        p += n;
        if (*p == '.') p++;
    }
    return *cur;
}

bool Json::truthy() const {
    switch (t_) {
    case Null: return false;
    case Bool: return b_;
    case Num: return n_ != 0.0;
    case Str: return !s_.empty();
    default: return !kids_.empty();
    }
}

// ------------------------------------------------------------------ parser
class JsonParser {
public:
    JsonParser(const char* d, size_t n) : p_(d), e_(d + n) {}
    bool run(Json& out) {
        if (e_ - p_ >= 3 && (unsigned char)p_[0] == 0xEF && (unsigned char)p_[1] == 0xBB &&
            (unsigned char)p_[2] == 0xBF) p_ += 3;
        ws();
        if (!value(out, 0)) return false;
        ws();
        return p_ == e_;
    }
private:
    const char* p_;
    const char* e_;

    void ws() { while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) p_++; }

    bool lit(const char* w) {
        size_t n = strlen(w);
        if ((size_t)(e_ - p_) < n || memcmp(p_, w, n) != 0) return false;
        p_ += n;
        return true;
    }

    bool value(Json& o, int depth) {
        if (p_ >= e_) return false;
        if (depth > Json::kMaxDepth) return false;
        char c = *p_;
        if (c == '{') return object(o, depth);
        if (c == '[') return array(o, depth);
        if (c == '"') { o.t_ = Json::Str; return string(o.s_); }
        if (c == 't') { if (!lit("true")) return false; o.t_ = Json::Bool; o.b_ = true; return true; }
        if (c == 'f') { if (!lit("false")) return false; o.t_ = Json::Bool; o.b_ = false; return true; }
        if (c == 'n') { if (!lit("null")) return false; o.t_ = Json::Null; return true; }
        return number(o);
    }

    bool number(Json& o) {
        const char* s = p_;
        if (p_ < e_ && *p_ == '-') p_++;
        const char* d0 = p_;
        while (p_ < e_ && *p_ >= '0' && *p_ <= '9') p_++;
        if (p_ == d0) return false;
        if (p_ < e_ && *p_ == '.') {
            p_++;
            const char* f0 = p_;
            while (p_ < e_ && *p_ >= '0' && *p_ <= '9') p_++;
            if (p_ == f0) return false;
        }
        if (p_ < e_ && (*p_ == 'e' || *p_ == 'E')) {
            p_++;
            if (p_ < e_ && (*p_ == '+' || *p_ == '-')) p_++;
            const char* x0 = p_;
            while (p_ < e_ && *p_ >= '0' && *p_ <= '9') p_++;
            if (p_ == x0) return false;
        }
        Str tmp(s, (size_t)(p_ - s));
        o.t_ = Json::Num;
        o.n_ = strtod(tmp.c_str(), 0);
        return true;
    }

    static void putUtf8(Str& s, unsigned long cp) {
        if (cp < 0x80) s += (char)cp;
        else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) {
            s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F));
            s += (char)(0x80 | (cp & 0x3F));
        } else {
            s += (char)(0xF0 | (cp >> 18)); s += (char)(0x80 | ((cp >> 12) & 0x3F));
            s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F));
        }
    }

    bool hex4(unsigned long& v) {
        if (e_ - p_ < 4) return false;
        v = 0;
        for (int i = 0; i < 4; i++) {
            char c = *p_++;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned long)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned long)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned long)(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool string(Str& out) {
        p_++;                                   // opening quote
        out.clear();
        while (p_ < e_) {
            unsigned char c = (unsigned char)*p_;
            if (c == '"') { p_++; return true; }
            if (c < 0x20) return false;
            if (c != '\\') {
                const char* s = p_;
                while (p_ < e_ && (unsigned char)*p_ != '"' && *p_ != '\\' && (unsigned char)*p_ >= 0x20) p_++;
                out.append(s, (size_t)(p_ - s));
                continue;
            }
            p_++;
            if (p_ >= e_) return false;
            char x = *p_++;
            switch (x) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned long cp;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00) {
                    unsigned long lo = 0;
                    if (e_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u') {
                        const char* save = p_;
                        p_ += 2;
                        if (hex4(lo) && lo >= 0xDC00 && lo < 0xE000)
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else { p_ = save; cp = 0xFFFD; }
                    } else cp = 0xFFFD;
                } else if (cp >= 0xDC00 && cp < 0xE000) cp = 0xFFFD;
                putUtf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        return false;
    }

    bool array(Json& o, int depth) {
        p_++;
        o.t_ = Json::Arr;
        ws();
        if (p_ < e_ && *p_ == ']') { p_++; return true; }
        for (;;) {
            ws();
            Json* c = new Json;
            o.kids_.push_back(c);
            if (!value(*c, depth + 1)) return false;
            ws();
            if (p_ >= e_) return false;
            if (*p_ == ',') { p_++; continue; }
            if (*p_ == ']') { p_++; return true; }
            return false;
        }
    }

    bool object(Json& o, int depth) {
        p_++;
        o.t_ = Json::Obj;
        ws();
        if (p_ < e_ && *p_ == '}') { p_++; return true; }
        for (;;) {
            ws();
            if (p_ >= e_ || *p_ != '"') return false;
            Str k;
            if (!string(k)) return false;
            ws();
            if (p_ >= e_ || *p_ != ':') return false;
            p_++;
            ws();
            Json* c = new Json;
            o.keys_.push_back(k);
            o.kids_.push_back(c);
            if (!value(*c, depth + 1)) return false;
            ws();
            if (p_ >= e_) return false;
            if (*p_ == ',') { p_++; continue; }
            if (*p_ == '}') { p_++; return true; }
            return false;
        }
    }
};

bool Json::parse(const char* data, size_t len, Json& out) {
    out.clear();
    JsonParser p(data, len);
    if (!p.run(out)) { out.clear(); return false; }
    return true;
}

Str JsonQuote(const Str& s) {
    static const char* hexd = "0123456789abcdef";
    Str r = "\"";
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"') r += "\\\"";
        else if (c == '\\') r += "\\\\";
        else if (c == '\n') r += "\\n";
        else if (c == '\r') r += "\\r";
        else if (c == '\t') r += "\\t";
        else if (c < 0x20) { r += "\\u00"; r += hexd[c >> 4]; r += hexd[c & 15]; }
        else r += (char)c;
    }
    r += '"';
    return r;
}

} // namespace yt
