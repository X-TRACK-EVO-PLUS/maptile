#include "log_capture.h"
#include "maptile/router.h"
#include "maptile/routing_graph.h"
#include "maptile/style.h"
#include "maptile/tile_source.h"
#include "maptile/tile_store.h"
#include "rng_builder.h"
#include "svg_canvas.h"
#include "temp_dir.h"
#include "test_common.h"
#include "tile_builder.h"
#include <cstring>
#ifdef MAPTILE_TEST_WITH_SQLITE
#include <sqlite3.h>
#endif
#include <string>
#include <vector>
using namespace MapTile;

/*
 * The faults of the files and of the system, and what the library says about them: a fault that fails a call is logged as an
 * error with what was being read and why, one that the library works around as a warning, and what is normal (a tile that is
 * not there) not at all. The tests read the messages by the log port, as a program would.
 */
namespace {

#ifdef MAPTILE_TEST_WITH_ZLIB
constexpr bool HAVE_ZLIB = true;
#else
constexpr bool HAVE_ZLIB = false;
#endif

/* A gzip stream of `size` zeros, in stored blocks (a stream that is as long as it says costs the memory that it says) */
std::vector<uint8_t> gzipOfZeros(size_t size)
{
    std::vector<uint8_t> g = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3 };
    for (size_t left = size; left > 0;) {
        const uint16_t n = (uint16_t)(left > 65535 ? 65535 : left);
        const bool last = left == n;
        g.push_back(last ? 1 : 0);
        g.push_back((uint8_t)(n & 0xff));
        g.push_back((uint8_t)(n >> 8));
        g.push_back((uint8_t)(~n & 0xff));
        g.push_back((uint8_t)((~n >> 8) & 0xff));
        g.insert(g.end(), n, 0);
        left -= n;
    }
    g.insert(g.end(), 8, 0); /* the crc and the size: the stream is refused before it comes to them */
    return g;
}

rng::Tile oneNode()
{
    rng::Tile t;
    t.node(116.4, 39.9, rng::NONE);
    return t;
}

}

TEST_CASE("log: a routing tile that is fine, and one that is not there, say nothing")
{
    LogCapture cap;
    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(rng::write(dir, 1, 1, oneNode()));
    RoutingGraph graph;
    const std::string fmt = rng::format(dir);
    graph.setDataPath(fmt.c_str());
    TileLoadStatus status;
    CHECK(graph.getTile(1, 1, &status) != nullptr);
    CHECK(graph.getTile(2, 2, &status) == nullptr);
    CHECK(status == TileLoadStatus::Absent);
    CHECK(cap.count() == 0);
}

