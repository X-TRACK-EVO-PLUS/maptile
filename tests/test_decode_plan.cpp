#include "maptile/decode_plan.h"
#include "maptile/renderer.h"
#include "maptile/timing.h"
#include "pb.h"
#include "svg_canvas.h"
#include "temp_dir.h"
#include "test_common.h"
#include "tile_builder.h"
#include <algorithm>
#include <string>
#include <vector>
using namespace MapTile;

/*
 * What a style reads of a tile, and a decoder that keeps only that: the plan for a range of zooms, the layers and features that the
 * decoder keeps for it, the store that keeps a tile for the plan it was decoded with, and a drawing that is the same with and
 * without the plan. The timing of the stages of a tile is here too, as the code that does it is in the same places.
 */
namespace {
const char* STYLE = R"({"schema": 2, "background": "#ffffff", "palette": {"label": "#111111", "poi": "#aa3300"},
    "layers": [
        {"id": "park", "source": "land", "type": "fill", "filter": {"kind": ["park"]}, "color": "#cdd7c0"},
        {"id": "road", "source": "roads", "type": "line", "filter": {"kind": ["primary"]}, "color": "#ffffff", "width": 2},
        {"id": "wood", "source": "land", "type": "fill", "filter": {"kind": ["forest"]}, "color": "#00aa00", "min_zoom": 16}
    ],
    "labels": [
        {"id": "names", "source": "pois", "field": "name", "filter": {"amenity": ["restaurant"]}, "color": "$label", "size": 12},
        {"id": "icons", "source": "pois", "filter": {"amenity": ["cafe"]}, "icon_from": "amenity", "icon_only": true, "icon_size": 16,
         "icon_color": "$poi"}
    ]})";

Style loadedStyle()
{
    Style style;
    REQUIRE(style.loadString(STYLE));
    return style;
}

/* ---- a tile written by hand, with features that the style reads and features that it does not ------------------------------- */
using tb::XY;

std::vector<uint8_t> handTile()
{
    tb::Layer land;
    land.name = "land";
    land.keys = { "kind" };
    land.values = { "park", "forest", "water" };
    const std::vector<XY> a = { { 100, 100 }, { 900, 100 }, { 900, 900 }, { 100, 900 } };
    const std::vector<XY> b = { { 1200, 1200 }, { 1900, 1200 }, { 1900, 1900 } };
    land.features = { tb::polygon(a, { { 0, 0 } }), /* 0: a park, read */
        tb::polygon(b, { { 0, 1 } }), /* 1: a forest, read only at zoom 16 and over */
        tb::polygon(b, { { 0, 2 } }), /* 2: water, never read */
        tb::line({ { 0, 0 }, { 500, 500 } }, { { 0, 0 } }), /* 3: a park that is a line: a fill does not read it */
        tb::polygon(b, { { 0, 0 } }) }; /* 4: a park, read */
    tb::Layer roads;
    roads.name = "roads";
    roads.keys = { "kind" };
    roads.values = { "primary", "service" };
    roads.features = { tb::line({ { 0, 2048 }, { 4096, 2048 } }, { { 0, 0 } }), /* 0 */
        tb::line({ { 2048, 0 }, { 2048, 4096 } }, { { 0, 1 } }), /* 1: not read */
        tb::polygon(a, { { 0, 0 } }) }; /* 2: a line style reads polygons too */
    tb::Layer other;
    other.name = "other";
    other.features = { tb::polygon(a, {}) };
    tb::Layer pois;
    pois.name = "pois";
    pois.keys = { "amenity", "name" };
    pois.values = { "restaurant", "cafe", "bank", "Noodles", "Coffee" };
    pois.features = { tb::point(2048, 2048, { { 0, 0 }, { 1, 3 } }), /* 0: a restaurant with a name, read */
        tb::point(2300, 2048, { { 0, 0 } }), /* 1: a restaurant with no name: the names read it only with a name */
        tb::point(3000, 2048, { { 0, 1 } }), /* 2: a cafe with no name, read by the icons, which need none */
        tb::point(3500, 2048, { { 0, 1 }, { 1, 4 } }), /* 3: a cafe with a name, read */
        tb::point(3700, 2048, { { 0, 2 }, { 1, 3 } }) }; /* 4: a bank, not read */
    return tb::tile({ land, roads, other, pois });
}

