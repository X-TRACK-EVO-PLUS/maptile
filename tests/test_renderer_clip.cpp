#include "maptile/renderer.h"
#include "test_common.h"
#include "tile_builder.h"
#include <algorithm>
#include <string>
#include <vector>
using namespace MapTile;
using tb::XY;

/*
 * A feature that is drawn far larger than its tile (the tile of a level that the data does not have, made from the data of its last
 * level) has vertices tens of thousands of pixels away, which the GPU does not take. What is far outside the view is cut away, and
 * what is in it stays where it was.
 */
namespace {
const char* STYLE = R"({"schema": 2, "background": "#ffffff", "layers": [
    {"id": "park", "source": "land", "type": "fill", "filter": {"kind": ["park"]}, "color": "#cdd7c0"},
    {"id": "road", "source": "roads", "type": "line", "filter": {"kind": ["primary"]}, "color": "#ffffff", "width": 2}
], "labels": []})";

class OneTile : public TileSource {
public:
    OneTile()
    {
        tb::Layer land;
        land.name = "land";
        land.keys = { "kind" };
        land.values = { "park" };
        /* a ring of 800 tile units on a side: at the 8 levels over the data it is 51200 pixels wide */
        land.features = { tb::polygon({ { 100, 100 }, { 900, 100 }, { 900, 900 }, { 100, 900 } }, { { 0, 0 } }) };
        tb::Layer roads;
        roads.name = "roads";
        roads.keys = { "kind" };
        roads.values = { "primary" };
        roads.features = { tb::line({ { 0, 2048 }, { 1000, 2048 }, { 1000, 3000 }, { 4096, 3000 } }, { { 0, 0 } }) };
        _tile = tb::tile({ land, roads });
    }

    bool getTile(int z, int x, int y, std::vector<uint8_t>& out) override
    {
        if (z != 14 || x != 8192 || y != 8192)
            return false;
        out = _tile;
        return true;
    }

    int minZoom() const override { return 14; }

    int maxZoom() const override { return 14; }

private:
    std::vector<uint8_t> _tile;
};

/* A canvas that keeps the paths it is given */
class Recorder : public Canvas {
public:
    std::vector<PathBatch> fills, strokes;

    void beginFrame(float, float, const Color&) override { }

    void fill(const PathBatch& b, const Color&) override { fills.push_back(b); }

    void stroke(const PathBatch& b, const LineStyle&) override { strokes.push_back(b); }

    Vec2 measureText(const char*, const TextStyle&) override { return { 0, 0 }; }

    void drawText(Vec2, const char*, const TextStyle&) override { }

    void endFrame() override { }
};

struct Box {
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
};

Box boxOf(const PathBatch& b)
{
    Box r;
    for (const Vec2& v : b.pts) {
        r.x0 = std::min(r.x0, v.x);
        r.y0 = std::min(r.y0, v.y);
        r.x1 = std::max(r.x1, v.x);
        r.y1 = std::max(r.y1, v.y);
    }
    return r;
}

/* the tile of level 22 that is `dx`, `dy` tiles of 1/256 from the first one of the data tile at 14/8192/8192 */
bool drawAt(Recorder& canvas, int dx, int dy, int bleed = 0)
{
    Style style;
    REQUIRE(style.loadString(STYLE));
    OneTile source;
    MapRenderer renderer(source, style);
    return renderer.drawBitmapTile(canvas, 22, 8192 * 256 + dx, 8192 * 256 + dy, 22.0f, bleed, RenderOptions());
}
}

TEST_CASE("clipping: a ring that reaches far outside the view is cut to a margin round it")
{
    Recorder canvas;
    /* the ring is from tile 6 to 56 of 256 on both sides: the view is at 30, 30, in the middle of it */
    REQUIRE(drawAt(canvas, 30, 30));
    REQUIRE(canvas.fills.size() == 1);
    const PathBatch& b = canvas.fills[0];
    REQUIRE(b.ends.size() == 1);
    CHECK(b.closed[0] == 1);
    /* the view is 256 pixels, the fill reaches 2 pixels past it, and the margin is 64 more */
    const Box box = boxOf(b);
    CHECK(box.x0 == doctest::Approx(-66));
    CHECK(box.y0 == doctest::Approx(-66));
    CHECK(box.x1 == doctest::Approx(256 + 66));
    CHECK(box.y1 == doctest::Approx(256 + 66));
    CHECK(b.pts.size() == 4); /* the view is wholly inside the ring: the corners of the cut are the ring */
}

