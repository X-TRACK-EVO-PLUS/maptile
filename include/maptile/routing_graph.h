/**
 * @file routing_graph.h
 * Routing network graph: .rng file loading and LRU block cache.
 */
#ifndef MAPTILE_ROUTING_GRAPH_H
#define MAPTILE_ROUTING_GRAPH_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace MapTile {

/* On-disk structures (packed, little-endian) */
/// The first four bytes of a routing tile
static const char RNG_MAGIC[4] = { 'R', 'N', 'G', '1' };

struct RngHeader {
    char magic[4]; // "RNG1"
    uint16_t version;
    uint16_t headerSize;
    uint32_t nodeCount;
    uint32_t edgeCount;
    uint32_t borderCount;
    int32_t bboxMinLon; // degrees * 1e7
    int32_t bboxMinLat;
    int32_t bboxMaxLon;
    int32_t bboxMaxLat;
};

struct RngNode {
    int32_t lon; // degrees * 1e7
    int32_t lat;
    uint32_t firstEdge; // index into edge table, 0xFFFFFFFF = no edges
};

struct RngEdge {
    uint32_t target; // local node index
    uint16_t distance; // meters
    uint16_t flags;
    int16_t elevGain; // meters
    uint16_t nextEdge; // offset to next edge from same source, 0xFFFF = end
};

struct RngBorderNode {
    uint32_t localNodeId;
    uint16_t remoteTileX;
    uint16_t remoteTileY;
    int32_t remoteLon; // degrees * 1e7
    int32_t remoteLat;
};

/* Edge flag accessors */
inline bool edgeIsOneway(uint16_t flags) { return (flags & 0x1) != 0; }

inline int edgeRoadClass(uint16_t flags) { return (flags >> 1) & 0x7; }

inline int edgeSurface(uint16_t flags) { return (flags >> 4) & 0x3; }

inline bool edgeIsBridge(uint16_t flags) { return (flags & (1 << 6)) != 0; }

inline bool edgeIsTunnel(uint16_t flags) { return (flags & (1 << 7)) != 0; }

inline int edgeBicycleAccess(uint16_t flags) { return (flags >> 8) & 0x3; }

/* The router will not use an edge of a motorway or one that bicycles may not enter (see edgeCost() in router.cpp) */
inline bool edgeIsRideable(uint16_t flags) { return edgeBicycleAccess(flags) != 0 && edgeRoadClass(flags) != 0; }

/**
 * A loaded tile block.
 */
struct TileBlock {
    RngHeader header;
    std::vector<RngNode> nodes;
    std::vector<RngEdge> edges;
    std::vector<RngBorderNode> borders;
    int tileX, tileY;
    uint32_t lruAge; // for LRU eviction
    size_t bytes = 0; // memory the tables take, for the cache limit
};

/**
 * Tile key for hash map.
 */
struct TileKey {
    int x, y;

    bool operator==(const TileKey& o) const { return x == o.x && y == o.y; }
};

struct TileKeyHash {
    size_t operator()(const TileKey& k) const
    {
        return std::hash<int>()(k.x) ^ (std::hash<int>()(k.y) << 16);
    }
};

/// Why a tile could not be had (see RoutingGraph::getTile)
enum class TileLoadStatus {
    Ok,
    Absent, // there is no file: the area has no road data (normal)
    Corrupt, // the file is there but is not a routing tile, or is cut short
    IoError, // the file could not be opened or read (the system said no)
};

/**
 * Routing graph with LRU tile cache.
 */
class RoutingGraph {
public:
    RoutingGraph();
    ~RoutingGraph();

    void setDataPath(const char* pathFormat);
    void setCacheSize(int maxBlocks);
    /** Also keep the loaded tables under this many bytes (0 = no limit). A tile of a dense city is a few MB; the least
     *  recently used are dropped first, but the two most recent are always kept. */
    void setCacheBytes(size_t bytes);

    /** Get or load a tile block. Returns nullptr when there is none; `status` (if given) says why. A tile that could
     *  not be loaded is not remembered: the next call tries the file again. */
    TileBlock* getTile(int tileX, int tileY, TileLoadStatus* status = nullptr);

    /** Find the nearest node in a tile to given lon/lat (1e7). With needEdges only the nodes that have a rideable edge leaving them count:
     *  a tile also holds copies of the nodes just across its border, reached by an edge and a border entry, and a route that
     *  starts at one of those has nowhere to go. */
    uint32_t findNearestNode(TileBlock* block, int32_t lon, int32_t lat, bool needEdges = false);

    /** Determine which tile a lon/lat point falls in at the configured zoom. */
    void lonLatToTile(double lon, double lat, int& tileX, int& tileY);

    int getZoom() const { return _zoom; }

private:
    TileBlock* loadTile(int tileX, int tileY, TileLoadStatus& status);
    void evictIfNeeded(size_t incoming);

    std::string _pathFormat;
    int _maxBlocks;
    size_t _maxBytes = 0;
    size_t _bytes = 0;
    int _zoom;
    uint32_t _ageCounter;
    std::unordered_map<TileKey, TileBlock*, TileKeyHash> _cache;
};

} // namespace MapTile

#endif // MAPTILE_ROUTING_GRAPH_H
