#include "maptile/mvt.h"
#include "maptile/tile_source.h"
#include "mvt_reference.h"
#include "test_common.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

using namespace MapTile;

/*
 * decodeMvt() against the decoder it replaced (tests/mvt_reference.cpp): the same tile, field by field, from real tiles and from
 * tiles that are cut or damaged. A decoder that is faster must not give another answer, nor another answer on bad input: what a
 * failed decode leaves in `out` is part of what it does.
 */

namespace {

const char* MINI = "tests/data/beijing-mini.mbtiles";

bool sameBytes(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

/* Empty when the tiles are the same; else what differs first */
std::string diff(const MvtTile& a, const MvtTile& b)
{
    if (a.layers.size() != b.layers.size())
        return "layer count " + std::to_string(a.layers.size()) + " vs " + std::to_string(b.layers.size());
    for (size_t i = 0; i < a.layers.size(); i++) {
        const MvtLayer &x = a.layers[i], &y = b.layers[i];
        const std::string at = "layer " + std::to_string(i) + " (" + x.name + "): ";
        if (x.name != y.name)
            return at + "name";
        if (x.extent != y.extent)
            return at + "extent";
        if (x.keys != y.keys)
            return at + "keys";
        if (x.values.size() != y.values.size())
            return at + "value count";
        for (size_t v = 0; v < x.values.size(); v++) {
            const MvtValue &p = x.values[v], &q = y.values[v];
            if (p.kind != q.kind || !sameBytes(p.number, q.number) || p.text != q.text)
                return at + "value " + std::to_string(v) + " '" + p.text + "' vs '" + q.text + "'";
        }
        if (x.partStart != y.partStart)
            return at + "partStart";
        if (x.tags != y.tags)
            return at + "tags";
        if (x.points.size() != y.points.size())
            return at + "point count";
        if (!x.points.empty() && std::memcmp(x.points.data(), y.points.data(), x.points.size() * sizeof(MvtPoint)) != 0)
            return at + "points";
        if (x.features.size() != y.features.size())
            return at + "feature count " + std::to_string(x.features.size()) + " vs " + std::to_string(y.features.size());
        for (size_t f = 0; f < x.features.size(); f++) {
            const MvtFeature &p = x.features[f], &q = y.features[f];
            if (p.type != q.type || p.part0 != q.part0 || p.partN != q.partN || p.tag0 != q.tag0 || p.tagN != q.tagN
                || p.minX != q.minX || p.minY != q.minY || p.maxX != q.maxX || p.maxY != q.maxY)
                return at + "feature " + std::to_string(f);
        }
    }
    return std::string();
}

/* Both decoders on `bytes`: the same answer, and the same tile left behind, whether it decoded or not */
bool agree(const std::vector<uint8_t>& bytes, std::string* why = nullptr)
{
    MvtTile now, ref;
    const bool a = decodeMvt(bytes.data(), bytes.size(), now);
    const bool b = MapTileRef::decodeMvtReference(bytes.data(), bytes.size(), ref);
    if (a != b) {
        if (why)
            *why = std::string("returns ") + (a ? "true" : "false") + ", the reference " + (b ? "true" : "false");
        return false;
    }
    const std::string d = diff(now, ref);
    if (!d.empty() && why)
        *why = d;
    return d.empty();
}

/* A fixed sequence: the tests do the same on every run */
struct Rng {
    uint64_t s;

    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return (uint32_t)(s >> 16);
    }
};

/* The tiles of the fixture: the two levels it has, a few tiles around its centre */
std::vector<std::vector<uint8_t>> fixtureTiles()
{
    std::vector<std::vector<uint8_t>> out;
    MBTilesSource src;
    if (!MBTilesSource::available() || !src.open(MINI))
        return out;
    const int centre[2][3] = { { 13, 6744, 3103 }, { 14, 13489, 6207 } };
    for (const auto& c : centre) {
        for (int dy = -6; dy <= 6; dy++) {
            for (int dx = -6; dx <= 6; dx++) {
                std::vector<uint8_t> bytes;
                if (src.getTile(c[0], c[1] + dx, c[2] + dy, bytes))
                    out.push_back(std::move(bytes));
            }
        }
    }
    return out;
}

const uint8_t HAND_BUILT[] = { 0x1a, 0x30, 0x0a, 0x01, 0x74, 0x12, 0x11, 0x12, 0x02, 0x00, 0x00, 0x18, 0x03, 0x22, 0x09, 0x09, 0x14,
    0x14, 0x12, 0x14, 0x00, 0x13, 0x14, 0x0f, 0x12, 0x07, 0x18, 0x01, 0x22, 0x03, 0x09, 0x02, 0x04, 0x1a, 0x04, 0x6b, 0x69, 0x6e,
    0x64, 0x22, 0x06, 0x0a, 0x04, 0x70, 0x61, 0x72, 0x6b, 0x28, 0x80, 0x20 };

}

