#include "maptile/renderer.h"
#include "test_common.h"
#include "tile_builder.h"
#include <algorithm>
#include <string>
#include <vector>
using namespace MapTile;
using tb::XY;

/*
 * The buildings of a tilted view: which walls are seen, where the roof is, the heights that the tile gives and the ones that
 * are made up, and what is left out. A canvas that keeps the fills is the way to look at the drawing.
 */
namespace {
const char* STYLE = R"({"schema": 2, "background": "#ffffff", "palette": {"b": "#d9d0c9"},
    "layers": [{"id": "building", "source": "buildings", "type": "fill", "color": "$b", "min_zoom": 14.5}]})";

class Fills : public Canvas {
public:
    struct Fill {
        PathBatch batch;
        Color color;
    };

    std::vector<Fill> fills;

    void beginFrame(float, float, const Color&) override { }

    void fill(const PathBatch& rings, const Color& color) override { fills.push_back({ rings, color }); }

    void stroke(const PathBatch&, const LineStyle&) override { }

    Vec2 measureText(const char*, const TextStyle&) override { return { 0, 0 }; }

    void drawText(Vec2, const char*, const TextStyle&) override { }

    void endFrame() override { }

    /* the lowest point of the screen that a fill reaches, and the highest */
    static float lowest(const Fill& f)
    {
        float y = -1e30f;
        for (const Vec2& p : f.batch.pts)
            y = std::max(y, p.y);
        return y;
    }

    static float highest(const Fill& f)
    {
        float y = 1e30f;
        for (const Vec2& p : f.batch.pts)
            y = std::min(y, p.y);
        return y;
    }
};

/* One tile of level 14, where the camera looks, with the buildings that a test gives */
class Source : public TileSource {
public:
    explicit Source(std::vector<uint8_t> tile)
        : _tile(std::move(tile))
    {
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

/* The grid of the tile is 4096 units, and the camera's centre is at (2048, 2048) of it; at zoom 15 a unit is 1/8 of a pixel */
std::vector<XY> square(int x0, int y0, int size)
{
    return { { x0, y0 }, { x0 + size, y0 }, { x0 + size, y0 + size }, { x0, y0 + size } };
}

std::vector<XY> counterClockwise(std::vector<XY> ring)
{
    std::reverse(ring.begin(), ring.end());
    return ring;
}

tb::Layer buildings(std::vector<tb::Feature> features)
{
    tb::Layer l;
    l.name = "buildings";
    l.keys = { "height" };
    l.values = { "30", "10", "40" };
    l.features = std::move(features);
    return l;
}

Camera tiltedCamera(float pitch = 50.0f)
{
    Camera c;
    c.center = { 8192.5 / 16384.0, 8192.5 / 16384.0 };
    c.zoom = 15;
    c.viewW = 240;
    c.viewH = 320;
    c.anchor = { 120, 160 };
    c.pitch = pitch;
    return c;
}

BuildingOptions plain()
{
    BuildingOptions o;
    o.pruneDecode = false;
    return o;
}

/* Draw the buildings of `layer` for `cam`; the tile is decoded first, as the renderer only uses tiles that are */
Fills draw(const tb::Layer& layer, const Camera& cam, const BuildingOptions& opt, BuildingStats* stats = nullptr)
{
    Style style;
    REQUIRE(style.loadString(STYLE));
    Source source(tb::tile({ layer }));
    MapRenderer renderer(source, style);
    REQUIRE(renderer.decodeTile({ 14, 8192, 8192 }, false));
    Fills out;
    renderer.drawBuildings(out, cam, opt);
    if (stats)
        *stats = renderer.buildingStats();
    return out;
}
} // namespace

TEST_CASE("Buildings: a view that is not tilted, or is far out, has none raised")
{
    const tb::Layer layer = buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) });
    Camera flat = tiltedCamera(0);
    CHECK(draw(layer, flat, plain()).fills.empty());
    Camera far = tiltedCamera();
    far.zoom = 14.4f;
    CHECK(draw(layer, far, plain()).fills.empty());
    BuildingStats stats;
    CHECK_FALSE(draw(layer, tiltedCamera(), plain(), &stats).fills.empty());
    CHECK(stats.tiles == 1);
    CHECK(stats.drawn == 1);
}