TEST_CASE("log: a routing tile that is damaged is an error that names the file and what is wrong")
{
    TempDir dir;
    REQUIRE(dir.ok());
    RoutingGraph graph;
    const std::string fmt = rng::format(dir);
    graph.setDataPath(fmt.c_str());
    TileLoadStatus status = TileLoadStatus::Ok;
    SUBCASE("not a routing tile")
    {
        std::vector<uint8_t> data = rng::bytes(oneNode());
        data[0] = 'X';
        REQUIRE(rng::write(dir, 1, 1, data));
        LogCapture cap;
        CHECK(graph.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::Corrupt);
        CHECK(cap.count(LogLevel::Error, "bad magic") == 1);
        CHECK(cap.count(LogLevel::Error, "1.rng") == 1);
    }
    SUBCASE("a header that is cut short")
    {
        std::vector<uint8_t> data = rng::bytes(oneNode());
        data.resize(10);
        REQUIRE(rng::write(dir, 1, 1, data));
        LogCapture cap;
        CHECK(graph.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::Corrupt);
        CHECK(cap.count(LogLevel::Error, "header") == 1);
    }
    SUBCASE("counts that the file does not have the bytes for are refused before memory is asked for them")
    {
        std::vector<uint8_t> data = rng::bytes(oneNode());
        RngHeader h;
        std::memcpy(&h, data.data(), sizeof h);
        h.nodeCount = 0xFFFFFFF0u;
        std::memcpy(data.data(), &h, sizeof h);
        REQUIRE(rng::write(dir, 1, 1, data));
        LogCapture cap;
        CHECK(graph.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::Corrupt);
        CHECK(cap.count(LogLevel::Error, "wants") == 1);
    }
    SUBCASE("a header that says it is smaller than the header")
    {
        std::vector<uint8_t> data = rng::bytes(oneNode());
        RngHeader h;
        std::memcpy(&h, data.data(), sizeof h);
        h.headerSize = 4;
        std::memcpy(data.data(), &h, sizeof h);
        REQUIRE(rng::write(dir, 1, 1, data));
        LogCapture cap;
        CHECK(graph.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::Corrupt);
        CHECK(cap.count(LogLevel::Error, "wants") == 1);
    }
    SUBCASE("a file that cannot be read")
    {
        REQUIRE(dir.write("10/1/1.rng/inside", "x")); /* the path is a directory */
        LogCapture cap;
        CHECK(graph.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::IoError);
        CHECK(cap.count(LogLevel::Error) >= 1);
    }
    SUBCASE("a path that does not fit")
    {
        const std::string longFmt = dir.path() + "/" + std::string(600, 'n') + "_%d_%d_%d.rng";
        graph.setDataPath(longFmt.c_str());
        LogCapture cap;
        CHECK(graph.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::IoError);
        CHECK(cap.count(LogLevel::Error, "does not fit") == 1);
    }
}

TEST_CASE("log: the router says that the state of a search went over its budget")
{
    TempDir dir;
    REQUIRE(dir.ok());
    RoutingGraph probe;
    int x = 0, y = 0;
    probe.lonLatToTile(116.4, 39.9, x, y);
    rng::Tile t;
    const int a = t.node(116.4, 39.9, 0);
    const int b = t.node(116.402, 39.9, 1);
    (void)a;
    t.edge((uint32_t)b, 170);
    t.edge(0, 170);
    REQUIRE(rng::write(dir, x, y, t));
    Router router;
    const std::string fmt = rng::format(dir);
    router.setDataPath(fmt.c_str());
    router.setMaxStateBytes(16);
    LogCapture cap;
    const RouteResult r = router.findRoute({ 116.4, 39.9 }, { 116.402, 39.9 });
    CHECK_FALSE(r.found);
    CHECK(cap.count(LogLevel::Warn, "over the limit") >= 1);
}

TEST_CASE("log: a tile of a directory that is not there says nothing, one that is not a tile is an error")
{
    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("14/4/4.mvt", ""));
    REQUIRE(dir.write("14/6/6.mvt", "plain"));
    DirectorySource source(dir.path() + "/%d/%d/%d.mvt");
    std::vector<uint8_t> out;
    {
        LogCapture cap;
        CHECK_FALSE(source.getTile(14, 9, 9, out));
        CHECK(cap.count() == 0);
        CHECK(source.getTile(14, 6, 6, out));
        CHECK(cap.count() == 0);
    }
    {
        LogCapture cap;
        CHECK_FALSE(source.getTile(14, 4, 4, out));
        CHECK(cap.count(LogLevel::Error, "not a tile") == 1);
    }
    SUBCASE("a path that does not fit")
    {
        DirectorySource longSource(dir.path() + "/" + std::string(600, 'n') + "_%d_%d_%d");
        LogCapture cap;
        CHECK_FALSE(longSource.getTile(14, 1, 1, out));
        CHECK(cap.count(LogLevel::Error, "does not fit") == 1);
    }
    SUBCASE("a file over the largest tile is refused before it is read")
    {
        const std::vector<uint8_t> big(MAX_TILE_BYTES + 1, 0);
        REQUIRE(dir.write("14/7/7.mvt", big.data(), big.size()));
        LogCapture cap;
        CHECK_FALSE(source.getTile(14, 7, 7, out));
        CHECK(cap.count(LogLevel::Error, "not a tile") == 1);
    }
}

