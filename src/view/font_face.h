// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace view::fonts {

// Fixed-cell 1-bit bitmap face: each glyph is (ascent + descent) rows of
// `advance` pixels, most significant bit leftmost.
struct Face {
    int advance;
    int ascent;
    int descent;
    const uint8_t* rows;
};

} // namespace view::fonts
