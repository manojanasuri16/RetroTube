// Port of pys60/translit.py. Unicode lays the 8 scripts out in the same order
// (ISCII), so one table indexed by the offset inside each block serves all.
#include "translit.h"


namespace yt {
namespace {

const unsigned int kBlocks[8] = {0x0980, 0x0A00, 0x0A80, 0x0B00,
                                 0x0B80, 0x0C00, 0x0C80, 0x0D00};

// Block base of cp, or 0 when cp is not in one of the 8 scripts.
unsigned int BlockOf(unsigned int cp) {
    for (int i = 0; i < 8; i++) {
        if (cp >= kBlocks[i] && cp < kBlocks[i] + 0x80) return kBlocks[i];
    }
    return 0;
}

// Independent vowels.
const char* Independent(unsigned int k) {
    switch (k) {
        case 0x05: return "a";
        case 0x06: return "aa";
        case 0x07: return "i";
        case 0x08: return "ee";
        case 0x09: return "u";
        case 0x0A: return "oo";
        case 0x0B: return "ru";
        case 0x0C: return "lu";
        case 0x0E: return "e";
        case 0x0F: return "ee";
        case 0x10: return "ai";
        case 0x12: return "o";
        case 0x13: return "oo";
        case 0x14: return "au";
    }
    return 0;
}

// Consonants (each one carries an implicit 'a' unless a sign or virama follows).
const char* Consonant(unsigned int k) {
    switch (k) {
        case 0x15: return "k";
        case 0x16: return "kh";
        case 0x17: return "g";
        case 0x18: return "gh";
        case 0x19: return "n";
        case 0x1A: return "ch";
        case 0x1B: return "chh";
        case 0x1C: return "j";
        case 0x1D: return "jh";
        case 0x1E: return "n";
        case 0x1F: return "t";
        case 0x20: return "th";
        case 0x21: return "d";
        case 0x22: return "dh";
        case 0x23: return "n";
        case 0x24: return "t";
        case 0x25: return "th";
        case 0x26: return "d";
        case 0x27: return "dh";
        case 0x28: return "n";
        case 0x29: return "n";
        case 0x2A: return "p";
        case 0x2B: return "ph";
        case 0x2C: return "b";
        case 0x2D: return "bh";
        case 0x2E: return "m";
        case 0x2F: return "y";
        case 0x30: return "r";
        case 0x31: return "r";
        case 0x32: return "l";
        case 0x33: return "l";
        case 0x34: return "zh";
        case 0x35: return "v";
        case 0x36: return "sh";
        case 0x37: return "sh";
        case 0x38: return "s";
        case 0x39: return "h";
    }
    return 0;
}

// Vowel signs (replace the implicit 'a').
const char* Sign(unsigned int k) {
    switch (k) {
        case 0x3E: return "aa";
        case 0x3F: return "i";
        case 0x40: return "ee";
        case 0x41: return "u";
        case 0x42: return "oo";
        case 0x43: return "ru";
        case 0x44: return "ruu";
        case 0x46: return "e";
        case 0x47: return "ee";
        case 0x48: return "ai";
        case 0x4A: return "o";
        case 0x4B: return "oo";
        case 0x4C: return "au";
        case 0x57: return "au";
    }
    return 0;
}

// Anusvara, visarga, candrabindu.
const char* Misc(unsigned int k) {
    switch (k) {
        case 0x01: return "n";
        case 0x02: return "m";
        case 0x03: return "h";
    }
    return 0;
}

void AppendUtf8(Str& out, unsigned int cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Decodes UTF-8 into code points; each bad byte becomes U+FFFD.
void DecodeUtf8(const Str& s, Vec<unsigned int>& cps) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        unsigned int cp = 0xFFFD;
        size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && c >= 0xC2) {
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
        } else if ((c & 0xF8) == 0xF0 && c <= 0xF4) {
            len = 4;
        }
        if (len > 1) {
            if (i + len > n) {
                len = 1;
            } else {
                unsigned int v = c & (0xFF >> (len + 1));
                bool bad = false;
                for (size_t k = 1; k < len && !bad; k++) {
                    unsigned char cc = static_cast<unsigned char>(s[i + k]);
                    bad = (cc & 0xC0) != 0x80;
                    v = (v << 6) | (cc & 0x3F);
                }
                if (bad) {
                    len = 1;
                } else {
                    cp = v;
                }
            }
        }
        cps.push_back(cp);
        i += len;
    }
}

}  // namespace

Str Romanize(const Str& utf8) {
    Vec<unsigned int> cps;
    DecodeUtf8(utf8, cps);

    bool needs = false;
    for (size_t i = 0; i < cps.size() && !needs; i++) {
        needs = cps[i] >= 0x0980 && cps[i] <= 0x0DFF;
    }
    if (!needs) return utf8;

    Str out;
    bool pending = false;  // a consonant was written, its 'a' may follow
    for (size_t i = 0; i < cps.size(); i++) {
        unsigned int cp = cps[i];
        unsigned int b = BlockOf(cp);
        if (b == 0) {
            if (pending) {
                out += 'a';
                pending = false;
            }
            AppendUtf8(out, cp);
            continue;
        }
        unsigned int k = cp - b;
        const char* r = Consonant(k);
        if (r) {
            if (pending) out += 'a';
            out += r;
            pending = true;
            continue;
        }
        r = Sign(k);
        if (r) {
            out += r;
            pending = false;
            continue;
        }
        if (k == 0x4D) {  // virama: no vowel after this consonant
            pending = false;
            continue;
        }
        r = Independent(k);
        if (!r) r = Misc(k);
        if (r) {
            if (pending) {
                out += 'a';
                pending = false;
            }
            out += r;
            continue;
        }
        if (k >= 0x66 && k <= 0x6F) {  // Indic digits
            if (pending) {
                out += 'a';
                pending = false;
            }
            out += static_cast<char>('0' + (k - 0x66));
        }
        // else: nukta, tone and length marks, rare letters: dropped, pending kept
    }
    if (pending) out += 'a';
    return out;
}

}  // namespace yt
