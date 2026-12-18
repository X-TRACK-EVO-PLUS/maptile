/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_TILT_H
#define MAPTILE_TILT_H
#include "maptile/geom.h"

namespace MapTile {
/// Degrees: above it the near edge of a view comes close to the eye
constexpr float MAX_PITCH = 70.0f;

/*
 * A pinhole camera over a map that lies on the ground: the flat view (the map turned by the bearing, y down) is tilted about
 * the horizontal line through the centre of the view, so that its top goes away from the eye. A point (x, y) of the flat
 * view, in pixels from the centre, is at the distance depth = eye - y sin(pitch) from the eye and lands at
 *   (eye x / depth, eye y cos(pitch) / depth)
 * from the centre. At pitch 0 that is the point itself; the centre never moves. Far points do not reach the horizon, they
 * come near it: it is at eye / tan(pitch) above the centre.
 */
struct Tilt {
    float pitch = 0; /* degrees from looking straight down */
    float eye = 1; /* distance from the eye to the centre, and the focal length, in pixels */

    bool tilted() const { return pitch > 0.01f; }

    /* False for a point that is on or behind the eye's plane: it has no place on the screen */
    bool project(Vec2 p, Vec2& out) const;
    /* Where a point of the flat view that is `height` pixels over the ground is seen: up the screen by sin(pitch) height, and nearer */
    bool project(Vec2 p, float height, Vec2& out) const;
    /* Where the eye is over the flat view, from the centre (the height of it is eye cos(pitch)): a wall is seen from the side that
     * this point is on */
    Vec2 eyeOnGround() const;
    /* The point of the flat view that is seen at `s`, from the centre. False at or above the horizon, where there is none. */
    bool unproject(Vec2 s, Vec2& out) const;
    /* Like unproject(), but for a point that is above the horizon or further than `farY` up (negative, from the centre): the point
     * of the line y = farY that is seen in the same column of the screen */
    Vec2 unprojectLimited(Vec2 s, float farY) const;
    /* Distance from the eye of the point of the flat view that is y pixels below the centre (negative above) */
    float depthAt(float y) const;
    /* Pixels from the centre of the horizon on the screen, negative above it; -infinity for a view that is not tilted */
    float horizonY() const;
};
} // namespace MapTile
#endif // MAPTILE_TILT_H
