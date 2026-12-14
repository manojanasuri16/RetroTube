// ui_text: UTF-8 text into the UI, through the romanise hook.
// Romanising: yt::Romanize (core/translit.cpp, linked in; yt::Str, no STL).
#ifndef UI_TEXT_H
#define UI_TEXT_H
#include <e32base.h>

void UiSetRomanize(TBool aOn);
TBool UiRomanizeOn();
// UTF-8 -> UTF-16, romanised when the setting is on.
HBufC* UiTextL(const char* aUtf8);
#endif
