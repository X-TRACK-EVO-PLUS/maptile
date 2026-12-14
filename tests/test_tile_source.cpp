#include "maptile/tile_source.h"
#include "temp_dir.h"
#include "test_common.h"
#include <string>
#include <vector>

using namespace MapTile;

namespace {

/* gzip of "hello, tile\n", and of a hundred thousand letters a (it takes the loop that reads the stream several turns of its buffer) */
const uint8_t GZ_HELLO[] = {
    0x1f,
    0x8b,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x02,
    0x03,
    0xcb,
    0x48,
    0xcd,
    0xc9,
    0xc9,
    0xd7,
    0x51,
    0x28,
    0xc9,
    0xcc,
    0x49,
    0xe5,
    0x02,
    0x00,
    0x5a,
    0x2e,
    0x10,
    0xf0,
    0x0c,
    0x00,
    0x00,
    0x00,
};

const uint8_t GZ_100K[] = {
    0x1f,
    0x8b,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x02,
    0x03,
    0xed,
    0xc1,
    0x31,
    0x01,
    0x00,
    0x00,
    0x00,
    0xc2,
    0xa0,
    0xac,
    0xeb,
    0x5f,
    0xc2,
    0x1a,
    0x1e,
    0x40,
    0x01,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0xaf,
    0x06,
    0x87,
    0xfa,
    0xe2,
    0x1b,
    0xa0,
    0x86,
    0x01,
    0x00,
};

/* Whether this build can read gzip (the library was built with zlib) */
#ifdef MAPTILE_TEST_WITH_ZLIB
constexpr bool HAVE_ZLIB = true;
#else
constexpr bool HAVE_ZLIB = false;
#endif

std::string text(const std::vector<uint8_t>& bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

}

TEST_CASE("gunzipMaybe: a gzip stream is inflated, in as many turns of the buffer as it takes")
{
    std::vector<uint8_t> out = { 9, 9, 9 };
    if (!HAVE_ZLIB) {
        /* without zlib a stream that is gzip cannot be read, and what the caller had in `out` is not left behind */
        CHECK_FALSE(gunzipMaybe(GZ_HELLO, sizeof GZ_HELLO, out));
        return;
    }
    REQUIRE(gunzipMaybe(GZ_HELLO, sizeof GZ_HELLO, out));
    CHECK(text(out) == "hello, tile\n");

    REQUIRE(gunzipMaybe(GZ_100K, sizeof GZ_100K, out));
    REQUIRE(out.size() == 100000);
    CHECK(out.front() == 'a');
    CHECK(out.back() == 'a');
}

TEST_CASE("gunzipMaybe: a stream that is damaged or cut short gives false and no bytes")
{
    std::vector<uint8_t> damaged(GZ_HELLO, GZ_HELLO + sizeof GZ_HELLO);
    damaged[12] ^= 0x55; /* inside the compressed data */
    std::vector<uint8_t> out = { 1, 2, 3 };
    CHECK_FALSE(gunzipMaybe(damaged.data(), damaged.size(), out));
    CHECK(out.empty());

    std::vector<uint8_t> badCrc(GZ_HELLO, GZ_HELLO + sizeof GZ_HELLO);
    badCrc[24] ^= 0xff; /* the checksum at the end */
    out = { 1, 2, 3 };
    CHECK_FALSE(gunzipMaybe(badCrc.data(), badCrc.size(), out));
    CHECK(out.empty());

    out = { 1, 2, 3 };
    CHECK_FALSE(gunzipMaybe(GZ_HELLO, sizeof GZ_HELLO - 4, out)); /* the end of it is missing */
    CHECK(out.empty());
    CHECK_FALSE(gunzipMaybe(GZ_100K, 20, out)); /* and only the beginning of this one */
    CHECK(out.empty());
}

TEST_CASE("gunzipMaybe: what is not gzip is handed back as it is, even when it is short or starts like gzip")
{
    std::vector<uint8_t> out = { 7 };
    const uint8_t plain[] = { 'p', 'l', 'a', 'i', 'n' };
    REQUIRE(gunzipMaybe(plain, sizeof plain, out));
    CHECK(text(out) == "plain");

    const uint8_t none[] = { 0 };
    REQUIRE(gunzipMaybe(none, 0, out));
    CHECK(out.empty());

    /* the two bytes of the magic number and nothing more are not a stream */
    const uint8_t magic[] = { 0x1f, 0x8b };
    REQUIRE(gunzipMaybe(magic, sizeof magic, out));
    CHECK(out.size() == 2);

    const uint8_t other[] = { 0x1f, 0x8c, 0x08 };
    REQUIRE(gunzipMaybe(other, sizeof other, out));
    CHECK(out.size() == 3);
}

TEST_CASE("TileSource: the range of zooms that a source says it has, when it says nothing")
{
    struct Bare : TileSource {
        bool getTile(int, int, int, std::vector<uint8_t>&) override { return false; }
    } bare;

    CHECK(bare.minZoom() == 0);
    CHECK(bare.maxZoom() == 14);
}

TEST_CASE("DirectorySource: the tiles of a directory, plain or gzip, and what is not there")
{
    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("14/3/5.mvt", "plain tile"));
    REQUIRE(dir.write("14/4/4.mvt", "")); /* a file with nothing in it is not a tile */
    REQUIRE(dir.write("14/5/5.mvt", GZ_HELLO, sizeof GZ_HELLO));
    REQUIRE(dir.write("9/1/1.mvt", "nine"));

