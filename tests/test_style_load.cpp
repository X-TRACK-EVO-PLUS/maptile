#include "maptile/style.h"
#include "temp_dir.h"
#include "test_common.h"
#include <string>

using namespace MapTile;

/* What the loader of a style takes and what it refuses: the forms of every field that the loader reads, and the message of every error */

namespace {

/* A style with the layers and the labels given (the text of the arrays) */
std::string styleOf(const std::string& layers, const std::string& labels = "")
{
    return R"({"schema": 2, "palette": {"c": "#336699"}, "layers": [)" + layers + R"(], "labels": [)" + labels + "]}";
}

/* The message of the style that does not load */
std::string errorOf(const std::string& text)
{
    Style style;
    INFO(text.substr(0, 120));
    REQUIRE_FALSE(style.loadString(text));
    return style.error();
}

bool says(const std::string& error, const char* part) { return error.find(part) != std::string::npos; }

}

TEST_CASE("Stops: no stops, one number, between the stops and past either end")
{
    Stops none;
    none.constant = 3;
    CHECK(none.at(0) == 3);
    CHECK(none.at(99) == 3);

    Stops s;
    s.stops = { { 10, 1 }, { 14, 5 }, { 16, 5 } };
    CHECK(s.at(5) == 1); /* before the first stop: the first value */
    CHECK(s.at(10) == 1);
    CHECK(s.at(12) == doctest::Approx(3)); /* half way */
    CHECK(s.at(14) == 5);
    CHECK(s.at(15) == 5);
    CHECK(s.at(30) == 5); /* after the last */

    Stops one;
    one.stops = { { 12, 7 } };
    CHECK(one.at(3) == 7);
    CHECK(one.at(12) == 7);
    CHECK(one.at(20) == 7);

    /* two stops at the same zoom make a step, and the value at the step is the first one before it and the last one at it */
    Stops step;
    step.stops = { { 10, 1 }, { 12, 1 }, { 12, 9 }, { 14, 9 } };
    CHECK(step.at(11) == 1);
    CHECK(step.at(12) == 1);
    CHECK(step.at(13) == 9);
}

TEST_CASE("Style: the files that cannot be read")
{
    Style style;
    CHECK_FALSE(style.loadFile("/no/such/dir/style.json"));
    CHECK(says(style.error(), "cannot open"));

    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("empty.json", ""));
    CHECK_FALSE(style.loadFile(dir.at("empty.json").c_str()));
    CHECK(says(style.error(), "cannot read"));

    REQUIRE(dir.write("ok.json", styleOf("")));
    CHECK(style.loadFile(dir.at("ok.json").c_str()));
    CHECK(style.error().empty());
}

TEST_CASE("Style: the document as a whole")
{
    CHECK(says(errorOf("{"), "style JSON:"));
    CHECK(says(errorOf("[]"), "top level must be an object"));
    CHECK(says(errorOf("{}"), "\"schema\": 2 is required"));
    CHECK(says(errorOf(R"({"schema": 1})"), "\"schema\": 2 is required"));
    CHECK(says(errorOf(R"({"schema": "2"})"), "\"schema\": 2 is required"));
    CHECK(says(errorOf(R"({"schema": 2, "palette": []})"), "palette must be an object"));
    CHECK(says(errorOf(R"({"schema": 2, "palette": {"a": 5}})"), "bad palette colour 'a'"));
    CHECK(says(errorOf(R"({"schema": 2, "palette": {"a": "nothex"}})"), "bad palette colour 'a'"));
    CHECK(says(errorOf(R"({"schema": 2, "background": 5})"), "colour must be a string"));
    CHECK(says(errorOf(R"({"schema": 2, "background": "#12"})"), "bad colour"));
    CHECK(says(errorOf(R"({"schema": 2, "layers": {}})"), "layers must be an array"));
    CHECK(says(errorOf(R"({"schema": 2, "labels": 3})"), "labels must be an array"));

    /* what is not there takes its default: no name, no layers, a grey background */
    Style style;
    REQUIRE(style.loadString(R"({"schema": 2})"));
    CHECK(style.name().empty());
    CHECK(style.layers().empty());
    CHECK(style.labels().empty());
    CHECK(style.background() == Color { 0xee, 0xee, 0xee, 255 });
}

TEST_CASE("Style: a layer that is wrong is refused, and the message says which")
{
    CHECK(says(errorOf(styleOf("{}")), "layer ?"));
    CHECK(says(errorOf(styleOf("{}")), "\"source\" and \"type\" are required"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "type": "fill"})")), "layer a"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s"})")), "\"source\" and \"type\" are required"));
    CHECK(says(errorOf(styleOf(R"("text")")), "\"source\" and \"type\" are required"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "circle"})")), "type must be fill or line"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "fill", "color": "red"})")), "layer a: bad colour 'red'"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "fill", "color": 5})")), "colour must be a string"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "line", "width": "wide"})")), "expected a number or"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "line", "width": [[1]]})")), "stops are [zoom, value] pairs"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "line", "width": [[1, 2, 3]]})")), "stops are [zoom, value] pairs"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "line", "width": [["a", 2]]})")), "stops are [zoom, value] pairs"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "line", "width": [3]})")), "stops are [zoom, value] pairs"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "line", "opacity": {}})")), "expected a number or"));
    CHECK(says(errorOf(styleOf(R"({"id": "a", "source": "s", "type": "fill", "filter": 5})")), "filter must be an object"));
}

