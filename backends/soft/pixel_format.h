/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_SOFT_PIXEL_FORMAT_H
#define MAPTILE_SOFT_PIXEL_FORMAT_H
#include <cstdint>

namespace MapTile {
/* The pixels of the software canvas: 0xAARRGGBB in a 32 bit word, the alpha of a pixel on a picture always opaque */
namespace argb {
    const uint32_t OPAQUE = 0xFF000000u;
    /* Red and blue in one word and green in another: three channels are mixed with two multiplications */
    const uint32_t RB_MASK = 0x00FF00FFu;
    const uint32_t G_MASK = 0x0000FF00u;
    const uint32_t CHANNEL_MASK = 0xFFu;
    const int CHANNEL_MAX = 255;
    const unsigned RED_SHIFT = 16;
    const unsigned GREEN_SHIFT = 8;
}
}
#endif // MAPTILE_SOFT_PIXEL_FORMAT_H