    DirectorySource source(dir.path() + "/%d/%d/%d.mvt");
    CHECK(source.minZoom() == 0);
    CHECK(source.maxZoom() == 14);

    std::vector<uint8_t> out;
    REQUIRE(source.getTile(14, 3, 5, out));
    CHECK(text(out) == "plain tile");
    CHECK(source.getTile(9, 1, 1, out));
    CHECK(text(out) == "nine");
    CHECK_FALSE(source.getTile(14, 3, 6, out)); /* no such file */
    CHECK_FALSE(source.getTile(14, 4, 4, out)); /* empty */
    /* gzip is inflated; a build without zlib cannot read it, and says so by not giving the tile */
    CHECK(source.getTile(14, 5, 5, out) == HAVE_ZLIB);
    if (HAVE_ZLIB)
        CHECK(text(out) == "hello, tile\n");
}

TEST_CASE("DirectorySource: the zooms are the ones it was given")
{
    DirectorySource source("nowhere/%d/%d/%d", 3, 9);
    CHECK(source.minZoom() == 3);
    CHECK(source.maxZoom() == 9);
    std::vector<uint8_t> out;
    CHECK_FALSE(source.getTile(5, 1, 1, out));
}

TEST_CASE("MBTilesSource: its metadata, closing it and opening it again")
{
    MBTilesSource source;
    CHECK_FALSE(source.isOpen());
    std::vector<uint8_t> out;
    CHECK_FALSE(source.getTile(14, 13489, 6207, out)); /* not open: no tile, and no crash */
    CHECK(source.metadata("bounds").empty());
    if (!MBTilesSource::available()) {
        CHECK_FALSE(source.open("tests/data/beijing-mini.mbtiles"));
        return;
    }
    REQUIRE(source.open("tests/data/beijing-mini.mbtiles"));
    CHECK(source.isOpen());
    CHECK(source.metadata("bounds") == "116.35,39.90,116.43,39.94");
    CHECK(source.metadata("format") == "pbf");
    CHECK(source.metadata("no such key").empty());
    CHECK(source.minZoom() == 13);
    CHECK(source.maxZoom() == 14);
    CHECK(source.getTile(14, 13489, 6207, out));
    CHECK_FALSE(out.empty());

    source.close();
    CHECK_FALSE(source.isOpen());
    CHECK_FALSE(source.getTile(14, 13489, 6207, out));
    CHECK(source.metadata("bounds").empty());
    source.close(); /* twice is nothing */

    REQUIRE(source.open("tests/data/beijing-mini.mbtiles"));
    CHECK(source.getTile(13, 6744, 3103, out));
    /* opening another file closes the first */
    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("other.mbtiles", "this is not a database"));
    source.open(dir.at("other.mbtiles").c_str());
    CHECK_FALSE(source.getTile(13, 6744, 3103, out));
}

TEST_CASE("MBTilesSource: a file that is not a database has no tiles and no metadata")
{
    if (!MBTilesSource::available())
        return;
    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("junk.mbtiles", "this is not a database, only text that is long enough to be taken for a header of one"));
    MBTilesSource source;
    /* sqlite opens a file when it first reads it, so whether open() says yes is not the point: nothing can be read */
    source.open(dir.at("junk.mbtiles").c_str());
    std::vector<uint8_t> out;
    CHECK_FALSE(source.getTile(14, 1, 1, out));
    CHECK(source.metadata("minzoom").empty());
    CHECK(source.minZoom() == 0); /* the defaults, when the file says nothing */
    CHECK(source.maxZoom() == 14);

    CHECK_FALSE(source.open(dir.at("nothing-here/x.mbtiles").c_str()));
}