TEST_CASE("Style: the forms of the fields of a layer")
{
    Style style;
    REQUIRE(style.loadString(styleOf(R"(
        {"id": "plain", "source": "s", "type": "fill", "color": "$c"},
        {"id": "road", "source": "streets", "type": "line", "color": "#abc", "width": [[10, 1], [16, 6]], "opacity": 0.5,
         "min_zoom": 9, "max_zoom": 17.5, "cap": "butt", "join": "miter", "dash": [4, 2.5]},
        {"id": "square", "source": "s", "type": "line", "cap": "square", "join": "bevel"},
        {"id": "other", "source": "s", "type": "line", "cap": "whatever", "join": "whatever"})")));
    REQUIRE(style.layers().size() == 4);

    const StyleLayer& plain = style.layers()[0];
    CHECK(plain.id == "plain");
    CHECK(plain.kind == StyleLayer::FILL);
    CHECK(plain.color.value == Color::rgb(0x336699));
    CHECK(plain.minZoom == 0);
    CHECK(plain.maxZoom == 99);
    CHECK(plain.cap == Cap::ROUND); /* what a layer has when it says nothing */
    CHECK(plain.join == Join::ROUND);
    CHECK(plain.dash.empty());

    const StyleLayer& road = style.layers()[1];
    CHECK(road.kind == StyleLayer::LINE);
    CHECK(road.source == "streets");
    CHECK(road.color.value == Color::rgb(0xaabbcc));
    CHECK(road.width.at(13) == doctest::Approx(3.5));
    CHECK(road.opacity.at(0) == doctest::Approx(0.5));
    CHECK(road.minZoom == 9);
    CHECK(road.maxZoom == doctest::Approx(17.5));
    CHECK(road.cap == Cap::BUTT);
    CHECK(road.join == Join::MITER);
    REQUIRE(road.dash.size() == 2);
    CHECK(road.dash[0] == 4);
    CHECK(road.dash[1] == doctest::Approx(2.5));

    CHECK(style.layers()[2].cap == Cap::SQUARE);
    CHECK(style.layers()[2].join == Join::BEVEL);
    /* a word that is none of them is the round one, not an error */
    CHECK(style.layers()[3].cap == Cap::ROUND);
    CHECK(style.layers()[3].join == Join::ROUND);
}

TEST_CASE("Style: a filter keeps the text of its values, whatever they are written as, and a ! in front of a key means not")
{
    Style style;
    REQUIRE(style.loadString(styleOf(R"({"id": "f", "source": "s", "type": "fill", "filter": {
        "kind": ["a", "b"], "one": "x", "n": 5, "frac": 2.5, "yes": true, "no": false, "nothing": null, "mixed": [1, "a", true, 0.25],
        "!tunnel": ["true"]}})")));
    const Filter& f = style.layers()[0].filter;
    REQUIRE(f.terms.size() == 9);
    auto term = [&](const char* key) -> const Filter::Term& {
        for (const auto& t : f.terms)
            if (t.key == key)
                return t;
        FAIL("no term " << key);
        return f.terms[0];
    };
    CHECK(term("kind").values == std::vector<std::string> { "a", "b" });
    CHECK(term("one").values == std::vector<std::string> { "x" });
    CHECK(term("n").values == std::vector<std::string> { "5" });
    CHECK(term("frac").values == std::vector<std::string> { "2.5" });
    CHECK(term("yes").values == std::vector<std::string> { "true" });
    CHECK(term("no").values == std::vector<std::string> { "false" });
    CHECK(term("nothing").values == std::vector<std::string> { "" });
    CHECK(term("mixed").values == std::vector<std::string> { "1", "a", "true", "0.25" });
    CHECK_FALSE(term("kind").negate);
    CHECK(term("tunnel").negate); /* the ! is not a part of the key */
    CHECK(term("tunnel").values == std::vector<std::string> { "true" });
}

TEST_CASE("Style: a label rule that is wrong is refused, and the message says which")
{
    CHECK(says(errorOf(styleOf("", "{}")), "label ?"));
    CHECK(says(errorOf(styleOf("", "{}")), "\"source\" is required"));
    CHECK(says(errorOf(styleOf("", R"({"id": "x"})")), "label x: \"source\" is required"));
    CHECK(says(errorOf(styleOf("", R"("x")")), "\"source\" is required"));
    CHECK(says(errorOf(styleOf("", R"({"id": "x", "source": "s", "color": "no"})")), "label x"));
    CHECK(says(errorOf(styleOf("", R"({"id": "x", "source": "s", "halo": 3})")), "colour must be a string"));
    CHECK(says(errorOf(styleOf("", R"({"id": "x", "source": "s", "size": "big"})")), "expected a number or"));
    CHECK(says(errorOf(styleOf("", R"({"id": "x", "source": "s", "filter": []})")), "filter must be an object"));
}

TEST_CASE("Style: the forms of the fields of a label rule, and what it has when it says nothing")
{
    Style style;
    REQUIRE(style.loadString(styleOf("", R"(
        {"id": "bare", "source": "s"},
        {"id": "full", "source": "street_labels", "field": "name:en", "weight": 700, "repeat": 90, "color": "$c", "halo": "#ffffffcc",
         "size": [[12, 9], [16, 12]], "min_zoom": 13, "max_zoom": 18, "filter": {"kind": ["primary"]}})")));
    REQUIRE(style.labels().size() == 2);

    const StyleLabel& bare = style.labels()[0];
    CHECK(bare.field == "name");
    CHECK(bare.weight == 500);
    CHECK(bare.repeat == 220);
    CHECK(bare.size.at(14) == 11);
    CHECK(bare.halo.value.a == 0); /* no halo */
    CHECK(bare.minZoom == 0);
    CHECK(bare.maxZoom == 99);
    CHECK_FALSE(bare.hasIcon());

    const StyleLabel& full = style.labels()[1];
    CHECK(full.id == "full");
    CHECK(full.field == "name:en");
    CHECK(full.weight == 700);
    CHECK(full.repeat == 90);
    CHECK(full.color.value == Color::rgb(0x336699));
    CHECK(full.halo.value == Color { 255, 255, 255, 0xcc });
    CHECK(full.size.at(14) == doctest::Approx(10.5));
    CHECK(full.minZoom == 13);
    CHECK(full.maxZoom == 18);
    CHECK(full.filter.terms.size() == 1);
}

TEST_CASE("Style: the palette")
{
    Style style;
    REQUIRE(style.loadString(styleOf("")));
    Color c;
    CHECK(style.color("c", c));
    CHECK(c == Color::rgb(0x336699));
    CHECK_FALSE(style.color("nothing", c));
    CHECK(style.palette().size() == 1);

    /* a colour that was set before a style is loaded is kept: a theme survives a reload of the style */
    Style themed;
    themed.setColor("c", Color::rgb(0x112233));
    REQUIRE(themed.loadString(styleOf("")));
    REQUIRE(themed.color("c", c));
    CHECK(c == Color::rgb(0x112233));

    /* a colour that no palette has is the colour that was written, and a reference to a name that is not there keeps the default */
    Style missing;
    REQUIRE(missing.loadString(styleOf(R"({"id": "a", "source": "s", "type": "fill", "color": "$nope"})")));
    CHECK(missing.layers()[0].color.name == "nope");
    CHECK(missing.layers()[0].color.value == Color { 0, 0, 0, 255 });
    missing.setColor("nope", Color::rgb(0x00ff00));
    CHECK(missing.layers()[0].color.value == Color::rgb(0x00ff00));
}

TEST_CASE("Style: a style that does not load leaves the one that was loaded as it was")
{
    Style style;
    REQUIRE(style.loadString(R"({"schema": 2, "name": "first", "layers": [{"id": "a", "source": "s", "type": "fill"}]})"));
    CHECK_FALSE(style.loadString(R"({"schema": 2, "name": "second", "layers": [{"id": "b"}]})"));
    CHECK(style.name() == "first");
    REQUIRE(style.layers().size() == 1);
    CHECK(style.layers()[0].id == "a");
    CHECK_FALSE(style.error().empty());
    CHECK(style.loadString(R"({"schema": 2, "name": "third"})"));
    CHECK(style.name() == "third");
    CHECK(style.error().empty());
}
