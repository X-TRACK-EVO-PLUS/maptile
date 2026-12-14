/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/tile_store.h"
#include "maptile/config.h"
#include "maptile/log.h"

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

bool TileStore::cached(int z, int x, int y) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _cache.count(tileKey(z, x, y)) != 0;
}

bool TileStore::find(int z, int x, int y, std::shared_ptr<const MvtTile>& out)
{
    std::lock_guard<std::mutex> lock(_mutex);
    auto it = _cache.find(tileKey(z, x, y));
    if (it == _cache.end()) {
        return false;
    }
    _lru.splice(_lru.begin(), _lru, it->second.lru);
    out = it->second.tile;
    return true;
}

void TileStore::setLimit(size_t tiles)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _limit = tiles;
    while (_cache.size() > _limit && _lru.size() > 1) {
        _cache.erase(_lru.back());
        _lru.pop_back();
    }
}

void TileStore::clear()
{
    std::lock_guard<std::mutex> lock(_mutex);
    _cache.clear();
    _lru.clear();
}

size_t TileStore::size() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _cache.size();
}

std::shared_ptr<const MvtTile> TileStore::get(int z, int x, int y, bool* decoded)
{
    const uint64_t key = tileKey(z, x, y);
    if (decoded) {
        *decoded = false;
    }
    {
        std::unique_lock<std::mutex> lock(_mutex);
        for (;;) {
            auto it = _cache.find(key);
            if (it != _cache.end()) {
                _lru.splice(_lru.begin(), _lru, it->second.lru);
                return it->second.tile;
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
            if (!decodeMvt(bytes.data(), bytes.size(), *tile)) {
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
    _cache[key] = { tile, _lru.begin() };
    _loading.erase(key);
    while (_cache.size() > _limit && _lru.size() > 1) {
        _cache.erase(_lru.back());
        _lru.pop_back();
    }
    _loaded.notify_all();
    return tile;
}
} // namespace MapTile
