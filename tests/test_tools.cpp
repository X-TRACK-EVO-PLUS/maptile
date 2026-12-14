#include "maptile/tile_source.h"
#include "temp_dir.h"
#include "test_common.h"
#include <cstdio>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace MapTile;

/*
 * The command-line tools (the .cpp files of tools/), run as programs: what they print, the files that they write, and the way that they say no
 * when the arguments or the data are wrong (an exit status of 1 for the data, 2 for the arguments, and no crash). The tests find
 * them where the build put them; a build without a tool (the SVG backend left out) has no test of it.
 */

namespace {

struct Run {
    int status = -1; /* the exit status, or -1 if the program did not exit (a signal) */
    std::string output; /* what it wrote, standard output and error together */
};

Run run(const std::string& command)
{
    Run r;
    FILE* p = popen((command + " 2>&1").c_str(), "r");
    if (!p)
        return r;
    char buf[1024];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, p)) > 0)
        r.output.append(buf, n);
    const int rc = pclose(p);
    r.status = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
    return r;
}

/* The path of a tool, or empty if there is none (the tests are told where the tools are built) */
std::string tool(const char* name)
{
#ifdef MAPTILE_TOOLS_DIR
    const std::string path = std::string(MAPTILE_TOOLS_DIR) + "/" + name;
    if (access(path.c_str(), X_OK) == 0)
        return path;
#else
    (void)name;
#endif
    return std::string();
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string slurp(const std::string& path)
{
    std::string out;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

const char* MINI = "tests/data/beijing-mini.mbtiles";
const char* STYLE = "tests/data/style-light.json";

/* the common part of a command of maptile-svg */
std::string svgBase(const std::string& svg) { return svg + " --mbtiles " + MINI + " --style " + STYLE; }

}

/* ---- maptile-svg --------------------------------------------------------------------------------------------------------------- */

TEST_CASE("maptile-svg: a view of the test data in a file, at the size and with the colours asked for")
{
    const std::string svg = tool("maptile-svg");
    if (svg.empty() || !MBTilesSource::available()) {
        MESSAGE("no maptile-svg or no sqlite3, skipping");
        return;
    }
    TempDir dir;
    REQUIRE(dir.ok());
    const std::string out = dir.at("map.svg");
    const Run r = run(svgBase(svg) + " --center 39.9225,116.3895 --zoom 14 --bearing 30 --size 200x300 --color land=#ff0000"
                                     " --color nothing-has-this-name=#00ff00 --color novalue --out "
        + out);
    INFO(r.output);
    REQUIRE(r.status == 0);
    /* what it says of the frame: the level, the tiles, the features, the labels */
    CHECK(has(r.output, out + ": z14, "));
    CHECK(has(r.output, " tiles ("));
    CHECK(has(r.output, " labels"));
    const std::string doc = slurp(out);
    CHECK(doc.compare(0, 4, "<svg") == 0);
    CHECK(has(doc, "width=\"200\" height=\"300\""));
    CHECK(has(doc, "fill=\"#ff0000\"")); /* the background is the colour that was given */
    CHECK(has(doc, "<path"));
    CHECK(has(doc, "<text"));
    CHECK(has(doc, "Noto Sans CJK SC"));
}

TEST_CASE("maptile-svg: the defaults, and a directory of tiles in place of an MBTiles file")
{
    const std::string svg = tool("maptile-svg");
    if (svg.empty() || !MBTilesSource::available()) {
        MESSAGE("no maptile-svg or no sqlite3, skipping");
        return;
    }
    /* the tile of the centre of the data, as a file of a directory */
    MBTilesSource mb;
    REQUIRE(mb.open(MINI));
    std::vector<uint8_t> tile;
    REQUIRE(mb.getTile(14, 13489, 6207, tile));
    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("14/13489/6207.mvt", tile.data(), tile.size()));

    const std::string out = dir.at("dir.svg");
    const Run r = run(svg + " --tiles '" + dir.path() + "/%d/%d/%d.mvt' --style " + STYLE + " --zoom 14 --out " + out);
    INFO(r.output);
    REQUIRE(r.status == 0);
    CHECK(has(r.output, "1 tiles")); /* the one that there is; the ones around it are missing */
    const std::string doc = slurp(out);
    CHECK(has(doc, "width=\"240\" height=\"320\"")); /* the size when none is asked for */
    CHECK(has(doc, "<path"));

    /* with nothing asked for but the data and the style, the file is map.svg in the directory that it runs in */
    char here[4096];
    REQUIRE(getcwd(here, sizeof here));
    const Run d = run("cd " + dir.path() + " && " + svg + " --mbtiles " + std::string(here) + "/" + MINI + " --style " + std::string(here) + "/" + STYLE);
    INFO(d.output);
    CHECK(d.status == 0);
    CHECK(access(dir.at("map.svg").c_str(), R_OK) == 0);
}

