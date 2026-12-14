#ifndef TEST_TILE_BUILDER_H
#define TEST_TILE_BUILDER_H
#include "pb.h"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/*
 * Tiles written by hand, for the tests that need a map of known shape: the layers, their features (a point, a line or a ring, at
 * places given in tile units, 4096 to a tile) and the properties of them. What the decoder makes of it is what the renderer draws.
 */
namespace tb {

struct Feature {
    uint32_t type = 0; /* 1 point, 2 line, 3 polygon, 0 none of them */
    std::vector<uint64_t> geometry; /* the words of the command stream */
    std::vector<std::pair<int, int>> tags; /* (index of the key, index of the value) */
    Feature() = default;

    Feature(uint32_t type_, std::vector<uint64_t> geometry_, std::vector<std::pair<int, int>> tags_)
        : type(type_)
        , geometry(std::move(geometry_))
        , tags(std::move(tags_))
    {
    }
};

struct Layer {
    std::string name;
    std::vector<std::string> keys, values;
    std::vector<Feature> features;
    uint32_t extent = 4096;
};

struct XY {
    int x, y;
};

/* The words of the commands that draw `points`: a move to the first, a line to each of the others and, for a ring, a close */
inline std::vector<uint64_t> path(const std::vector<XY>& points, bool ring)
{
    std::vector<uint64_t> w;
    if (points.empty())
        return w;
    w.push_back(1 | (1 << 3));
    w.push_back(pb::zigzag(points[0].x));
    w.push_back(pb::zigzag(points[0].y));
    if (points.size() > 1) {
        w.push_back(2 | (uint64_t)((points.size() - 1) << 3));
        for (size_t i = 1; i < points.size(); i++) {
            w.push_back(pb::zigzag(points[i].x - points[i - 1].x));
            w.push_back(pb::zigzag(points[i].y - points[i - 1].y));
        }
    }
    if (ring)
        w.push_back(7 | (1 << 3));
    return w;
}

inline Feature point(int x, int y, std::vector<std::pair<int, int>> tags = {})
{
    return { 1, path({ { x, y } }, false), std::move(tags) };
}

inline Feature line(const std::vector<XY>& points, std::vector<std::pair<int, int>> tags = {})
{
    return { 2, path(points, false), std::move(tags) };
}

inline Feature polygon(const std::vector<XY>& ring, std::vector<std::pair<int, int>> tags = {})
{
    return { 3, path(ring, true), std::move(tags) };
}

/* A feature of a type that is none of the three, with a geometry that a decoder keeps all the same */
inline Feature unknown(const std::vector<XY>& points)
{
    return { 0, path(points, false), {} };
}

inline std::vector<uint8_t> tile(const std::vector<Layer>& layers)
{
    pb::Pb t;
    for (const Layer& l : layers) {
        pb::Pb layer;
        layer.text(1, l.name);
        for (const Feature& f : l.features) {
            pb::Pb feature, tags, geometry;
            for (const auto& kv : f.tags)
                tags.varint((uint64_t)kv.first).varint((uint64_t)kv.second);
            for (uint64_t w : f.geometry)
                geometry.varint(w);
            if (!f.tags.empty())
                feature.bytes(2, tags.b);
            feature.number(3, f.type).bytes(4, geometry.b);
            layer.bytes(2, feature.b);
        }
        for (const std::string& k : l.keys)
            layer.text(3, k);
        for (const std::string& v : l.values)
            layer.bytes(4, pb::Pb().text(1, v).b);
        layer.number(5, l.extent);
        t.bytes(3, layer.b);
    }
    return t.b;
}

}

#endif // TEST_TILE_BUILDER_H
