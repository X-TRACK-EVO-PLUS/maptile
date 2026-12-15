/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_DECODE_PLAN_H
#define MAPTILE_DECODE_PLAN_H
#include "maptile/style.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace MapTile {

/*
 * What a style reads of a tile, for a range of zooms: the decoder keeps only the layers and features that some style layer
 * or label would draw in that range. A feature nothing reads costs nothing to decode and is never scanned again.
 */
struct DecodePlan {
    struct Use {
        Filter filter;
        uint8_t types; /* bit i set: MvtFeature::Type i is read */
        std::string field; /* labels: the feature must have a non-empty value here */
    };

    struct Layer {
        std::string name;
        std::vector<Use> uses;
    };

    uint64_t id = 0; /* what a decoded tile was decoded for; a tile is reused only for the same id */
    std::vector<Layer> layers;
    const Layer* find(const char* name, size_t n) const;

    /* The plan for drawing at any zoom in [zoomLo, zoomHi) */
    static std::shared_ptr<const DecodePlan> build(const Style& style, float zoomLo, float zoomHi);
};

} // namespace MapTile
#endif // MAPTILE_DECODE_PLAN_H