/* What a feature is, so that a feature of one decoding can be compared with the same feature of another */
std::string describe(const MvtLayer& l, const MvtFeature& f)
{
    std::string s = "type " + std::to_string((int)f.type) + " tags";
    std::vector<std::string> tags;
    for (uint32_t i = 0; i < f.tagN; i++) {
        const uint32_t t = (f.tag0 + i) * 2;
        tags.push_back(l.keys[l.tags[t]] + "=" + l.values[l.tags[t + 1]].text);
    }
    std::sort(tags.begin(), tags.end());
    for (const std::string& t : tags)
        s += " " + t;
    s += " parts";
    for (uint32_t p = f.part0; p < f.part0 + f.partN; p++) {
        s += " [";
        for (uint32_t i = l.partBegin(p); i < l.partEnd(p); i++)
            s += std::to_string(l.points[i].x) + "," + std::to_string(l.points[i].y) + " ";
        s += "]";
    }
    return s;
}

std::vector<std::string> describeAll(const MvtLayer& l)
{
    std::vector<std::string> out;
    for (const MvtFeature& f : l.features)
        out.push_back(describe(l, f));
    return out;
}

/* The features of `full` at `which`, as a plan should have kept them */
std::vector<std::string> pick(const MvtLayer& full, const std::vector<size_t>& which)
{
    const std::vector<std::string> all = describeAll(full);
    std::vector<std::string> out;
    for (size_t i : which)
        out.push_back(all[i]);
    return out;
}
}

TEST_CASE("DecodePlan: the layers and rules that are on in a range of zooms, and what each reads")
{
    const Style style = loadedStyle();
    const auto plan = DecodePlan::build(style, 14, 15);
    REQUIRE(bool(plan));
    CHECK(plan->id != 0);
    /* the rules in the order of the style: land (park), roads, then pois (the names, the icons); "wood" is on from 16 */
    REQUIRE(plan->layers.size() == 3);
    const DecodePlan::Layer* land = plan->find("land", 4);
    REQUIRE(land);
    REQUIRE(land->uses.size() == 1);
    CHECK(land->uses[0].types == (1u << MvtFeature::POLYGON)); /* a fill reads rings only */
    CHECK(land->uses[0].field.empty());
    const DecodePlan::Layer* roads = plan->find("roads", 5);
    REQUIRE(roads);
    REQUIRE(roads->uses.size() == 1);
    CHECK(roads->uses[0].types == ((1u << MvtFeature::LINE) | (1u << MvtFeature::POLYGON))); /* a line reads lines and rings */
    const DecodePlan::Layer* pois = plan->find("pois", 4);
    REQUIRE(pois);
    REQUIRE(pois->uses.size() == 2);
    CHECK(pois->uses[0].field == "name"); /* a text needs its name */
    CHECK(pois->uses[1].field.empty()); /* an icon only needs none */
    CHECK(pois->uses[0].types == ((1u << MvtFeature::POINT) | (1u << MvtFeature::LINE) | (1u << MvtFeature::POLYGON)));
    CHECK(plan->find("other", 5) == nullptr);
    CHECK(plan->find("land", 3) == nullptr); /* the name is compared whole */
    CHECK(plan->find("lan", 3) == nullptr);
}

