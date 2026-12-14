#include "bitmap_pool.h"
#include "maptile/renderer.h"
#include "soft_canvas.h"
#include "temp_dir.h"
#include "test_common.h"
#include "tile_builder.h"
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace MapTile;

/*
 * The renderer, and what lies under it, on tiles written by hand: a polygon, a line, a point and a feature of no type, in layers
 * that the style may or may not use, with filters on properties that the tile has and does not have. What reaches the canvas is
 * counted, so that "nothing is drawn" is a number and not an absence.
 */

namespace {

/* One tile of level 14, the one that the camera below looks at */
class OneTile : public TileSource {
public:
    explicit OneTile(std::vector<uint8_t> bytes)
        : _bytes(std::move(bytes))
    {
    }

    bool getTile(int z, int x, int y, std::vector<uint8_t>& out) override
    {
        asked++;
        if (z != 14 || x != 8192 || y != 8192)
            return false;
        out = _bytes;
        return true;
    }

    int minZoom() const override { return 14; }

    int maxZoom() const override { return 14; }

    int asked = 0;

private:
    std::vector<uint8_t> _bytes;
};

Camera camera(float zoom = 14)
{
    Camera c;
    c.center = { 8192.5 / 16384.0, 8192.5 / 16384.0 };
    c.zoom = zoom;
    c.viewW = 240;
    c.viewH = 320;
    c.anchor = { 120, 160 };
    return c;
}

/* What was drawn: how many fills and strokes, how many of their sub-paths, and the texts */
struct Counting : Canvas {
    int fills = 0, strokes = 0, rings = 0, lines = 0;
    std::vector<std::string> texts;
    std::vector<Vec2> where;
    std::vector<Color> colours;
    float lastWidth = 0;

    void beginFrame(float, float, const Color&) override { }

    void fill(const PathBatch& b, const Color& c) override
    {
        fills++;
        rings += (int)b.ends.size();
        colours.push_back(c);
    }

    void stroke(const PathBatch& b, const LineStyle& s) override
    {
        strokes++;
        lines += (int)b.ends.size();
        lastWidth = s.width;
        colours.push_back(s.color);
    }

    Vec2 measureText(const char* t, const TextStyle& s) override { return { 6.0f * (float)std::strlen(t), s.size * 1.2f }; }

    void drawText(Vec2 c, const char* t, const TextStyle&) override
    {
        texts.push_back(t);
        where.push_back(c);
    }

