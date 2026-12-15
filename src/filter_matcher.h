/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_FILTER_MATCHER_H
#define MAPTILE_FILTER_MATCHER_H
#include "maptile/mvt.h"
#include "maptile/style.h"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace MapTile {

/* A style filter bound to one tile layer: each value of the layer is
 * tested once, so matching a feature is a few array lookups. */
struct FilterMatcher {
    struct Term {
        int key;
        bool negate;
        std::vector<uint8_t> ok; /* per value index */
    };

    std::vector<Term> terms;
    bool impossible = false;

    FilterMatcher(const MvtLayer& layer, const Filter& filter)
    {
        for (const auto& t : filter.terms) {
            int key = layer.keyIndex(t.key.c_str());
            if (key < 0) {
                if (!t.negate)
                    impossible = true; /* nothing here has this property */
                continue;
            }
            Term term { key, t.negate, std::vector<uint8_t>(layer.values.size(), 0) };
            for (size_t i = 0; i < layer.values.size(); i++)
                term.ok[i] = std::find(t.values.begin(), t.values.end(), layer.values[i].text) != t.values.end();
            terms.push_back(std::move(term));
        }
    }

    /* `tags`: n pairs of (key, value) indices, as MvtLayer::tags holds them */
    bool matches(const uint16_t* tags, uint32_t n) const
    {
        for (const auto& t : terms) {
            int v = -1;
            for (uint32_t i = 0; i < n; i++) {
                if (tags[i * 2] == t.key) {
                    v = tags[i * 2 + 1];
                    break;
                }
            }
            bool in = v >= 0 && t.ok[v];
            if (in == t.negate)
                return false;
        }
        return true;
    }

    bool operator()(const MvtLayer& layer, const MvtFeature& f) const
    {
        return matches(layer.tags.data() + (size_t)f.tag0 * 2, f.tagN);
    }
};

} // namespace MapTile

#endif // MAPTILE_FILTER_MATCHER_H
