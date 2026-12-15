/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_TIMING_H
#define MAPTILE_TIMING_H
#include <cstdint>

namespace MapTile {
/* A clock for timing the stages of a tile: microseconds, free to wrap (only differences are used). The library has none of its own,
 * so that it needs no system call for it; without one nothing is timed. */
typedef uint32_t (*TimestampFn)();
void setTimestampHandler(TimestampFn fn);
bool hasTimestampHandler();
uint32_t timestampUs(); /* 0 without a handler */

/* The time split of one tile. The code that draws a tile points g_tileTiming at one of these, and each stage adds its time to it;
 * with no pointer set (or no clock) a stage costs one load and a branch. The caller says what it measured, for instance in the
 * log. Not thread safe: only one thread at a time may set it. */
struct TileTiming {
    uint32_t readUs = 0, gunzipUs = 0, decodeUs = 0, layersUs = 0;
    uint32_t waitUs = 0; /* of the program that draws the tile, for the GPU */
    uint32_t bytesIn = 0, bytesRaw = 0; /* 0 when the decoded tile came from the store */
};

extern TileTiming* g_tileTiming;

inline uint32_t segBegin() { return g_tileTiming ? timestampUs() : 0; }

inline void segEnd(uint32_t begin, uint32_t TileTiming::*field)
{
    if (g_tileTiming)
        g_tileTiming->*field += timestampUs() - begin;
}
} // namespace MapTile
#endif // MAPTILE_TIMING_H
