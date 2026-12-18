/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/camera.h"
#include <algorithm>

namespace MapTile {

/* The latitude where the Web Mercator square ends: atan(sinh(pi)) */
static const double MAX_LAT = 85.0511287798066;
/* The length of the equator, 2 * pi * the radius of WGS-84 (6378137 m) */
static const double EQUATOR_METRES = 40075016.685578488;
static const double HALF_TURN_DEGREES = 180.0;
static const double FULL_TURN_DEGREES = 360.0;

WorldPos lonLatToWorld(double lon, double lat)
{
    lat = std::max(-MAX_LAT, std::min(MAX_LAT, lat));
    double s = std::sin(lat * DEG_TO_RAD);
    WorldPos w;
    w.x = (lon + HALF_TURN_DEGREES) / FULL_TURN_DEGREES;
    w.y = 0.5 - std::log((1.0 + s) / (1.0 - s)) / (4.0 * PI);
    return w;
}

void worldToLonLat(const WorldPos& w, double& lon, double& lat)
{
    lon = w.x * FULL_TURN_DEGREES - HALF_TURN_DEGREES;
    lat = std::atan(std::sinh(PI * (1.0 - 2.0 * w.y))) * RAD_TO_DEG;
}

double metresPerWorldUnit(double lat)
{
    return EQUATOR_METRES * std::cos(lat * DEG_TO_RAD);
}

double Camera::metresPerPixel() const
{
    double lon, lat;
    worldToLonLat(center, lon, lat);
    return metresPerWorldUnit(lat) / worldToPixel();
}

Tilt Camera::tilt() const
{
    Tilt t;
    t.pitch = std::max(0.0f, std::min(MAX_PITCH, pitch));
    t.eye = 1.5f * std::max(viewW, viewH);
    return t;
}

Vec2 Camera::toScreen(const WorldPos& w) const
{
    double k = worldToPixel();
    Vec2 d { (float)((w.x - center.x) * k), (float)((w.y - center.y) * k) };
    return (Matrix::translate(anchor.x, anchor.y) * Matrix::rotate(-bearing)).apply(d);
}

WorldPos Camera::toWorld(Vec2 s) const
{
    Matrix inv = (Matrix::translate(anchor.x, anchor.y) * Matrix::rotate(-bearing)).inverse();
    Vec2 d = inv.apply(s);
    double k = worldToPixel();
    return { center.x + d.x / k, center.y + d.y / k };
}

bool Camera::projectToScreen(const WorldPos& w, Vec2& out) const
{
    const Vec2 flat = toScreen(w);
    Vec2 s;
    if (!tilt().project({ flat.x - anchor.x, flat.y - anchor.y }, s))
        return false;
    out = { s.x + anchor.x, s.y + anchor.y };
    return true;
}

bool Camera::unprojectFromScreen(Vec2 screen, WorldPos& out) const
{
    Vec2 g;
    if (!tilt().unproject({ screen.x - anchor.x, screen.y - anchor.y }, g))
        return false;
    out = toWorld({ g.x + anchor.x, g.y + anchor.y });
    return true;
}

Camera Camera::groundView() const
{
    const Tilt t = tilt();
    if (!t.tilted())
        return *this;
    const float farY = -std::min(tiltFar, TILT_LABEL_FAR) * viewH;
    Vec2 bottom;
    if (!t.unproject({ 0, viewH - anchor.y }, bottom))
        bottom = { 0, viewH - anchor.y };
    /* the ground is wider the further it is, by the depth: the screen that holds the far edge holds the rest */
    const float widen = t.depthAt(farY) / t.eye;
    Camera g = *this;
    g.pitch = 0;
    g.anchor = { anchor.x * widen, -farY };
    g.viewW = g.anchor.x + (viewW - anchor.x) * widen;
    g.viewH = bottom.y - farY;
    return g;
}

void Camera::panByScreenAt(Vec2 at, float dx, float dy)
{
    const Tilt t = tilt();
    Vec2 from, to;
    if (!t.tilted() || !t.unproject(at, from) || !t.unproject({ at.x + dx, at.y + dy }, to)) {
        panByScreen(dx, dy);
        return;
    }
    Matrix inv = Matrix::rotate(-bearing).inverse();
    Vec2 d = inv.apply({ from.x - to.x, from.y - to.y });
    double k = worldToPixel();
    center.x += d.x / k;
    center.y += d.y / k;
}

void Camera::panByScreen(float dx, float dy)
{
    /* the map follows the finger: the centre moves the other way */
    Matrix inv = Matrix::rotate(-bearing).inverse();
    const float foreshortening = std::cos(tilt().pitch * (float)DEG_TO_RAD);
    Vec2 d = inv.apply({ -dx, -dy / foreshortening });
    double k = worldToPixel();
    center.x += d.x / k;
    center.y += d.y / k;
}

} // namespace MapTile
