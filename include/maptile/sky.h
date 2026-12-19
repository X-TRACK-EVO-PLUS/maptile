/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_SKY_H
#define MAPTILE_SKY_H
#include "maptile/geom.h"
#include <cstdint>
#include <vector>

namespace MapTile {
/* The colours of the sky over a tilted view: the zenith at the top, the horizon at the bottom (the colour of the fog, so that the
 * ground and the sky meet without a line), and the clouds, which cover `cover` of it (0: none, 1: overcast) */
struct SkyStyle {
    Color zenith { 0x86, 0xb6, 0xe8 };
    Color horizon { 0xee, 0xee, 0xee };
    Color cloud { 0xff, 0xff, 0xff };
    float cover = 0.35f;
};

/*
 * A strip of sky, `width` x `height`, top row first, for a view that turns: column 0 follows the last one, so that copies of it side
 * by side are one sky with no seam, and a caller that moves them by the bearing turns the sky with the map. The clouds are on a plane
 * over the eye, seen in perspective: large at the top, smaller and flatter down to the horizon, where they go into the haze. The
 * same arguments give the same pixels.
 */
void renderSky(int width, int height, const SkyStyle& style, uint32_t seed, std::vector<Color>& out);
} // namespace MapTile
#endif // MAPTILE_SKY_H