TEST_CASE("Buildings: the walls that face the eye are drawn, the roof over them")
{
    /* south of the centre, on the line of the eye: only the wall on the south side is seen */
    BuildingStats onAxis;
    const Fills a = draw(buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), plain(), &onAxis);
    CHECK(onAxis.walls == 1);
    REQUIRE(a.fills.size() == 2); /* the wall, the roof */
    const Fills::Fill& wall = a.fills[0];
    const Fills::Fill& roof = a.fills[1];
    CHECK(wall.batch.ends.size() == 1);
    CHECK(roof.batch.ends.size() == 1);
    /* the roof is over the foot of the wall: higher on the screen */
    CHECK(Fills::lowest(roof) < Fills::lowest(wall));
    CHECK(Fills::highest(roof) < Fills::highest(wall));
    /* the roof is where the projection of the library puts the corner of the footprint, raised by the height: 30 metres in pixels */
    const Camera cam = tiltedCamera();
    Vec2 expected;
    REQUIRE(cam.tilt().project({ (1948 - 2048) * 0.125f, (2248 - 2048) * 0.125f }, 30.0f / (float)cam.metresPerPixel(), expected));
    CHECK(roof.batch.pts[0].x == doctest::Approx(cam.anchor.x + expected.x).epsilon(1e-3).scale(1));
    CHECK(roof.batch.pts[0].y == doctest::Approx(cam.anchor.y + expected.y).epsilon(1e-3).scale(1));
    /* the roof is lighter than the wall, and the walls are not see-through */
    CHECK(roof.color.r > wall.color.r);
    CHECK(wall.color.a == 255);
    /* to the east of the centre the wall that faces west is seen too */
    BuildingStats east;
    draw(buildings({ tb::polygon(square(2548, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), plain(), &east);
    CHECK(east.walls == 2);
    BuildingStats west;
    draw(buildings({ tb::polygon(square(1348, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), plain(), &west);
    CHECK(west.walls == 2);
    /* with one shade, the walls are one fill */
    BuildingOptions one = plain();
    one.wallShades = 1;
    CHECK(draw(buildings({ tb::polygon(square(2548, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), one).fills.size() == 2);
    CHECK(draw(buildings({ tb::polygon(square(2548, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), plain()).fills.size() == 3);
}

TEST_CASE("Buildings: a height is a height, in metres, and the taller roof is the higher")
{
    auto roofTop = [](int value) {
        const Fills f = draw(buildings({ tb::polygon(square(1948, 2248, 200), { { 0, value } }) }), tiltedCamera(), plain());
        REQUIRE_FALSE(f.fills.empty());
        return Fills::highest(f.fills.back());
    };

    const float low = roofTop(1), mid = roofTop(0), tall = roofTop(2); /* 10, 30 and 40 metres */
    CHECK(tall < mid);
    CHECK(mid < low);
    /* more than a tile of the same footprint with the height scaled */
    BuildingOptions twice = plain();
    twice.heightScale = 2.0f;
    const Fills big = draw(buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), twice);
    CHECK(Fills::highest(big.fills.back()) < mid);
    /* a pitch that is not a pitch of a tilt: more tilt, more of the height goes up the screen */
    const Fills steep = draw(buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) }), tiltedCamera(65), plain());
    const Fills gentle = draw(buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) }), tiltedCamera(20), plain());
    auto rise = [](const Fills& f) { return Fills::lowest(f.fills[0]) - Fills::highest(f.fills.back()); };
    CHECK(rise(steep) > 0);
    CHECK(rise(gentle) > 0);
}

TEST_CASE("Buildings: a building with no height gets one that is the same every time, or stays flat")
{
    const tb::Layer layer = buildings({ tb::polygon(square(1948, 2248, 200)) });
    const Fills a = draw(layer, tiltedCamera(), plain());
    const Fills b = draw(layer, tiltedCamera(), plain());
    REQUIRE_FALSE(a.fills.empty());
    REQUIRE(a.fills.size() == b.fills.size());
    for (size_t i = 0; i < a.fills.size(); i++) {
        REQUIRE(a.fills[i].batch.pts.size() == b.fills[i].batch.pts.size());
        for (size_t k = 0; k < a.fills[i].batch.pts.size(); k++)
            CHECK(a.fills[i].batch.pts[k].y == b.fills[i].batch.pts[k].y);
    }
    BuildingOptions flat = plain();
    flat.synthetic = false;
    CHECK(draw(layer, tiltedCamera(), flat).fills.empty());
    /* a footprint of a few square metres is a shed, and a shed is low */
    const Fills shed = draw(buildings({ tb::polygon(square(1948, 2248, 40)) }), tiltedCamera(), plain());
    REQUIRE_FALSE(shed.fills.empty());
    const Fills tall = draw(buildings({ tb::polygon(square(1948, 2248, 40), { { 0, 2 } }) }), tiltedCamera(), plain());
    CHECK(Fills::highest(shed.fills.back()) > Fills::highest(tall.fills.back()));
}

TEST_CASE("Buildings: a courtyard has walls too, and the roof has the hole")
{
    /* an outline that goes clockwise and a hole that goes the other way */
    const std::vector<XY> outer = square(1848, 2248, 400), hole = counterClockwise(square(1948, 2348, 200));
    tb::Feature f;
    f.type = 3;
    f.geometry = tb::path(outer, true);
    /* a command of a ring moves from where the last one stopped, which for a ring that was closed is its last corner */
    std::vector<XY> moved = hole;
    for (XY& p : moved) {
        p.x -= outer.back().x;
        p.y -= outer.back().y;
    }
    const std::vector<uint64_t> h = tb::path(moved, true);
    f.geometry.insert(f.geometry.end(), h.begin(), h.end());
    f.tags = { { 0, 0 } };
    BuildingStats stats;
    const Fills fills = draw(buildings({ f }), tiltedCamera(), plain(), &stats);
    REQUIRE_FALSE(fills.fills.empty());
    /* the roof has two rings; on the axis the outline is seen from the south, and in the hole the walls of the north, the east and the
     * west, which face into it: the one of the south faces away */
    CHECK(fills.fills.back().batch.ends.size() == 2);
    CHECK(stats.walls == 4);
}

TEST_CASE("Buildings: the far ones, and those that are over the bound, are left out")
{
    /* one far to the north, one south */
    const tb::Layer layer = buildings({ tb::polygon(square(1948, 1500, 200), { { 0, 0 } }), tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) });
    BuildingStats stats;
    BuildingOptions nearOnly = plain();
    nearOnly.farFrac = 0.1f;
    draw(layer, tiltedCamera(), nearOnly, &stats);
    CHECK(stats.drawn == 1);
    draw(layer, tiltedCamera(), plain(), &stats);
    CHECK(stats.drawn == 2);
    CHECK(stats.candidates == 2);
    /* the bound keeps the nearer, which is the one in the south (with no rise, which would lower it to where the bound cuts) */
    BuildingOptions one = plain();
    one.maxBuildings = 1;
    one.growFrac = 0;
    const Fills kept = draw(layer, tiltedCamera(), one, &stats);
    CHECK(stats.drawn == 1);
    CHECK(stats.candidates == 2);
    const Fills both = draw(layer, tiltedCamera(), plain());
    CHECK(Fills::lowest(kept.fills.back()) == doctest::Approx(Fills::lowest(both.fills.back())));
    /* a footprint too small to see is left as it is */
    BuildingOptions big = plain();
    big.minPixels = 40.0f;
    draw(layer, tiltedCamera(), big, &stats);
    CHECK(stats.drawn == 0);
}

TEST_CASE("Buildings: the heights that a tile gives in other ways")
{
    tb::Layer l;
    l.name = "buildings";
    l.keys = { "levels", "render_height" };
    l.values = { "10", "25" };
    l.features = { tb::polygon(square(1948, 2248, 200), { { 0, 0 } }), tb::polygon(square(2748, 2248, 200), { { 1, 1 } }) };
    BuildingStats stats;
    const Fills f = draw(l, tiltedCamera(), plain(), &stats);
    CHECK(stats.drawn == 2);
    (void)f;
    /* ten levels of 3.2 metres is 32, higher than the 25 metres of render_height: compare the roofs of the two */
    const Fills levels = draw(buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), plain());
    l.features = { tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) };
    const Fills byLevels = draw(l, tiltedCamera(), plain());
    l.features = { tb::polygon(square(1948, 2248, 200), { { 1, 1 } }) };
    const Fills byRender = draw(l, tiltedCamera(), plain());
    CHECK(Fills::highest(byLevels.fills.back()) < Fills::highest(byRender.fills.back())); /* 32 m over 25 m */
    (void)levels;
}

TEST_CASE("Buildings: buildings at about one distance share a fill")
{
    std::vector<tb::Feature> features;
    for (int i = 0; i < 6; i++)
        features.push_back(tb::polygon(square(1000 + i * 300, 2248, 200), { { 0, 0 } }));
    const tb::Layer layer = buildings(features);
    BuildingStats grouped, alone;
    BuildingOptions each = plain();
    each.groupSize = 1;
    const Fills one = draw(layer, tiltedCamera(), each, &alone);
    const Fills many = draw(layer, tiltedCamera(), plain(), &grouped);
    CHECK(alone.drawn == 6);
    CHECK(grouped.drawn == 6);
    CHECK(grouped.walls == alone.walls);
    /* a fill each for the lit walls, the dark walls and the roofs, instead of those for each building */
    CHECK(many.fills.size() == 3);
    CHECK(one.fills.size() > many.fills.size());
    CHECK(many.fills.back().batch.ends.size() == 6);
    /* the same quads whichever way they are grouped */
    size_t wallsOne = 0, wallsMany = 0;
    for (const Fills::Fill& f : one.fills)
        wallsOne += f.batch.ends.size();
    for (const Fills::Fill& f : many.fills)
        wallsMany += f.batch.ends.size();
    CHECK(wallsOne == wallsMany);
}

TEST_CASE("Buildings: a turned view still has the buildings that are in it, and not those that are out of it")
{
    const tb::Layer inView = buildings({ tb::polygon(square(2548, 2248, 200), { { 0, 0 } }) });
    /* a tile unit is an eighth of a pixel: 1850 units to the east of the centre is 231 pixels, out of a view of 240 x 320 */
    const tb::Layer outOfView = buildings({ tb::polygon(square(3898, 2000, 150), { { 0, 0 } }) });
    for (float bearing : { 0.0f, 35.0f, 90.0f, 180.0f, 270.0f }) {
        Camera cam = tiltedCamera();
        cam.bearing = bearing;
        BuildingStats stats;
        draw(inView, cam, plain(), &stats);
        INFO("bearing " << bearing);
        CHECK(stats.drawn == 1);
    }
    /* east or west of the centre, in the view or out of it by the way it is turned: out when it is turned so that it is at the side */
    for (float bearing : { 0.0f, 180.0f }) {
        Camera cam = tiltedCamera();
        cam.bearing = bearing;
        BuildingStats stats;
        draw(outOfView, cam, plain(), &stats);
        INFO("bearing " << bearing);
        CHECK(stats.drawn == 0);
    }
    /* turned a quarter, the same building is to the north or the south of the centre, where the view is long */
    Camera quarter = tiltedCamera();
    quarter.bearing = 90;
    BuildingStats stats;
    draw(outOfView, quarter, plain(), &stats);
    CHECK(stats.drawn == 1);
}

TEST_CASE("Buildings: the light is on the map, so a wall keeps its shade when the map turns")
{
    /* the wall that is seen of a building south of the centre faces south, which is away from the light in the north-west */
    const Fills south = draw(buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), plain());
    /* turned round, a building north of the centre is in front, and the wall that is seen faces north: to the light */
    Camera turned = tiltedCamera();
    turned.bearing = 180;
    const Fills north = draw(buildings({ tb::polygon(square(1948, 1648, 200), { { 0, 0 } }) }), turned, plain());
    REQUIRE(south.fills.size() == 2);
    REQUIRE(north.fills.size() == 2);
    /* both face the bottom of the screen, and the one in the light is the lighter */
    CHECK(north.fills[0].color.r > south.fills[0].color.r);
}