TEST_CASE("decodeMvt: every tile of the fixture is what the reference decoder gives")
{
    const auto tiles = fixtureTiles();
    if (tiles.empty()) {
        MESSAGE("built without sqlite3, skipping");
        return;
    }
    CHECK(tiles.size() >= 20);
    size_t features = 0;
    for (size_t i = 0; i < tiles.size(); i++) {
        std::string why;
        INFO("tile " << i << ": " << why);
        CHECK(agree(tiles[i], &why));
        MvtTile t;
        REQUIRE(decodeMvt(tiles[i].data(), tiles[i].size(), t));
        for (const MvtLayer& l : t.layers)
            features += l.features.size();
    }
    /* the comparison saw something: the fixture is a city */
    CHECK(features > 10000);
}

TEST_CASE("decodeMvt: the hand-built tile, and every prefix of it, are what the reference decoder gives")
{
    const std::vector<uint8_t> full(HAND_BUILT, HAND_BUILT + sizeof HAND_BUILT);
    for (size_t cut = 0; cut <= full.size(); cut++) {
        const std::vector<uint8_t> prefix(full.begin(), full.begin() + cut);
        std::string why;
        INFO("prefix " << cut << ": " << why);
        CHECK(agree(prefix, &why));
    }
}

TEST_CASE("decodeMvt: tiles that are cut short give what the reference decoder gives")
{
    const auto tiles = fixtureTiles();
    if (tiles.empty())
        return;
    size_t failed = 0, tried = 0;
    for (size_t i = 0; i < tiles.size(); i += 5) {
        const std::vector<uint8_t>& full = tiles[i];
        const size_t step = full.size() / 60 + 1;
        for (size_t cut = 0; cut < full.size(); cut += step) {
            const std::vector<uint8_t> prefix(full.begin(), full.begin() + cut);
            std::string why;
            INFO("tile " << i << " cut at " << cut << ": " << why);
            CHECK(agree(prefix, &why));
            MvtTile t;
            failed += !decodeMvt(prefix.data(), prefix.size(), t);
            tried++;
        }
    }
    /* a cut tile is mostly refused: this is a test of the refusals as much as of the answers */
    CHECK(tried > 200);
    CHECK(failed > tried / 4);
}

TEST_CASE("decodeMvt: tiles with damaged bytes give what the reference decoder gives, and do not crash")
{
    const auto tiles = fixtureTiles();
    if (tiles.empty())
        return;
    Rng rng { 0x9e3779b97f4a7c15ull };
    size_t refused = 0, tried = 0;
    for (size_t i = 0; i < tiles.size(); i += 4) {
        for (int round = 0; round < 40; round++) {
            std::vector<uint8_t> bytes = tiles[i];
            const int damage = 1 + (int)(rng.next() % 3);
            for (int d = 0; d < damage; d++)
                bytes[rng.next() % bytes.size()] = (uint8_t)rng.next();
            std::string why;
            INFO("tile " << i << " round " << round << ": " << why);
            CHECK(agree(bytes, &why));
            MvtTile t;
            refused += !decodeMvt(bytes.data(), bytes.size(), t);
            tried++;
        }
    }
    CHECK(tried > 200);
    /* some of the damage is refused and some is not seen: both are the reference's answer, which is what is checked */
    CHECK(refused > 0);
    CHECK(refused < tried);
}

TEST_CASE("decodeMvt: damage in the geometry and the tags, where the decoder reads counts, is what the reference decoder gives")
{
    const auto tiles = fixtureTiles();
    if (tiles.empty())
        return;
    /* the bytes that follow a tile's first feature header are geometry commands and tags: counts that a flipped bit makes huge */
    Rng rng { 0x2545f4914f6cdd1dull };
    for (size_t i = 0; i < tiles.size(); i += 6) {
        for (int round = 0; round < 60; round++) {
            std::vector<uint8_t> bytes = tiles[i];
            const size_t at = rng.next() % bytes.size();
            bytes[at] ^= (uint8_t)(1u << (rng.next() % 8));
            std::string why;
            INFO("tile " << i << " byte " << at << ": " << why);
            CHECK(agree(bytes, &why));
        }
    }
}

namespace {

/* Just enough protobuf to write the tiles that the fixture does not have */
struct Pb {
    std::vector<uint8_t> b;

    Pb& varint(uint64_t v)
    {
        while (v >= 0x80) {
            b.push_back((uint8_t)(v | 0x80));
            v >>= 7;
        }
        b.push_back((uint8_t)v);
        return *this;
    }

    Pb& key(uint32_t num, uint32_t wire) { return varint((uint64_t)num << 3 | wire); }

    Pb& number(uint32_t num, uint64_t v) { return key(num, 0).varint(v); }

