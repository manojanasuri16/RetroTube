// Indic romanisation for the phone's fonts (port of pys60/translit.py).
// The 808 draws Devanagari (Hindi) but has no glyphs for Telugu, Tamil, Kannada,
// Malayalam, Bengali, Gujarati, Gurmukhi or Oriya; those become Latin letters.
// Portable C++98: no Symbian headers.
#ifndef YT_TRANSLIT_H
#define YT_TRANSLIT_H

#include "ytstr.h"


namespace yt {

// utf8 in, utf8 out. Latin, Hindi, digits and punctuation are left alone.
// Invalid UTF-8 bytes are read as U+FFFD.
Str Romanize(const Str& utf8);

}  // namespace yt

#endif
