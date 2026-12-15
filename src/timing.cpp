/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/timing.h"

namespace MapTile {
namespace {
    TimestampFn g_timestamp = nullptr;
}

TileTiming* g_tileTiming = nullptr;

void setTimestampHandler(TimestampFn fn) { g_timestamp = fn; }

bool hasTimestampHandler() { return g_timestamp != nullptr; }

uint32_t timestampUs() { return g_timestamp ? g_timestamp() : 0; }
} // namespace MapTile
