/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace MapTile {

namespace {
    const char* const HEIGHT_KEYS[] = { "height", "render_height", "building:height" };
    const char* const LEVEL_KEYS[] = { "levels", "building:levels" };
    constexpr float METRES_PER_LEVEL = 3.2f;
    /* The buildings of a tile are not raised beyond what a pixel of them can hold: a footprint of a few metres is a shed */
    constexpr float SHED_AREA_M2 = 30.0f;
    constexpr float SHED_HEIGHT_M = 3.0f;
    constexpr float SYNTH_BASE_M = 6.0f, SYNTH_SPREAD_M = 36.0f;
    /* How far outside the view a building may be and still lean into it */
    constexpr float VIEW_PAD_PX = 80.0f;
    /* Where the light is, on the screen: up and to the left */
    constexpr float LIGHT_X = -0.5f, LIGHT_Y = -0.866f;

    uint32_t mix(uint32_t a, uint32_t b, uint32_t c)
    {
        uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu ^ (c + 0x165667B1u) * 0xC2B2AE35u;
        h ^= h >> 15;
        h *= 0x2C1B3C6Du;
        h ^= h >> 12;
        return h;
    }

    float numberOf(const MvtValue& v)
    {
        if (v.kind == MvtValue::NUMBER)
            return (float)v.number;
        if (v.kind == MvtValue::STRING)
            return (float)std::atof(v.text.c_str());
        return 0.0f;
    }

    /* The height in metres that the tile gives the building; 0 if it gives none */
    float heightOf(const MvtLayer& layer, const MvtFeature& f, const int heightKeys[3], const int levelKeys[2])
    {
        for (int i = 0; i < 3; i++) {
            const int v = heightKeys[i] >= 0 ? layer.valueOf(f, heightKeys[i]) : -1;
            if (v >= 0 && numberOf(layer.values[(size_t)v]) > 0)
                return numberOf(layer.values[(size_t)v]);
        }
        for (int i = 0; i < 2; i++) {
            const int v = levelKeys[i] >= 0 ? layer.valueOf(f, levelKeys[i]) : -1;
            if (v >= 0 && numberOf(layer.values[(size_t)v]) > 0)
                return numberOf(layer.values[(size_t)v]) * METRES_PER_LEVEL;
        }
        return 0.0f;
    }

    /* A height for a building that has none: mostly low, a few tall, and the same one every time the building is drawn */
    float syntheticHeight(uint32_t seed, float areaM2)
    {
        if (areaM2 < SHED_AREA_M2)
            return SHED_HEIGHT_M;
        const float u = (float)(seed & 0xFFFF) / 65535.0f;
        return SYNTH_BASE_M + SYNTH_SPREAD_M * u * u;
    }

    Color shade(const Color& c, float k) { return { (uint8_t)std::min(255.0f, c.r * k), (uint8_t)std::min(255.0f, c.g * k), (uint8_t)std::min(255.0f, c.b * k), c.a }; }

    /* What a batch held, to cut it back to when a building turns out not to be drawable half way */
    struct Mark {
        size_t pts, rings;
    };

    Mark markOf(const PathBatch& b) { return { b.pts.size(), b.ends.size() }; }

    void cutBack(PathBatch& b, const Mark& m)
    {
        b.pts.resize(m.pts);
        b.ends.resize(m.rings);
        b.closed.resize(m.rings);
    }

    /* A quad as a closed ring of the one winding, whichever way its corners were given */
    void addQuad(PathBatch& batch, Vec2 a, Vec2 b, Vec2 c, Vec2 d)
    {
        const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y) + (c.x - a.x) * (d.y - a.y) - (d.x - a.x) * (c.y - a.y);
        batch.begin();
        if (area >= 0) {
            batch.add(a);
            batch.add(b);
            batch.add(c);
            batch.add(d);
        } else {
            batch.add(d);
            batch.add(c);
            batch.add(b);
            batch.add(a);
        }
        batch.end(true);
    }
}