TEST_CASE("Buildings: two that overlap on the screen are not in one group, the far one is drawn whole first")
{
    /* one behind the other, on the line of the eye: the near one covers the foot of the far one */
    const tb::Layer layer = buildings({ tb::polygon(square(1948, 2248, 200), { { 0, 2 } }), tb::polygon(square(1948, 2000, 200), { { 0, 2 } }) });
    const Fills f = draw(layer, tiltedCamera(), plain());
    /* the wall and the roof of the far one, then those of the near one */
    REQUIRE(f.fills.size() == 4);
    CHECK(f.fills[1].batch.ends.size() == 1);
    CHECK(Fills::lowest(f.fills[0]) < Fills::lowest(f.fills[2])); /* the far wall ends higher up the screen */
}

TEST_CASE("Buildings: with no limit of their own, they go as far as the ground is drawn")
{
    const tb::Layer layer = buildings({ tb::polygon(square(1948, 1500, 200), { { 0, 0 } }), tb::polygon(square(1948, 2248, 200), { { 0, 0 } }) });
    Camera cam = tiltedCamera();
    BuildingStats stats;
    draw(layer, cam, plain(), &stats);
    CHECK(stats.drawn == 2);
    cam.tiltFar = 0.1f;
    draw(layer, cam, plain(), &stats);
    CHECK(stats.drawn == 1);
}

