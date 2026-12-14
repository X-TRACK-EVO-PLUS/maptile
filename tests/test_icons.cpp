#include "maptile/renderer.h"
#include "pb.h"
#include "svg_canvas.h"
#include "test_common.h"
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace MapTile;
using pb::Pb;
using pb::zigzag;

/*
 * The icons of a label rule (docs/04-icons-design.md): how the style says which feature gets which icon, and how an icon and its text
 * are laid out and kept clear of the others. Most tests draw a tile written by hand, one point at a known place, so that where
 * everything goes can be worked out and not only counted; the last ones draw the tiles of the test data.
 */

namespace {

/* ---- a tile of points, written by hand ---------------------------------------------------------------------------------------- */

/* One point of the layer "pois": `dx` and `dy` are screen pixels from the middle of the view at zoom 14 */
struct Poi {
    int dx, dy;
    std::string amenity, shop, name;
};

std::vector<uint8_t> poiTile(const std::vector<Poi>& pois)
{
    const std::vector<std::string> keys = { "amenity", "shop", "name" };
    std::vector<std::string> values;
    auto valueOf = [&](const std::string& v) {
        for (size_t i = 0; i < values.size(); i++)
            if (values[i] == v)
                return (int)i;
        values.push_back(v);
        return (int)values.size() - 1;
    };
    std::vector<std::vector<uint8_t>> features;
    for (const Poi& p : pois) {
        Pb tags;
        const std::string* of[3] = { &p.amenity, &p.shop, &p.name };
        for (int k = 0; k < 3; k++)
            if (!of[k]->empty())
                tags.varint((uint64_t)k).varint((uint64_t)valueOf(*of[k]));
        /* 4096 units across a tile of 256 pixels: 16 units a pixel, and the middle of the tile is the middle of the view */
        Pb geometry;
        geometry.varint(9).varint(zigzag(2048 + 16 * p.dx)).varint(zigzag(2048 + 16 * p.dy));
        Pb f;
        f.bytes(2, tags.b).number(3, 1).bytes(4, geometry.b);
        features.push_back(f.b);
    }
    Pb layer;
    layer.text(1, "pois");
    for (const auto& f : features)
        layer.bytes(2, f);
    for (const std::string& k : keys)
        layer.text(3, k);
    for (const std::string& v : values)
        layer.bytes(4, Pb().text(1, v).b);
    layer.number(5, 4096);
    return Pb().bytes(3, layer.b).b;
}

/* The one tile of level 14 that the camera of these tests looks at */
class PoiSource : public TileSource {
public:
    explicit PoiSource(std::vector<uint8_t> tile)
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

Camera poiCamera(float zoom = 14)
{
    Camera c;
    c.center = { 8192.5 / 16384.0, 8192.5 / 16384.0 };
    c.zoom = zoom;
    c.viewW = 240;
    c.viewH = 320;
    c.anchor = { 120, 160 };
    return c;
}

/* ---- canvases that write down what they are asked to draw ---------------------------------------------------------------- */

struct IconDraw {
    Vec2 at;
    std::string name;
    float size;
    Color color;
};

struct TextDraw {
    Vec2 at;
    std::string text;
};

/* A canvas with no icons of its own: it has the defaults of Canvas, and says every text is 6 pixels a letter and 1.2 em high */
class TextCanvas : public Canvas {
public:
    std::vector<TextDraw> texts;
    std::vector<std::string> order; /* "icon:name" and "text:..." as they were drawn */

    void beginFrame(float, float, const Color&) override { }

    void fill(const PathBatch&, const Color&) override { }

    void stroke(const PathBatch&, const LineStyle&) override { }

    Vec2 measureText(const char* utf8, const TextStyle& style) override { return { 6.0f * (float)std::strlen(utf8), style.size * 1.2f }; }

    void drawText(Vec2 center, const char* utf8, const TextStyle&) override
    {
        texts.push_back({ center, utf8 });
        order.push_back(std::string("text:") + utf8);
    }

    void endFrame() override { }
};

/* The same, with icons: the names it knows are squares of the size asked for */
class IconCanvas : public TextCanvas {
public:
    std::set<std::string> known;
    std::vector<IconDraw> icons;
    int measured = 0;

