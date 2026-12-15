/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/tile_source.h"
#include "maptile/log.h"
#include "maptile/timing.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef MAPTILE_WITH_ZLIB
#include <zlib.h>
#endif
#ifdef MAPTILE_WITH_SQLITE
#include <sqlite3.h>
#endif

namespace MapTile {
namespace {
    /// The window of zlib that reads gzip: 15 bits, plus 16 to say "gzip header"
    const int GZIP_WINDOW_BITS = 16 + 15;
    /// The first two bytes of a gzip stream (RFC 1952)
    /// The bytes that are inflated in one turn, on the stack
    const size_t INFLATE_CHUNK_BYTES = 16 * 1024;
    const uint8_t GZIP_ID1 = 0x1f, GZIP_ID2 = 0x8b;
#ifdef MAPTILE_WITH_SQLITE
    /// The deepest zoom that a tile pyramid has (the tile x and y of a level 30 fill 30 bits)
    const long MAX_ZOOM_LEVEL = 30;

    /// The zoom that the metadata of an MBTiles file gives, when it is a number in range; otherwise `zoom` is left as it is
    void readZoom(const char* name, const std::string& text, int& zoom)
    {
        if (text.empty())
            return;
        char* end = nullptr;
        const long v = std::strtol(text.c_str(), &end, 10);
        if (end == text.c_str() || *end != '\0' || v < 0 || v > MAX_ZOOM_LEVEL) {
            MAPTILE_LOGW("mbtiles: the metadata %s is \"%s\", which is not a zoom level; %d is kept", name, text.c_str(), zoom);
            return;
        }
        zoom = (int)v;
    }
#endif
}

bool gunzipMaybe(const uint8_t* src, size_t size, std::vector<uint8_t>& dst)
{
    dst.clear();
    bool gz = size > 2 && src[0] == GZIP_ID1 && src[1] == GZIP_ID2;
    if (!gz) {
        dst.assign(src, src + size);
        return true;
    }
#ifdef MAPTILE_WITH_ZLIB
    z_stream zs;
    std::memset(&zs, 0, sizeof zs);
    if (inflateInit2(&zs, GZIP_WINDOW_BITS) != Z_OK) {
        MAPTILE_LOGE("gunzip: inflateInit2 failed (out of memory)");
        return false;
    }
    zs.next_in = (Bytef*)src;
    zs.avail_in = (uInt)size;
    uint8_t buf[INFLATE_CHUNK_BYTES];
    int rc;
    do {
        zs.next_out = buf;
        zs.avail_out = sizeof buf;
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            MAPTILE_LOGE("gunzip: inflate failed: code %d (%s)", rc, zs.msg ? zs.msg : "no message");
            inflateEnd(&zs);
            dst.clear();
            return false;
        }
        if (dst.size() + (sizeof buf - zs.avail_out) > MAX_TILE_BYTES) {
            MAPTILE_LOGE("gunzip: the tile is over %u bytes unpacked", (unsigned)MAX_TILE_BYTES);
            inflateEnd(&zs);
            dst.clear();
            return false;
        }
        dst.insert(dst.end(), buf, buf + (sizeof buf - zs.avail_out));
    } while (rc != Z_STREAM_END);
    if (inflateEnd(&zs) != Z_OK) {
        /* the data is complete (Z_STREAM_END); only the release of the state went wrong */
        MAPTILE_LOGW("gunzip: inflateEnd failed");
    }
    return true;
#else
    MAPTILE_LOGE("gunzip: a gzip tile, and the library was built without zlib");
    return false;
#endif
}

DirectorySource::DirectorySource(const std::string& pattern, int minZ, int maxZ)
    : _pattern(pattern)
    , _minZoom(minZ)
    , _maxZoom(maxZ)
{
}

bool DirectorySource::getTile(int z, int x, int y, std::vector<uint8_t>& out)
{
    char path[512];
    const int pathLen = std::snprintf(path, sizeof path, _pattern.c_str(), z, x, y);
    if (pathLen < 0 || (size_t)pathLen >= sizeof path) {
        MAPTILE_LOGE("tile %d/%d/%d: the path does not fit in %u bytes", z, x, y, (unsigned)sizeof path);
        return false;
    }
    const uint32_t tRead = segBegin();
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        segEnd(tRead, &TileTiming::readUs);
        /* a tile that is not there is normal (the map has holes); anything else is the system refusing */
        if (errno != ENOENT && errno != ENOTDIR)
            MAPTILE_LOGE("tile %s: cannot open: %s", path, std::strerror(errno));
        return false;
    }
    long n = -1;
    if (std::fseek(f, 0, SEEK_END) == 0)
        n = std::ftell(f);
    if (n < 0 || std::fseek(f, 0, SEEK_SET) != 0) {
        MAPTILE_LOGE("tile %s: cannot get the size: %s", path, std::strerror(errno));
        std::fclose(f);
        return false;
    }
    if (n == 0 || (unsigned long)n > MAX_TILE_BYTES) {
        MAPTILE_LOGE("tile %s: %ld bytes is not a tile", path, n);
        std::fclose(f);
        return false;
    }
    std::vector<uint8_t> raw((size_t)n);
    const bool ok = std::fread(raw.data(), 1, raw.size(), f) == raw.size();
    if (!ok)
        MAPTILE_LOGE("tile %s: read failed: %s", path, std::ferror(f) ? std::strerror(errno) : "the file is cut short");
    if (std::fclose(f) != 0)
        MAPTILE_LOGW("tile %s: close failed: %s", path, std::strerror(errno));
    segEnd(tRead, &TileTiming::readUs);
    const uint32_t tGunzip = segBegin();
    const uint32_t bytesIn = (uint32_t)raw.size();
    const bool got = ok && gunzipMaybe(raw.data(), raw.size(), out);
    segEnd(tGunzip, &TileTiming::gunzipUs);
    if (g_tileTiming) {
        g_tileTiming->bytesIn = bytesIn;
        g_tileTiming->bytesRaw = (uint32_t)out.size();
    }
    return got;
}

