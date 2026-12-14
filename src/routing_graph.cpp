/**
 * @file routing_graph.cpp
 */
#include "maptile/routing_graph.h"
#include "maptile/camera.h"
#include "maptile/log.h"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

using namespace MapTile;

RoutingGraph::RoutingGraph()
    : _maxBlocks(8)
    , _zoom(10)
    , _ageCounter(0)
{
}

RoutingGraph::~RoutingGraph()
{
    for (auto& kv : _cache)
        delete kv.second;
}

void RoutingGraph::setDataPath(const char* pathFormat)
{
    _pathFormat = pathFormat;
}

void RoutingGraph::setCacheSize(int maxBlocks)
{
    _maxBlocks = maxBlocks;
}

void RoutingGraph::setCacheBytes(size_t bytes)
{
    _maxBytes = bytes;
}

void RoutingGraph::lonLatToTile(double lon, double lat, int& tileX, int& tileY)
{
    WorldPos w = lonLatToWorld(lon, lat);
    double n = (double)(1 << _zoom);
    tileX = (int)std::floor(w.x * n);
    tileY = (int)std::floor(w.y * n);
}

TileBlock* RoutingGraph::getTile(int tileX, int tileY, TileLoadStatus* status)
{
    TileLoadStatus local = TileLoadStatus::Ok;
    TileLoadStatus& st = status ? *status : local;
    st = TileLoadStatus::Ok;
    TileKey key = { tileX, tileY };
    auto it = _cache.find(key);
    if (it != _cache.end()) {
        it->second->lruAge = ++_ageCounter;
        return it->second;
    }
    return loadTile(tileX, tileY, st);
}

namespace {
/// Closes the file on every way out of loadTile()
struct FileCloser {
    FILE* f;

    ~FileCloser()
    {
        if (f && fclose(f) != 0) {
            /* the file was only read: what was read is good, so this is not a fault of the tile */
            MAPTILE_LOGW("routing tile: close failed: %s", strerror(errno));
        }
    }
};

/// The size of the file, or -1; leaves the position at the start
long fileSize(FILE* f)
{
    if (fseek(f, 0, SEEK_END) != 0)
        return -1;
    const long n = ftell(f);
    if (n < 0 || fseek(f, 0, SEEK_SET) != 0)
        return -1;
    return n;
}
}

