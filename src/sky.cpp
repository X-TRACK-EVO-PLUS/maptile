/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/sky.h"
#include <algorithm>
#include <cmath>

namespace MapTile {

namespace {
    /* The elevation of the top and of the bottom row over the horizon, as the tangent: a strip of sky over the fog, a few degrees */
    constexpr float TAN_TOP = 0.25f, TAN_BOTTOM = 0.012f;
    /* Clouds per unit of the cloud plane at the height 1 over the eye, for the first octave */
    constexpr float CLOUD_FREQ = 0.32f;
    constexpr int OCTAVES = 4;
    /* An octave finer than this many cycles a pixel is left out, and one over half of it fades, so that the far clouds do not alias */
    constexpr float MAX_CYCLES_PER_PX = 0.22f;
    /* Under this elevation (as a tangent) the clouds go into the haze */
    constexpr float HAZE_TAN = 0.085f;
    /* How soft the edge of a cloud is, as a range of the noise */
    constexpr float EDGE_SOFTNESS = 0.32f;
    /* The share of the strip from the top over which the clouds come in */
    constexpr float TOP_FADE = 0.2f;
    constexpr float TWO_PI = 6.2831853f;

    float smooth(float t) { return t * t * (3 - 2 * t); }

    float hash(int32_t x, int32_t y, uint32_t seed)
    {
        uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u ^ seed * 0xCB1AB31Fu;
        h ^= h >> 13;
        h *= 0x5BD1E995u;
        h ^= h >> 15;
        return (float)(h & 0xFFFFFF) / (float)0xFFFFFF;
    }

    /* Value noise in 0..1, smooth between the integer points */
    float noise(float x, float y, uint32_t seed)
    {
        const float fx = std::floor(x), fy = std::floor(y);
        const int32_t ix = (int32_t)fx, iy = (int32_t)fy;
        const float u = smooth(x - fx), v = smooth(y - fy);
        const float a = hash(ix, iy, seed), b = hash(ix + 1, iy, seed), c = hash(ix, iy + 1, seed), d = hash(ix + 1, iy + 1, seed);
        return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
    }

    uint8_t mixByte(uint8_t a, uint8_t b, float t) { return (uint8_t)std::lround((float)a + ((float)b - (float)a) * t); }

    Color mix(const Color& a, const Color& b, float t) { return { mixByte(a.r, b.r, t), mixByte(a.g, b.g, t), mixByte(a.b, b.b, t), ALPHA_OPAQUE }; }
}

void renderSky(int width, int height, const SkyStyle& style, uint32_t seed, std::vector<Color>& out)
{
    out.assign((size_t)std::max(0, width) * (size_t)std::max(0, height), Color());
    if (width <= 0 || height <= 0)
        return;
    const float cover = std::max(0.0f, std::min(1.0f, style.cover));
    std::vector<float> cs((size_t)width), sn((size_t)width);
    for (int x = 0; x < width; x++) {
        cs[(size_t)x] = std::cos(TWO_PI * (float)x / (float)width);
        sn[(size_t)x] = std::sin(TWO_PI * (float)x / (float)width);
    }
    for (int y = 0; y < height; y++) {
        const float v = height > 1 ? (float)y / (float)(height - 1) : 0.0f; /* 0 at the top */
        /* the tangent of the elevation falls from the top to the bottom as it does on the screen of a pinhole: linearly */
        const float tanE = TAN_TOP + (TAN_BOTTOM - TAN_TOP) * v;
        /* a point of the cloud plane at the height 1 that is seen there is 1 / tan away; a column is an azimuth */
        const float r = 1.0f / tanE;
        /* the gradient of the clear sky: most of its change is near the horizon */
        const Color clear = mix(style.zenith, style.horizon, std::pow(v, 2.2f));
        /* none at the bottom row, so that it is the colour of the fog that it meets, and none at the top row, which meets the zenith
         * colour that a caller fills the rest of the sky with */
        const float haze = smooth(std::max(0.0f, std::min(1.0f, (tanE - TAN_BOTTOM) / (HAZE_TAN - TAN_BOTTOM))))
            * smooth(std::min(1.0f, v / TOP_FADE));
        for (int x = 0; x < width; x++) {
            const float px = r * cs[(size_t)x], py = r * sn[(size_t)x];
            float sum = 0, norm = 0, freq = CLOUD_FREQ, amp = 1, firstKeep = 0;
            for (int o = 0; o < OCTAVES; o++) {
                /* the cycles a pixel of this octave makes across the strip, at this distance */
                const float cycles = freq * TWO_PI * r / (float)width;
                const float keep = std::max(0.0f, std::min(1.0f, 2.0f - 2.0f * cycles / MAX_CYCLES_PER_PX));
                if (o == 0)
                    firstKeep = keep;
                if (keep <= 0)
                    break;
                sum += amp * keep * noise(px * freq, py * freq, seed + (uint32_t)o * 0x9E37u);
                norm += amp * keep;
                freq *= 2.03f;
                amp *= 0.5f;
            }
            const float n = norm > 0 ? sum / norm : 0.5f;
            /* the share of the sky that is cloud sets the level of the noise over which there is one */
            const float edge = 1.0f - cover;
            /* where even the first octave is too fine to show, there are no clouds to see, only haze */
            const float c = cover <= 0 ? 0.0f : firstKeep * smooth(std::max(0.0f, std::min(1.0f, (n - edge) / EDGE_SOFTNESS + 0.5f)));
            /* a cloud is lit from above: the dense part, which is its lower side, is a little darker */
            const Color cloud = mix(style.cloud, style.horizon, 0.25f * c);
            out[(size_t)y * (size_t)width + (size_t)x] = mix(clear, cloud, c * haze * 0.9f);
        }
    }
}
} // namespace MapTile