    void endFrame() override { }
};

bool load(Style& style, const std::string& layers, const std::string& labels = "")
{
    return style.loadString(R"({"schema": 2, "background": "#ffffff", "palette": {"p": "#336699"}, "layers": [)" + layers + R"(], "labels": [)" + labels + "]}");
}

/*
 * A layer "things" with the four kinds of feature, near the middle of the view, and the properties kind (park or lake) and name.
 * Values: 0 park, 1 lake, 2 Green Park, 3 Mirror Lake, 4 Lone Tree, 5 Old Wall
 */
tb::Layer things()
{
    tb::Layer l;
    l.name = "things";
    l.keys = { "kind", "name" };
    l.values = { "park", "lake", "Green Park", "Mirror Lake", "Lone Tree", "Old Wall" };
    /* a park (a square of 600 units, 37 pixels, a little east and south of the middle of the view), and a lake south-east of it */
    l.features.push_back(tb::polygon({ { 1800, 1800 }, { 2400, 1800 }, { 2400, 2400 }, { 1800, 2400 } }, { { 0, 0 }, { 1, 2 } }));
    l.features.push_back(tb::polygon({ { 2800, 2900 }, { 3400, 2900 }, { 3400, 3400 }, { 2800, 3400 } }, { { 0, 1 }, { 1, 3 } }));
    /* a road, of the kind park and with no name, and a tree, that has one */
    l.features.push_back(tb::line({ { 100, 3000 }, { 3900, 3000 } }, { { 0, 0 } }));
    l.features.push_back(tb::point(2048, 3400, { { 0, 0 }, { 1, 4 } }));
    /* a feature that is of no type: the decoder keeps what it has, and the renderer has no use for it */
    l.features.push_back(tb::unknown({ { 500, 500 }, { 900, 900 } }));
    return l;
}

}

TEST_CASE("MapRenderer: a layer draws the polygons that pass its filter, and a line layer draws their outlines too")
{
    OneTile source(tb::tile({ things() }));
    Style style;
    REQUIRE(load(style, R"(
        {"id": "parks", "source": "things", "type": "fill", "color": "$p", "filter": {"kind": ["park"]}},
        {"id": "all-outlines", "source": "things", "type": "line", "color": "#000000", "width": 2}
    )"));
    MapRenderer renderer(source, style);
    Counting canvas;
    renderer.render(canvas, camera());
    /* one fill, of one ring (the park, not the lake); the outline layer: the two rings and the road, as one batch of lines */
    CHECK(canvas.fills == 1);
    CHECK(canvas.rings == 1);
    CHECK(canvas.strokes == 1);
    CHECK(canvas.lines == 3);
    CHECK(canvas.lastWidth == doctest::Approx(2));
    CHECK(renderer.stats().drawCalls == 2);
    CHECK(renderer.stats().tilesDrawn == 1);
}

TEST_CASE("MapRenderer: a filter on a property that the layer does not have draws nothing, unless it asks for what is without it")
{
    OneTile source(tb::tile({ things() }));
    Style none, without, notThere;
    /* kind is a key of the layer; "height" is not: what has to be height ... is not there to be, and so nothing passes */
    REQUIRE(load(none, R"({"id": "a", "source": "things", "type": "fill", "filter": {"height": ["10"]}})"));
    REQUIRE(load(without, R"({"id": "b", "source": "things", "type": "fill", "filter": {"!height": ["10"]}})"));
    /* and a layer of the tile that there is no such layer in */
    REQUIRE(load(notThere, R"({"id": "c", "source": "water", "type": "fill"})"));

    Counting a, b, c;
    MapRenderer(source, none).render(a, camera());
    MapRenderer(source, without).render(b, camera());
    MapRenderer(source, notThere).render(c, camera());
    CHECK(a.fills == 0);
    CHECK(b.fills == 1); /* what is not height 10 is all of them, and a property that is missing counts */
    CHECK(b.rings == 2);
    CHECK(c.fills == 0);
}

TEST_CASE("MapRenderer: a layer that cannot be seen is not drawn: no opacity, a line too thin, or out of its zoom")
{
    OneTile source(tb::tile({ things() }));
    Style style;
    REQUIRE(load(style, R"(
        {"id": "clear", "source": "things", "type": "fill", "color": "#336699", "opacity": 0},
        {"id": "hair", "source": "things", "type": "line", "width": 0.1},
        {"id": "later", "source": "things", "type": "fill", "min_zoom": 15},
        {"id": "earlier", "source": "things", "type": "fill", "max_zoom": 14},
        {"id": "seen", "source": "things", "type": "fill", "min_zoom": 14, "max_zoom": 15}
    )"));
    MapRenderer renderer(source, style);
    Counting canvas;
    renderer.render(canvas, camera(14));
    /* only the last: max_zoom is not included, and min_zoom is */
    CHECK(canvas.fills == 1);
    CHECK(canvas.strokes == 0);
    CHECK(renderer.stats().drawCalls == 1);
}

TEST_CASE("MapRenderer: a point is not outlined by a line layer, and a polygon is not drawn by a fill of points; a feature of no type is ignored")
{
    tb::Layer l;
    l.name = "only";
    l.features.push_back(tb::point(2048, 2048));
    l.features.push_back(tb::unknown({ { 2000, 2000 }, { 2100, 2100 } }));
    OneTile source(tb::tile({ l }));
    Style style;
    REQUIRE(load(style, R"(
        {"id": "f", "source": "only", "type": "fill"},
        {"id": "l", "source": "only", "type": "line", "width": 2}
    )"));
    MapRenderer renderer(source, style);
    Counting canvas;
    renderer.render(canvas, camera());
    CHECK(canvas.fills == 0);
    CHECK(canvas.strokes == 0);
    CHECK(renderer.stats().features == 0);
}

TEST_CASE("MapRenderer: labels on the middle of a polygon, on a point, and along a line; a rule that has no use here is skipped")
{
    OneTile source(tb::tile({ things() }));
    Style style;
    REQUIRE(load(style, "", R"(
        {"id": "polygons", "source": "things", "field": "name", "size": 10, "filter": {"kind": ["park", "lake"]}},
        {"id": "points", "source": "things", "field": "name", "size": 10, "filter": {"kind": ["park"]}},
        {"id": "no-field-here", "source": "things", "field": "nothing", "size": 10},
        {"id": "no-such-property", "source": "things", "field": "name", "size": 10, "filter": {"height": ["10"]}},
        {"id": "too-small", "source": "things", "field": "name", "size": 2},
        {"id": "no-such-layer", "source": "elsewhere", "field": "name", "size": 10}
    )"));
    MapRenderer renderer(source, style);
    Counting canvas;
    renderer.render(canvas, camera());
    /* the two polygons are written at their middle; the tree is a park of the kind filter and has its name; the road has none */
    REQUIRE(canvas.texts.size() == 3);
    CHECK(canvas.texts[0] == "Green Park");
    CHECK(canvas.texts[1] == "Mirror Lake");
    CHECK(canvas.texts[2] == "Lone Tree");
    /* a polygon of 600 units, at 16 units to a pixel: its middle is at (2100 - 2048) / 16 = 3.25 pixels from the middle of the view */
    CHECK(canvas.where[0].x == doctest::Approx(120 + 3.25).epsilon(0.001));
    CHECK(canvas.where[0].y == doctest::Approx(160 + 3.25).epsilon(0.001));
    CHECK(canvas.where[2].x == doctest::Approx(120).epsilon(0.001));
    CHECK(renderer.stats().labelsPlaced == 3);
}

TEST_CASE("MapRenderer: a line is labelled along its length, over and over, and a short one is not")
{
    tb::Layer l;
    l.name = "roads";
    l.keys = { "name" };
    l.values = { "Long Street", "Stub" };
    /* 3800 units are 237 pixels: wide enough for a repeat of 100; and a stub of 400 units, 25 pixels, which is not long enough */
    l.features.push_back(tb::line({ { 100, 2048 }, { 3900, 2048 } }, { { 0, 0 } }));
    l.features.push_back(tb::line({ { 100, 3500 }, { 500, 3500 } }, { { 0, 1 } }));
    OneTile source(tb::tile({ l }));
    Style style;
    REQUIRE(load(style, "", R"({"id": "r", "source": "roads", "field": "name", "size": 10, "repeat": 40})"));
    MapRenderer renderer(source, style);
    Counting canvas;
    renderer.render(canvas, camera());
    REQUIRE(canvas.texts.size() >= 1);
    for (const std::string& t : canvas.texts)
        CHECK(t == "Long Street");
    /* the first sits in the middle of the line: half of the length, taken back to a multiple of the repeat */
    for (const Vec2& w : canvas.where)
        CHECK(w.y == doctest::Approx(160).epsilon(0.001));
}

TEST_CASE("MapRenderer: the cost of a frame is reported in the stats, and clearing them begins again")
{
    OneTile source(tb::tile({ things() }));
    Style style;
    REQUIRE(load(style, R"({"id": "p", "source": "things", "type": "fill", "filter": {"kind": ["park"]}})"));
    MapRenderer renderer(source, style);
    Counting canvas;
    renderer.render(canvas, camera());
    CHECK(renderer.stats().vertices == 4);
    CHECK(renderer.stats().features == 1);
    renderer.resetStats();
    CHECK(renderer.stats().vertices == 0);
    CHECK(renderer.stats().drawCalls == 0);
}

/* ---- the store of decoded tiles ------------------------------------------------------------------------------------------------ */

namespace {

/* A source that has a tile for every place, and says how many times it was asked */
class Many : public TileSource {
public:
    bool getTile(int z, int x, int y, std::vector<uint8_t>& out) override
    {
        asked++;
        if (garbage) {
            out = { 0x1a, 0xff, 0xff }; /* a layer whose length does not end */
            return true;
        }
        out = tb::tile({ things() });
        (void)z;
        (void)x;
        (void)y;
        return true;
    }

    int minZoom() const override { return 0; }

    int maxZoom() const override { return 20; }

    int asked = 0;
    bool garbage = false;
};

}

TEST_CASE("TileStore: the tiles over the limit go, the least recently used first, in a get and when the limit is lowered")
{
    Many source;
    TileStore store(source, 2);
    CHECK(store.get(10, 1, 1).get() != nullptr);
    CHECK(store.get(10, 1, 2).get() != nullptr);
    CHECK(store.size() == 2);
    CHECK(source.asked == 2);
    CHECK(store.get(10, 1, 1).get() != nullptr); /* kept: no new read, and it is the most recent now */
    CHECK(source.asked == 2);
    CHECK(store.get(10, 1, 3).get() != nullptr); /* a third: (1,2) is the one that goes */
    CHECK(store.size() == 2);
    CHECK(store.cached(10, 1, 1));
    CHECK_FALSE(store.cached(10, 1, 2));
    CHECK(store.cached(10, 1, 3));

    store.setLimit(1); /* lowering it drops what is over, but the most recent is kept */
    CHECK(store.size() == 1);
    CHECK(store.cached(10, 1, 3));
    store.setLimit(0);
    CHECK(store.size() == 1); /* never the last one: a tile that was just asked for is not taken away from the one that asked */
    store.clear();
    CHECK(store.size() == 0);
}

TEST_CASE("TileStore: a tile that cannot be decoded is no tile, and is asked for again the next time")
{
    Many source;
    source.garbage = true;
    TileStore store(source, 4);
    CHECK(store.get(10, 5, 5).get() == nullptr);
    CHECK(source.asked == 1);
    /* what the source answered with is remembered as "not there" */
    CHECK(store.get(10, 5, 5).get() == nullptr);
    CHECK(source.asked == 1);
    std::shared_ptr<const MvtTile> found;
    CHECK(store.find(10, 5, 5, found));
    CHECK(found.get() == nullptr);
}

TEST_CASE("MvtTile::memoryBytes: what a decoded tile takes, which is more with more in it")
{
    MvtTile empty;
    CHECK(empty.memoryBytes() == sizeof(MvtTile));

    Many source;
    TileStore store(source, 4);
    const std::shared_ptr<const MvtTile> tile = store.get(10, 1, 1);
    REQUIRE(tile.get() != nullptr);
    const size_t full = tile->memoryBytes();
    CHECK(full > sizeof(MvtTile) + 100);

    /* a tile of one point is smaller than one of a polygon, a line, a point and more */
    tb::Layer l;
    l.name = "one";
    l.features.push_back(tb::point(10, 10));
    std::vector<uint8_t> bytes = tb::tile({ l });
    MvtTile small;
    REQUIRE(decodeMvt(bytes.data(), bytes.size(), small));
    CHECK(small.memoryBytes() > sizeof(MvtTile));
    CHECK(small.memoryBytes() < full);
}

/* ---- the pieces of the rasteriser ---------------------------------------------------------------------------------------------- */

TEST_CASE("drawTileBitmap: a tile that would be wider than the canvas can be is not drawn, and says so")
{
    Many source;
    TileStore store(source, 4);
    Style style;
    REQUIRE(load(style, R"({"id": "p", "source": "things", "type": "fill"})"));
    MapRenderer renderer(store, style);
    TileBitmap bitmap;
    bitmap.level = 14;
    bitmap.x = 3;
    bitmap.y = 3;
    bitmap.bleed = 2;
    /* 256 pixels at zoom 14, 512 at zoom 15: past the 480 that a SoftCanvas takes */
    bitmap.zoom = 15;
    CHECK_FALSE(drawTileBitmap(renderer, bitmap));
    CHECK_FALSE(bitmap.data);
    bitmap.zoom = 14;
    CHECK(drawTileBitmap(renderer, bitmap));
    CHECK(bitmap.size == 260);
    CHECK(bitmap.data);
    /* a level that is not a level of the map: nothing, again */
    TileBitmap off;
    off.level = 40;
    off.zoom = 14;
    CHECK_FALSE(drawTileBitmap(renderer, off));
}

TEST_CASE("SoftCanvas: a line that is too thin to see is not drawn, and the text calls do nothing")
{
    std::vector<uint32_t> px(20 * 20);
    SoftCanvas canvas(px.data(), 20, 20, 20 * 4);
    canvas.beginFrame(20, 20, Color::rgb(0xffffff));
    PathBatch line;
    line.begin();
    line.add({ 0, 10 });
    line.add({ 20, 10 });
    line.end(false);
    LineStyle thin;
    thin.color = Color::rgb(0);
    thin.width = 0.05f;
    canvas.stroke(line, thin);
    for (uint32_t p : px)
        CHECK(p == 0xffffffffu);
    thin.width = 2;
    canvas.stroke(line, thin);
    CHECK(px[10 * 20 + 5] != 0xffffffffu);
    /* a canvas that draws no text says that a text is nothing, and takes the call */
    const Vec2 size = canvas.measureText("text", TextStyle());
    CHECK(size.x == 0);
    CHECK(size.y == 0);
    canvas.drawText({ 5, 5 }, "text", TextStyle());
    canvas.endFrame();
}