    Pb& bytes(uint32_t num, const std::vector<uint8_t>& payload)
    {
        key(num, 2).varint(payload.size());
        b.insert(b.end(), payload.begin(), payload.end());
        return *this;
    }

    Pb& text(uint32_t num, const std::string& s) { return bytes(num, std::vector<uint8_t>(s.begin(), s.end())); }

    Pb& fixed64(uint32_t num, double d)
    {
        key(num, 1);
        uint8_t raw[8];
        std::memcpy(raw, &d, 8);
        b.insert(b.end(), raw, raw + 8);
        return *this;
    }

    Pb& fixed32(uint32_t num, float f)
    {
        key(num, 5);
        uint8_t raw[4];
        std::memcpy(raw, &f, 4);
        b.insert(b.end(), raw, raw + 4);
        return *this;
    }
};

uint64_t zigzag(int64_t v) { return ((uint64_t)v << 1) ^ (uint64_t)(v < 0 ? -1 : 0); }

std::vector<uint8_t> packed(std::initializer_list<uint64_t> words)
{
    Pb p;
    for (uint64_t w : words)
        p.varint(w);
    return p.b;
}

/* A tile of one layer "t" with the features and values given */
std::vector<uint8_t> oneLayer(const std::vector<std::vector<uint8_t>>& features, const std::vector<std::vector<uint8_t>>& values)
{
    Pb layer;
    layer.text(1, "t");
    for (const auto& f : features)
        layer.bytes(2, f);
    layer.text(3, "k");
    for (const auto& v : values)
        layer.bytes(4, v);
    layer.number(5, 4096);
    Pb tile;
    tile.bytes(3, layer.b);
    return tile.b;
}

std::vector<uint8_t> feature(uint32_t type, const std::vector<std::vector<uint8_t>>& geometryFields, bool tagged = false)
{
    Pb f;
    if (tagged)
        f.bytes(2, packed({ 0, 0 }));
    f.number(3, type);
    for (const auto& g : geometryFields)
        f.bytes(4, g);
    return f.b;
}

}

TEST_CASE("decodeMvt: a geometry in several fields of a feature runs on as one stream, as the reference decoder reads it")
{
    /* a line: MoveTo (5,5), LineTo (8,5) (8,9) */
    const std::vector<uint64_t> words = { 9, zigzag(5), zigzag(5), 2 << 3 | 2, zigzag(3), zigzag(0), zigzag(0), zigzag(4) };
    Pb whole;
    for (uint64_t w : words)
        whole.varint(w);

    std::vector<std::vector<uint8_t>> features;
    /* in one field, and split after every word: the command and its coordinates in different fields */
    features.push_back(feature(2, { whole.b }));
    for (size_t cut = 1; cut < words.size(); cut++) {
        Pb a, b;
        for (size_t i = 0; i < words.size(); i++)
            (i < cut ? a : b).varint(words[i]);
        features.push_back(feature(2, { a.b, b.b }));
    }
    /* every word in a field of its own, and an empty field among them */
    std::vector<std::vector<uint8_t>> each;
    for (uint64_t w : words) {
        each.push_back(Pb().varint(w).b);
        each.push_back({});
    }
    features.push_back(feature(2, each));

    const std::vector<uint8_t> tile = oneLayer(features, { Pb().text(1, "x").b });
    std::string why;
    INFO(why);
    CHECK(agree(tile, &why));

    MvtTile t;
    REQUIRE(decodeMvt(tile.data(), tile.size(), t));
    REQUIRE(t.layers.size() == 1);
    /* the splits are the same line: the decoder reads one stream (this is what the reference gives, it is checked above) */
    REQUIRE(t.layers[0].features.size() == features.size());
    for (const MvtFeature& f : t.layers[0].features) {
        CHECK(f.partN == 1);
        CHECK(f.minX == 5);
        CHECK(f.maxX == 8);
        CHECK(f.maxY == 9);
    }
}

TEST_CASE("decodeMvt: geometry that ends in the middle of a word or of a coordinate pair is refused, as the reference decoder refuses it")
{
    const std::vector<uint8_t> value = Pb().text(1, "x").b;
    const std::vector<std::vector<std::vector<uint8_t>>> broken = {
        /* a varint that does not end: a field that stops on a byte with the continuation bit */
        { { 0x09, 0x0a, 0x80 } },
        /* a command with its coordinates missing, in one field and in two */
        { { 0x09, 0x0a } },
        { { 0x09 }, { 0x0a } },
        /* a command that does not exist */
        { { 0x0b, 0x00, 0x00 } },
        { { 0x00 } },
        /* a count that is far more than there is */
        { Pb().varint(0xffffffffull << 3 | 1).varint(2).varint(2).b },
        /* a close with nothing open, and a line to with no move to before it */
        { { 0x0f } },
        { { 0x12, 0x02, 0x02 } },
    };
    for (size_t i = 0; i < broken.size(); i++) {
        std::string why;
        INFO("case " << i << ": " << why);
        CHECK(agree(oneLayer({ feature(2, broken[i]) }, { value }), &why));
    }
}

