/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/tile_store.h"
#include "maptile/config.h"
#include "maptile/log.h"
#include "maptile/timing.h"

namespace MapTile {
namespace {
    /* The key of a tile: the zoom, x and y in 12, 26 and 26 bits, as the coordinates of a tile of level 26 or less fit them */
    const unsigned KEY_COORD_BITS = 26;

    uint64_t tileKey(int z, int x, int y) { return (uint64_t(z) << (2 * KEY_COORD_BITS)) | (uint64_t(x) << KEY_COORD_BITS) | uint64_t(y); }
}

TileStore::TileStore(TileSource& source, size_t limit)
    : _source(source)
    , _limit(limit)
{
}

bool TileStore::cached(int z, int x, int y, const DecodePlan* plan) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    auto it = _cache.find(tileKey(z, x, y));
    return it != _cache.end() && it->second.plan == (plan ? plan->id : 0);
}

bool TileStore::find(int z, int x, int y, std::shared_ptr<const MvtTile>& out, const DecodePlan* plan)
{
    std::lock_guard<std::mutex> lock(_mutex);
    auto it = _cache.find(tileKey(z, x, y));
    if (it == _cache.end() || it->second.plan != (plan ? plan->id : 0)) {
        return false;
    }
    _lru.splice(_lru.begin(), _lru, it->second.lru);
    out = it->second.tile;
    return true;
}

void TileStore::trim()
{
    while (_lru.size() > 1 && (_cache.size() > _limit || (_byteLimit && _bytes > _byteLimit))) {
        auto last = _cache.find(_lru.back());
        _bytes -= last->second.bytes;
        _cache.erase(last);
        _lru.pop_back();
    }
}

void TileStore::setLimit(size_t tiles)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _limit = tiles;
    trim();
}

void TileStore::setByteLimit(size_t bytes)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _byteLimit = bytes;
    trim();
}

size_t TileStore::bytes() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _bytes;
}

void TileStore::clear()
{
    std::lock_guard<std::mutex> lock(_mutex);
    _cache.clear();
    _lru.clear();
    _bytes = 0;
}

size_t TileStore::size() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _cache.size();
}

std::shared_ptr<const MvtTile> TileStore::get(int z, int x, int y, bool* decoded, const DecodePlan* plan)
{
    const uint64_t key = tileKey(z, x, y);
    const uint64_t planId = plan ? plan->id : 0;
    if (decoded) {
        *decoded = false;
    }
    {
        std::unique_lock<std::mutex> lock(_mutex);
        for (;;) {
            auto it = _cache.find(key);
            if (it != _cache.end() && it->second.plan == planId) {
                _lru.splice(_lru.begin(), _lru, it->second.lru);
                return it->second.tile;
            }
            if (it != _cache.end() && !_loading.count(key)) {
                _bytes -= it->second.bytes;
                _lru.erase(it->second.lru);
                _cache.erase(it);
            }
            if (!_loading.count(key)) {
                break;
            }
            /* another thread is on it */
            _loaded.wait(lock);
        }
        _loading.insert(key);
    }
    std::shared_ptr<MvtTile> tile;
    bool threw = false;
#if MAPTILE_HAS_EXCEPTIONS
    try {
#endif
        std::vector<uint8_t> bytes;
        bool got;
        {
            std::lock_guard<std::mutex> reading(_sourceMutex);
            got = _source.getTile(z, x, y, bytes);
        }
        if (got) {
            tile = std::make_shared<MvtTile>();
            const uint32_t tDecode = segBegin();
            const bool decodedOk = decodeMvt(bytes.data(), bytes.size(), *tile, plan);
            segEnd(tDecode, &TileTiming::decodeUs);
            if (!decodedOk) {
                if (tile->layers.empty()) {
                    MAPTILE_LOGE("tile %d/%d/%d: cannot decode (%u bytes)", z, x, y, (unsigned)bytes.size());
                    tile.reset();
                } else {
                    MAPTILE_LOGW("tile %d/%d/%d: damaged, drawn as far as it reads (%u layers)", z, x, y,
                        (unsigned)tile->layers.size());
                }
            }
        }
#if MAPTILE_HAS_EXCEPTIONS
    } catch (...) {
        threw = true;
    }
#endif
    if (threw) {
        /* The source or the decoder threw (out of memory, a damaged file). The key must not stay in _loading: the threads that wait
         * for this tile would wait for ever. Nothing is kept for it, so that a later frame asks again; this one has no tile. */
        MAPTILE_LOGE("tile %d/%d/%d: an exception while loading it", z, x, y);
        std::lock_guard<std::mutex> lock(_mutex);
        _loading.erase(key);
        _loaded.notify_all();
        return nullptr;
    }
    if (decoded) {
        *decoded = true;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    _lru.push_front(key);
    Entry entry;
    entry.tile = tile;
    entry.plan = planId;
    entry.lru = _lru.begin();
    entry.bytes = tile ? tile->memoryBytes() : 0;
    _bytes += entry.bytes;
    _cache[key] = entry;
    _loading.erase(key);
    trim();
    _loaded.notify_all();
    return tile;
}
} // namespace MapTile
