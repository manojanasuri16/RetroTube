#include "auth.h"
#include "ytm.h"

namespace auth {

static yt::Str Trim(const yt::Str& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}

static yt::Str Lower(const yt::Str& s)
{
    yt::Str r;
    for (size_t i = 0; i < s.size(); i++) { char c = s[i]; r.push_back(c >= 'A' && c <= 'Z' ? (char)(c + 32) : c); }
    return r;
}

static bool EndsWith(const yt::Str& s, const char* t)
{
    size_t n = strlen(t);
    return s.size() >= n && s.substr(s.size() - n) == t;
}

static bool Seen(const yt::Vec<yt::Str>& names, const yt::Str& n)
{
    for (size_t i = 0; i < names.size(); i++) if (names[i] == n) return true;
    return false;
}

yt::Str ParseCookie(const yt::Str& aText)
{
    yt::Vec<yt::Str> names, values;
    size_t pos = 0;
    while (pos <= aText.size()) {
        size_t e = pos;
        while (e < aText.size() && aText[e] != '\n' && aText[e] != '\r') e++;
        yt::Str s = Trim(aText.substr(pos, e - pos));
        pos = e + 1;
        if (s.size() >= 10 && s.substr(0, 10) == "#HttpOnly_") s = s.substr(10);
        else if (s.empty() || s[0] == '#') continue;
        // Netscape: 7 tab separated fields
        yt::Vec<yt::Str> f;
        size_t a = 0;
        for (;;) {
            size_t t = s.find('\t', a);
            if (t == yt::Str::npos) { f.push_back(s.substr(a)); break; }
            f.push_back(s.substr(a, t - a));
            a = t + 1;
        }
        if (f.size() >= 7) {
            yt::Str dom = f[0];
            while (!dom.empty() && dom[0] == '.') dom.erase(0, 1);
            dom = Lower(dom);
            if (dom == "youtube.com" || EndsWith(dom, ".youtube.com")) {
                yt::Str n = Trim(f[5]);
                if (!n.empty() && !Seen(names, n)) { names.push_back(n); values.push_back(Trim(f[6])); }
            }
            continue;
        }
        if (s.size() >= 7 && Lower(s.substr(0, 7)) == "cookie:") s = s.substr(7);
        a = 0;
        while (a <= s.size()) {
            size_t sc = s.find(';', a);
            yt::Str p = s.substr(a, sc == yt::Str::npos ? yt::Str::npos : sc - a);
            a = sc == yt::Str::npos ? s.size() + 1 : sc + 1;
            size_t eq = p.find('=');
            if (eq == yt::Str::npos) continue;
            yt::Str n = Trim(p.substr(0, eq));
            if (!n.empty() && !Seen(names, n)) { names.push_back(n); values.push_back(Trim(p.substr(eq + 1))); }
        }
    }
    yt::Str out;
    for (size_t i = 0; i < names.size(); i++) {
        if (i) out += "; ";
        out += names[i]; out += "="; out += values[i];
    }
    if (yt::SapisidOf(out).empty()) return yt::Str();
    return out;
}

yt::Str ReadCookieFile(RFs& aFs, const TDesC& aPath)
{
    RFile f;
    if (f.Open(aFs, aPath, EFileRead | EFileShareAny) != KErrNone) return yt::Str();
    TInt size = 0;
    f.Size(size);
    yt::Str text;
    if (size > 0 && size < 65536) {
        HBufC8* h = HBufC8::New(size);
        if (h) {
            TPtr8 p = h->Des();
            if (f.Read(p) == KErrNone) text = yt::Str((const char*)p.Ptr(), (size_t)p.Length());
            delete h;
        }
    }
    f.Close();
    return ParseCookie(text);
}

} // namespace auth