void MapRenderer::drawBuildings(Canvas& canvas, const Camera& cam, const BuildingOptions& opt)
{
    _buildingStats = BuildingStats();
    const Tilt tilt = cam.tilt();
    if (!tilt.tilted() || cam.zoom < opt.minZoom)
        return;

    Color base { 0xd9, 0xd0, 0xc9 };
    for (const StyleLayer& l : _style.layers()) {
        if (l.source == "buildings") {
            base = l.color.value;
            break;
        }
    }
    base.a = ALPHA_OPAQUE;

    /* the tiles of the source that the view shows: at the last level of the source one is a part of a tile, drawn larger */
    const int level = displayLevel(cam.zoom);
    const int zs = std::min(level, _store->maxZoom());
    const int d = level - zs;
    const int dataLevel = std::min(std::max(level, _store->minZoom()), _store->maxZoom());
    const DecodePlan* plan = opt.pruneDecode ? planForLevel(dataLevel) : nullptr;

    struct Source {
        std::shared_ptr<const MvtTile> tile;
        const MvtLayer* layer;
        float ux, uy, k; /* the top left corner of the tile from the centre, and the pixels of a unit of its grid */
        int x, y;
        int heightKeys[3];
        int levelKeys[2];
    };

    std::vector<Source> sources;
    for (const TileRef& t : visibleTiles(cam)) {
        const int sx = t.x >> d, sy = t.y >> d;
        bool seen = false;
        for (const Source& s : sources)
            seen |= s.x == sx && s.y == sy;
        if (seen)
            continue;
        std::shared_ptr<const MvtTile> tile;
        if (!_store->find(zs, sx, sy, tile, plan) || !tile)
            continue;
        const MvtLayer* ml = tile->find("buildings");
        if (!ml || ml->features.empty())
            continue;
        const TileRef r = tileRef(cam, zs, sx, sy);
        Source s { tile, ml, (float)r.ux, (float)r.uy, r.scale * (float)TILE_PIXELS / (float)ml->extent, sx, sy, { -1, -1, -1 }, { -1, -1 } };
        for (int i = 0; i < 3; i++)
            s.heightKeys[i] = ml->keyIndex(HEIGHT_KEYS[i]);
        for (int i = 0; i < 2; i++)
            s.levelKeys[i] = ml->keyIndex(LEVEL_KEYS[i]);
        sources.push_back(std::move(s));
    }
    _buildingStats.tiles = (int)sources.size();

    /* the buildings that may be seen, the nearest ones first */
    const Matrix rot = Matrix::rotate(-cam.bearing);
    const float farY = -opt.farFrac * cam.viewH;

    struct Candidate {
        size_t source, feature;
        float depth;
    };

    std::vector<Candidate> cands;
    for (size_t si = 0; si < sources.size(); si++) {
        const Source& s = sources[si];
        for (size_t fi = 0; fi < s.layer->features.size(); fi++) {
            const MvtFeature& f = s.layer->features[fi];
            if (f.type != MvtFeature::POLYGON || f.partN == 0)
                continue;
            const Vec2 c[4] = { rot.apply({ s.ux + f.minX * s.k, s.uy + f.minY * s.k }), rot.apply({ s.ux + f.maxX * s.k, s.uy + f.minY * s.k }),
                rot.apply({ s.ux + f.maxX * s.k, s.uy + f.maxY * s.k }), rot.apply({ s.ux + f.minX * s.k, s.uy + f.maxY * s.k }) };
            float x0 = c[0].x, x1 = c[0].x, y0 = c[0].y, y1 = c[0].y;
            for (int i = 1; i < 4; i++) {
                x0 = std::min(x0, c[i].x);
                x1 = std::max(x1, c[i].x);
                y0 = std::min(y0, c[i].y);
                y1 = std::max(y1, c[i].y);
            }
            if (y1 < farY || std::max(x1 - x0, y1 - y0) < opt.minPixels)
                continue;
            const Vec2 mid { (x0 + x1) / 2, (y0 + y1) / 2 };
            Vec2 on;
            if (!tilt.project(mid, on))
                continue;
            const float sx = cam.anchor.x + on.x, sy = cam.anchor.y + on.y;
            if (sx < -VIEW_PAD_PX || sx > cam.viewW + VIEW_PAD_PX || sy < -VIEW_PAD_PX || sy > cam.viewH + VIEW_PAD_PX)
                continue;
            cands.push_back({ si, fi, tilt.depthAt(mid.y) });
        }
    }
    _buildingStats.candidates = (int)cands.size();
    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.depth < b.depth; });
    if ((int)cands.size() > opt.maxBuildings)
        cands.resize((size_t)opt.maxBuildings);

    const float metresPerPixel = (float)cam.metresPerPixel();
    const Vec2 eye = tilt.eyeOnGround();
    const Color roofColor { (uint8_t)(base.r + (255 - base.r) / 5), (uint8_t)(base.g + (255 - base.g) / 5), (uint8_t)(base.b + (255 - base.b) / 5) };
    const Color litWall = shade(base, 0.88f), darkWall = shade(base, opt.wallShades > 1 ? 0.68f : 0.88f);
    PathBatch roof, lit, dark;
    std::vector<Vec2> groundPts, topPts;

    struct Ring {
        size_t from, count;
    };

    std::vector<Ring> rings;
    std::vector<Vec2> pts;
    int inGroup = 0;
    /* the walls of a group, then its roofs, so that the roof of a building of the group is over the walls of the ones behind it */
    auto flush = [&]() {
        if (!dark.empty()) {
            canvas.fill(dark, darkWall);
            _buildingStats.fills++;
        }
        if (!lit.empty()) {
            canvas.fill(lit, litWall);
            _buildingStats.fills++;
        }
        if (!roof.empty()) {
            canvas.fill(roof, roofColor);
            _buildingStats.fills++;
        }
        roof.clear();
        lit.clear();
        dark.clear();
        inGroup = 0;
    };
    /* the farthest first, so that a near building covers a far one */
    for (size_t ci = cands.size(); ci-- > 0;) {
        const Source& s = sources[cands[ci].source];
        const MvtFeature& f = s.layer->features[cands[ci].feature];
        /* the rings of the footprint, in the flat view from the centre, and the area that the outer ones cover */
        rings.clear();
        pts.clear();
        float unitsArea = 0;
        for (uint32_t p = f.part0; p < f.part0 + f.partN; p++) {
            const uint32_t b = s.layer->partBegin(p), e = s.layer->partEnd(p);
            const size_t from = pts.size();
            float twice = 0;
            for (uint32_t i = b; i < e; i++) {
                const MvtPoint& q = s.layer->points[i];
                const MvtPoint& n = s.layer->points[i + 1 < e ? i + 1 : b];
                twice += (float)q.x * (float)n.y - (float)n.x * (float)q.y;
                pts.push_back(rot.apply({ s.ux + q.x * s.k, s.uy + q.y * s.k }));
            }
            if (twice > 0)
                unitsArea += twice / 2;
            size_t count = pts.size() - from;
            /* a ring whose last point is the first does not need it twice */
            if (count > 1 && pts[from].x == pts.back().x && pts[from].y == pts.back().y) {
                pts.pop_back();
                count--;
            }
            if (count >= 3)
                rings.push_back({ from, count });
        }
        if (rings.empty())
            continue;
        float metres = heightOf(*s.layer, f, s.heightKeys, s.levelKeys);
        if (metres <= 0) {
            if (!opt.synthetic)
                continue;
            const float metresPerUnit = metresPerPixel * s.k;
            metres = syntheticHeight(mix((uint32_t)s.x, (uint32_t)s.y, (uint32_t)cands[ci].feature), unitsArea * metresPerUnit * metresPerUnit);
        }
        const float height = metres / metresPerPixel * opt.heightScale;

        const Mark roofMark = markOf(roof), litMark = markOf(lit), darkMark = markOf(dark);
        bool placed = true;
        int walls = 0;
        for (const Ring& r : rings) {
            groundPts.assign(r.count, Vec2());
            topPts.assign(r.count, Vec2());
            for (size_t i = 0; i < r.count && placed; i++) {
                const Vec2 p = pts[r.from + i];
                Vec2 g, t;
                placed = tilt.project(p, g) && tilt.project(p, height, t);
                groundPts[i] = { cam.anchor.x + g.x, cam.anchor.y + g.y };
                topPts[i] = { cam.anchor.x + t.x, cam.anchor.y + t.y };
            }
            if (!placed)
                break;
            roof.begin();
            for (const Vec2& t : topPts)
                roof.add(t);
            roof.end(true);
            for (size_t i = 0; i < r.count; i++) {
                const size_t j = i + 1 < r.count ? i + 1 : 0;
                const Vec2 a = pts[r.from + i], b = pts[r.from + j];
                /* the side of the solid, whatever the ring is: rings of the outline go clockwise and holes the other way */
                const Vec2 n { b.y - a.y, -(b.x - a.x) };
                const float len = std::hypot(n.x, n.y);
                if (len <= 0)
                    continue;
                const float seen = n.x * (eye.x - (a.x + b.x) / 2) + n.y * (eye.y - (a.y + b.y) / 2);
                if (seen <= 0)
                    continue;
                const bool toLight = (n.x * LIGHT_X + n.y * LIGHT_Y) / len > 0;
                addQuad(toLight || opt.wallShades < 2 ? lit : dark, groundPts[i], groundPts[j], topPts[j], topPts[i]);
                walls++;
            }
        }
        if (!placed) {
            cutBack(roof, roofMark);
            cutBack(lit, litMark);
            cutBack(dark, darkMark);
            continue;
        }
        _buildingStats.walls += walls;
        _buildingStats.drawn++;
        if (++inGroup >= std::max(1, opt.groupSize))
            flush();
    }
    flush();
}

} // namespace MapTile