TEST_CASE("decodeMvt: the text of a number is what the reference decoder writes, to the ends of the range")
{
    std::vector<std::vector<uint8_t>> values;
    values.push_back(Pb().fixed64(3, 0.0).b);
    values.push_back(Pb().fixed64(3, -0.0).b);
    values.push_back(Pb().fixed64(3, 0.5).b);
    values.push_back(Pb().fixed64(3, -123456789.0).b);
    values.push_back(Pb().fixed64(3, 9007199254740993.0).b);
    values.push_back(Pb().fixed64(3, -9223372036854775808.0).b); /* -2^63: the first that fits */
    values.push_back(Pb().fixed64(3, 9223372036854774784.0).b); /* the last double below 2^63 */
    values.push_back(Pb().fixed32(2, 1.5f).b);
    values.push_back(Pb().fixed32(2, 16777216.0f).b);
    values.push_back(Pb().number(4, (uint64_t)INT64_MIN).b);
    values.push_back(Pb().number(4, (uint64_t)-1).b);
    values.push_back(Pb().number(5, 0).b);
    values.push_back(Pb().number(6, zigzag(INT64_MIN)).b);
    values.push_back(Pb().number(6, zigzag(-1)).b);
    values.push_back(Pb().number(7, 1).b);
    values.push_back(Pb().number(7, 0).b);
    const std::vector<std::string> expected = { "0", "0", "0.5", "-123456789", "9007199254740992", "-9223372036854775808",
        "9223372036854774784", "1.5", "16777216", "-9223372036854775808", "-1", "0",
        "-9223372036854775808", "-1", "true", "false" };
    REQUIRE(values.size() == expected.size());

    const std::vector<uint8_t> tile = oneLayer({ feature(1, { packed({ 9, 2, 2 }) }) }, values);
    std::string why;
    INFO(why);
    CHECK(agree(tile, &why));
    MvtTile t;
    REQUIRE(decodeMvt(tile.data(), tile.size(), t));
    const MvtLayer& l = t.layers.at(0);
    REQUIRE(l.values.size() == expected.size());
    for (size_t i = 0; i < expected.size(); i++) {
        INFO("value " << i);
        CHECK(l.values[i].text == expected[i]);
    }
}

TEST_CASE("decodeMvt: a number out of the range of a 64-bit integer is written as a float, not cast")
{
    /* The reference decoder casts these to an integer, which is undefined, and gives what the machine gives: nothing to compare
     * with, the text is what is asked for. */
    std::vector<std::vector<uint8_t>> values;
    values.push_back(Pb().fixed64(3, 9223372036854775808.0).b); /* 2^63: the first that does not fit */
    values.push_back(Pb().fixed64(3, 1e30).b);
    values.push_back(Pb().fixed64(3, -1e30).b);
    values.push_back(Pb().fixed64(3, std::numeric_limits<double>::infinity()).b);
    values.push_back(Pb().fixed64(3, -std::numeric_limits<double>::infinity()).b);
    values.push_back(Pb().fixed64(3, std::numeric_limits<double>::quiet_NaN()).b);
    values.push_back(Pb().number(5, UINT64_MAX).b);
    values.push_back(Pb().number(4, (uint64_t)INT64_MAX).b); /* as a double it is 2^63 */
    const std::vector<uint8_t> tile = oneLayer({ feature(1, { packed({ 9, 2, 2 }) }) }, values);
    MvtTile t;
    REQUIRE(decodeMvt(tile.data(), tile.size(), t));
    const MvtLayer& l = t.layers.at(0);
    REQUIRE(l.values.size() == values.size());
    char want[8][32];
    std::snprintf(want[0], sizeof want[0], "%g", 9223372036854775808.0);
    std::snprintf(want[1], sizeof want[1], "%g", 1e30);
    std::snprintf(want[2], sizeof want[2], "%g", -1e30);
    std::snprintf(want[3], sizeof want[3], "%g", std::numeric_limits<double>::infinity());
    std::snprintf(want[4], sizeof want[4], "%g", -std::numeric_limits<double>::infinity());
    std::snprintf(want[5], sizeof want[5], "%g", std::numeric_limits<double>::quiet_NaN());
    std::snprintf(want[6], sizeof want[6], "%g", (double)UINT64_MAX);
    std::snprintf(want[7], sizeof want[7], "%g", (double)INT64_MAX);
    for (size_t i = 0; i < values.size(); i++) {
        INFO("value " << i);
        CHECK(l.values[i].text == want[i]);
    }
}
