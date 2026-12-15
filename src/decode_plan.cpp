/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/decode_plan.h"
#include "maptile/mvt.h"
#include "maptile/timing.h"
#include <cstring>

namespace MapTile {

namespace {
    struct Fnv {
        uint64_t h = 1469598103934665603ull;

        void mix(const void* p, size_t n)
        {
            const uint8_t* b = (const uint8_t*)p;
            for (size_t i = 0; i < n; i++) {
                h ^= b[i];
                h *= 1099511628211ull;
            }
        }

        void mix(const std::string& s)
        {
            mix(s.data(), s.size());
            const char sep = 0;
            mix(&sep, 1);
        }
    };

    constexpr uint8_t bit(MvtFeature::Type t) { return (uint8_t)(1u << t); }
}

const DecodePlan::Layer* DecodePlan::find(const char* name, size_t n) const
{
    for (const Layer& l : layers)
        if (l.name.size() == n && std::memcmp(l.name.data(), name, n) == 0)
            return &l;
    return nullptr;
}

std::shared_ptr<const DecodePlan> DecodePlan::build(const Style& style, float zoomLo, float zoomHi)
{
    auto plan = std::make_shared<DecodePlan>();
    auto add = [&](const std::string& source, const Filter& filter, uint8_t types, const std::string& field) {
        Layer* layer = nullptr;
        for (Layer& l : plan->layers)
            if (l.name == source)
                layer = &l;
        if (!layer) {
            plan->layers.push_back({ source, {} });
            layer = &plan->layers.back();
        }
        layer->uses.push_back({ filter, types, field });
    };
    /* the same tests as MapRenderer::drawLayer() and drawLabels() make before they look at a feature */
    for (const StyleLayer& l : style.layers()) {
        if (!(l.minZoom < zoomHi && l.maxZoom > zoomLo))
            continue;
        const uint8_t types = l.kind == StyleLayer::LINE ? (uint8_t)(bit(MvtFeature::LINE) | bit(MvtFeature::POLYGON)) : bit(MvtFeature::POLYGON);
        add(l.source, l.filter, types, std::string());
    }
    for (const StyleLabel& l : style.labels()) {
        if (!(l.minZoom < zoomHi && l.maxZoom > zoomLo))
            continue;
        add(l.source, l.filter, (uint8_t)(bit(MvtFeature::POINT) | bit(MvtFeature::LINE) | bit(MvtFeature::POLYGON)), l.iconOnly ? std::string() : l.field);
    }
    Fnv f;
    for (const Layer& l : plan->layers) {
        f.mix(l.name);
        for (const Use& u : l.uses) {
            f.mix(&u.types, 1);
            f.mix(u.field);
            for (const Filter::Term& t : u.filter.terms) {
                f.mix(t.key);
                f.mix(&t.negate, 1);
                for (const std::string& v : t.values)
                    f.mix(v);
            }
            const char end = 1;
            f.mix(&end, 1);
        }
    }
    plan->id = f.h | 1; /* 0 is a tile decoded without a plan */
    return plan;
}

} // namespace MapTile