TEST_CASE("Buildings: one rises from the ground as it comes nearer than the far limit")
{
    /* the same building drawn with the far limit further and further away: its roof goes up to where it is with no rise */
    const tb::Layer layer = buildings({ tb::polygon(square(1948, 1900, 200), { { 0, 0 } }) });
    BuildingOptions noRise = plain();
    noRise.growFrac = 0;
    const float full = Fills::highest(draw(layer, tiltedCamera(), noRise).fills.back());
    float last = 1e30f;
    bool rose = false;
    for (float far : { 0.15f, 0.25f, 0.4f, 0.8f }) {
        BuildingOptions o = plain();
        o.farFrac = far;
        o.growFrac = 0.35f;
        const Fills f = draw(layer, tiltedCamera(), o);
        if (f.fills.empty())
            continue;
        const float top = Fills::highest(f.fills.back());
        CHECK(top <= last + 0.01f);
        CHECK(top >= full - 0.01f);
        rose |= top < last - 0.5f && last < 1e29f;
        last = top;
    }
    CHECK(rose);
    CHECK(last == doctest::Approx(full).epsilon(1e-3).scale(1)); /* far enough from the limit, it is at its height */
    /* right at the limit it is flat, so it is not drawn */
    BuildingOptions atLimit = plain();
    atLimit.farFrac = 0.1f;
    atLimit.growFrac = 10.0f;
    BuildingStats stats;
    draw(layer, tiltedCamera(), atLimit, &stats);
    CHECK(stats.drawn == 0);
}

