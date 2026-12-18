/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_CAMERA_H
#define MAPTILE_CAMERA_H
#include "maptile/geom.h"
#include "maptile/tilt.h"

namespace MapTile {

/// The pixels of a tile (of the side of a square) at the zoom where it is shown at its own size
const double TILE_PIXELS = 256.0;

/* Web Mercator "world" coordinates: x and y in [0, 1), y grows southwards. */
struct WorldPos {
    double x = 0.5;
    double y = 0.5;
    WorldPos() = default;

    constexpr WorldPos(double x_, double y_)
        : x(x_)
        , y(y_)
    {
    }
};

WorldPos lonLatToWorld(double lon, double lat);
void worldToLonLat(const WorldPos& w, double& lon, double& lat);
/* Ground distance of one world unit at `lat`, in metres. */
double metresPerWorldUnit(double lat);

/// How far up a tilted view lays out its labels, in heights of the view (the ground beyond is in the fog)
constexpr float TILT_LABEL_FAR = 0.8f;

/*
 * The view onto the map: a continuous zoom (tile size 256 px at zoom 0 covers
 * the world), a bearing and the screen position that shows the centre.
 * bearing is the compass direction that points up on screen.
 */
struct Camera {
    WorldPos center;
    float zoom = 14.0f;
    float bearing = 0.0f; /* degrees clockwise from north */
    float viewW = 240.0f;
    float viewH = 320.0f;
    Vec2 anchor { 120.0f, 160.0f }; /* screen position of `center` */
    /* Tilt of the view from looking straight down, in degrees (0 to MAX_PITCH), and how far up the map is shown, in heights of
     * the view: the tiles beyond are not drawn, and a caller covers the end of the map with a fog */
    float pitch = 0.0f;
    float tiltFar = 1.2f;

    void setCenterLonLat(double lon, double lat) { center = lonLatToWorld(lon, lat); }

    /* Screen pixels per world unit */
    double worldToPixel() const { return TILE_PIXELS * std::exp2((double)zoom); }

    /* Metres per screen pixel at the centre latitude */
    double metresPerPixel() const;

    /* The tilt of this camera; the eye is 1.5 times as far as the longer side of the view */
    Tilt tilt() const;

    /* toScreen() and toWorld() are those of the flat view, before the tilt */
    Vec2 toScreen(const WorldPos& w) const;
    WorldPos toWorld(Vec2 screen) const;

    /* The same, in a tilted view: where the point is on the screen, and the point that is at a place of the screen. False for a point
     * that has no place (behind the eye), and for a place at or above the horizon. */
    bool projectToScreen(const WorldPos& w, Vec2& out) const;
    bool unprojectFromScreen(Vec2 screen, WorldPos& out) const;

    /*
     * A flat camera for the ground that a tilted view lays its labels on: the same centre, bearing and zoom, a screen that is the
     * ground as far as TILT_LABEL_FAR and as wide as the view is there. A view that is not tilted is its own.
     */
    Camera groundView() const;

    Vec2 lonLatToScreen(double lon, double lat) const { return toScreen(lonLatToWorld(lon, lat)); }

    void screenToLonLat(Vec2 s, double& lon, double& lat) const { worldToLonLat(toWorld(s), lon, lat); }

    /* Move the centre by a screen-space drag (dx, dy) in pixels; in a tilted view it is the drag at the centre of the screen */
    void panByScreen(float dx, float dy);
    /* The same for a finger at `at` of the screen (from the anchor) that moved by (dx, dy): the ground under it moves with it, which
     * in a tilted view is not the same near the horizon as at the centre. Falls back to panByScreen() where the finger is on none. */
    void panByScreenAt(Vec2 at, float dx, float dy);
};

} // namespace MapTile

#endif // MAPTILE_CAMERA_H