TEST_CASE("DecodePlan: a rule is in the plan when its zoom range meets the range of the plan")
{
    const Style style = loadedStyle();
    const auto before = DecodePlan::build(style, 14, 15);
    const auto at16 = DecodePlan::build(style, 16, 17);
    REQUIRE(at16->find("land", 4));
    CHECK(at16->find("land", 4)->uses.size() == 2); /* the wood is on */
    CHECK(before->find("land", 4)->uses.size() == 1);
    /* the zoom of the rule is a half open range: a plan that ends where a rule starts does not have it */
    CHECK(DecodePlan::build(style, 15, 16)->find("land", 4)->uses.size() == 1);
    CHECK(DecodePlan::build(style, 15.5f, 16.5f)->find("land", 4)->uses.size() == 2);
    /* what a plan is is what it reads: the same reading is the same id, another reading another */
    CHECK(DecodePlan::build(style, 14, 15)->id == before->id);
    CHECK(DecodePlan::build(style, 10, 12)->id == before->id);
    CHECK(at16->id != before->id);
    /* a range with nothing in it is a plan that reads nothing, which is not the plan of no plan (id 0) */
    Style empty;
    REQUIRE(empty.loadString(R"({"schema": 2, "background": "#ffffff", "layers": [], "labels": []})"));
    const auto none = DecodePlan::build(empty, 0, 30);
    CHECK(none->layers.empty());
    CHECK(none->id != 0);
}

TEST_CASE("decodeMvt with a plan: the layers and features that are read, the same as the whole decoding made them")
{
    const std::vector<uint8_t> bytes = handTile();
    MvtTile full;
    REQUIRE(decodeMvt(bytes.data(), bytes.size(), full));
    REQUIRE(full.layers.size() == 4);
    const Style style = loadedStyle();
    const auto plan = DecodePlan::build(style, 14, 15);
    MvtTile part;
    REQUIRE(decodeMvt(bytes.data(), bytes.size(), part, plan.get()));
    /* the layer that no rule reads is not there, the others are in the order they were */
    REQUIRE(part.layers.size() == 3);
    CHECK(part.find("other") == nullptr);
    const MvtLayer* land = part.find("land");
    const MvtLayer* roads = part.find("roads");
    const MvtLayer* pois = part.find("pois");
    REQUIRE((land && roads && pois));
    CHECK(part.layers[0].name == "land");
    CHECK(part.layers[1].name == "roads");
    CHECK(part.layers[2].name == "pois");
    CHECK(describeAll(*land) == pick(*full.find("land"), { 0, 4 }));
    CHECK(describeAll(*roads) == pick(*full.find("roads"), { 0, 2 }));
    CHECK(describeAll(*pois) == pick(*full.find("pois"), { 0, 2, 3 }));
    /* what is kept is what is held: a layer does not carry the room of the features that were left out */
    CHECK(land->points.capacity() <= full.find("land")->points.capacity());
    CHECK(part.memoryBytes() < full.memoryBytes());
    /* the keys and values are the layer's own, so the tags of a kept feature still read the same */
    CHECK(land->keys == full.find("land")->keys);
    CHECK(pois->values.size() == full.find("pois")->values.size());
    /* the wood at zoom 16 */
    const auto at16 = DecodePlan::build(style, 16, 17);
    MvtTile wood;
    REQUIRE(decodeMvt(bytes.data(), bytes.size(), wood, at16.get()));
    CHECK(describeAll(*wood.find("land")) == pick(*full.find("land"), { 0, 1, 4 }));
}

TEST_CASE("decodeMvt with a plan: a layer that has no name, a plan that reads nothing, a geometry in more than one field")
{
    using pb::Pb;
    using pb::zigzag;
    const Style style = loadedStyle();
    const auto plan = DecodePlan::build(style, 14, 15);
    /* a layer with no name is no layer that a rule names */
    Pb nameless;
    nameless.bytes(2, Pb().number(3, 3).bytes(4, Pb().varint(9).varint(0).varint(0).b).b).number(5, 4096);
    Pb tile;
    tile.bytes(3, nameless.b);
    MvtTile t;
    REQUIRE(decodeMvt(tile.b.data(), tile.b.size(), t));
    CHECK(t.layers.size() == 1);
    MvtTile planned;
    REQUIRE(decodeMvt(tile.b.data(), tile.b.size(), planned, plan.get()));
    CHECK(planned.layers.empty());
    /* a plan with no layers keeps nothing */
    const std::vector<uint8_t> bytes = handTile();
    Style empty;
    REQUIRE(empty.loadString(R"({"schema": 2, "background": "#ffffff", "layers": [], "labels": []})"));
    const auto none = DecodePlan::build(empty, 0, 30);
    MvtTile nothing;
    REQUIRE(decodeMvt(bytes.data(), bytes.size(), nothing, none.get()));
    CHECK(nothing.layers.empty());
    /* a feature whose geometry is in two fields: the words of them are one stream, cut where a command and its numbers are apart */
    const std::vector<uint64_t> ring = tb::path({ { 100, 100 }, { 900, 100 }, { 900, 900 } }, true);
    auto landOf = [&](const std::vector<std::vector<uint64_t>>& fields) {
        Pb feature;
        feature.bytes(2, Pb().varint(0).varint(0).b).number(3, 3);
        for (const auto& words : fields) {
            Pb g;
            for (uint64_t w : words)
                g.varint(w);
            feature.bytes(4, g.b);
        }
        Pb layer;
        layer.text(1, "land").bytes(2, feature.b).text(3, "kind").bytes(4, Pb().text(1, "park").b).number(5, 4096);
        return Pb().bytes(3, layer.b).b;
    };
    const std::vector<uint8_t> one = landOf({ ring });
    const std::vector<uint8_t> two = landOf({ std::vector<uint64_t>(ring.begin(), ring.begin() + 1),
        std::vector<uint64_t>(ring.begin() + 1, ring.end()) });
    MvtTile oneFull, twoFull, onePlan, twoPlan;
    REQUIRE(decodeMvt(one.data(), one.size(), oneFull));
    REQUIRE(decodeMvt(two.data(), two.size(), twoFull));
    REQUIRE(decodeMvt(one.data(), one.size(), onePlan, plan.get()));
    REQUIRE(decodeMvt(two.data(), two.size(), twoPlan, plan.get()));
    REQUIRE(oneFull.layers.size() == 1);
    REQUIRE(oneFull.layers[0].features.size() == 1);
    const std::string expected = describe(oneFull.layers[0], oneFull.layers[0].features[0]);
    REQUIRE(twoFull.layers[0].features.size() == 1);
    CHECK(describe(twoFull.layers[0], twoFull.layers[0].features[0]) == expected);
    REQUIRE(onePlan.layers.size() == 1);
    REQUIRE(onePlan.layers[0].features.size() == 1);
    CHECK(describe(onePlan.layers[0], onePlan.layers[0].features[0]) == expected);
    REQUIRE(twoPlan.layers.size() == 1);
    REQUIRE(twoPlan.layers[0].features.size() == 1);
    CHECK(describe(twoPlan.layers[0], twoPlan.layers[0].features[0]) == expected);
    /* a feature with two whole rings in two fields keeps both */
    const std::vector<uint64_t> ring2 = tb::path({ { 1000, 1000 }, { 1500, 1000 }, { 1500, 1500 } }, true);
    const std::vector<uint8_t> rings = landOf({ ring, ring2 });
    MvtTile ringsPlan;
    REQUIRE(decodeMvt(rings.data(), rings.size(), ringsPlan, plan.get()));
    REQUIRE(ringsPlan.layers[0].features.size() == 1);
    CHECK(ringsPlan.layers[0].features[0].partN == 2);
}

namespace {
/* A source of the one hand-written tile at level 14, that counts how many times it gives it */
class CountingSource : public TileSource {
public:
    explicit CountingSource(std::vector<uint8_t> tile)
        : _tile(std::move(tile))
    {
    }

    bool getTile(int z, int x, int y, std::vector<uint8_t>& out) override
    {
        if (z != 14 || x != 8192 || y != 8192)
            return false;
        calls++;
        out = _tile;
        return true;
    }

    int minZoom() const override { return 14; }

    int maxZoom() const override { return 14; }

    int calls = 0;

private:
    std::vector<uint8_t> _tile;
};

Camera handCamera(float zoom = 14)
{
    Camera c;
    c.center = { 8192.5 / 16384.0, 8192.5 / 16384.0 };
    c.zoom = zoom;
    c.viewW = 240;
    c.viewH = 320;
    c.anchor = { 120, 160 };
    return c;
}
}

TEST_CASE("TileStore: a tile is kept for the plan it was decoded with, and decoded again for another")
{
    CountingSource source(handTile());
    TileStore store(source);
    const Style style = loadedStyle();
    const auto a = DecodePlan::build(style, 14, 15);
    const auto b = DecodePlan::build(style, 16, 17);
    bool decoded = false;
    std::shared_ptr<const MvtTile> found;
    CHECK_FALSE(store.cached(14, 8192, 8192, a.get()));
    auto tileA = store.get(14, 8192, 8192, &decoded, a.get());
    REQUIRE(bool(tileA));
    CHECK(decoded);
    CHECK(source.calls == 1);
    CHECK(store.cached(14, 8192, 8192, a.get()));
    CHECK_FALSE(store.cached(14, 8192, 8192, b.get()));
    CHECK_FALSE(store.cached(14, 8192, 8192)); /* no plan is the whole tile, which this is not */
    CHECK(store.find(14, 8192, 8192, found, a.get()));
    CHECK((found == tileA));
    CHECK_FALSE(store.find(14, 8192, 8192, found, b.get()));
    CHECK_FALSE(store.find(14, 8192, 8192, found));
    /* the same plan: nothing is read */
    auto again = store.get(14, 8192, 8192, &decoded, a.get());
    CHECK_FALSE(decoded);
    CHECK((again == tileA));
    CHECK(source.calls == 1);
    /* another plan, and the whole tile: each reads and decodes, and replaces the one that was kept */
    const size_t bytesA = store.bytes();
    auto tileB = store.get(14, 8192, 8192, &decoded, b.get());
    REQUIRE(bool(tileB));
    CHECK(decoded);
    CHECK(source.calls == 2);
    CHECK((tileB != tileA));
    CHECK(store.size() == 1);
    CHECK(store.cached(14, 8192, 8192, b.get()));
    CHECK_FALSE(store.cached(14, 8192, 8192, a.get()));
    auto whole = store.get(14, 8192, 8192, &decoded);
    REQUIRE(bool(whole));
    CHECK(decoded);
    CHECK(store.size() == 1);
    CHECK(whole->layers.size() == 4);
    CHECK(tileA->layers.size() == 3); /* a tile that is held keeps what it was */
    CHECK(store.bytes() > bytesA); /* the whole tile is more than the part of it */
    CHECK(store.bytes() == whole->memoryBytes());
}

TEST_CASE("MapRenderer: with the plan, the drawing is the one without it")
{
    const Style style = loadedStyle();
    for (float zoom : { 14.0f, 14.6f, 16.0f }) {
        CountingSource sourceA(handTile()), sourceB(handTile());
        MapRenderer whole(sourceA, style), part(sourceB, style);
        SvgCanvas a, b;
        RenderOptions optA, optB;
        optB.pruneDecode = true;
        whole.render(a, handCamera(zoom), optA);
        part.render(b, handCamera(zoom), optB);
        INFO("zoom " << zoom);
        CHECK(a.svg() == b.svg());
        CHECK(whole.stats().features == part.stats().features);
        CHECK(whole.stats().labelsPlaced == part.stats().labelsPlaced);
        CHECK(whole.stats().iconsPlaced == part.stats().iconsPlaced);
    }
    /* the icons of the cafes are in it, and the name of the restaurant */
    CountingSource source(handTile());
    MapRenderer renderer(source, style);
    SvgCanvas canvas;
    RenderOptions opt;
    opt.pruneDecode = true;
    renderer.render(canvas, handCamera(), opt);
    CHECK(canvas.svg().find("data-icon=\"cafe\"") != std::string::npos);
    CHECK(canvas.svg().find("Noodles") != std::string::npos);
    CHECK(renderer.stats().iconsPlaced == 2);
}

TEST_CASE("MapRenderer: a tile drawn for its bitmap and the tile of the labels are decoded once, for the plan of the level")
{
    const Style style = loadedStyle();
    CountingSource source(handTile());
    MapRenderer renderer(source, style);
    RenderOptions opt;
    opt.pruneDecode = true;
    SvgCanvas bitmap, labels;
    REQUIRE(renderer.drawBitmapTile(bitmap, 14, 8192, 8192, 14.0f, 2, opt));
    CHECK(source.calls == 1);
    renderer.renderLabels(labels, handCamera(), opt);
    CHECK(source.calls == 1);
    /* without the plan the tile is another one */
    RenderOptions whole;
    SvgCanvas other;
    renderer.renderLabels(other, handCamera(), whole);
    CHECK(source.calls == 2);
    /* the same drawing as without the plan */
    CountingSource sourceB(handTile());
    MapRenderer plain(sourceB, style);
    SvgCanvas bitmapPlain;
    REQUIRE(plain.drawBitmapTile(bitmapPlain, 14, 8192, 8192, 14.0f, 2, whole));
    CHECK(bitmap.svg() == bitmapPlain.svg());
}

TEST_CASE("MapRenderer: decodeTile fills the store for the plan, and uncachedTiles then has nothing left")
{
    const Style style = loadedStyle();
    CountingSource source(handTile());
    MapRenderer renderer(source, style);
    RenderOptions opt;
    opt.pruneDecode = true;
    std::vector<TileId> wanted = renderer.uncachedTiles(handCamera(), true);
    REQUIRE_FALSE(wanted.empty());
    for (const TileId& id : wanted)
        CHECK(renderer.decodeTile(id, true) == (id.x == 8192 && id.y == 8192));
    /* the tiles that the source has not are kept as not there, so that they are not asked for again */
    CHECK(renderer.cachedTiles() == wanted.size());
    CHECK(renderer.uncachedTiles(handCamera(), true).empty());
    /* what is kept is kept for a plan: asked about the whole tile, it is not there */
    CHECK(renderer.uncachedTiles(handCamera(), false).size() == wanted.size());
    SvgCanvas canvas;
    renderer.renderLabels(canvas, handCamera(), opt);
    CHECK(renderer.stats().tilesPending == 0);
    /* the plan is the one of the rendering: with the other, the tile is not there */
    MapRenderer other(source, style);
    CHECK(other.decodeTile({ 14, 8192, 8192 }, false));
    const std::vector<TileId> left = other.uncachedTiles(handCamera());
    CHECK(left.size() == wanted.size() - 1);
    CHECK(other.uncachedTiles(handCamera(), true).size() == wanted.size());
}

TEST_CASE("MapRenderer: the tiles of a view as bitmaps are placed, from the level that the zoom rounds to")
{
    const Style style = loadedStyle();
    CountingSource source(handTile());
    MapRenderer renderer(source, style);
    CHECK(renderer.displayLevel(14.0f) == 14);
    CHECK(renderer.displayLevel(14.49f) == 14);
    CHECK(renderer.displayLevel(14.5f) == 15);
    CHECK(renderer.displayLevel(9.0f) == 14); /* not under the first level of the source */
    CHECK(renderer.displayLevel(30.0f) == 22); /* nor over 22 */
    Camera cam = handCamera(14);
    const auto tiles = renderer.visibleTiles(cam, 0);
    REQUIRE_FALSE(tiles.empty());
    CHECK(tiles.size() <= 96);
    const MapRenderer::TileRef* middle = nullptr;
    for (const auto& t : tiles) {
        CHECK(t.level == 14);
        if (t.x == 8192 && t.y == 8192)
            middle = &t;
    }
    REQUIRE(middle);
    /* one pixel of a tile of 256 is a pixel of the screen at its own zoom, and the middle of the view is in the tile */
    CHECK(middle->scale == doctest::Approx(1.0f));
    CHECK(middle->center.x == doctest::Approx(120 - 0.0f).epsilon(0.05));
    const MapRenderer::TileRef again = renderer.tileRef(cam, 14, 8192, 8192);
    CHECK(again.level == 14);
    CHECK(again.x == 8192);
    CHECK(again.ux == doctest::Approx(middle->ux));
    CHECK(again.uy == doctest::Approx(middle->uy));
    CHECK(again.center.x == doctest::Approx(middle->center.x));
    CHECK(again.center.y == doctest::Approx(middle->center.y));
    /* a tile of a finer level is smaller on the screen, by the ratio of the levels */
    CHECK(renderer.tileRef(cam, 15, 16384, 16384).scale == doctest::Approx(0.5f));
    /* a pad takes in the tiles beside the view, and the number of them is kept in bounds */
    CHECK(renderer.visibleTiles(cam, 400).size() >= tiles.size());
    cam.zoom = 20;
    CHECK(renderer.visibleTiles(cam, 1000).size() <= 96);
}

TEST_CASE("MapRenderer: a tilted view takes in the ground that it sees, up to the far limit")
{
    const Style style = loadedStyle();
    CountingSource source(handTile());
    MapRenderer renderer(source, style);
    Camera flat = handCamera(14);
    Camera tilted = flat;
    tilted.pitch = 55;
    const auto flatTiles = renderer.visibleTiles(flat, 0);
    const auto tiles = renderer.visibleTiles(tilted, 0);
    REQUIRE_FALSE(tiles.empty());
    CHECK(tiles.size() > flatTiles.size());
    CHECK(tiles.size() <= 96);
    const float farY = -tilted.tiltFar * tilted.viewH;
    for (const auto& t : tiles) {
        /* the lower edge of a tile is not beyond the far limit (the view is not turned) */
        CHECK((float)t.uy + 256.0f * t.scale >= farY);
    }
    /* what the far limit takes away is a function of it */
    tilted.tiltFar = 0.1f;
    const auto nearTiles = renderer.visibleTiles(tilted, 0);
    CHECK(nearTiles.size() < tiles.size());
    /* a view that is turned is as full: the far limit is in the turned view */
    tilted.tiltFar = 1.2f;
    tilted.bearing = 40;
    CHECK_FALSE(renderer.visibleTiles(tilted, 0).empty());
    /* a pitch that is out of bounds is the nearest one in bounds */
    tilted.bearing = 0;
    tilted.pitch = 200;
    CHECK(tilted.tilt().pitch == doctest::Approx(MAX_PITCH));
    tilted.pitch = -5;
    CHECK_FALSE(tilted.tilt().tilted());
}

TEST_CASE("Camera: a drag in a tilted view moves the map by the ground that the finger covers at the centre")
{
    Camera a = handCamera(14), b = a;
    b.pitch = 60; /* cos 60 = 0.5: a pixel up the screen is two of the ground */
    a.panByScreen(0, 10);
    b.panByScreen(0, 10);
    const Camera c = handCamera(14);
    const double k = c.worldToPixel();
    CHECK((c.center.y - a.center.y) * k == doctest::Approx(10.0).epsilon(1e-4));
    CHECK((c.center.y - b.center.y) * k == doctest::Approx(20.0).epsilon(1e-4));
    /* across the screen it is the same */
    a = b = handCamera(14);
    b.pitch = 60;
    a.panByScreen(10, 0);
    b.panByScreen(10, 0);
    CHECK(a.center.x == doctest::Approx(b.center.x));
}

TEST_CASE("Camera: a point of the map goes to the screen of a tilted view and back")
{
    Camera cam = handCamera(14);
    cam.pitch = 50;
    cam.bearing = 30;
    for (Vec2 s : { Vec2 { 120, 160 }, Vec2 { 30, 40 }, Vec2 { 200, 300 }, Vec2 { 180, 90 } }) {
        WorldPos w;
        REQUIRE(cam.unprojectFromScreen(s, w));
        Vec2 back;
        REQUIRE(cam.projectToScreen(w, back));
        CHECK(back.x == doctest::Approx(s.x).epsilon(1e-3).scale(1));
        CHECK(back.y == doctest::Approx(s.y).epsilon(1e-3).scale(1));
    }
    /* above the horizon there is no ground */
    cam.pitch = MAX_PITCH;
    WorldPos w;
    CHECK_FALSE(cam.unprojectFromScreen({ 120, cam.anchor.y + cam.tilt().horizonY() - 5 }, w));
}

TEST_CASE("Camera: a drag in a tilted view keeps the ground under the finger")
{
    for (float bearing : { 0.0f, 35.0f }) {
        Camera cam = handCamera(14);
        cam.pitch = 55;
        cam.bearing = bearing;
        const Vec2 at { 40, -90 }; /* from the anchor: the far half of the view, right of the middle */
        WorldPos under;
        REQUIRE(cam.unprojectFromScreen({ cam.anchor.x + at.x, cam.anchor.y + at.y }, under));
        cam.panByScreenAt(at, 12, -17);
        Vec2 s;
        REQUIRE(cam.projectToScreen(under, s));
        CHECK(s.x == doctest::Approx(cam.anchor.x + at.x + 12).epsilon(1e-3).scale(1));
        CHECK(s.y == doctest::Approx(cam.anchor.y + at.y - 17).epsilon(1e-3).scale(1));
    }
    /* at the centre it is the drag of panByScreen(); with no tilt it is the same everywhere */
    Camera a = handCamera(14), b = a;
    a.pitch = b.pitch = 0;
    a.panByScreenAt({ 70, -50 }, 9, 4);
    b.panByScreen(9, 4);
    CHECK(a.center.x == doctest::Approx(b.center.x));
    CHECK(a.center.y == doctest::Approx(b.center.y));
    /* a finger above the horizon covers no ground: the drag is the one at the centre */
    Camera c = handCamera(14), d = c;
    c.pitch = d.pitch = 60;
    c.panByScreenAt({ 0, c.tilt().horizonY() - 10 }, 5, 5);
    d.panByScreen(5, 5);
    CHECK(c.center.x == doctest::Approx(d.center.x));
    CHECK(c.center.y == doctest::Approx(d.center.y));
}

TEST_CASE("Camera: the ground view of a tilted view holds the ground that the labels are laid on")
{
    const Camera flat = handCamera(14);
    const Camera same = flat.groundView();
    CHECK(same.viewW == flat.viewW);
    CHECK(same.viewH == flat.viewH);
    CHECK(same.pitch == 0);
    Camera cam = flat;
    cam.pitch = 55;
    cam.bearing = 20;
    const Camera g = cam.groundView();
    CHECK(g.pitch == 0);
    CHECK(g.bearing == cam.bearing);
    CHECK(g.zoom == cam.zoom);
    CHECK(g.center.x == cam.center.x);
    CHECK(g.viewH > flat.viewH * 0.8f);
    CHECK(g.viewW > flat.viewW);
    /* every point of the tilted view that is not beyond the label limit is on the ground view */
    const float limit = -TILT_LABEL_FAR * cam.viewH;
    for (Vec2 s : { Vec2 { 5, 315 }, Vec2 { 235, 315 }, Vec2 { 5, 120 }, Vec2 { 235, 120 }, Vec2 { 120, 5 } }) {
        const Tilt t = cam.tilt();
        Vec2 ground;
        REQUIRE(t.unproject({ s.x - cam.anchor.x, s.y - cam.anchor.y }, ground));
        if (ground.y < limit)
            continue; /* beyond the labels: the layout is not asked for it */
        /* (the view is turned: ground is in the turned frame, which is the frame of the ground view's screen) */
        CHECK(ground.x + g.anchor.x >= -0.5f);
        CHECK(ground.x + g.anchor.x <= g.viewW + 0.5f);
        CHECK(ground.y + g.anchor.y >= -0.5f);
        CHECK(ground.y + g.anchor.y <= g.viewH + 0.5f);
    }
}

namespace {
uint32_t g_fakeClock = 0;

uint32_t fakeClock() { return g_fakeClock += 10; }

/* The clock and the timing that a test sets, put back when it is done */
struct TimingGuard {
    TileTiming timing;

    explicit TimingGuard(bool clock = true, bool measure = true)
    {
        g_fakeClock = 0;
        setTimestampHandler(clock ? fakeClock : nullptr);
        g_tileTiming = measure ? &timing : nullptr;
    }

    ~TimingGuard()
    {
        g_tileTiming = nullptr;
        setTimestampHandler(nullptr);
    }
};
}

TEST_CASE("timing: a clock is given to the library, and without a tile to measure no stage is timed")
{
    {
        TimingGuard none(false, false);
        CHECK_FALSE(hasTimestampHandler());
        CHECK(timestampUs() == 0);
    }
    TimingGuard guard(true, false);
    CHECK(hasTimestampHandler());
    CHECK(timestampUs() == 10);
    /* with nothing set to collect the time, the clock is not read */
    CHECK(segBegin() == 0);
    segEnd(5, &TileTiming::readUs);
    CHECK(g_fakeClock == 10);
    g_tileTiming = &guard.timing;
    const uint32_t begin = segBegin();
    CHECK(begin == 20);
    segEnd(begin, &TileTiming::layersUs);
    segEnd(begin, &TileTiming::layersUs);
    CHECK(guard.timing.layersUs == 10 + 20); /* each end adds the time since the begin */
    /* a clock that has no handler measures nothing, and is not an error */
    setTimestampHandler(nullptr);
    CHECK(segBegin() == 0);
    segEnd(0, &TileTiming::waitUs);
    CHECK(guard.timing.waitUs == 0);
}

TEST_CASE("timing: the stages of a tile that the library does are added to what the caller points at")
{
    TempDir dir;
    REQUIRE(dir.ok());
    const std::vector<uint8_t> bytes = handTile();
    REQUIRE(dir.write("14/8192/8192.mvt", bytes.data(), bytes.size()));
    DirectorySource source(dir.path() + "/%d/%d/%d.mvt", 14, 14);
    TileStore store(source);
    TimingGuard guard;
    bool decoded = false;
    REQUIRE(bool(store.get(14, 8192, 8192, &decoded)));
    CHECK(decoded);
    /* a stage is a begin and an end of the clock, which goes 10 on at each reading */
    CHECK(guard.timing.readUs == 10);
    CHECK(guard.timing.gunzipUs == 10);
    CHECK(guard.timing.decodeUs == 10);
    CHECK(guard.timing.bytesIn == bytes.size());
    CHECK(guard.timing.bytesRaw == bytes.size());
    /* a tile that is kept is not read or decoded again: nothing is added */
    const TileTiming before = guard.timing;
    REQUIRE(bool(store.get(14, 8192, 8192, &decoded)));
    CHECK_FALSE(decoded);
    CHECK(guard.timing.readUs == before.readUs);
    CHECK(guard.timing.decodeUs == before.decodeUs);
    /* a tile that is not there takes the time of the look for it */
    CHECK_FALSE(bool(store.get(14, 1, 1)));
    CHECK(guard.timing.readUs == before.readUs + 10);
    /* the drawing of the layers of a tile */
    const Style style = loadedStyle();
    MapRenderer renderer(source, style);
    SvgCanvas canvas;
    REQUIRE(renderer.drawBitmapTile(canvas, 14, 8192, 8192, 14.0f, 0, RenderOptions()));
    CHECK(guard.timing.layersUs >= 10);
}
