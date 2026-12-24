// Shift-JIS (code page 932) for Android, whose iconv does not know it. Elsewhere the system converts.
#pragma once

#include <cstdint>

namespace amg::cp932 {

struct Pair {
    uint16_t code, character;
};
inline constexpr Pair TABLE[] = {
#include "cp932.inc"
};

// 0 when there is none. ASCII is the caller's.
inline unsigned to_unicode(unsigned code) {
    for (const Pair& p : TABLE)
        if (p.code == code) return p.character;
    return 0;
}
inline unsigned from_unicode(unsigned character) {
    for (const Pair& p : TABLE)
        if (p.character == character) return p.code;
    return 0;
}

}  // namespace amg::cp932
