#include "log_capture.h"
#include "maptile/mvt.h"
#include "maptile/tile_source.h"
#include "maptile/tile_store.h"
#include "test_common.h"
#include "tile_builder.h"
#include <string>
#include <vector>
using namespace MapTile;

/*
 * What the library holds in memory: a decoded tile has no room that it does not use, the tags of a feature take 16 bits, and a
 * store of tiles can be kept under a number of bytes and not only a number of tiles.
 */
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

/* A layer of `lines` lines of three points, each with the tag (key 0, value 0) */
tb::Layer roads(int lines)
{
    tb::Layer l;
    l.name = "roads";
    l.keys = { "class" };
    l.values = { "primary" };
    for (int i = 0; i < lines; i++)
        l.features.push_back(tb::line({ { i, 0 }, { i, 50 }, { i + 20, 100 } }, { { 0, 0 } }));
    return l;
}

template <typename T>
bool noRoomOver(const std::vector<T>& v)
{
    return v.capacity() - v.size() <= v.size() / 8;
}

}

TEST_CASE("memory: a decoded tile holds no room beyond an eighth of what it uses")
{
    if (!MBTilesSource::available())
        return;
    MBTilesSource source;
    REQUIRE(source.open("tests/data/beijing-mini.mbtiles"));
    std::vector<uint8_t> raw;
    REQUIRE(source.getTile(14, 13489, 6207, raw));
    MvtTile tile;
    REQUIRE(decodeMvt(raw.data(), raw.size(), tile));
    REQUIRE_FALSE(tile.layers.empty());
    for (const MvtLayer& l : tile.layers) {
        CHECK(noRoomOver(l.points));
        CHECK(noRoomOver(l.partStart));
        CHECK(noRoomOver(l.features));
        CHECK(noRoomOver(l.tags));
    }
}

TEST_CASE("memory: a tile of lines is decoded with its tags, which take two 16 bit words each")
{
    const std::vector<uint8_t> bytes = tb::tile({ roads(40) });
    MvtTile tile;
    REQUIRE(decodeMvt(bytes.data(), bytes.size(), tile));
    REQUIRE(tile.layers.size() == 1);
    const MvtLayer& l = tile.layers[0];
    REQUIRE(l.features.size() == 40);
    CHECK(l.tags.size() == 80);
    CHECK(sizeof(l.tags[0]) == 2);
    for (const MvtFeature& f : l.features) {
        REQUIRE(f.tagN == 1);
        CHECK(l.text(f, l.keyIndex("class")) == "primary");
    }
}

TEST_CASE("memory: a tag that names a value past the 65536th is dropped and said, the others stay")
{
    tb::Layer l;
    l.name = "poi";
    l.keys = { "name", "kind" };
    for (int i = 0; i < 70000; i++)
        l.values.push_back("v" + std::to_string(i));
    l.features.push_back(tb::point(1, 1, { { 0, 69999 } })); /* the value is past what 16 bits hold */
    l.features.push_back(tb::point(2, 2, { { 0, 5 }, { 1, 65535 } })); /* both can be named */
    l.features.push_back(tb::point(3, 3, { { 1, 65536 } }));
    const std::vector<uint8_t> bytes = tb::tile({ l });
    MvtTile tile;
    LogCapture cap;
    REQUIRE(decodeMvt(bytes.data(), bytes.size(), tile));
    REQUIRE(tile.layers.size() == 1);
    const MvtLayer& layer = tile.layers[0];
    REQUIRE(layer.features.size() == 3);
    CHECK(layer.features[0].tagN == 0);
    CHECK(layer.features[1].tagN == 2);
    CHECK(layer.text(layer.features[1], 0) == "v5");
    CHECK(layer.text(layer.features[1], 1) == "v65535");
    CHECK(layer.features[2].tagN == 0);
    CHECK(cap.count(LogLevel::Warn, "poi") == 1);
    CHECK(cap.count(LogLevel::Warn, "2 tags") == 1);
}

TEST_CASE("TileStore: the tiles are kept under a number of bytes, the ones used last first, and the newest stays")
{
    Fixed source(tb::tile({ roads(40) }));
    MvtTile one;
    {
        const std::vector<uint8_t> bytes = tb::tile({ roads(40) });
        REQUIRE(decodeMvt(bytes.data(), bytes.size(), one));
    }
    const size_t tileBytes = one.memoryBytes();
    REQUIRE(tileBytes > 0);
    TileStore store(source, 100);
    CHECK(store.bytes() == 0);
    store.get(14, 1, 1);
    store.get(14, 2, 2);
    store.get(14, 3, 3);
    CHECK(store.size() == 3);
    CHECK(store.bytes() == 3 * tileBytes);
    /* room for two and a half: the one used longest ago goes */
    store.setByteLimit(tileBytes * 5 / 2);
    CHECK(store.size() == 2);
    CHECK(store.bytes() == 2 * tileBytes);
    CHECK_FALSE(store.cached(14, 1, 1));
    CHECK(store.cached(14, 2, 2));
    CHECK(store.cached(14, 3, 3));
    /* a tile that was used is not the one that goes */
    store.get(14, 2, 2);
    store.get(14, 4, 4);
    CHECK(store.size() == 2);
    CHECK(store.cached(14, 2, 2));
    CHECK(store.cached(14, 4, 4));
    CHECK_FALSE(store.cached(14, 3, 3));
    /* a limit under one tile keeps the newest: a tile that was just read is not thrown away before it is drawn */
    store.setByteLimit(1);
    CHECK(store.size() == 1);
    CHECK(store.cached(14, 4, 4));
    store.get(14, 5, 5);
    CHECK(store.size() == 1);
    CHECK(store.cached(14, 5, 5));
    /* no limit again; the count of tiles still counts */
    store.setByteLimit(0);
    store.get(14, 6, 6);
    store.get(14, 7, 7);
    CHECK(store.size() == 3);
    store.setLimit(2);
    CHECK(store.size() == 2);
    CHECK(store.bytes() == 2 * tileBytes);
    store.clear();
    CHECK(store.size() == 0);
    CHECK(store.bytes() == 0);
}

TEST_CASE("TileStore: a tile that the source does not have takes no bytes")
{
    class None : public TileSource {
    public:
        bool getTile(int, int, int, std::vector<uint8_t>&) override { return false; }
    } source;

    TileStore store(source, 4);
    CHECK(store.get(14, 1, 1).get() == nullptr);
    CHECK(store.size() == 1); /* "not there" is remembered */
    CHECK(store.bytes() == 0);
}