    explicit IconCanvas(std::set<std::string> names)
        : known(std::move(names))
    {
    }

    Vec2 measureIcon(const char* name, float size) override
    {
        measured++;
        return known.count(name) ? Vec2 { size, size } : Vec2 { 0, 0 };
    }

    void drawIcon(Vec2 center, const char* name, float size, const Color& color) override
    {
        icons.push_back({ center, name, size, color });
        order.push_back(std::string("icon:") + name);
    }
};

/* ---- styles -------------------------------------------------------------------------------------------------------------------- */

/* A style of the label rules given (the text of the elements of "labels") */
bool loadStyle(Style& style, const std::string& rules)
{
    return style.loadString(R"({"schema": 2, "background": "#ffffff", "palette": {"label": "#111111", "poi": "#aa3300"},
        "layers": [], "labels": [)"
        + rules + "]}");
}

const char* FOOD = R"({"id": "food", "source": "pois", "filter": {"amenity": ["restaurant", "cafe"]}, "icon_from": "amenity",
    "icon_only": true, "icon_size": 16, "icon_color": "$poi"})";

bool near(float a, float b) { return std::fabs(a - b) < 0.05f; }

}

/* ---- the style ----------------------------------------------------------------------------------------------------------------- */

TEST_CASE("Style: the icon fields of a label rule, and what a rule without them has")
{
    Style style;
    const bool loaded = loadStyle(style, std::string(FOOD) + R"(, {"id": "plain", "source": "pois", "field": "name", "color": "$label"},
        {"id": "both", "source": "pois", "icon": "pin", "icon_from": "shop", "icon_size": [[13, 10], [15, 20]],
         "icon_color": "#112233", "field": "name"})");
    INFO(style.error());
    REQUIRE(loaded);
    REQUIRE(style.labels().size() == 3);

    const StyleLabel& food = style.labels()[0];
    CHECK(food.iconFrom == "amenity");
    CHECK(food.icon.empty());
    CHECK(food.iconOnly);
    CHECK(food.hasIcon());
    CHECK(food.iconSize.at(14) == doctest::Approx(16));
    CHECK(food.iconColorSet);
    CHECK(food.iconColor.name == "poi");
    CHECK(food.iconColor.value == Color::rgb(0xaa3300));

    /* a rule that says nothing of icons has none, and the size is there if one is asked for */
    const StyleLabel& plain = style.labels()[1];
    CHECK_FALSE(plain.hasIcon());
    CHECK_FALSE(plain.iconOnly);
    CHECK_FALSE(plain.iconColorSet);
    CHECK(plain.iconSize.at(14) == doctest::Approx(14));

    const StyleLabel& both = style.labels()[2];
    CHECK(both.icon == "pin");
    CHECK(both.iconFrom == "shop");
    CHECK_FALSE(both.iconOnly);
    CHECK(both.iconSize.at(14) == doctest::Approx(15)); /* between the stops */
    CHECK(both.iconColor.value == Color::rgb(0x112233));
}

TEST_CASE("Style: the colour of an icon follows the palette, so that a theme changes it")
{
    Style style;
    REQUIRE(loadStyle(style, FOOD));
    CHECK(style.labels()[0].iconColor.value == Color::rgb(0xaa3300));
    style.setColor("poi", Color::rgb(0x00ccff));
    CHECK(style.labels()[0].iconColor.value == Color::rgb(0x00ccff));
}

TEST_CASE("Style: an icon field that is wrong is refused, and the message says which rule and which field")
{
    const struct {
        const char* rule;
        const char* mentions;
    } bad[] = {
        { R"({"id": "poi", "source": "pois", "icon": 3})", "icon" },
        { R"({"id": "poi", "source": "pois", "icon": ""})", "icon" },
        { R"({"id": "poi", "source": "pois", "icon_from": ["amenity"]})", "icon_from" },
        { R"({"id": "poi", "source": "pois", "icon_from": ""})", "icon_from" },
        { R"({"id": "poi", "source": "pois", "icon": "pin", "icon_only": "yes"})", "icon_only" },
        { R"({"id": "poi", "source": "pois", "icon_only": true})", "icon_only" },
        { R"({"id": "poi", "source": "pois", "icon": "pin", "icon_size": "big"})", "icon_size" },
        { R"({"id": "poi", "source": "pois", "icon": "pin", "icon_color": "red"})", "icon_color" },
        { R"({"id": "poi", "source": "pois", "icon": "pin", "icon_color": 7})", "icon_color" },
    };

    for (const auto& b : bad) {
        Style style;
        INFO(b.rule);
        CHECK_FALSE(loadStyle(style, b.rule));
        CHECK(style.error().find("poi") != std::string::npos);
        CHECK(style.error().find(b.mentions) != std::string::npos);
    }
}

