#include "svg_canvas.h"
#include "temp_dir.h"
#include "test_common.h"
#include <cstdio>
#include <string>

using namespace MapTile;

namespace {

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

PathBatch square(float x, float y, float s)
{
    PathBatch b;
    b.begin();
    b.add({ x, y });
    b.add({ x + s, y });
    b.add({ x + s, y + s });
    b.add({ x, y + s });
    b.end(true);
    return b;
}

}

TEST_CASE("SvgCanvas: a frame is a document with a background, and the size is written without a pointless .0")
{
    SvgCanvas svg;
    svg.beginFrame(240.5f, 320, Color::rgb(0xe6e4dd));
    svg.endFrame();
    const std::string& out = svg.svg();
    CHECK(has(out, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"240.5\" height=\"320\" viewBox=\"0 0 240.5 320\">"));
    CHECK(has(out, "fill=\"#e6e4dd\""));
    CHECK(out.substr(out.size() - 7) == "</svg>\n");
    /* a new frame starts the document again */
    svg.beginFrame(10, 10, Color::rgb(0));
    CHECK(svg.svg().find("</svg>") == std::string::npos);
    CHECK(has(svg.svg(), "width=\"10\" height=\"10\""));
}

TEST_CASE("SvgCanvas: a fill is a path of the rings, closed, and a translucent colour has an opacity")
{
    SvgCanvas svg;
    svg.beginFrame(100, 100, Color::rgb(0xffffff));
    PathBatch b = square(1, 2.5f, 10);
    b.begin();
    b.add({ 40, 40 });
    b.add({ 50, 40 });
    b.add({ 50, 50 });
    b.end(true);
    svg.fill(b, Color { 10, 20, 30, 128 });
    const std::string& out = svg.svg();
    CHECK(has(out, "d=\"M1 2.5L11 2.5L11 12.5L1 12.5ZM40 40L50 40L50 50Z\""));
    CHECK(has(out, "fill=\"#0a141e\" fill-rule=\"nonzero\" opacity=\"0.502\"/>"));

    SvgCanvas opaque;
    opaque.beginFrame(10, 10, Color::rgb(0));
    opaque.fill(square(0, 0, 5), Color::rgb(0x336699));
    CHECK_FALSE(has(opaque.svg(), "opacity"));
}

TEST_CASE("SvgCanvas: a stroke has its width, its caps, its joins and its dashes")
{
    PathBatch line;
    line.begin();
    line.add({ 0, 0 });
    line.add({ 10, 5 });
    line.end(false);

    SvgCanvas round;
    round.beginFrame(20, 20, Color::rgb(0));
    LineStyle s;
    s.color = Color::rgb(0x112233);
    s.width = 2.5f;
    round.stroke(line, s); /* the defaults: round, round, no dash */
    CHECK(has(round.svg(), "d=\"M0 0L10 5\" fill=\"none\" stroke=\"#112233\" stroke-width=\"2.5\""));
    CHECK(has(round.svg(), "stroke-linecap=\"round\" stroke-linejoin=\"round\""));
    CHECK_FALSE(has(round.svg(), "dasharray"));
    CHECK_FALSE(has(round.svg(), "opacity"));

    SvgCanvas butt;
    butt.beginFrame(20, 20, Color::rgb(0));
    s.cap = Cap::BUTT;
    s.join = Join::MITER;
    const float dash[] = { 4, 2.5f };
    s.dash = dash;
    s.dashCount = 2;
    s.color.a = 64;
    butt.stroke(line, s);
    CHECK(has(butt.svg(), "stroke-linecap=\"butt\" stroke-linejoin=\"miter\""));
    CHECK(has(butt.svg(), "stroke-dasharray=\"4 2.5\""));
    CHECK(has(butt.svg(), "opacity=\"0.251\""));

    SvgCanvas square;
    square.beginFrame(20, 20, Color::rgb(0));
    s.cap = Cap::SQUARE;
    s.join = Join::BEVEL;
    s.dashCount = 0; /* a dash with no count is no dash */
    square.stroke(line, s);
    CHECK(has(square.svg(), "stroke-linecap=\"square\" stroke-linejoin=\"bevel\""));
    CHECK_FALSE(has(square.svg(), "dasharray"));
}

TEST_CASE("SvgCanvas: a text is centred, a halo is a stroke under it, and what is markup in it is escaped")
{
    SvgCanvas svg("serif");
    svg.beginFrame(100, 100, Color::rgb(0xffffff));
    TextStyle plain;
    plain.size = 10;
    plain.weight = 700;
    plain.color = Color::rgb(0x102030);
    svg.drawText({ 50, 40 }, "A & B < C > D", plain);
    TextStyle halo = plain;
    halo.halo = Color::rgb(0xffffff);
    svg.drawText({ 10, 10 }, "halo", halo);
    const std::string& out = svg.svg();
    CHECK(has(out, "<text x=\"50\" y=\"43.5\" font-size=\"10\" font-weight=\"700\" font-family=\"serif\" text-anchor=\"middle\" fill=\"#102030\">"));
    CHECK(has(out, "A &amp; B &lt; C &gt; D</text>"));
    /* the halo only on the text that has one */
    CHECK(has(out, "paint-order=\"stroke\" stroke=\"#ffffff\" stroke-width=\"2.5\" stroke-linejoin=\"round\">halo</text>"));
    CHECK(out.find("paint-order") == out.rfind("paint-order"));
}

TEST_CASE("SvgCanvas: the width of a text is estimated, a letter or a character of CJK at a time")
{
    SvgCanvas svg;
    TextStyle s;
    s.size = 10;
    const Vec2 latin = svg.measureText("ab", s);
    CHECK(latin.x == doctest::Approx(11.2));
    CHECK(latin.y == doctest::Approx(12));
    /* three bytes of UTF-8 are one character, as wide as the size is high */
    const Vec2 cjk = svg.measureText("\xE4\xB8\xAD\xE6\x96\x87", s);
    CHECK(cjk.x == doctest::Approx(20));
    CHECK(svg.measureText("", s).x == 0);
    s.size = 20;
    CHECK(svg.measureText("ab", s).x == doctest::Approx(22.4));
}

TEST_CASE("SvgCanvas: the document is saved to a file, or save says that it could not")
{
    SvgCanvas svg;
    svg.beginFrame(10, 10, Color::rgb(0x123456));
    svg.fill(square(1, 1, 3), Color::rgb(0xff0000));
    svg.endFrame();

    TempDir dir;
    REQUIRE(dir.ok());
    const std::string path = dir.at("out.svg");
    REQUIRE(svg.save(path.c_str()));
    FILE* f = std::fopen(path.c_str(), "rb");
    REQUIRE(f);
    std::string back;
    char buf[256];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        back.append(buf, n);
    std::fclose(f);
    CHECK(back == svg.svg());

    CHECK_FALSE(svg.save(dir.at("no/such/dir/out.svg").c_str()));
}
