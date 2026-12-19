/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/renderer.h"
#include "maptile/timing.h"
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
    /* Where the light comes from, on the map: the north-west, so that a wall keeps its shade when the map turns */
    /* where a depth is too small to put a point on the screen, as a part of the distance of the eye */
    constexpr float MIN_DEPTH_RATIO = 1e-3f;
    constexpr float FLOAT_BIG = 1e30f;
    /* a building that has risen less than this is flat, as the bitmap of its tile already shows it */
    constexpr float MIN_GROW = 0.02f;
    /* a building lower than this on the screen is flat, pixels */
    constexpr float MIN_HEIGHT_PX = 1.0f;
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

    const uint32_t t0 = timestampUs();
    /* the same arithmetic as Tilt::project() with the sine and cosine of the pitch taken once: a building has tens of corners to put
     * on the screen twice, and a library sine is the dearest thing in that on a device */
    const float pitchRad = tilt.pitch * (float)DEG_TO_RAD;
    const float sinP = std::sin(pitchRad), cosP = std::cos(pitchRad);
    auto put = [&](Vec2 p, float z, Vec2& out) {
        const float depth = tilt.eye - (p.y * sinP + z * cosP);
        if (depth < tilt.eye * MIN_DEPTH_RATIO)
            return false;
        const float k = tilt.eye / depth;
        out = { p.x * k, (p.y * cosP - z * sinP) * k };
        return true;
    };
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
    const uint32_t t1 = timestampUs();
    _buildingStats.tilesUs = t1 - t0;

    /* the buildings that may be seen, the nearest ones first */
    const Matrix rot = Matrix::rotate(-cam.bearing);
    const float farY = -(opt.farFrac > 0 ? opt.farFrac : cam.tiltFar) * cam.viewH;
    const float growLen = std::max(0.0f, opt.growFrac) * cam.viewH;

    struct Candidate {
        size_t source, feature;
        float depth;
        float y; /* of the middle of the footprint, in the flat view from the centre */
        float grow; /* of the height, 0 to 1 */
    };

    /*
     * A tile holds thousands of buildings and the view a few hundred of them: the ones that are not on the ground that can matter
     * (the width of the far edge, from the far limit to a margin under the near edge) are left out on the bounds of the feature
     * alone, in the units of the tile, before any of them is moved or put on the screen.
     */
    const float widen = (tilt.eye - farY * sinP) / tilt.eye;
    const float halfW = (std::max(cam.anchor.x, cam.viewW - cam.anchor.x) + VIEW_PAD_PX) * widen;
    Vec2 nearEdge;
    const float nearY = tilt.unproject({ 0, cam.viewH - cam.anchor.y + VIEW_PAD_PX }, nearEdge) ? nearEdge.y : 1e9f;
    const Matrix unrot = rot.inverse();
    const Vec2 region[4] = { unrot.apply({ -halfW, farY }), unrot.apply({ halfW, farY }), unrot.apply({ halfW, nearY }), unrot.apply({ -halfW, nearY }) };
    float gx0 = region[0].x, gx1 = region[0].x, gy0 = region[0].y, gy1 = region[0].y;
    for (int i = 1; i < 4; i++) {
        gx0 = std::min(gx0, region[i].x);
        gx1 = std::max(gx1, region[i].x);
        gy0 = std::min(gy0, region[i].y);
        gy1 = std::max(gy1, region[i].y);
    }
    std::vector<Candidate> cands;
    for (size_t si = 0; si < sources.size(); si++) {
        const Source& s = sources[si];
        const float ux0 = (gx0 - s.ux) / s.k, ux1 = (gx1 - s.ux) / s.k, uy0 = (gy0 - s.uy) / s.k, uy1 = (gy1 - s.uy) / s.k;
        for (size_t fi = 0; fi < s.layer->features.size(); fi++) {
            const MvtFeature& f = s.layer->features[fi];
            if (f.maxX < ux0 || f.minX > ux1 || f.maxY < uy0 || f.minY > uy1)
                continue;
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
            if (!put(mid, 0, on))
                continue;
            const float sx = cam.anchor.x + on.x, sy = cam.anchor.y + on.y;
            if (sx < -VIEW_PAD_PX || sx > cam.viewW + VIEW_PAD_PX || sy < -VIEW_PAD_PX || sy > cam.viewH + VIEW_PAD_PX)
                continue;
            if (mid.y < farY)
                continue;
            cands.push_back({ si, fi, tilt.eye - mid.y * sinP, mid.y, 0 });
        }
    }
    _buildingStats.candidates = (int)cands.size();
    auto nearer = [](const Candidate& a, const Candidate& b) { return a.depth < b.depth; };
    /* where the buildings end: the far limit, or nearer where the bound cuts, which is the nearest of those left out */
    float endY = farY;
    if ((int)cands.size() > opt.maxBuildings) {
        std::nth_element(cands.begin(), cands.begin() + opt.maxBuildings, cands.end(), nearer);
        for (size_t i = (size_t)opt.maxBuildings; i < cands.size(); i++)
            endY = std::max(endY, cands[i].y);
        cands.resize((size_t)opt.maxBuildings);
    }
    /* a building rises from the ground as it comes nearer than where they end, so that none comes into sight or goes at once */
    size_t kept = 0;
    for (Candidate& c : cands) {
        const float u = growLen > 0 ? std::min(1.0f, (c.y - endY) / growLen) : 1.0f;
        if (u <= MIN_GROW)
            continue;
        c.grow = u * u * (3 - 2 * u);
        cands[kept++] = c;
    }
    cands.resize(kept);
    std::sort(cands.begin(), cands.end(), nearer);

    const uint32_t t2 = timestampUs();
    _buildingStats.scanUs = t2 - t1;
    const float metresPerPixel = (float)cam.metresPerPixel();
    const Vec2 eye = tilt.eyeOnGround();
    const Vec2 light = rot.apply({ LIGHT_X, LIGHT_Y });
    const Color roofColor { (uint8_t)(base.r + (255 - base.r) / 5), (uint8_t)(base.g + (255 - base.g) / 5), (uint8_t)(base.b + (255 - base.b) / 5) };
    const Color litWall = shade(base, 0.88f), darkWall = shade(base, opt.wallShades > 1 ? 0.68f : 0.88f);
    std::vector<Vec2> groundPts, topPts; /* of all the rings of a building, back to back */

    struct Ring {
        size_t from, count;
    };

    std::vector<Ring> rings;
    std::vector<Vec2> pts;

    /*
     * The buildings go into layers that are drawn one after the other, each as its walls and then its roofs. A layer holds buildings
     * that do not overlap on the screen, so the order in it does not matter; a building goes into the first layer after the last one
     * that holds a building it overlaps, which is farther. The farther of two that overlap is so always drawn first, and there are as
     * many layers as buildings stand one behind the other, not as many as there are buildings.
     */
    std::vector<BuildingLayer>& layers = _buildingLayers;
    size_t layersUsed = 0;
    for (BuildingLayer& l : layers) {
        l.roof.clear();
        l.lit.clear();
        l.dark.clear();
        l.boxes.clear();
    }
    const float tolSq = opt.simplify * opt.simplify;
    const size_t perLayer = (size_t)std::max(1, opt.groupSize);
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
                const Vec2 corner = rot.apply({ s.ux + q.x * s.k, s.uy + q.y * s.k });
                /* a corner nearer to the last than a pixel or so is not seen, and each is two more points of walls and roof */
                if (pts.size() > from) {
                    const float dx = corner.x - pts.back().x, dy = corner.y - pts.back().y;
                    if (dx * dx + dy * dy < tolSq)
                        continue;
                }
                pts.push_back(corner);
            }
            if (twice > 0)
                unitsArea += twice / 2;
            size_t count = pts.size() - from;
            /* a ring whose last point is the first, or next to it, does not need it twice */
            if (count > 1 && (pts[from].x - pts.back().x) * (pts[from].x - pts.back().x) + (pts[from].y - pts.back().y) * (pts[from].y - pts.back().y) < tolSq) {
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
        const float height = metres / metresPerPixel * opt.heightScale * cands[ci].grow;
        if (height < MIN_HEIGHT_PX)
            continue;

        bool placed = true;
        groundPts.resize(pts.size());
        topPts.resize(pts.size());
        Rect box { FLOAT_BIG, FLOAT_BIG, -FLOAT_BIG, -FLOAT_BIG };
        for (size_t i = 0; i < pts.size() && placed; i++) {
            Vec2 g, t;
            placed = put(pts[i], 0, g) && put(pts[i], height, t);
            groundPts[i] = { cam.anchor.x + g.x, cam.anchor.y + g.y };
            topPts[i] = { cam.anchor.x + t.x, cam.anchor.y + t.y };
            box.x0 = std::min(box.x0, std::min(groundPts[i].x, topPts[i].x));
            box.y0 = std::min(box.y0, std::min(groundPts[i].y, topPts[i].y));
            box.x1 = std::max(box.x1, std::max(groundPts[i].x, topPts[i].x));
            box.y1 = std::max(box.y1, std::max(groundPts[i].y, topPts[i].y));
        }
        if (!placed)
            continue;
        size_t li = 0;
        for (size_t l = layersUsed; l-- > 0;) {
            bool hit = false;
            for (const Rect& other : layers[l].boxes)
                hit |= other.intersects(box);
            if (hit) {
                li = l + 1;
                break;
            }
        }
        while (li < layersUsed && layers[li].boxes.size() >= perLayer)
            li++;
        if (li == layersUsed) {
            if (layersUsed == layers.size())
                layers.emplace_back();
            layersUsed++;
        }
        BuildingLayer& layer = layers[li];
        PathBatch &roof = layer.roof, &lit = layer.lit, &dark = layer.dark;
        int walls = 0;
        for (const Ring& r : rings) {
            roof.begin();
            for (size_t i = 0; i < r.count; i++)
                roof.add(topPts[r.from + i]);
            roof.end(true);
            for (size_t i = 0; i < r.count; i++) {
                const size_t a0 = r.from + i, b0 = r.from + (i + 1 < r.count ? i + 1 : 0);
                const Vec2 a = pts[a0], b = pts[b0];
                /* the side of the solid, whatever the ring is: rings of the outline go clockwise and holes the other way */
                const Vec2 n { b.y - a.y, -(b.x - a.x) };
                if (n.x == 0 && n.y == 0)
                    continue;
                const float seen = n.x * (eye.x - (a.x + b.x) / 2) + n.y * (eye.y - (a.y + b.y) / 2);
                if (seen <= 0)
                    continue;
                const bool toLight = n.x * light.x + n.y * light.y > 0;
                addQuad(toLight || opt.wallShades < 2 ? lit : dark, groundPts[a0], groundPts[b0], topPts[b0], topPts[a0]);
                walls++;
            }
        }
        layer.boxes.push_back(box);
        _buildingStats.walls += walls;
        _buildingStats.drawn++;
    }
    const uint32_t t3 = timestampUs();
    for (size_t li = 0; li < layersUsed; li++) {
        const BuildingLayer& l = layers[li];
        if (!l.dark.empty()) {
            canvas.fill(l.dark, darkWall);
            _buildingStats.fills++;
        }
        if (!l.lit.empty()) {
            canvas.fill(l.lit, litWall);
            _buildingStats.fills++;
        }
        if (!l.roof.empty()) {
            canvas.fill(l.roof, roofColor);
            _buildingStats.fills++;
        }
    }
    const uint32_t t4 = timestampUs();
    _buildingStats.drawUs = t3 - t2;
    _buildingStats.fillUs = t4 - t3;
}

} // namespace MapTile