/* ---- where an icon goes -------------------------------------------------------------------------------------------------------- */

TEST_CASE("an icon only rule draws an icon on every feature that passes the filter, with no name needed")
{
    PoiSource source(poiTile({ { 0, 0, "restaurant", "", "" }, { 30, 0, "cafe", "", "" }, { 0, 40, "bank", "", "" } }));
    Style style;
    REQUIRE(loadStyle(style, FOOD));
    MapRenderer renderer(source, style);
    IconCanvas canvas({ "restaurant", "cafe", "bank" });
    renderer.render(canvas, poiCamera());

    /* the bank is not in the filter */
    REQUIRE(canvas.icons.size() == 2);
    CHECK(canvas.texts.empty());
    CHECK(canvas.icons[0].name == "restaurant");
    CHECK(near(canvas.icons[0].at.x, 120));
    CHECK(near(canvas.icons[0].at.y, 160));
    CHECK(canvas.icons[1].name == "cafe");
    CHECK(near(canvas.icons[1].at.x, 150));
    CHECK(near(canvas.icons[1].at.y, 160));
    for (const IconDraw& d : canvas.icons) {
        CHECK(d.size == doctest::Approx(16));
        CHECK(d.color == Color::rgb(0xaa3300));
    }
    CHECK(renderer.stats().iconsPlaced == 2);
    CHECK(renderer.stats().labelsPlaced == 2);
}

TEST_CASE("the icon is named by the property of the feature, and the icon of the style is the default")
{
    /* a restaurant; a clinic that the canvas has no icon for; a feature with no amenity at all */
    PoiSource source(poiTile({ { -40, 0, "restaurant", "", "" }, { 0, 0, "veterinary", "", "" }, { 40, 0, "", "bakery", "" } }));
    const std::string rule = R"({"id": "all", "source": "pois", "icon_from": "amenity", "icon": "pin", "icon_only": true,
        "icon_size": 12})";
    Style style;
    REQUIRE(loadStyle(style, rule));
    MapRenderer renderer(source, style);

    SUBCASE("a name the canvas does not have, and no name, are the default")
    {
        IconCanvas canvas({ "restaurant", "pin" });
        renderer.render(canvas, poiCamera());
        REQUIRE(canvas.icons.size() == 3);
        CHECK(canvas.icons[0].name == "restaurant");
        CHECK(canvas.icons[1].name == "pin");
        CHECK(canvas.icons[2].name == "pin");
    }

    SUBCASE("without a default, only what the canvas has is drawn")
    {
        Style bare;
        REQUIRE(loadStyle(bare, R"({"id": "all", "source": "pois", "icon_from": "amenity", "icon_only": true, "icon_size": 12})"));
        MapRenderer r2(source, bare);
        IconCanvas canvas({ "restaurant", "pin" });
        r2.render(canvas, poiCamera());
        REQUIRE(canvas.icons.size() == 1);
        CHECK(canvas.icons[0].name == "restaurant");
    }

    SUBCASE("a fixed icon is the same for every feature")
    {
        Style fixed;
        REQUIRE(loadStyle(fixed, R"({"id": "all", "source": "pois", "icon": "pin", "icon_only": true, "icon_size": 12})"));
        MapRenderer r2(source, fixed);
        IconCanvas canvas({ "pin" });
        r2.render(canvas, poiCamera());
        REQUIRE(canvas.icons.size() == 3);
        for (const IconDraw& d : canvas.icons)
            CHECK(d.name == "pin");
    }
}

