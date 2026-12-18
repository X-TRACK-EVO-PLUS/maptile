/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/tilt.h"
#include <cmath>
#include <limits>

namespace MapTile {
namespace {
    /* smaller than this a depth, or a divisor, is zero: a point there is at the plane of the eye */
    const float MIN_DEPTH_RATIO = 1e-3f;
}

bool Tilt::project(Vec2 p, Vec2& out) const
{
    const float rad = pitch * (float)DEG_TO_RAD;
    const float depth = eye - p.y * std::sin(rad);
    if (depth < eye * MIN_DEPTH_RATIO)
        return false;
    out = { eye * p.x / depth, eye * p.y * std::cos(rad) / depth };
    return true;
}

bool Tilt::project(Vec2 p, float height, Vec2& out) const
{
    const float rad = pitch * (float)DEG_TO_RAD;
    const float sp = std::sin(rad), cp = std::cos(rad);
    const float depth = eye - (p.y * sp + height * cp);
    if (depth < eye * MIN_DEPTH_RATIO)
        return false;
    out = { eye * p.x / depth, eye * (p.y * cp - height * sp) / depth };
    return true;
}

Vec2 Tilt::eyeOnGround() const { return { 0, eye * std::sin(pitch * (float)DEG_TO_RAD) }; }

bool Tilt::unproject(Vec2 s, Vec2& out) const
{
    const float rad = pitch * (float)DEG_TO_RAD;
    const float sp = std::sin(rad), cp = std::cos(rad);
    const float div = eye * cp + s.y * sp;
    if (div < eye * MIN_DEPTH_RATIO)
        return false;
    const float y = s.y * eye / div;
    out = { s.x * (eye - y * sp) / eye, y };
    return true;
}

Vec2 Tilt::unprojectLimited(Vec2 s, float farY) const
{
    Vec2 g;
    if (unproject(s, g) && g.y >= farY)
        return g;
    const float depth = eye - farY * std::sin(pitch * (float)DEG_TO_RAD);
    return { s.x * depth / eye, farY };
}

float Tilt::depthAt(float y) const { return eye - y * std::sin(pitch * (float)DEG_TO_RAD); }

float Tilt::horizonY() const
{
    const float rad = pitch * (float)DEG_TO_RAD;
    if (!tilted())
        return -std::numeric_limits<float>::infinity();
    return -eye * std::cos(rad) / std::sin(rad);
}
} // namespace MapTile