TEST_CASE("clipping: a ring that has an edge in the view keeps the edge where it was")
{
    Recorder canvas;
    /* the left edge of the ring is at x = 100 / 4096 of the tile: 6.25 tiles of 1/256, so it is 64 pixels into tile 6 */
    REQUIRE(drawAt(canvas, 6, 30));
    REQUIRE(canvas.fills.size() == 1);
    const Box box = boxOf(canvas.fills[0]);
    CHECK(box.x0 == doctest::Approx(0.25f * 256).epsilon(0.001)); /* the edge: 64 pixels */
    CHECK(box.x1 == doctest::Approx(256 + 66));
    CHECK(box.y0 == doctest::Approx(-66));
}

TEST_CASE("clipping: a line is cut into the pieces that are inside, and a piece that is whole is not touched")
{
    Recorder canvas;
    /* the line goes along y = 2048 of 4096 (the row 128 of 256) from the left of the tile to x = 1000 (the column 62.5), down to
     * y = 3000 (the row 187.5) and on to the right: at the column 30 only the first run reaches the view */
    REQUIRE(drawAt(canvas, 30, 128));
    REQUIRE(canvas.strokes.size() == 1);
    const PathBatch& b = canvas.strokes[0];
    REQUIRE(b.ends.size() == 1);
    CHECK(b.closed[0] == 0);
    const Box box = boxOf(b);
    /* the view reaches the width of the line and 2 past the bitmap, and the margin is 64 more */
    CHECK(box.x0 == doctest::Approx(-68));
    CHECK(box.x1 <= 256 + 68 + 0.01f);
    CHECK(box.y0 == doctest::Approx(0).epsilon(0.5));
    CHECK(box.y1 == doctest::Approx(0).epsilon(0.5));
    /* nothing is farther out than the margin, in any of what is drawn */
    for (const PathBatch& s : canvas.strokes)
        for (const Vec2& v : s.pts) {
            CHECK(v.x >= -68.01f);
            CHECK(v.x <= 256 + 68.01f);
            CHECK(v.y >= -68.01f);
            CHECK(v.y <= 256 + 68.01f);
        }
}

TEST_CASE("clipping: a line that goes out of the margin and comes back is two pieces")
{
    Recorder canvas;
    /* at the column 62 the line turns down by 940 units (59 tiles): the view at 62, 128 has the corner in it, and the corner is
     * the only place where the line is inside; the run to the left of it and the run down from it are cut at the margin */
    REQUIRE(drawAt(canvas, 62, 128));
    REQUIRE(canvas.strokes.size() == 1);
    const PathBatch& b = canvas.strokes[0];
    REQUIRE_FALSE(b.ends.empty());
    for (const Vec2& v : b.pts) {
        CHECK(v.x >= -68.01f);
        CHECK(v.x <= 256 + 68.01f);
        CHECK(v.y >= -68.01f);
        CHECK(v.y <= 256 + 68.01f);
    }
}

TEST_CASE("clipping: what is inside the margin is drawn as it always was")
{
    /* the data level itself: nothing of the tile is farther out than the margin, so the cut is never made */
    Style style;
    REQUIRE(style.loadString(STYLE));
    OneTile source;
    MapRenderer renderer(source, style);
    Recorder canvas;
    REQUIRE(renderer.drawBitmapTile(canvas, 14, 8192, 8192, 14.0f, 0, RenderOptions()));
    REQUIRE(canvas.fills.size() == 1);
    CHECK(canvas.fills[0].pts.size() == 4);
    const Box box = boxOf(canvas.fills[0]);
    /* the corners of the ring, at 100 and 900 of 4096 on a tile of 256 pixels */
    CHECK(box.x0 == doctest::Approx(100 * 256.0f / 4096).epsilon(0.001));
    CHECK(box.x1 == doctest::Approx(900 * 256.0f / 4096).epsilon(0.001));
}