TEST_CASE("an icon with a text: the text is under the icon, and the two are one box")
{
    /* the second place is clear of the first one's icon (16 pixels wide) and not of its text (6 pixels a letter, 12 letters: it
     * reaches 36 pixels each way); the third is clear of both */
    PoiSource source(poiTile({ { 0, 0, "", "", "Noodle House" }, { 45, 0, "", "", "Tea Shop" }, { 80, 0, "", "", "Book Store" } }));
    Style style;
    REQUIRE(loadStyle(style, R"({"id": "named", "source": "pois", "field": "name", "icon": "pin", "icon_size": 16, "size": 10,
        "color": "#111111"})"));
    MapRenderer renderer(source, style);
    IconCanvas canvas({ "pin" });
    renderer.render(canvas, poiCamera());

    REQUIRE(canvas.icons.size() == 2);
    REQUIRE(canvas.texts.size() == 2);
    CHECK(canvas.texts[0].text == "Noodle House");
    CHECK(canvas.texts[1].text == "Book Store"); /* "Tea Shop" would have been over the text of the first */
    /* the icon is centred on the point; the text is centred under it: below the icon (8), a gap (1), half of its height (6) */
    CHECK(near(canvas.icons[0].at.x, 120));
    CHECK(near(canvas.icons[0].at.y, 160));
    CHECK(near(canvas.texts[0].at.x, 120));
    CHECK(near(canvas.texts[0].at.y, 160 + 8 + 1 + 6));
    CHECK(near(canvas.icons[1].at.x, 200));
    /* the icon of a place is drawn before its text */
    CHECK(canvas.order == std::vector<std::string> { "icon:pin", "text:Noodle House", "icon:pin", "text:Book Store" });
    CHECK(renderer.stats().labelsPlaced == 2);
    CHECK(renderer.stats().iconsPlaced == 2);
}

TEST_CASE("a canvas with no icons lays the text out as if the rule had none")
{
    PoiSource source(poiTile({ { 0, 0, "", "", "Noodle House" }, { 0, 50, "", "", "Tea Shop" }, { -50, -30, "restaurant", "", "" } }));
    Style withIcons, without;
    REQUIRE(loadStyle(withIcons, R"({"id": "named", "source": "pois", "field": "name", "icon": "pin", "icon_size": 16, "size": 10},
        {"id": "food", "source": "pois", "icon_from": "amenity", "icon": "pin", "icon_only": true})"));
    REQUIRE(loadStyle(without, R"({"id": "named", "source": "pois", "field": "name", "size": 10})"));

    TextCanvas a, b;
    MapRenderer r1(source, withIcons), r2(source, without);
    r1.render(a, poiCamera());
    r2.render(b, poiCamera());

    /* the text goes where it would, and the rule of icons only has nothing to draw */
    REQUIRE(a.texts.size() == 2);
    REQUIRE(b.texts.size() == 2);
    for (size_t i = 0; i < 2; i++) {
        CHECK(a.texts[i].text == b.texts[i].text);
        CHECK(a.texts[i].at.x == b.texts[i].at.x);
        CHECK(a.texts[i].at.y == b.texts[i].at.y);
    }
    CHECK(r1.stats().iconsPlaced == 0);
    CHECK(r1.stats().labelsPlaced == 2);
}

TEST_CASE("the order of the rules is their priority, and an icon keeps out of the others and of the reserved places")
{
    /* a restaurant and a cafe 5 pixels apart: one of them has to go */
    PoiSource source(poiTile({ { 0, 0, "restaurant", "", "" }, { 5, 0, "cafe", "", "" } }));
    const std::string restaurants = R"({"id": "r", "source": "pois", "filter": {"amenity": ["restaurant"]}, "icon": "restaurant",
        "icon_only": true, "icon_size": 16})";
    const std::string cafes = R"({"id": "c", "source": "pois", "filter": {"amenity": ["cafe"]}, "icon": "cafe", "icon_only": true,
        "icon_size": 16})";

    SUBCASE("the rule that comes first is placed first")
    {
        Style style;
        REQUIRE(loadStyle(style, restaurants + "," + cafes));
        MapRenderer renderer(source, style);
        IconCanvas canvas({ "restaurant", "cafe" });
        renderer.render(canvas, poiCamera());
        REQUIRE(canvas.icons.size() == 1);
        CHECK(canvas.icons[0].name == "restaurant");
    }

    SUBCASE("and the other way round")
    {
        Style style;
        REQUIRE(loadStyle(style, cafes + "," + restaurants));
        MapRenderer renderer(source, style);
        IconCanvas canvas({ "restaurant", "cafe" });
        renderer.render(canvas, poiCamera());
        REQUIRE(canvas.icons.size() == 1);
        CHECK(canvas.icons[0].name == "cafe");
    }

    SUBCASE("a reserved rectangle keeps an icon out, and the one that is clear of it is drawn")
    {
        Style style;
        REQUIRE(loadStyle(style, restaurants + "," + cafes));
        MapRenderer renderer(source, style);
        IconCanvas canvas({ "restaurant", "cafe" });
        RenderOptions opt;
        opt.labelKeepOut.push_back({ 100, 140, 124, 180 }); /* over the restaurant, short of the cafe's box (x from 125 - 10) */
        renderer.render(canvas, poiCamera(), opt);
        /* the cafe's box reaches over x = 117: it is in the rectangle too */
        CHECK(canvas.icons.empty());

        RenderOptions narrow;
        narrow.labelKeepOut.push_back({ 100, 140, 110, 180 });
        IconCanvas again({ "restaurant", "cafe" });
        renderer.render(again, poiCamera(), narrow);
        REQUIRE(again.icons.size() == 1);
        CHECK(again.icons[0].name == "restaurant");
    }

    SUBCASE("an icon that would be half off the screen is not drawn")
    {
        PoiSource edge(poiTile({ { -118, 0, "restaurant", "", "" }, { 0, 0, "restaurant", "", "" } }));
        Style style;
        REQUIRE(loadStyle(style, restaurants));
        MapRenderer renderer(edge, style);
        IconCanvas canvas({ "restaurant" });
        renderer.render(canvas, poiCamera());
        REQUIRE(canvas.icons.size() == 1);
        CHECK(near(canvas.icons[0].at.x, 120));
    }
}