TEST_CASE("maptile-svg: the arguments and the data that are wrong are told, with an exit status that says which")
{
    const std::string svg = tool("maptile-svg");
    if (svg.empty()) {
        MESSAGE("no maptile-svg, skipping");
        return;
    }
    TempDir dir;
    REQUIRE(dir.ok());
    const std::string out = " --out " + dir.at("never.svg");

    Run r = run(svg);
    CHECK(r.status == 2);
    CHECK(has(r.output, "usage: maptile-svg"));

    r = run(svg + " --style " + STYLE); /* no data */
    CHECK(r.status == 2);
    CHECK(has(r.output, "usage: maptile-svg"));

    r = run(svg + " --mbtiles " + MINI); /* no style */
    CHECK(r.status == 2);

    r = run(svg + " --frobnicate");
    CHECK(r.status == 2);
    CHECK(has(r.output, "unknown option --frobnicate"));

    r = run(svgBase(svg) + " --color land=red" + out);
    CHECK(r.status == 2);
    CHECK(has(r.output, "bad colour red"));

    r = run(svg + " --mbtiles " + MINI + " --style /no/such/style.json" + out);
    CHECK(r.status == 1);
    CHECK(has(r.output, "cannot open /no/such/style.json"));

    r = run(svg + " --mbtiles /no/such/map.mbtiles --style " + STYLE + out);
    CHECK(r.status == 1);
    CHECK(has(r.output, "cannot open /no/such/map.mbtiles"));

    if (MBTilesSource::available()) {
        r = run(svgBase(svg) + " --out /no/such/dir/map.svg");
        CHECK(r.status == 1);
        CHECK(has(r.output, "cannot write /no/such/dir/map.svg"));
    }
    CHECK(access(dir.at("never.svg").c_str(), F_OK) != 0);
}

/* ---- bench_tile ---------------------------------------------------------------------------------------------------------------- */

TEST_CASE("bench_tile: the time of a tile of the test data, and the picture of it as a PPM")
{
    const std::string bench = tool("bench_tile");
    if (bench.empty() || !MBTilesSource::available()) {
        MESSAGE("no bench_tile or no sqlite3, skipping");
        return;
    }
    TempDir dir;
    REQUIRE(dir.ok());
    const std::string out = dir.at("tile.ppm");
    const Run r = run(bench + " --mbtiles " + MINI + " --style " + STYLE + " --lon 116.3895 --lat 39.9225 --level 16 --zoom 16.2 --n 2 --out " + out);
    INFO(r.output);
    REQUIRE(r.status == 0);
    CHECK(has(r.output, "geometry alone (no pixels) best "));
    CHECK(has(r.output, "tile z16 "));
    CHECK(has(r.output, "at zoom 16.20"));
    /* 256 pixels at zoom 16 are 294.07 at 16.2: 295 of them and two of bleed on each side */
    CHECK(has(r.output, "299x299 px"));
    const std::string ppm = slurp(out);
    const std::string header = "P6\n299 299\n255\n";
    REQUIRE(ppm.size() == header.size() + 299 * 299 * 3);
    CHECK(ppm.compare(0, header.size(), header) == 0);
    /* it is a map and not a blank: more than one colour in it */
    bool varied = false;
    for (size_t i = header.size() + 3; i + 2 < ppm.size() && !varied; i += 3)
        varied = ppm[i] != ppm[header.size()] || ppm[i + 1] != ppm[header.size() + 1] || ppm[i + 2] != ppm[header.size() + 2];
    CHECK(varied);
}

