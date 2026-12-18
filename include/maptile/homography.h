/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_HOMOGRAPHY_H
#define MAPTILE_HOMOGRAPHY_H
#include "maptile/geom.h"

namespace MapTile {
/*
 * A projective transform of the plane, for a bitmap that is seen at an angle (a tile on the ground of a tilted map):
 *   w  = m[2][0] x + m[2][1] y + m[2][2]
 *   x' = (m[0][0] x + m[0][1] y + m[0][2]) / w
 *   y' = (m[1][0] x + m[1][1] y + m[1][2]) / w
 * The layout of the matrix is that of lv_matrix_t, so it can be handed over as it is.
 */
struct Homography {
    float m[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };

    /* w of a point: it is positive in front of the vanishing line, and on or behind it the point has no place on the screen */
    float w(Vec2 p) const { return m[2][0] * p.x + m[2][1] * p.y + m[2][2]; }

    Vec2 apply(Vec2 p) const
    {
        const float iw = 1.0f / w(p);
        return { (m[0][0] * p.x + m[0][1] * p.y + m[0][2]) * iw, (m[1][0] * p.x + m[1][1] * p.y + m[1][2]) * iw };
    }

    /*
     * The transform that does this one and then moves by (dx, dy). A move after the division by w is a move of the rows of x and y
     * by w times the distance, so it is not the same as adding to the third column.
     */
    Homography thenTranslate(float dx, float dy) const
    {
        Homography h;
        for (int k = 0; k < 3; k++) {
            h.m[0][k] = m[0][k] + dx * m[2][k];
            h.m[1][k] = m[1][k] + dy * m[2][k];
            h.m[2][k] = m[2][k];
        }
        return h;
    }

    /*
     * The transform that puts the rectangle (0, 0) to (width, height) onto the quad q, whose corners are those of the rectangle
     * in the order top left, top right, bottom right, bottom left. False if there is none: the quad is not convex, or two of its
     * corners are the same, or three are in a line, or a corner of the rectangle would be on or behind the vanishing line.
     */
    static bool rectToQuad(float width, float height, const Vec2 q[4], Homography& out);
};
} // namespace MapTile
#endif // MAPTILE_HOMOGRAPHY_H
