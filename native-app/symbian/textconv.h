// textconv.h: UTF-8 <-> UTF-16 at the Symbian/core boundary (header only, no charconv needed).
#ifndef YT_TEXTCONV_H
#define YT_TEXTCONV_H
#include <e32base.h>
#include "ytstr.h"

namespace tc {

// UTF-8 bytes -> UTF-16 descriptor (truncates at aOut.MaxLength(); bad bytes -> U+FFFD).
static inline void ToUtf16(const char* aS, TInt aLen, TDes& aOut)
{
    aOut.Zero();
    const unsigned char* s = (const unsigned char*)aS;
    TInt i = 0;
    while (i < aLen) {
        TUint32 c = s[i];
        TInt n = 0;
        if (c < 0x80) n = 0;
        else if ((c & 0xE0) == 0xC0) { c &= 0x1F; n = 1; }
        else if ((c & 0xF0) == 0xE0) { c &= 0x0F; n = 2; }
        else if ((c & 0xF8) == 0xF0) { c &= 0x07; n = 3; }
        else { c = 0xFFFD; n = 0; }
        i++;
        for (TInt k = 0; k < n; k++) {
            if (i < aLen && (s[i] & 0xC0) == 0x80) { c = (c << 6) | (s[i] & 0x3F); i++; }
            else { c = 0xFFFD; break; }
        }
        if (c > 0x10FFFF) c = 0xFFFD;
        if (c >= 0x10000) {
            if (aOut.Length() + 2 > aOut.MaxLength()) return;
            c -= 0x10000;
            aOut.Append((TUint16)(0xD800 + (c >> 10)));
            aOut.Append((TUint16)(0xDC00 + (c & 0x3FF)));
        } else {
            if (aOut.Length() + 1 > aOut.MaxLength()) return;
            aOut.Append((TUint16)c);
        }
    }
}
static inline void ToUtf16(const yt::Str& aS, TDes& aOut) { ToUtf16(aS.data(), (TInt)aS.size(), aOut); }
static inline void ToUtf16(const TDesC8& aS, TDes& aOut) { ToUtf16((const char*)aS.Ptr(), aS.Length(), aOut); }

static inline HBufC* ToUtf16L(const char* aS, TInt aLen)
{
    HBufC* h = HBufC::NewL(aLen + 1);     // UTF-16 length <= UTF-8 length
    TPtr p = h->Des();
    ToUtf16(aS, aLen, p);
    return h;
}
static inline HBufC* ToUtf16L(const yt::Str& aS) { return ToUtf16L(aS.data(), (TInt)aS.size()); }

// UTF-16 -> UTF-8 (lone surrogates -> U+FFFD)
static inline void ToUtf8(const TDesC& aIn, yt::Str& aOut)
{
    aOut.clear();
    TInt n = aIn.Length();
    for (TInt i = 0; i < n; i++) {
        TUint32 c = aIn[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && aIn[i + 1] >= 0xDC00 && aIn[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (aIn[i + 1] - 0xDC00);
            i++;
        } else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        if (c < 0x80) aOut.push_back((char)c);
        else if (c < 0x800) { aOut.push_back((char)(0xC0 | (c >> 6))); aOut.push_back((char)(0x80 | (c & 0x3F))); }
        else if (c < 0x10000) {
            aOut.push_back((char)(0xE0 | (c >> 12))); aOut.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
            aOut.push_back((char)(0x80 | (c & 0x3F)));
        } else {
            aOut.push_back((char)(0xF0 | (c >> 18))); aOut.push_back((char)(0x80 | ((c >> 12) & 0x3F)));
            aOut.push_back((char)(0x80 | ((c >> 6) & 0x3F))); aOut.push_back((char)(0x80 | (c & 0x3F)));
        }
    }
}
static inline yt::Str ToUtf8(const TDesC& aIn) { yt::Str s; ToUtf8(aIn, s); return s; }

static inline TPtrC8 Ptr8(const yt::Str& aS) { return TPtrC8((const TUint8*)aS.data(), (TInt)aS.size()); }
static inline yt::Str Str8(const TDesC8& aD) { return yt::Str((const char*)aD.Ptr(), (size_t)aD.Length()); }

} // namespace tc
#endif
