// Tiny shared logger: E:\retroytmn_log.txt (header only, thread-safe: no shared
// state, each call opens its own RFs/RFile and appends one line).
//   LogLine("text");  LogF("net %d ms", ms);  (Symbian format: %d %u %x %s(char*) %S(TDesC8*))
#ifndef YT_LOG_H
#define YT_LOG_H
#include <e32std.h>
#include <e32base.h>
#include <f32file.h>

_LIT(KYtLogPath, "E:\\retroytmn_log.txt");

static inline void LogLine(const char* aText)
{
    TBuf8<512> line;
    TTime now;
    now.HomeTime();
    TDateTime dt = now.DateTime();
    line.Format(_L8("%02d:%02d:%02d.%03d "), dt.Hour(), dt.Minute(), dt.Second(),
        dt.MicroSecond() / 1000);
    TPtrC8 t((const TUint8*)aText);
    line.Append(t.Left(line.MaxLength() - line.Length() - 2));
    line.Append(_L8("\r\n"));
    RFs fs;
    if (fs.Connect() != KErrNone) return;
    RFile f;
    TInt err = KErrInUse;
    for (TInt i = 0; i < 5 && err == KErrInUse; i++) {
        err = f.Open(fs, KYtLogPath, EFileWrite | EFileShareAny);
        if (err == KErrNotFound) err = f.Create(fs, KYtLogPath, EFileWrite | EFileShareAny);
        if (err == KErrInUse) User::After(2000);
    }
    if (err == KErrNone) {
        TInt pos = 0;
        f.Seek(ESeekEnd, pos);
        f.Write(line);
        f.Close();
    }
    fs.Close();
}

class TLogOverflow8 : public TDes8Overflow
{
public:
    void Overflow(TDes8&) {}      // too long: cut instead of panicking
};

static inline void LogF(const char* aFmt, ...)
{
    TBuf8<400> b;
    TPtrC8 fmt((const TUint8*)aFmt);
    VA_LIST list;
    VA_START(list, aFmt);
    TLogOverflow8 ov;
    b.AppendFormatList(fmt, list, &ov);
    VA_END(list);
    if (b.Length() > b.MaxLength() - 1) b.SetLength(b.MaxLength() - 1);
    b.Append(TChar(0));
    LogLine((const char*)b.Ptr());
}
#endif
