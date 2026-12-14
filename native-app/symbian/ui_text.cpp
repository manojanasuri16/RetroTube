// ui_text: see ui_text.h. Romanising goes through core/translit.cpp
// (yt::Romanize on yt::Str: no STL, MACRO YT_OWN_CONTAINERS on Symbian).
#include "ui_text.h"
#include "ui_gfx.h"
#include "translit.h"

static TBool gRomanize = EFalse;

void UiSetRomanize(TBool aOn) { gRomanize = aOn; }
TBool UiRomanizeOn() { return gRomanize; }

HBufC* UiTextL(const char* aUtf8)
    {
    if (!aUtf8) return HBufC::NewL(0);
    if (gRomanize)
        {
        yt::Str r = yt::Romanize(yt::Str(aUtf8));
        return UiFromUtf8L(r.c_str());
        }
    return UiFromUtf8L(aUtf8);
    }