TEST_CASE("log: a gzip stream that cannot be inflated is an error, and says why")
{
    std::vector<uint8_t> out;
    const uint8_t damaged[] = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3, 0xff, 0xff, 0xff, 0xff };
    LogCapture cap;
    CHECK_FALSE(gunzipMaybe(damaged, sizeof damaged, out));
    if (HAVE_ZLIB) {
        CHECK(cap.count(LogLevel::Error, "inflate failed") == 1);
        cap.clear();
        const std::vector<uint8_t> bomb = gzipOfZeros(MAX_TILE_BYTES + 100000); /* more than one turn of the buffer over the limit: the crc at the end is not reached */
        CHECK_FALSE(gunzipMaybe(bomb.data(), bomb.size(), out));
        CHECK(out.empty());
        CHECK(cap.count(LogLevel::Error, "unpacked") == 1);
    } else {
        CHECK(cap.count(LogLevel::Error, "without zlib") == 1);
    }
}

TEST_CASE("log: an MBTiles file that cannot be opened or read is an error, a tile that is not in it is not")
{
    if (!MBTilesSource::available())
        return;
    TempDir dir;
    REQUIRE(dir.ok());
    MBTilesSource source;
    std::vector<uint8_t> out;
    {
        LogCapture cap;
        CHECK_FALSE(source.open(dir.at("nothing-here/x.mbtiles").c_str()));
        CHECK(cap.count(LogLevel::Error, "cannot open") == 1);
    }
    {
        LogCapture cap;
        CHECK(source.open("tests/data/beijing-mini.mbtiles"));
        CHECK_FALSE(source.getTile(14, 1, 1, out)); /* not in the file: normal */
        CHECK(cap.count() == 0);
    }
    REQUIRE(dir.write("junk.mbtiles", "this is not a database, only text that is long enough to be taken for a header of one"));
    source.open(dir.at("junk.mbtiles").c_str());
    LogCapture cap;
    CHECK_FALSE(source.getTile(14, 1, 1, out));
    CHECK(cap.count(LogLevel::Error) >= 1);
}

TEST_CASE("log: a style that cannot be loaded is an error that names the file, and the error() of the style still says why")
{
    TempDir dir;
    REQUIRE(dir.ok());
    REQUIRE(dir.write("bad.json", "{ \"schema\": 1 }"));
    REQUIRE(dir.write("ok.json", "{ \"schema\": 2, \"layers\": [] }"));
    Style style;
    {
        LogCapture cap;
        CHECK(style.loadFile(dir.at("ok.json").c_str()));
        CHECK(cap.count() == 0);
    }
    {
        LogCapture cap;
        CHECK_FALSE(style.loadFile(dir.at("nothing.json").c_str()));
        CHECK(cap.count(LogLevel::Error, "cannot open") == 1);
        CHECK(style.error().find("cannot open") != std::string::npos);
    }
    {
        LogCapture cap;
        CHECK_FALSE(style.loadFile(dir.at("bad.json").c_str()));
        CHECK(cap.count(LogLevel::Error, "bad.json") == 1);
        CHECK(cap.count(LogLevel::Error, "schema") == 1);
    }
    {
        REQUIRE(dir.write("empty.json", ""));
        LogCapture cap;
        CHECK_FALSE(style.loadFile(dir.at("empty.json").c_str()));
        CHECK(cap.count(LogLevel::Error, "cannot read") == 1);
    }
}

namespace {
class Fixed : public TileSource {
public:
    explicit Fixed(std::vector<uint8_t> bytes)
        : _bytes(std::move(bytes))
    {
    }

    bool getTile(int, int, int, std::vector<uint8_t>& out) override
    {
        out = _bytes;
        return true;
    }

private:
    std::vector<uint8_t> _bytes;
};
}