TEST_CASE("icons are not thinned out the way a name that repeats is")
{
    /* two restaurants 20 pixels apart, and two places with the same name 20 pixels apart */
    PoiSource source(poiTile({ { -10, -60, "restaurant", "", "" }, { 10, -60, "restaurant", "", "" }, { -10, 60, "", "", "Same Name" },
        { 10, 60, "", "", "Same Name" } }));
    Style style;
    REQUIRE(loadStyle(style, R"({"id": "r", "source": "pois", "filter": {"amenity": ["restaurant"]}, "icon": "restaurant",
        "icon_only": true, "icon_size": 12},
        {"id": "n", "source": "pois", "field": "name", "size": 10, "icon": "pin", "icon_size": 12})"));
    MapRenderer renderer(source, style);
    IconCanvas canvas({ "restaurant", "pin" });
    renderer.render(canvas, poiCamera());

    int restaurants = 0, pins = 0;
    for (const IconDraw& d : canvas.icons)
        (d.name == "restaurant" ? restaurants : pins)++;
    CHECK(restaurants == 2);
    /* the name is written once, and its icon goes with it */
    CHECK(canvas.texts.size() == 1);
    CHECK(pins == 1);
}

TEST_CASE("the size of an icon follows the zoom, a rule has its range, and an icon too small to see is none")
{
    PoiSource source(poiTile({ { 0, 0, "restaurant", "", "Noodle House" } }));

    SUBCASE("the stops")
    {
        Style style;
        REQUIRE(loadStyle(style, R"({"id": "r", "source": "pois", "icon": "restaurant", "icon_only": true,
            "icon_size": [[13, 10], [15, 20]]})"));
        MapRenderer renderer(source, style);
        IconCanvas canvas({ "restaurant" });
        renderer.render(canvas, poiCamera(14));
        REQUIRE(canvas.icons.size() == 1);
        CHECK(canvas.icons[0].size == doctest::Approx(15));
    }

    SUBCASE("min_zoom and max_zoom are those of the rule")
    {
        Style style;
        REQUIRE(loadStyle(style, R"({"id": "r", "source": "pois", "icon": "restaurant", "icon_only": true, "icon_size": 12,
            "min_zoom": 15})"));
        MapRenderer renderer(source, style);
        IconCanvas canvas({ "restaurant" });
        renderer.render(canvas, poiCamera(14));
        CHECK(canvas.icons.empty());
    }

    SUBCASE("an icon of 3 pixels is not drawn: a rule of icons only has nothing, a rule with text keeps the text")
    {
        Style style;
        REQUIRE(loadStyle(style, R"({"id": "r", "source": "pois", "icon": "restaurant", "icon_only": true, "icon_size": 3},
            {"id": "n", "source": "pois", "field": "name", "size": 10, "icon": "restaurant", "icon_size": 3})"));
        MapRenderer renderer(source, style);
        IconCanvas canvas({ "restaurant" });
        renderer.render(canvas, poiCamera(14));
        CHECK(canvas.icons.empty());
        REQUIRE(canvas.texts.size() == 1);
        CHECK(near(canvas.texts[0].at.y, 160)); /* where the text would be with no icon */
    }

    SUBCASE("the icon takes the colour of the text when the rule has none of its own")
    {
        Style style;
        REQUIRE(loadStyle(style, R"({"id": "r", "source": "pois", "icon": "restaurant", "icon_only": true, "icon_size": 12,
            "color": "#336699"})"));
        MapRenderer renderer(source, style);
        IconCanvas canvas({ "restaurant" });
        renderer.render(canvas, poiCamera(14));
        REQUIRE(canvas.icons.size() == 1);
        CHECK(canvas.icons[0].color == Color::rgb(0x336699));
    }
}

TEST_CASE("the icons count as labels, up to the most that are asked for")
{
    PoiSource source(poiTile({ { -60, 0, "restaurant", "", "" }, { -30, 0, "restaurant", "", "" }, { 0, 0, "restaurant", "", "" },
        { 30, 0, "restaurant", "", "" }, { 60, 0, "restaurant", "", "" } }));
    Style style;
    REQUIRE(loadStyle(style, R"({"id": "r", "source": "pois", "icon": "restaurant", "icon_only": true, "icon_size": 12})"));
    MapRenderer renderer(source, style);
    IconCanvas canvas({ "restaurant" });
    RenderOptions opt;
    opt.maxLabels = 3;
    renderer.render(canvas, poiCamera(), opt);
    CHECK(canvas.icons.size() == 3);
    CHECK(renderer.stats().labelsPlaced == 3);
}

TEST_CASE("an icon is measured once for a size, not for every feature")
{
    PoiSource source(poiTile({ { -60, 0, "restaurant", "", "" }, { -30, 0, "restaurant", "", "" }, { 0, 0, "restaurant", "", "" },
        { 30, 0, "restaurant", "", "" }, { 60, 0, "restaurant", "", "" } }));
    Style style;
    REQUIRE(loadStyle(style, R"({"id": "r", "source": "pois", "icon": "restaurant", "icon_only": true, "icon_size": 12})"));
    MapRenderer renderer(source, style);
    IconCanvas canvas({ "restaurant" });
    renderer.render(canvas, poiCamera());
    CHECK(canvas.icons.size() == 5);
    CHECK(canvas.measured == 1);
}

/* ---- the test data ------------------------------------------------------------------------------------------------------------- */

namespace {

struct Fixture {
    MBTilesSource source;
    Style style;
    bool ok = false;

    Fixture()
    {
        ok = MBTilesSource::available() && source.open("tests/data/beijing-mini.mbtiles") && style.loadFile("tests/data/style-light.json");
    }

    static Camera camera(float zoom)
    {
        Camera c;
        c.setCenterLonLat(FIXTURE_LON, FIXTURE_LAT);
        c.zoom = zoom;
        c.viewW = 240;
        c.viewH = 320;
        c.anchor = { 120, 160 };
        return c;
    }
};

}

TEST_CASE("a style with no icons gives the labels it gave before, whether or not the canvas has icons")
{
    Fixture fx;
    if (!fx.ok) {
        MESSAGE("built without sqlite3, skipping");
        return;
    }
    for (float zoom : { 14.0f, 14.5f, 15.0f }) {
        MapRenderer a(fx.source, fx.style), b(fx.source, fx.style);
        TextCanvas plain;
        IconCanvas rich({ "restaurant", "cafe", "pin" });
        a.render(plain, Fixture::camera(zoom));
        b.render(rich, Fixture::camera(zoom));
        INFO("zoom " << zoom);
        REQUIRE(plain.texts.size() >= 3);
        REQUIRE(plain.texts.size() == rich.texts.size());
        for (size_t i = 0; i < plain.texts.size(); i++) {
            CHECK(plain.texts[i].text == rich.texts[i].text);
            CHECK(plain.texts[i].at.x == rich.texts[i].at.x);
            CHECK(plain.texts[i].at.y == rich.texts[i].at.y);
        }
        CHECK(rich.icons.empty());
        CHECK(b.stats().iconsPlaced == 0);
    }
}

TEST_CASE("the points of the pois layer of the test data get an icon by their amenity, and the icons do not overlap")
{
    Fixture fx;
    if (!fx.ok) {
        MESSAGE("built without sqlite3, skipping");
        return;
    }
    Style style;
    REQUIRE(loadStyle(style, R"({"id": "amenity", "source": "pois", "icon_from": "amenity", "icon": "pin", "icon_only": true,
        "icon_size": 14, "icon_color": "$poi", "filter": {"amenity": ["restaurant", "cafe", "bank", "school", "toilets"]}})"));
    MapRenderer renderer(fx.source, style);
    IconCanvas canvas({ "restaurant", "cafe", "bank", "school", "pin" });
    renderer.render(canvas, Fixture::camera(15));

    REQUIRE(canvas.icons.size() >= 5);
    std::set<std::string> names;
    for (const IconDraw& d : canvas.icons) {
        names.insert(d.name);
        CHECK(d.size == doctest::Approx(14));
        CHECK(d.at.x >= 7);
        CHECK(d.at.x <= 233);
        CHECK(d.at.y >= 7);
        CHECK(d.at.y <= 313);
    }
    /* amenities that the canvas has, and the default for the toilets that it does not */
    CHECK(names.size() >= 2);
    for (const std::string& n : names)
        CHECK(canvas.known.count(n));
    for (size_t i = 0; i < canvas.icons.size(); i++) {
        for (size_t j = i + 1; j < canvas.icons.size(); j++) {
            const bool apart = std::fabs(canvas.icons[i].at.x - canvas.icons[j].at.x) >= 14 || std::fabs(canvas.icons[i].at.y - canvas.icons[j].at.y) >= 14;
            INFO(i << " and " << j);
            CHECK(apart);
        }
    }
}

/* ---- the canvases -------------------------------------------------------------------------------------------------------------- */

TEST_CASE("SvgCanvas draws an icon as a square that carries its name")
{
    SvgCanvas svg;
    svg.beginFrame(100, 100, Color::rgb(0xffffff));
    const Vec2 size = svg.measureIcon("restaurant", 16);
    CHECK(size.x == 16);
    CHECK(size.y == 16);
    svg.drawIcon({ 50, 40 }, "restaurant", 16, Color::rgb(0xaa3300));
    svg.drawIcon({ 10, 10 }, "a\"b<c&d", 8, Color::rgb(0x000000));
    svg.endFrame();
    const std::string& out = svg.svg();
    CHECK(out.find("data-icon=\"restaurant\"") != std::string::npos);
    CHECK(out.find("x=\"42\" y=\"32\" width=\"16\" height=\"16\"") != std::string::npos); /* centred on (50, 40) */
    CHECK(out.find("fill=\"#aa3300\"") != std::string::npos);
    /* the name is in an attribute: its quote and its markup do not get out of it */
    CHECK(out.find("data-icon=\"a&quot;b&lt;c&amp;d\"") != std::string::npos);
    CHECK(out.find("data-icon=\"a\"") == std::string::npos); /* the attribute did not end at the quote of the name */
}

TEST_CASE("Canvas: the defaults know no icon and draw none")
{
    TextCanvas canvas;
    const Vec2 size = canvas.measureIcon("restaurant", 16);
    CHECK(size.x == 0);
    CHECK(size.y == 0);
    canvas.drawIcon({ 1, 1 }, "restaurant", 16, Color::rgb(0)); /* nothing to see, and nothing wrong */
    CHECK(canvas.order.empty());
}