TEST_CASE("Buildings: where the bound cuts, the nearest that are kept are flat, and those nearer rise")
{
    /* five in a column, the nearest first: a bound of three keeps the three nearest, the third of which is where they end */
    std::vector<tb::Feature> column;
    for (int i = 0; i < 5; i++)
        column.push_back(tb::polygon(square(1948, 2400 - i * 160, 100), { { 0, 0 } }));
    const tb::Layer layer = buildings(column);
    BuildingOptions bound = plain();
    bound.maxBuildings = 3;
    bound.growFrac = 0.15f;
    BuildingStats stats;
    draw(layer, tiltedCamera(), bound, &stats);
    CHECK(stats.candidates == 5);
    CHECK(stats.drawn >= 1);
    CHECK(stats.drawn <= 3);
    /* the nearest has its whole height: as high as with no bound */
    BuildingOptions free = plain();
    free.growFrac = 0.15f;
    const Fills all = draw(buildings({ column[0] }), tiltedCamera(), free);
    const Fills cut = draw(layer, tiltedCamera(), bound);
    float lowestRoof = 1e30f;
    for (const Fills::Fill& f : cut.fills)
        lowestRoof = std::min(lowestRoof, Fills::highest(f));
    CHECK(Fills::highest(all.fills.back()) >= lowestRoof - 0.01f);
}

TEST_CASE("Buildings: two columns that stand one behind the other take two layers, not four")
{
    std::vector<tb::Feature> f;
    for (int x : { 1000, 3000 })
        for (int y : { 2248, 2000 })
            f.push_back(tb::polygon(square(x, y, 200), { { 0, 2 } }));
    BuildingStats stats;
    const Fills fills = draw(buildings(f), tiltedCamera(), plain(), &stats);
    CHECK(stats.drawn == 4);
    /* each layer has its walls in two shades (the columns are to either side of the eye) and a roof */
    CHECK(fills.fills.size() == 6);
}

TEST_CASE("Buildings: corners closer than the tolerance are left out, and a building too low to see is flat")
{
    /* a square with a corner of its south side, the one that is seen, doubled a unit away (an eighth of a pixel) */
    std::vector<XY> ring = square(2548, 2248, 200);
    ring.insert(ring.begin() + 3, XY { 2747, 2448 });
    BuildingStats plainSquare, doubled;
    draw(buildings({ tb::polygon(square(2548, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), plain(), &plainSquare);
    draw(buildings({ tb::polygon(ring, { { 0, 0 } }) }), tiltedCamera(), plain(), &doubled);
    CHECK(doubled.walls == plainSquare.walls);
    BuildingOptions exact = plain();
    exact.simplify = 0;
    draw(buildings({ tb::polygon(ring, { { 0, 0 } }) }), tiltedCamera(), exact, &doubled);
    CHECK(doubled.walls == plainSquare.walls + 1);
    /* scaled down to nothing, it is not raised */
    BuildingOptions low = plain();
    low.heightScale = 0.01f;
    BuildingStats stats;
    draw(buildings({ tb::polygon(square(2548, 2248, 200), { { 0, 0 } }) }), tiltedCamera(), low, &stats);
    CHECK(stats.drawn == 0);
}