TEST_CASE("log: a tile that does not decode is an error, one that decodes in part is a warning, a good one says nothing")
{
    tb::Layer layer;
    layer.name = "roads";
    layer.features.push_back(tb::line({ { 0, 0 }, { 100, 100 } }));
    const std::vector<uint8_t> good = tb::tile({ layer });
    {
        Fixed source(good);
        TileStore store(source, 4);
        LogCapture cap;
        CHECK(store.get(14, 1, 1).get() != nullptr);
        CHECK(cap.count() == 0);
    }
    {
        std::vector<uint8_t> damaged = good;
        damaged.push_back(0xff); /* a field that does not end */
        Fixed source(damaged);
        TileStore store(source, 4);
        LogCapture cap;
        CHECK(store.get(14, 1, 1).get() != nullptr);
        CHECK(cap.count(LogLevel::Warn, "14/1/1") == 1);
    }
    {
        Fixed source({ 0x1a, 0xff, 0xff });
        TileStore store(source, 4);
        LogCapture cap;
        CHECK(store.get(14, 2, 3).get() == nullptr);
        CHECK(cap.count(LogLevel::Error, "14/2/3") == 1);
    }
}

TEST_CASE("log: an SVG that cannot be written is an error that names the file")
{
    SvgCanvas svg;
    svg.beginFrame(10, 10, Color::rgb(0));
    svg.endFrame();
    TempDir dir;
    REQUIRE(dir.ok());
    LogCapture cap;
    CHECK(svg.save(dir.at("out.svg").c_str()));
    CHECK(cap.count() == 0);
    CHECK_FALSE(svg.save(dir.at("no/such/dir/out.svg").c_str()));
    CHECK(cap.count(LogLevel::Error, "out.svg") == 1);
}

#ifdef MAPTILE_TEST_WITH_SQLITE
namespace {
/* An MBTiles file whose metadata is `minzoom` and `maxzoom`, and nothing else */
bool writeMbtiles(const std::string& path, const char* minzoom, const char* maxzoom)
{
    sqlite3* db = nullptr;
    if (sqlite3_open(path.c_str(), &db) != SQLITE_OK) {
        sqlite3_close(db);
        return false;
    }
    const std::string sql = std::string("CREATE TABLE metadata (name TEXT, value TEXT);")
        + "INSERT INTO metadata VALUES ('minzoom', '" + minzoom + "'), ('maxzoom', '" + maxzoom + "');"
        + "CREATE TABLE tiles (zoom_level INTEGER, tile_column INTEGER, tile_row INTEGER, tile_data BLOB);";
    const bool ok = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK;
    sqlite3_close(db);
    return ok;
}
}

TEST_CASE("log: the zooms of an MBTiles file that are not numbers in range are told, and the defaults are kept")
{
    if (!MBTilesSource::available())
        return;
    TempDir dir;
    REQUIRE(dir.ok());
    {
        REQUIRE(writeMbtiles(dir.at("good.mbtiles"), "5", "12"));
        MBTilesSource source;
        LogCapture cap;
        REQUIRE(source.open(dir.at("good.mbtiles").c_str()));
        CHECK(source.minZoom() == 5);
        CHECK(source.maxZoom() == 12);
        CHECK(cap.count() == 0);
    }
    {
        REQUIRE(writeMbtiles(dir.at("bad.mbtiles"), "abc", "99"));
        MBTilesSource source;
        LogCapture cap;
        REQUIRE(source.open(dir.at("bad.mbtiles").c_str()));
        CHECK(source.minZoom() == 0);
        CHECK(source.maxZoom() == 14);
        CHECK(cap.count(LogLevel::Warn, "minzoom") == 1);
        CHECK(cap.count(LogLevel::Warn, "maxzoom") == 1);
    }
    {
        REQUIRE(writeMbtiles(dir.at("tail.mbtiles"), "7x", "-1"));
        MBTilesSource source;
        LogCapture cap;
        REQUIRE(source.open(dir.at("tail.mbtiles").c_str()));
        CHECK(source.minZoom() == 0);
        CHECK(source.maxZoom() == 14);
        CHECK(cap.count(LogLevel::Warn) == 2);
    }
}
#endif