TileBlock* RoutingGraph::loadTile(int tileX, int tileY, TileLoadStatus& status)
{
    char path[512];
    const int pathLen = snprintf(path, sizeof(path), _pathFormat.c_str(), _zoom, tileX, tileY);
    if (pathLen < 0 || (size_t)pathLen >= sizeof(path)) {
        status = TileLoadStatus::IoError;
        MAPTILE_LOGE("routing tile %d/%d/%d: the path does not fit in %u bytes", _zoom, tileX, tileY, (unsigned)sizeof(path));
        return nullptr;
    }
    FILE* f = fopen(path, "rb");
    if (!f) {
        const int err = errno;
        // no file is normal (no road data there); anything else is the system refusing
        if (err == ENOENT || err == ENOTDIR) {
            status = TileLoadStatus::Absent;
        } else {
            status = TileLoadStatus::IoError;
            MAPTILE_LOGE("routing tile %s: cannot open: %s", path, strerror(err));
        }
        return nullptr;
    }
    FileCloser closer = { f };
    // A read that came up short: the file is cut off, or the system failed the read
    auto shortRead = [&](const char* what) {
        status = ferror(f) ? TileLoadStatus::IoError : TileLoadStatus::Corrupt;
        MAPTILE_LOGE("routing tile %s: %s: %s", path, what, ferror(f) ? strerror(errno) : "the file is cut short");
    };
    const long size = fileSize(f);
    if (size < 0) {
        status = TileLoadStatus::IoError;
        MAPTILE_LOGE("routing tile %s: cannot get the size: %s", path, strerror(errno));
        return nullptr;
    }
    RngHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1) {
        shortRead("header");
        return nullptr;
    }
    if (memcmp(hdr.magic, RNG_MAGIC, sizeof hdr.magic) != 0) {
        status = TileLoadStatus::Corrupt;
        MAPTILE_LOGE("routing tile %s: not a routing tile (bad magic)", path);
        return nullptr;
    }
    // The counts are the file's word: do not allocate for them before the file has that many bytes
    const uint64_t need = (uint64_t)hdr.headerSize + (uint64_t)hdr.nodeCount * sizeof(RngNode)
        + (uint64_t)hdr.edgeCount * sizeof(RngEdge) + (uint64_t)hdr.borderCount * sizeof(RngBorderNode);
    if (hdr.headerSize < sizeof(RngHeader) || need > (uint64_t)size) {
        status = TileLoadStatus::Corrupt;
        MAPTILE_LOGE("routing tile %s: the header wants %llu bytes, the file has %ld", path, (unsigned long long)need, size);
        return nullptr;
    }
    // Seek past header (in case headerSize > sizeof(RngHeader))
    if (fseek(f, hdr.headerSize, SEEK_SET) != 0) {
        status = TileLoadStatus::IoError;
        MAPTILE_LOGE("routing tile %s: cannot seek: %s", path, strerror(errno));
        return nullptr;
    }
    std::unique_ptr<TileBlock> block(new (std::nothrow) TileBlock());
    if (!block) {
        status = TileLoadStatus::IoError;
        MAPTILE_LOGE("routing tile %s: out of memory", path);
        return nullptr;
    }
    block->header = hdr;
    block->tileX = tileX;
    block->tileY = tileY;
    block->lruAge = ++_ageCounter;
    // Read nodes, edges and border nodes
    block->nodes.resize(hdr.nodeCount);
    if (hdr.nodeCount > 0 && fread(block->nodes.data(), sizeof(RngNode), hdr.nodeCount, f) != hdr.nodeCount) {
        shortRead("nodes");
        return nullptr;
    }
    block->edges.resize(hdr.edgeCount);
    if (hdr.edgeCount > 0 && fread(block->edges.data(), sizeof(RngEdge), hdr.edgeCount, f) != hdr.edgeCount) {
        shortRead("edges");
        return nullptr;
    }
    block->borders.resize(hdr.borderCount);
    if (hdr.borderCount > 0 && fread(block->borders.data(), sizeof(RngBorderNode), hdr.borderCount, f) != hdr.borderCount) {
        shortRead("borders");
        return nullptr;
    }
    block->bytes = block->nodes.size() * sizeof(RngNode) + block->edges.size() * sizeof(RngEdge)
        + block->borders.size() * sizeof(RngBorderNode);
    evictIfNeeded(block->bytes);
    TileKey key = { tileX, tileY };
    _bytes += block->bytes;
    TileBlock* result = block.release();
    _cache[key] = result;
    return result;
}

void RoutingGraph::evictIfNeeded(size_t incoming)
{
    // the search holds on to the tile it is in and, while it crosses a border, to the one beside it
    while ((int)_cache.size() >= _maxBlocks || (_maxBytes && _cache.size() > 2 && _bytes + incoming > _maxBytes)) {
        // Find LRU entry
        auto oldest = _cache.begin();
        for (auto it = _cache.begin(); it != _cache.end(); ++it) {
            if (it->second->lruAge < oldest->second->lruAge)
                oldest = it;
        }
        _bytes -= oldest->second->bytes;
        delete oldest->second;
        _cache.erase(oldest);
    }
}

static bool hasRideableEdge(const TileBlock* block, uint32_t node)
{
    uint32_t k = block->nodes[node].firstEdge;
    while (k != RNG_NO_EDGE && k < (uint32_t)block->edges.size()) {
        const RngEdge& e = block->edges[k];
        if (edgeIsRideable(e.flags))
            return true;
        if (e.nextEdge == RNG_LAST_EDGE)
            break;
        k += e.nextEdge;
    }
    return false;
}

uint32_t RoutingGraph::findNearestNode(TileBlock* block, int32_t lon, int32_t lat, bool needEdges)
{
    if (!block || block->nodes.empty())
        return UINT32_MAX;

    uint32_t best = UINT32_MAX;
    int64_t bestDist = std::numeric_limits<int64_t>::max();

    for (uint32_t i = 0; i < (uint32_t)block->nodes.size(); i++) {
        if (needEdges && !hasRideableEdge(block, i))
            continue;
        int64_t dx = (int64_t)block->nodes[i].lon - lon;
        int64_t dy = (int64_t)block->nodes[i].lat - lat;
        int64_t d = dx * dx + dy * dy;
        if (d < bestDist) {
            bestDist = d;
            best = i;
        }
    }
    return best;
}
