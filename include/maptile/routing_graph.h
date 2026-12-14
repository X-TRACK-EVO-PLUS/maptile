/**
 * @file routing_graph.h
 * Routing network graph: .rng file loading and LRU block cache.
 */
#ifndef MAPTILE_ROUTING_GRAPH_H
#define MAPTILE_ROUTING_GRAPH_H

#include <cstdint>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace MapTile {

/* On-disk structures (packed, little-endian) */
/// The coordinates of a node are degrees times this
static const double RNG_COORD_SCALE = 1e7;
/// A unit of a coordinate, in degrees (written out, since x * 1e-7 is not always the same double as x / 1e7)
static const double RNG_UNIT_DEGREES = 1e-7;
/// RngNode::firstEdge of a node that has no edges
static const uint32_t RNG_NO_EDGE = UINT32_MAX;
/// RngEdge::nextEdge of the last edge of a node
static const uint16_t RNG_LAST_EDGE = UINT16_MAX;
/// A tile index is stored in 16 bits
static const int RNG_MAX_TILE_INDEX = UINT16_MAX;

/// Road classes, bicycle access and surfaces, as the flags of an edge say them
enum RngRoadClass {
    RNG_ROAD_MOTORWAY = 0, ///< the router does not use it
    RNG_ROAD_TRUNK = 1,
    RNG_ROAD_PRIMARY = 2,
    RNG_ROAD_SECONDARY = 3,
    RNG_ROAD_TERTIARY = 4,
    RNG_ROAD_RESIDENTIAL = 5,
    RNG_ROAD_CYCLEWAY = 6,
    RNG_ROAD_PATH = 7,
    RNG_ROAD_CLASS_COUNT = 8,
};

enum RngSurface { RNG_SURFACE_PAVED = 0,
    RNG_SURFACE_UNPAVED = 1,
    RNG_SURFACE_GRAVEL = 2 };

enum RngBicycleAccess { RNG_BICYCLE_NO = 0, ///< the router does not use the edge
    RNG_BICYCLE_DESIGNATED = 3 };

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
/* The place of each field in the flags of an edge */
static const unsigned EDGE_ONEWAY_BIT = 0;
static const unsigned EDGE_ROAD_CLASS_SHIFT = 1, EDGE_ROAD_CLASS_MASK = 0x7; // 3 bits
static const unsigned EDGE_SURFACE_SHIFT = 4, EDGE_SURFACE_MASK = 0x3; // 2 bits
static const unsigned EDGE_BRIDGE_BIT = 6;
static const unsigned EDGE_TUNNEL_BIT = 7;
static const unsigned EDGE_BICYCLE_SHIFT = 8, EDGE_BICYCLE_MASK = 0x3; // 2 bits

inline bool edgeIsOneway(uint16_t flags) { return (flags & (1u << EDGE_ONEWAY_BIT)) != 0; }

inline int edgeRoadClass(uint16_t flags) { return (flags >> EDGE_ROAD_CLASS_SHIFT) & EDGE_ROAD_CLASS_MASK; }

inline int edgeSurface(uint16_t flags) { return (flags >> EDGE_SURFACE_SHIFT) & EDGE_SURFACE_MASK; }

inline bool edgeIsBridge(uint16_t flags) { return (flags & (1u << EDGE_BRIDGE_BIT)) != 0; }

inline bool edgeIsTunnel(uint16_t flags) { return (flags & (1u << EDGE_TUNNEL_BIT)) != 0; }

inline int edgeBicycleAccess(uint16_t flags) { return (flags >> EDGE_BICYCLE_SHIFT) & EDGE_BICYCLE_MASK; }

/* The router will not use an edge of a motorway or one that bicycles may not enter (see edgeCost() in router.cpp) */
inline bool edgeIsRideable(uint16_t flags) { return edgeBicycleAccess(flags) != RNG_BICYCLE_NO && edgeRoadClass(flags) != RNG_ROAD_MOTORWAY; }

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
