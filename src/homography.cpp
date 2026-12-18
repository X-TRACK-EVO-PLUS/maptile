/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/homography.h"
#include <cmath>

namespace MapTile {
/* The smallest w that a corner of the rectangle may have, w being 1 at the first: a corner a ten thousandth as near as that has the
 * image stretched out of use towards the vanishing line */
static const float MIN_W = 1e-4f;

/* Heckbert, "Fundamental Techniques for Projective Mappings": the unit square onto a quad */
bool Homography::rectToQuad(float width, float height, const Vec2 q[4], Homography& out)
{
    if (!(width > 0) || !(height > 0))
        return false;
    /* a convex quad turns the same way at each of its corners; a straight corner or a repeated one has no turn */
    float turn = 0;
    for (int i = 0; i < 4; i++) {
        const Vec2& a = q[i];
        const Vec2& b = q[(i + 1) & 3];
        const Vec2& c = q[(i + 2) & 3];
        const float cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        if (!std::isfinite(cross) || cross == 0)
            return false;
        if (turn == 0)
            turn = cross;
        else if ((cross > 0) != (turn > 0))
            return false;
    }
    const float x0 = q[0].x, y0 = q[0].y, x1 = q[1].x, y1 = q[1].y, x2 = q[2].x, y2 = q[2].y, x3 = q[3].x, y3 = q[3].y;
    const float sx = x0 - x1 + x2 - x3;
    const float sy = y0 - y1 + y2 - y3;
    float g = 0, h = 0;
    if (sx != 0 || sy != 0) {
        const float dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
        /* minus the turn at the third corner, which is not 0 */
        const float den = dx1 * dy2 - dx2 * dy1;
        g = (sx * dy2 - dx2 * sy) / den;
        h = (dx1 * sy - sx * dy1) / den;
    }
    /* w at the corners (u, v) of the unit square is 1, 1 + g, 1 + g + h and 1 + h */
    if (!(1 + g > MIN_W) || !(1 + h > MIN_W) || !(1 + g + h > MIN_W))
        return false;
    Homography r;
    /* the unit square is scaled to the rectangle first: u = x / width, v = y / height */
    r.m[0][0] = (x1 - x0 + g * x1) / width;
    r.m[0][1] = (x3 - x0 + h * x3) / height;
    r.m[0][2] = x0;
    r.m[1][0] = (y1 - y0 + g * y1) / width;
    r.m[1][1] = (y3 - y0 + h * y3) / height;
    r.m[1][2] = y0;
    r.m[2][0] = g / width;
    r.m[2][1] = h / height;
    r.m[2][2] = 1;
    out = r;
    return true;
}
} // namespace MapTile
