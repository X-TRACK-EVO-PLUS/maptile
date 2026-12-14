#ifndef TEST_RNG_BUILDER_H
#define TEST_RNG_BUILDER_H
#include "maptile/routing_graph.h"
#include "temp_dir.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

/* Routing tiles (.rng) written by hand: a road network of a few nodes, whose roads and whose faults are known */
namespace rng {

using namespace MapTile;

constexpr uint16_t END = 0xFFFF; /* the edge is the last of its node */
constexpr uint32_t NONE = 0xFFFFFFFF; /* the node has no edges */

/* road classes, bicycle access and surfaces as the flags of an edge say them */
enum { MOTORWAY = 0,
    PRIMARY = 2,
    RESIDENTIAL = 5 };

enum { NO_BIKE = 0,
    BIKE = 1,
    DESIGNATED = 3 };

enum { PAVED = 0,
    UNPAVED = 1,
    GRAVEL = 2 };

struct Tile {
    std::vector<RngNode> nodes;
    std::vector<RngEdge> edges;
    std::vector<RngBorderNode> borders;

    /* A node at degrees; its first edge is the index in `edges` */
    int node(double lon, double lat, uint32_t firstEdge)
    {
        nodes.push_back({ (int32_t)(lon * 1e7), (int32_t)(lat * 1e7), firstEdge });
        return (int)nodes.size() - 1;
    }

    /* An edge to node `target`, `metres` long; `next` is how far on in `edges` the next edge of the same node is */
    void edge(uint32_t target, uint16_t metres, int roadClass = RESIDENTIAL, int bike = BIKE, int surface = PAVED, int16_t elevGain = 0,
        uint16_t next = END)
    {
        const uint16_t flags = (uint16_t)((roadClass << 1) | (surface << 4) | (bike << 8));
        edges.push_back({ target, metres, flags, elevGain, next });
    }

    /* The node `local` of this tile leads to the tile (x, y), where the node nearest to (lon, lat) is the other end */
    void border(uint32_t local, int x, int y, double lon, double lat)
    {
        borders.push_back({ local, (uint16_t)x, (uint16_t)y, (int32_t)(lon * 1e7), (int32_t)(lat * 1e7) });
    }
};

/* The bytes of the file of a tile */
inline std::vector<uint8_t> bytes(const Tile& t)
{
    RngHeader h;
    std::memset(&h, 0, sizeof h);
    std::memcpy(h.magic, "RNG1", 4);
    h.version = 1;
    h.headerSize = sizeof(RngHeader);
    h.nodeCount = (uint32_t)t.nodes.size();
    h.edgeCount = (uint32_t)t.edges.size();
    h.borderCount = (uint32_t)t.borders.size();
    h.bboxMinLon = 1000000000;
    h.bboxMinLat = 300000000;
    h.bboxMaxLon = 1300000000;
    h.bboxMaxLat = 500000000;
    std::vector<uint8_t> out(sizeof h);
    std::memcpy(out.data(), &h, sizeof h);
    auto append = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    append(t.nodes.data(), t.nodes.size() * sizeof(RngNode));
    append(t.edges.data(), t.edges.size() * sizeof(RngEdge));
    append(t.borders.data(), t.borders.size() * sizeof(RngBorderNode));
    return out;
}

/* The path of the tile (x, y) of the zoom that the router uses, under `dir` */
inline std::string path(const TempDir& dir, int x, int y) { return dir.at("10/" + std::to_string(x) + "/" + std::to_string(y) + ".rng"); }

/* The format of the paths, as Router::setDataPath() takes it */
inline std::string format(const TempDir& dir) { return dir.path() + "/%d/%d/%d.rng"; }

inline bool write(const TempDir& dir, int x, int y, const std::vector<uint8_t>& data)
{
    return dir.write("10/" + std::to_string(x) + "/" + std::to_string(y) + ".rng", data.data(), data.size());
}

inline bool write(const TempDir& dir, int x, int y, const Tile& t) { return write(dir, x, y, bytes(t)); }

}

#endif // TEST_RNG_BUILDER_H