TEST_CASE("bench_tile: with no zoom the tile is drawn at its level, and the data or the picture that cannot be used are told")
{
    const std::string bench = tool("bench_tile");
    if (bench.empty() || !MBTilesSource::available()) {
        MESSAGE("no bench_tile or no sqlite3, skipping");
        return;
    }
    Run r = run(bench + " --mbtiles " + MINI + " --style " + STYLE + " --level 14 --n 1");
    INFO(r.output);
    CHECK(r.status == 0);
    CHECK(has(r.output, "tile z14 "));
    CHECK(has(r.output, "at zoom 14.00"));
    CHECK(has(r.output, "260x260 px"));

    r = run(bench);
    CHECK(r.status == 1);
    CHECK(has(r.output, "cannot open the data or the style"));
    r = run(bench + " --mbtiles " + MINI + " --style /no/such/style.json");
    CHECK(r.status == 1);

    r = run(bench + " --mbtiles " + MINI + " --style " + STYLE + " --level 14 --n 1 --out /no/such/dir/tile.ppm");
    CHECK(r.status == 1);
    CHECK(has(r.output, "cannot write /no/such/dir/tile.ppm"));
}

/* ---- route_validate ------------------------------------------------------------------------------------------------------------ */

TEST_CASE("route_validate: the sweep of the weight of the heuristic over pairs of points of the test routing tiles")
{
    const std::string validate = tool("route_validate");
    if (validate.empty()) {
        MESSAGE("no route_validate, skipping");
        return;
    }
    const Run r = run(validate + " tests/data/routing 3 1");
    INFO(r.output);
    REQUIRE(r.status == 0);
    /* three bands of distance, each with the four weights; the tiles are small, so the long ones have no pairs */
    CHECK(has(r.output, "short: 3 pairs"));
    CHECK(has(r.output, "medium: "));
    CHECK(has(r.output, "long: "));
    for (const char* h : { "H=0.80", "H=1.00", "H=1.15", "H=1.30" })
        CHECK(has(r.output, h));
    CHECK(has(r.output, "found 3 giveup 0")); /* the short pairs are found */

    /* the same seed is the same pairs, and so the same numbers; another seed is allowed to differ */
    const Run again = run(validate + " tests/data/routing 3 1");
    CHECK(again.output == r.output);
}

TEST_CASE("route_validate: the arguments and the data that are wrong are told, and the program does not crash")
{
    const std::string validate = tool("route_validate");
    if (validate.empty()) {
        MESSAGE("no route_validate, skipping");
        return;
    }
    Run r = run(validate);
    CHECK(r.status == 2);
    CHECK(has(r.output, "usage: route_validate <routingDir> <pairsPerBand> <seed>"));
    r = run(validate + " tests/data/routing 3");
    CHECK(r.status == 2);
    r = run(validate + " tests/data/routing 0 1");
    CHECK(r.status == 2);
    CHECK(has(r.output, "pairsPerBand"));

    r = run(validate + " /no/such/dir 3 1");
    CHECK(r.status == 1);
    CHECK(has(r.output, "cannot open /no/such/dir/10"));

    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("10/.keep", "")); /* the level is there and no tile in it */
    r = run(validate + " " + dir.path() + " 3 1");
    CHECK(r.status == 1);
    CHECK(has(r.output, "no routing tiles in"));

    /* a file where a column of tiles should be is passed over, not opened as a directory */
    REQUIRE(dir.write("10/stray", "not a directory"));
    r = run(validate + " " + dir.path() + " 3 1");
    CHECK(r.status == 1);
    CHECK(has(r.output, "no routing tiles in"));
}