bool LayeredSource::getTile(int z, int x, int y, std::vector<uint8_t>& out)
{
    if (z >= _detail.minZoom() && z <= _detail.maxZoom() && _detail.getTile(z, x, y, out))
        return true;
    return _overview && z >= _overview->minZoom() && z <= _overview->maxZoom() && _overview->getTile(z, x, y, out);
}

int LayeredSource::minZoom() const
{
    return _overview ? std::min(_detail.minZoom(), _overview->minZoom()) : _detail.minZoom();
}

int LayeredSource::maxZoom() const
{
    return _overview ? std::max(_detail.maxZoom(), _overview->maxZoom()) : _detail.maxZoom();
}

#ifdef MAPTILE_WITH_SQLITE

MBTilesSource::MBTilesSource() = default;

MBTilesSource::~MBTilesSource() { close(); }

bool MBTilesSource::available() { return true; }

bool MBTilesSource::open(const char* path)
{
    close();
    const int rc = sqlite3_open_v2(path, &_db, SQLITE_OPEN_READONLY, nullptr);
    if (rc != SQLITE_OK) {
        MAPTILE_LOGE("mbtiles %s: cannot open: %s", path, _db ? sqlite3_errmsg(_db) : sqlite3_errstr(rc));
        close();
        return false;
    }
    const std::string lo = metadata("minzoom"), hi = metadata("maxzoom");
    readZoom("minzoom", lo, _minZoom);
    readZoom("maxzoom", hi, _maxZoom);
    return true;
}

void MBTilesSource::close()
{
    if (_db) {
        const int rc = sqlite3_close(_db);
        if (rc != SQLITE_OK)
            MAPTILE_LOGW("mbtiles: close failed: %s", sqlite3_errstr(rc));
    }
    _db = nullptr;
}

std::string MBTilesSource::metadata(const std::string& key)
{
    std::string value;
    sqlite3_stmt* st = nullptr;
    if (_db && sqlite3_prepare_v2(_db, "SELECT value FROM metadata WHERE name=?", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_bind_text(st, 1, key.c_str(), -1, SQLITE_STATIC) != SQLITE_OK) {
            MAPTILE_LOGE("mbtiles: metadata \"%s\": bind failed: %s", key.c_str(), sqlite3_errmsg(_db));
        } else {
            const int rc = sqlite3_step(st);
            if (rc == SQLITE_ROW) {
                const unsigned char* t = sqlite3_column_text(st, 0);
                if (t)
                    value = (const char*)t;
            } else if (rc != SQLITE_DONE) {
                MAPTILE_LOGE("mbtiles: metadata \"%s\": %s", key.c_str(), sqlite3_errmsg(_db));
            }
        }
    }
    if (st)
        sqlite3_finalize(st);
    return value;
}

bool MBTilesSource::getTile(int z, int x, int y, std::vector<uint8_t>& out)
{
    if (!_db)
        return false;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(_db, "SELECT tile_data FROM tiles WHERE zoom_level=? AND tile_column=? AND tile_row=?", -1, &st,
            nullptr)
        != SQLITE_OK) {
        MAPTILE_LOGE("mbtiles: cannot prepare the query: %s", sqlite3_errmsg(_db));
        return false;
    }
    bool ok = false;
    /* MBTiles rows are TMS */
    if (sqlite3_bind_int(st, 1, z) != SQLITE_OK || sqlite3_bind_int(st, 2, x) != SQLITE_OK
        || sqlite3_bind_int(st, 3, (1 << z) - 1 - y) != SQLITE_OK) {
        MAPTILE_LOGE("mbtiles: tile %d/%d/%d: bind failed: %s", z, x, y, sqlite3_errmsg(_db));
    } else {
        const int rc = sqlite3_step(st);
        if (rc == SQLITE_ROW) {
            const void* blob = sqlite3_column_blob(st, 0);
            const int n = sqlite3_column_bytes(st, 0);
            ok = blob && n > 0 && (unsigned long)n <= MAX_TILE_BYTES && gunzipMaybe((const uint8_t*)blob, (size_t)n, out);
        } else if (rc != SQLITE_DONE) {
            /* DONE is a tile that is not in the file: normal */
            MAPTILE_LOGE("mbtiles: tile %d/%d/%d: %s", z, x, y, sqlite3_errmsg(_db));
        }
    }
    sqlite3_finalize(st);
    return ok;
}
#else

MBTilesSource::MBTilesSource() = default;
MBTilesSource::~MBTilesSource() = default;

bool MBTilesSource::available() { return false; }

bool MBTilesSource::open(const char*) { return false; }

void MBTilesSource::close() { }

bool MBTilesSource::getTile(int, int, int, std::vector<uint8_t>&) { return false; }

std::string MBTilesSource::metadata(const std::string&) { return std::string(); }

#endif

} // namespace MapTile
