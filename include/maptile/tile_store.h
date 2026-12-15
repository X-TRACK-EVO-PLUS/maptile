/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_TILE_STORE_H
#define MAPTILE_TILE_STORE_H
#include "maptile/decode_plan.h"
#include "maptile/mvt.h"
#include "maptile/tile_source.h"
#include <condition_variable>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>

namespace MapTile {
/*
 * The decoded tiles of a source that were used last: what a renderer asks for, kept so that the next frame does not read and
 * decode the tile again. Any number of threads may ask at once; a tile that two of them want is read and decoded by one while
 * the other waits for it. The tiles it hands out never change, so they can be drawn from on any thread.
 */
class TileStore {
public:
    explicit TileStore(TileSource& source, size_t limit = 48);
    /* The tile, or null if the source has none (or it is damaged). `decoded` tells whether it was read from the source now. */
    std::shared_ptr<const MvtTile> get(int z, int x, int y, bool* decoded = nullptr, const DecodePlan* plan = nullptr);
    /* Whether get() would answer at once. A tile is kept for the plan it was decoded with (none: all of it); asked for with
     * another, it is decoded again. */
    bool cached(int z, int x, int y, const DecodePlan* plan = nullptr) const;
    /* The tile if it is kept (`out`, null when the source has none) and true; false, and nothing read, if it is not: for
     * a thread that must not wait. cached() then get() could find it gone in between, read by another thread. */
    bool find(int z, int x, int y, std::shared_ptr<const MvtTile>& out, const DecodePlan* plan = nullptr);
    void setLimit(size_t tiles);
    /* Also keep the decoded tiles under this many bytes (0, the start, is no limit): a tile is a few tens of KB to a few hundred, so
     * a count of tiles is no measure of memory. The tiles used last are kept; the one that was just read is always kept. */
    void setByteLimit(size_t bytes);
    /* What the kept tiles take (MvtTile::memoryBytes of each) */
    size_t bytes() const;
    void clear();
    size_t size() const;

    int minZoom() const { return _source.minZoom(); }

    int maxZoom() const { return _source.maxZoom(); }

private:
    struct Entry {
        std::shared_ptr<const MvtTile> tile; /* null: not available */
        uint64_t plan = 0; /* DecodePlan::id it was decoded with */
        std::list<uint64_t>::iterator lru;
        size_t bytes = 0;
    };

    TileSource& _source;
    mutable std::mutex _mutex; /* the cache, its order, the tiles being read */
    std::condition_variable _loaded;
    std::map<uint64_t, Entry> _cache;
    std::list<uint64_t> _lru;
    std::set<uint64_t> _loading;
    /* Drops the tiles used longest ago while there are too many, or they take too much; the one that is newest stays. _mutex is held. */
    void trim();
    size_t _limit;
    size_t _byteLimit = 0;
    size_t _bytes = 0;
    std::mutex _sourceMutex; /* a source is read by one thread at a time */
};
} // namespace MapTile
#endif
