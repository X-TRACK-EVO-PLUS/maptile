#include "maptile/sky.h"
#include "maptile/style.h"
#include "test_common.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
using namespace MapTile;

namespace {
int distance(const Color& a, const Color& b) { return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b); }

SkyStyle style(float cover)
{
    SkyStyle s;
    s.zenith = Color::rgb(0x3070c0);
    s.horizon = Color::rgb(0xe8e4dc);
    s.cloud = Color::rgb(0xffffff);
    s.cover = cover;
    return s;
}
} // namespace

TEST_CASE("Sky: with no clouds it is the gradient from the zenith at the top to the horizon at the bottom")
{
    std::vector<Color> px;
    renderSky(32, 16, style(0), 1, px);
    REQUIRE(px.size() == 32u * 16u);
    for (int x = 0; x < 32; x++) {
        CHECK(px[(size_t)x] == style(0).zenith);
        CHECK(px[15u * 32u + (size_t)x] == style(0).horizon);
    }
    /* it gets nearer the horizon row by row, and every pixel is opaque */
    for (int y = 1; y < 16; y++)
        CHECK(distance(px[(size_t)y * 32], style(0).horizon) <= distance(px[(size_t)(y - 1) * 32], style(0).horizon));
    for (const Color& c : px)
        CHECK(c.a == ALPHA_OPAQUE);
}

TEST_CASE("Sky: the clouds are there, the same for the same seed, and others for another")
{
    std::vector<Color> clear, a, b, other;
    renderSky(128, 32, style(0), 7, clear);
    renderSky(128, 32, style(0.6f), 7, a);
    renderSky(128, 32, style(0.6f), 7, b);
    renderSky(128, 32, style(0.6f), 8, other);
    CHECK(a == b);
    CHECK(a != other);
    int clouded = 0;
    for (size_t i = 0; i < a.size(); i++)
        clouded += distance(a[i], clear[i]) > 24;
    CHECK(clouded > (int)a.size() / 10);
    CHECK(clouded < (int)a.size());
    /* more cover, more cloud */
    std::vector<Color> overcast;
    renderSky(128, 32, style(0.95f), 7, overcast);
    int more = 0;
    for (size_t i = 0; i < a.size(); i++)
        more += distance(overcast[i], clear[i]) > 24;
    CHECK(more > clouded);
}

TEST_CASE("Sky: the last column goes on into the first, so that copies side by side have no seam")
{
    const int w = 256, h = 48;
    std::vector<Color> px;
    renderSky(w, h, style(0.6f), 3, px);
    /* the step from the last column to the first is no bigger than the steps between neighbours elsewhere */
    long seam = 0, steps = 0;
    for (int y = 0; y < h; y++) {
        seam += distance(px[(size_t)y * w + (w - 1)], px[(size_t)y * w]);
        for (int x = 1; x < w; x++)
            steps += distance(px[(size_t)y * w + x], px[(size_t)y * w + x - 1]);
    }
    const double mean = (double)steps / (double)(w - 1);
    CHECK((double)seam <= mean * 2.5 + 1);
    /* the bottom row is the haze and the top row the zenith: the clouds come in and go out between, so that the strip has no edge */
    for (int x = 0; x < w; x++) {
        CHECK(distance(px[(size_t)(h - 1) * w + x], style(0.6f).horizon) <= 6);
        CHECK(px[(size_t)x] == style(0.6f).zenith);
    }
}

TEST_CASE("Sky: a strip of no size is nothing")
{
    std::vector<Color> px(5);
    renderSky(0, 10, style(0.5f), 1, px);
    CHECK(px.empty());
    renderSky(4, 1, style(0.5f), 1, px);
    CHECK(px.size() == 4u);
}

TEST_CASE("Style: the sky is that of the style, or one that suits the background")
{
    Style day;
    const char* light = R"({"schema": 2, "background": "#eae6df"})";
    REQUIRE(day.loadString(light, strlen(light)));
    CHECK(day.sky().horizon == Color::rgb(0xeae6df));
    CHECK(day.sky().zenith.b > day.sky().zenith.r); /* blue */
    Style night;
    const char* dark = R"({"schema": 2, "background": "#101418"})";
    REQUIRE(night.loadString(dark, strlen(dark)));
    CHECK(night.sky().horizon == Color::rgb(0x101418));
    CHECK((int)night.sky().zenith.r + night.sky().zenith.g + night.sky().zenith.b < 160);
    CHECK((int)night.sky().cloud.r + night.sky().cloud.g + night.sky().cloud.b < 300);
    Style own;
    const char* given = R"({"schema": 2, "palette": {"z": "#204080"}, "background": "#eae6df",
        "sky": {"zenith": "$z", "horizon": "#ffffff", "cloud": "#f0f0f0", "cover": 0.2}})";
    REQUIRE(own.loadString(given, strlen(given)));
    CHECK(own.sky().zenith == Color::rgb(0x204080));
    CHECK(own.sky().horizon == Color::rgb(0xffffff));
    CHECK(own.sky().cloud == Color::rgb(0xf0f0f0));
    CHECK(own.sky().cover == doctest::Approx(0.2f));
    /* a palette colour that is changed changes the sky */
    own.setColor("z", Color::rgb(0x102030));
    CHECK(own.sky().zenith == Color::rgb(0x102030));
    /* what is wrong is said */
    Style bad;
    for (const char* j : { R"({"schema": 2, "sky": 1})", R"({"schema": 2, "sky": {"zenith": 3}})", R"({"schema": 2, "sky": {"cover": 2}})",
             R"({"schema": 2, "sky": {"cover": "x"}})", R"({"schema": 2, "sky": {"horizon": "#zz"}})", R"({"schema": 2, "sky": {"cloud": "#zz"}})" }) {
        INFO(j);
        CHECK_FALSE(bad.loadString(j, strlen(j)));
        CHECK(bad.error().find("sky") != std::string::npos);
    }
}
