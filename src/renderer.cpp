/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/renderer.h"
#include "filter_matcher.h"
#include "maptile/timing.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>

namespace MapTile {

namespace {

    /* The suffix of the key of a measured text: "|" and a size (a %g of a double is at most 13 characters), "|" and a weight (an
     * int is at most 11): a key that is cut short would give the size of one text to another */
    const size_t KEY_BYTES = 32;
    /* The start of a search for the smallest and the largest: every number is below the one and above the other */
    const float FLOAT_MAX = std::numeric_limits<float>::max();
    const double DBL_LIMIT = std::numeric_limits<double>::max();

    Rect transformedBounds(const Matrix& m, float x0, float y0, float x1, float y1)
    {
        Vec2 c[4] = { m.apply({ x0, y0 }), m.apply({ x1, y0 }), m.apply({ x1, y1 }), m.apply({ x0, y1 }) };
        Rect r { c[0].x, c[0].y, c[0].x, c[0].y };
        for (int i = 1; i < 4; i++) {
            r.x0 = std::min(r.x0, c[i].x);
            r.y0 = std::min(r.y0, c[i].y);
            r.x1 = std::max(r.x1, c[i].x);
            r.y1 = std::max(r.y1, c[i].y);
        }
        return r;
    }

    /* Where the unit square of `m` (a tile of the flat view) is on the screen of a tilted view. A tile that is wholly beyond
     * `farY` is nowhere, one with a corner that has no place on the screen (behind the eye) is taken to be everywhere. */
    Rect tiltedBounds(const Matrix& m, Vec2 anchor, const Tilt& tilt, float farY)
    {
        const Vec2 corners[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        Rect r { FLOAT_MAX, FLOAT_MAX, -FLOAT_MAX, -FLOAT_MAX };
        float nearestY = -FLOAT_MAX;
        for (const Vec2& u : corners) {
            const Vec2 flat = m.apply(u);
            const Vec2 rel { flat.x - anchor.x, flat.y - anchor.y };
            nearestY = std::max(nearestY, rel.y);
            Vec2 s;
            if (!tilt.project(rel, s))
                return { -FLOAT_MAX, -FLOAT_MAX, FLOAT_MAX, FLOAT_MAX };
            r.x0 = std::min(r.x0, s.x + anchor.x);
            r.y0 = std::min(r.y0, s.y + anchor.y);
            r.x1 = std::max(r.x1, s.x + anchor.x);
            r.y1 = std::max(r.y1, s.y + anchor.y);
        }
        if (nearestY < farY)
            return { FLOAT_MAX, FLOAT_MAX, FLOAT_MAX, FLOAT_MAX };
        return r;
    }

    /* Project one part into `batch`, dropping vertices closer than the
     * tolerance to the previous one. Returns false (and adds nothing) if too
     * little is left to draw. */
    /* How far outside the view a part may reach, in pixels. A feature that is drawn many times larger than its tile (the tile
     * of a level that the data does not have, drawn from the data of the last one) has vertices tens of thousands of pixels
     * away, and the tessellation of the GPU does not hold up with them: it hangs. What is past the margin is cut away. */
    const float CLIP_MARGIN = 64;

    /* The ring `in` cut to `r` (Sutherland-Hodgman, one side of the rectangle at a time) */
    void clipRing(const std::vector<Vec2>& in, const Rect& r, std::vector<Vec2>& out)
    {
        std::vector<Vec2> a = in, b;
        for (int side = 0; side < 4 && !a.empty(); side++) {
            auto inside = [&](Vec2 p) {
                return side == 0 ? p.x >= r.x0 : side == 1 ? p.x <= r.x1
                    : side == 2                            ? p.y >= r.y0
                                                           : p.y <= r.y1;
            };
            auto cut = [&](Vec2 p, Vec2 q) {
                if (side < 2) {
                    const float x = side == 0 ? r.x0 : r.x1;
                    return Vec2 { x, p.y + (q.y - p.y) * (x - p.x) / (q.x - p.x) };
                }
                const float y = side == 2 ? r.y0 : r.y1;
                return Vec2 { p.x + (q.x - p.x) * (y - p.y) / (q.y - p.y), y };
            };
            b.clear();
            for (size_t i = 0; i < a.size(); i++) {
                const Vec2 cur = a[i], prev = a[(i + a.size() - 1) % a.size()];
                if (inside(cur)) {
                    if (!inside(prev))
                        b.push_back(cut(prev, cur));
                    b.push_back(cur);
                } else if (inside(prev)) {
                    b.push_back(cut(prev, cur));
                }
            }
            a.swap(b);
        }
        out.swap(a);
    }

    /* The part of the segment p-q that is inside `r` as the range [t0, t1] of it (Liang-Barsky); false if none is */
    bool clipSegment(Vec2 p, Vec2 q, const Rect& r, float& t0, float& t1)
    {
        t0 = 0;
        t1 = 1;
        /* for each side of the rectangle: how fast the segment goes towards the outside of it (d, negative: it goes in), and how far
         * the start is inside it (dist, negative: outside) */
        const float d[4] = { p.x - q.x, q.x - p.x, p.y - q.y, q.y - p.y };
        const float dist[4] = { p.x - r.x0, r.x1 - p.x, p.y - r.y0, r.y1 - p.y };
        for (int i = 0; i < 4; i++) {
            if (d[i] == 0) {
                if (dist[i] < 0)
                    return false;
                continue;
            }
            const float t = dist[i] / d[i];
            if (d[i] < 0)
                t0 = std::max(t0, t);
            else
                t1 = std::min(t1, t);
            if (t0 > t1)
                return false;
        }
        return true;
    }

    /* The part that was just collected into `batch`, if it reaches past `clip`, cut to it: a ring stays one ring, a line becomes the
     * pieces of it that are inside */
    void clipLastPart(PathBatch& batch, bool ring, const Rect& clip)
    {
        const std::vector<Vec2> whole(batch.pts.end() - (long)batch.count(), batch.pts.end());
        batch.rollback();
        if (ring) {
            std::vector<Vec2> cut;
            clipRing(whole, clip, cut);
            if (cut.size() < 3)
                return;
            batch.begin();
            for (const Vec2& v : cut)
                batch.add(v);
            batch.end(true);
            return;
        }
        std::vector<Vec2> piece;
        auto flush = [&]() {
            if (piece.size() >= 2) {
                batch.begin();
                for (const Vec2& v : piece)
                    batch.add(v);
                batch.end(false);
            }
            piece.clear();
        };
        for (size_t i = 0; i + 1 < whole.size(); i++) {
            float t0, t1;
            if (!clipSegment(whole[i], whole[i + 1], clip, t0, t1)) {
                flush();
                continue;
            }
            const Vec2 a = whole[i], d { whole[i + 1].x - a.x, whole[i + 1].y - a.y };
            const Vec2 enter { a.x + d.x * t0, a.y + d.y * t0 }, leave { a.x + d.x * t1, a.y + d.y * t1 };
            if (piece.empty() || t0 > 0)
                piece.push_back(enter);
            piece.push_back(leave);
            if (t1 < 1)
                flush();
        }
        flush();
    }

    bool emitPart(PathBatch& batch, const MvtLayer& layer, uint32_t part, const Matrix& m, float tolSq, bool ring,
        float minExtent, const Rect& clip)
    {
        uint32_t a = layer.partBegin(part), b = layer.partEnd(part);
        batch.begin();
        Vec2 last {}, v {};
        float minX = FLOAT_MAX, minY = FLOAT_MAX, maxX = -FLOAT_MAX, maxY = -FLOAT_MAX;
        bool dropped = false;
        for (uint32_t i = a; i < b; i++) {
            v = m.apply({ (float)layer.points[i].x, (float)layer.points[i].y });
            if (i == a || (v.x - last.x) * (v.x - last.x) + (v.y - last.y) * (v.y - last.y) >= tolSq) {
                batch.add(v);
                last = v;
                dropped = false;
                minX = std::min(minX, v.x);
                minY = std::min(minY, v.y);
                maxX = std::max(maxX, v.x);
                maxY = std::max(maxY, v.y);
            } else {
                dropped = true;
            }
        }
        if (dropped && !ring) {
            batch.add(v); /* a line keeps its true end point */
            minX = std::min(minX, v.x);
            minY = std::min(minY, v.y);
            maxX = std::max(maxX, v.x);
            maxY = std::max(maxY, v.y);
        }
        uint32_t n = batch.count();
        bool tiny = (maxX - minX) < minExtent && (maxY - minY) < minExtent;
        if (n < (ring ? 3u : 2u) || tiny) {
            batch.rollback();
            return false;
        }
        if (minX < clip.x0 || minY < clip.y0 || maxX > clip.x1 || maxY > clip.y1) {
            const size_t before = batch.ends.size();
            clipLastPart(batch, ring, clip);
            return batch.ends.size() > before;
        }
        batch.end(ring);
        return true;
    }

} // namespace

MapRenderer::MapRenderer(TileSource& source, const Style& style)
    : _own(new TileStore(source))
    , _store(_own.get())
    , _style(style)
{
}

MapRenderer::MapRenderer(TileStore& store, const Style& style)
    : _store(&store)
    , _style(style)
{
}

int MapRenderer::tileLevel(float zoom) const
{
    int z = (int)std::floor(zoom + 0.5f);
    return std::max(_store->minZoom(), std::min(_store->maxZoom(), z));
}

std::shared_ptr<const MvtTile> MapRenderer::loadTile(int z, int x, int y, bool& decoded, const DecodePlan* plan)
{
    return _store->get(z, x, y, &decoded, plan);
}

/* The plan for the zooms that tileLevel() maps to `level` */
const DecodePlan* MapRenderer::planForLevel(int level)
{
    const float inf = 1e9f;
    return planFor(level <= _store->minZoom() ? -inf : (float)level - 0.5f, level >= _store->maxZoom() ? inf : (float)level + 0.5f);
}

const DecodePlan* MapRenderer::planFor(float zoomLo, float zoomHi)
{
    if (_planRevision != _style.revision()) {
        _plans.clear();
        _planRevision = _style.revision();
    }
    std::shared_ptr<const DecodePlan>& p = _plans[std::make_pair(zoomLo, zoomHi)];
    if (!p)
        p = DecodePlan::build(_style, zoomLo, zoomHi);
    return p.get();
}

std::vector<MapRenderer::FrameTile> MapRenderer::collectTiles(const Camera& cam, const RenderOptions& opt)
{
    int z = tileLevel(cam.zoom);
    _stats.tileZoom = z;
    const DecodePlan* plan = opt.pruneDecode ? planForLevel(z) : nullptr;
    const double n = std::exp2((double)z);
    /* tile range covering the (rotated) viewport */
    const float pad = 24;
    Vec2 corners[4] = { { -pad, -pad }, { cam.viewW + pad, -pad }, { cam.viewW + pad, cam.viewH + pad },
        { -pad, cam.viewH + pad } };
    double minX = DBL_LIMIT, minY = DBL_LIMIT, maxX = -DBL_LIMIT, maxY = -DBL_LIMIT;
    for (const Vec2& c : corners) {
        WorldPos w = cam.toWorld(c);
        minX = std::min(minX, w.x);
        minY = std::min(minY, w.y);
        maxX = std::max(maxX, w.x);
        maxY = std::max(maxY, w.y);
    }
    int tx0 = std::max(0, (int)std::floor(minX * n)), tx1 = std::min((int)n - 1, (int)std::floor(maxX * n));
    int ty0 = std::max(0, (int)std::floor(minY * n)), ty1 = std::min((int)n - 1, (int)std::floor(maxY * n));
    const double S = cam.worldToPixel();
    const Matrix base = Matrix::translate(cam.anchor.x, cam.anchor.y) * Matrix::rotate(-cam.bearing);
    const Rect view { -pad, -pad, cam.viewW + pad, cam.viewH + pad };
    std::vector<FrameTile> tiles;
    _pending.clear();
    int decodedNow = 0;
    int budget = opt.loadBudget;
    for (int ty = ty0; ty <= ty1 && tiles.size() < 96; ty++) {
        for (int tx = tx0; tx <= tx1 && tiles.size() < 96; tx++) {
            Matrix m = base * Matrix::translate((float)((tx / n - cam.center.x) * S), (float)((ty / n - cam.center.y) * S))
                * Matrix::scale((float)(S / n), (float)(S / n));
            if (!transformedBounds(m, 0, 0, 1, 1).intersects(view))
                continue;
            std::shared_ptr<const MvtTile> tile;
            const bool cached = _store->find(z, tx, ty, tile, plan);
            if (!cached && ((budget > 0 && decodedNow >= budget) || opt.onlyCached)) {
                _stats.tilesPending++;
                _pending.push_back({ z, tx, ty });
                continue;
            }
            if (!cached) {
                bool decoded = false;
                tile = loadTile(z, tx, ty, decoded, plan);
                decodedNow += decoded;
            }
            if (!tile) {
                _stats.tilesMissing++;
                continue;
            }
            _stats.tilesDrawn++;
            tiles.push_back({ tx, ty, tile, m });
        }
    }
    return tiles;
}

void MapRenderer::render(Canvas& canvas, const Camera& cam, const RenderOptions& opt)
{
    _stats = RenderStats();
    canvas.beginFrame(cam.viewW, cam.viewH, _style.background());
    const std::vector<FrameTile> tiles = collectTiles(cam, opt);
    for (const StyleLayer& layer : _style.layers())
        drawLayer(canvas, layer, tiles, cam, opt);
    if (opt.labels)
        drawLabels(canvas, tiles, cam, opt);
    canvas.endFrame();
}

void MapRenderer::renderLabels(Canvas& canvas, const Camera& cam, const RenderOptions& opt)
{
    const std::vector<FrameTile> tiles = collectTiles(cam, opt);
    drawLabels(canvas, tiles, cam, opt);
    canvas.endFrame();
}

int MapRenderer::displayLevel(float zoom) const
{
    return std::max(_store->minZoom(), std::min(22, (int)std::floor(zoom + 0.5f)));
}

std::vector<MapRenderer::TileRef> MapRenderer::visibleTiles(const Camera& cam, float pad) const
{
    std::vector<TileRef> out;
    const int z = displayLevel(cam.zoom);
    const double n = std::exp2((double)z);
    const Tilt tilt = cam.tilt();
    const bool tilted = tilt.tilted();
    const float farY = -cam.tiltFar * cam.viewH;
    Vec2 corners[4] = { { -pad, -pad }, { cam.viewW + pad, -pad }, { cam.viewW + pad, cam.viewH + pad }, { -pad, cam.viewH + pad } };
    double minX = 1e30, minY = 1e30, maxX = -1e30, maxY = -1e30;
    for (Vec2 c : corners) {
        if (tilted) {
            /* the ground that the corner of the screen sees, in the flat view */
            const Vec2 g = tilt.unprojectLimited({ c.x - cam.anchor.x, c.y - cam.anchor.y }, farY);
            c = { g.x + cam.anchor.x, g.y + cam.anchor.y };
        }
        WorldPos w = cam.toWorld(c);
        minX = std::min(minX, w.x);
        minY = std::min(minY, w.y);
        maxX = std::max(maxX, w.x);
        maxY = std::max(maxY, w.y);
    }
    const int tx0 = std::max(0, (int)std::floor(minX * n)), tx1 = std::min((int)n - 1, (int)std::floor(maxX * n));
    const int ty0 = std::max(0, (int)std::floor(minY * n)), ty1 = std::min((int)n - 1, (int)std::floor(maxY * n));
    const double S = cam.worldToPixel();
    const Matrix base = Matrix::translate(cam.anchor.x, cam.anchor.y) * Matrix::rotate(-cam.bearing);
    const Rect view { -pad, -pad, cam.viewW + pad, cam.viewH + pad };
    for (int ty = ty0; ty <= ty1 && out.size() < 96; ty++) {
        for (int tx = tx0; tx <= tx1 && out.size() < 96; tx++) {
            const double ux = (tx / n - cam.center.x) * S, uy = (ty / n - cam.center.y) * S;
            Matrix m = base * Matrix::translate((float)ux, (float)uy) * Matrix::scale((float)(S / n), (float)(S / n));
            const bool seen = tilted ? tiltedBounds(m, cam.anchor, tilt, farY).intersects(view) : transformedBounds(m, 0, 0, 1, 1).intersects(view);
            if (!seen)
                continue;
            out.push_back({ z, tx, ty, ux, uy, (float)(S / n / TILE_PIXELS), m.apply({ 0.5f, 0.5f }) });
        }
    }
    return out;
}

MapRenderer::TileRef MapRenderer::tileRef(const Camera& cam, int level, int x, int y) const
{
    const double n = std::exp2((double)level);
    const double S = cam.worldToPixel();
    const double ux = (x / n - cam.center.x) * S, uy = (y / n - cam.center.y) * S;
    const Matrix m = Matrix::translate(cam.anchor.x, cam.anchor.y) * Matrix::rotate(-cam.bearing) * Matrix::translate((float)ux, (float)uy)
        * Matrix::scale((float)(S / n), (float)(S / n));
    return { level, x, y, ux, uy, (float)(S / n / TILE_PIXELS), m.apply({ 0.5f, 0.5f }) };
}

bool MapRenderer::decodeTile(const TileId& t, bool prune)
{
    bool decoded = false;
    return loadTile(t.z, t.x, t.y, decoded, prune ? planForLevel(t.z) : nullptr) != nullptr;
}

std::vector<TileId> MapRenderer::uncachedTiles(const Camera& cam, bool prune)
{
    RenderOptions opt;
    opt.onlyCached = true;
    opt.pruneDecode = prune;
    const RenderStats stats = _stats;
    collectTiles(cam, opt);
    _stats = stats;
    return _pending;
}

float MapRenderer::bitmapPixels(int level, float zoom)
{
    return (float)(TILE_PIXELS * std::exp2((double)zoom - (double)level));
}

bool MapRenderer::drawBitmapTile(Canvas& canvas, int level, int x, int y, float zoom, int bleed, const RenderOptions& opt)
{
    if (level < _store->minZoom() || level > 22 || x < 0 || y < 0 || x >= (1 << std::min(level, 30)) || y >= (1 << std::min(level, 30)))
        return false;
    /* the tile of the source that holds it: at the source's last level it is a part of a tile, drawn larger */
    const int zs = std::min(level, _store->maxZoom());
    const int d = level - zs;
    const int sx = x >> d, sy = y >> d;
    const double px = (double)bitmapPixels(level, zoom);
    const int size = (int)std::ceil(px) + 2 * bleed;
    bool decoded = false;
    /* the plan of the level that the data is of, so that the tiles that the labels use are not decoded again */
    const int dataLevel = std::min(std::max(level, _store->minZoom()), _store->maxZoom());
    const DecodePlan* plan = opt.pruneDecode ? planForLevel(dataLevel) : nullptr;
    const std::shared_ptr<const MvtTile> tile = loadTile(zs, sx, sy, decoded, plan);
    canvas.beginFrame((float)size, (float)size, _style.background());
    if (tile) {
        const double ox = (double)(x - (sx << d)) * px, oy = (double)(y - (sy << d)) * px;
        const float scale = (float)(px * (double)(1 << d));
        std::vector<FrameTile> tiles;
        tiles.push_back({ sx, sy, tile, Matrix::translate((float)(bleed - ox), (float)(bleed - oy)) * Matrix::scale(scale, scale) });
        Camera cam;
        cam.zoom = zoom;
        cam.viewW = cam.viewH = (float)size;
        const uint32_t tLayers = segBegin();
        for (const StyleLayer& layer : _style.layers())
            drawLayer(canvas, layer, tiles, cam, opt);
        segEnd(tLayers, &TileTiming::layersUs);
    }
    canvas.endFrame();
    return true;
}

void MapRenderer::drawLayer(Canvas& canvas, const StyleLayer& layer, const std::vector<FrameTile>& tiles,
    const Camera& cam, const RenderOptions& opt)
{
    const float zoom = cam.zoom;
    if (zoom < layer.minZoom || zoom >= layer.maxZoom)
        return;
    Color color = layer.color.value;
    color.a = (uint8_t)std::max(0.0f, std::min(255.0f, color.a * layer.opacity.at(zoom)));
    if (color.a == 0)
        return;
    const bool line = layer.kind == StyleLayer::LINE;
    const float width = line ? layer.width.at(zoom) : 0;
    if (line && width < 0.2f)
        return;

    /* The farther out, the less of a shape the eye tells, and the more of them there are on a screen: a screen of a
     * hundred kilometres holds hundreds of thousands of vertices of road and coast at the tolerance of a street map, and
     * the software rasteriser pays by the vertex. So the tolerance grows to two and a half times, and the bits of road
     * that are shorter than a few pixels are left out. */
    const float far = std::max(0.0f, std::min(1.5f, (13.0f - zoom) * 0.25f));
    const float tol = opt.simplify * (1 + far);
    const float tolSq = tol * tol;
    const float lineMin = line && zoom < 12.0f ? 1.0f + far * 1.5f : 0.0f;
    const float cull = width + 2;
    const Rect view { -cull, -cull, cam.viewW + cull, cam.viewH + cull };
    const Rect clip { view.x0 - CLIP_MARGIN, view.y0 - CLIP_MARGIN, view.x1 + CLIP_MARGIN, view.y1 + CLIP_MARGIN };
    _batch.clear();
    for (const FrameTile& ft : tiles) {
        const MvtLayer* ml = ft.tile->find(layer.source);
        if (!ml)
            continue;
        FilterMatcher match(*ml, layer.filter);
        if (match.impossible)
            continue;
        const float inv = 1.0f / (float)ml->extent;
        const Matrix m = ft.toScreen * Matrix::scale(inv, inv);
        for (const MvtFeature& f : ml->features) {
            if (line ? f.type == MvtFeature::POINT : f.type != MvtFeature::POLYGON)
                continue;
            if (f.type == MvtFeature::UNKNOWN)
                continue;
            if (!transformedBounds(m, f.minX, f.minY, f.maxX, f.maxY).intersects(view))
                continue;
            if (!match(*ml, f))
                continue;
            _stats.features++;
            const bool ring = f.type == MvtFeature::POLYGON;
            for (uint32_t p = f.part0; p < f.part0 + f.partN; p++)
                emitPart(_batch, *ml, p, m, tolSq, ring, line ? lineMin : 1.0f, clip);
        }
    }
    if (_batch.empty())
        return;
    _stats.drawCalls++;
    _stats.vertices += (int)_batch.pts.size();
    if (line) {
        LineStyle ls;
        ls.color = color;
        ls.width = width;
        ls.cap = layer.cap;
        ls.join = layer.join;
        ls.dash = layer.dash.empty() ? nullptr : layer.dash.data();
        ls.dashCount = (int)layer.dash.size();
        canvas.stroke(_batch, ls);
    } else {
        canvas.fill(_batch, color);
    }
}

void MapRenderer::drawLabels(Canvas& canvas, const std::vector<FrameTile>& tiles, const Camera& cam,
    const RenderOptions& opt)
{
    /* What is drawn for one place: an icon, a text, or an icon with the text under it */
    struct Placed {
        Vec2 pos; /* where the text is centred */
        std::string text; /* empty: no text */
        TextStyle style;
        std::string icon; /* empty: no icon */
        Vec2 iconPos;
        float iconSize = 0;
        Color iconColor;
    };

    /* the space between an icon and the text under it */
    const float iconGap = 1;
    std::vector<Placed> placed;
    std::vector<Rect> boxes = opt.labelKeepOut;
    std::map<std::string, Vec2> measured;
    std::map<std::string, Vec2> measuredIcons;
    static const std::string none;
    const Rect screen { 2, 2, cam.viewW - 2, cam.viewH - 2 };
    const float zoom = cam.zoom;

    for (const StyleLabel& sl : _style.labels()) {
        if (zoom < sl.minZoom || zoom >= sl.maxZoom)
            continue;
        TextStyle ts;
        ts.color = sl.color.value;
        ts.halo = sl.halo.value;
        ts.size = sl.size.at(zoom);
        ts.weight = sl.weight;
        if (!sl.iconOnly && ts.size < 4)
            continue;
        /* an icon that is too small to see is no icon: the text goes on alone, and a rule of icons only has nothing to draw */
        const float iconPx = sl.iconSize.at(zoom);
        const bool iconsOn = sl.hasIcon() && iconPx >= 4;
        if (sl.iconOnly && !iconsOn)
            continue;
        const Color iconColor = sl.iconColorSet ? sl.iconColor.value : sl.color.value;
        const float repeat = std::max(40.0f, sl.repeat);

        auto tryPlace = [&](const std::string& text, const std::string& iconName, Vec2 p) {
            if ((int)placed.size() >= opt.maxLabels)
                return;
            if (p.x < screen.x0 || p.x > screen.x1 || p.y < screen.y0 || p.y > screen.y1)
                return;
            /* the icon, if the canvas has it: it is centred on the point, and the text goes under it. The icon of the style is the
             * default: it is what a feature gets when the canvas has no icon of the name that the feature gives */
            auto measureIcon = [&](const std::string& name) {
                char ikey[KEY_BYTES];
                std::snprintf(ikey, sizeof ikey, "|%g", iconPx);
                auto ii = measuredIcons.find(name + ikey);
                if (ii == measuredIcons.end())
                    ii = measuredIcons.insert(std::make_pair(name + ikey, canvas.measureIcon(name.c_str(), iconPx))).first;
                return ii->second.x > 0 && ii->second.y > 0 ? ii->second : Vec2 { 0, 0 };
            };
            Vec2 isz { 0, 0 };
            const std::string* iconUsed = &iconName;
            if (iconsOn && !iconName.empty()) {
                isz = measureIcon(iconName);
                if (isz.x <= 0 && !sl.icon.empty() && iconName != sl.icon) {
                    isz = measureIcon(sl.icon);
                    iconUsed = &sl.icon;
                }
            }
            const bool icon = isz.x > 0;
            if (sl.iconOnly && !icon)
                return;
            Vec2 sz { 0, 0 };
            if (!sl.iconOnly) {
                char key[KEY_BYTES];
                std::snprintf(key, sizeof key, "|%g|%d", ts.size, ts.weight);
                auto mi = measured.find(text + key);
                if (mi == measured.end())
                    mi = measured.insert(std::make_pair(text + key, canvas.measureText(text.c_str(), ts))).first;
                sz = mi->second;
            }
            Vec2 textPos = p;
            Rect box { p.x - sz.x / 2 - 2, p.y - sz.y / 2 - 1, p.x + sz.x / 2 + 2, p.y + sz.y / 2 + 1 };
            if (icon) {
                const Rect ib { p.x - isz.x / 2, p.y - isz.y / 2, p.x + isz.x / 2, p.y + isz.y / 2 };
                box = { ib.x0 - 2, ib.y0 - 1, ib.x1 + 2, ib.y1 + 1 };
                if (!sl.iconOnly) {
                    textPos = { p.x, ib.y1 + iconGap + sz.y / 2 };
                    box.x0 = std::min(box.x0, textPos.x - sz.x / 2 - 2);
                    box.x1 = std::max(box.x1, textPos.x + sz.x / 2 + 2);
                    box.y1 = std::max(box.y1, textPos.y + sz.y / 2 + 1);
                }
            }
            if (box.x0 < 0 || box.y0 < 0 || box.x1 > cam.viewW || box.y1 > cam.viewH)
                return;
            for (const Rect& b : boxes)
                if (box.intersects(b))
                    return;
            /* a name that is already on the screen near here is not written again; icons are not thinned out, a street full of
             * restaurants has an icon for each */
            if (!sl.iconOnly) {
                for (const Placed& o : placed) {
                    if (o.text == text) {
                        float dx = o.pos.x - textPos.x, dy = o.pos.y - textPos.y;
                        if (dx * dx + dy * dy < repeat * repeat * 0.5f)
                            return;
                    }
                }
            }
            boxes.push_back(box);
            Placed pl;
            pl.pos = textPos;
            pl.text = sl.iconOnly ? std::string() : text;
            pl.style = ts;
            if (icon) {
                pl.icon = *iconUsed;
                pl.iconPos = p;
                pl.iconSize = iconPx;
                pl.iconColor = iconColor;
            }
            placed.push_back(std::move(pl));
        };
        for (const FrameTile& ft : tiles) {
            const MvtLayer* ml = ft.tile->find(sl.source);
            if (!ml)
                continue;
            const int field = sl.iconOnly ? -1 : ml->keyIndex(sl.field.c_str());
            if (!sl.iconOnly && field < 0)
                continue;
            const int iconKey = iconsOn && !sl.iconFrom.empty() ? ml->keyIndex(sl.iconFrom.c_str()) : -1;
            FilterMatcher match(*ml, sl.filter);
            if (match.impossible)
                continue;
            const float inv = 1.0f / (float)ml->extent;
            const Matrix m = ft.toScreen * Matrix::scale(inv, inv);
            for (const MvtFeature& f : ml->features) {
                const std::string& text = sl.iconOnly ? none : ml->text(f, field);
                if ((!sl.iconOnly && text.empty()) || !match(*ml, f))
                    continue;
                /* the name of the icon: the property of the feature, else the one in the style */
                const std::string& named = iconKey >= 0 ? ml->text(f, iconKey) : none;
                const std::string& iconName = named.empty() ? sl.icon : named;
                if (!transformedBounds(m, f.minX, f.minY, f.maxX, f.maxY).intersects(screen))
                    continue;
                if (f.type == MvtFeature::POINT) {
                    uint32_t a = ml->partBegin(f.part0);
                    tryPlace(text, iconName, m.apply({ (float)ml->points[a].x, (float)ml->points[a].y }));
                } else if (f.type == MvtFeature::POLYGON) {
                    tryPlace(text, iconName, m.apply({ (f.minX + f.maxX) * 0.5f, (f.minY + f.maxY) * 0.5f }));
                } else if (f.type == MvtFeature::LINE) {
                    for (uint32_t p = f.part0; p < f.part0 + f.partN; p++) {
                        uint32_t a = ml->partBegin(p), b = ml->partEnd(p);
                        if (b - a < 2)
                            continue;
                        std::vector<Vec2> line;
                        line.reserve(b - a);
                        float total = 0;
                        for (uint32_t i = a; i < b; i++) {
                            line.push_back(m.apply({ (float)ml->points[i].x, (float)ml->points[i].y }));
                            if (line.size() > 1) {
                                float dx = line.back().x - line[line.size() - 2].x;
                                float dy = line.back().y - line[line.size() - 2].y;
                                total += std::sqrt(dx * dx + dy * dy);
                            }
                        }
                        if (total < 36)
                            continue;
                        /* anchors every `repeat` px, centred on the line */
                        float s = total * 0.5f;
                        s -= std::floor(s / repeat) * repeat;
                        for (int guard = 0; s < total && guard < 12; s += repeat, guard++) {
                            float acc = 0;
                            for (size_t i = 1; i < line.size(); i++) {
                                float dx = line[i].x - line[i - 1].x, dy = line[i].y - line[i - 1].y;
                                float seg = std::sqrt(dx * dx + dy * dy);
                                if (acc + seg >= s && seg > 0) {
                                    float t = (s - acc) / seg;
                                    tryPlace(text, iconName, { line[i - 1].x + dx * t, line[i - 1].y + dy * t });
                                    break;
                                }
                                acc += seg;
                            }
                        }
                    }
                }
            }
        }
    }
    int icons = 0;
    for (const Placed& p : placed) {
        if (!p.icon.empty()) {
            canvas.drawIcon(p.iconPos, p.icon.c_str(), p.iconSize, p.iconColor);
            icons++;
        }
        if (!p.text.empty())
            canvas.drawText(p.pos, p.text.c_str(), p.style);
    }
    _stats.labelsPlaced = (int)placed.size();
    _stats.iconsPlaced = icons;
}

} // namespace MapTile
