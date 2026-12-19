/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "tile_raster.h"
#include "maptile/log.h"
#include "maptile/timing.h"
#include <algorithm>
#include <cmath>

namespace MapTile {

namespace {
    /* How far the camera may go from the last layout before the labels are laid out again while it moves: the layout holds the
     * labels of the screen it was made for, so the further the camera is from it the less is left on this one. */
    constexpr float FROZEN_REFRESH_PX = 250.0f;
    constexpr size_t MISSING_SINCE_MAX = 64;

    bool isTiled(const lv_draw_buf_t* buf)
    {
#if MAPTILE_LVGL_TILED_BUFFERS
        return lv_draw_buf_is_tiled(buf);
#else
        (void)buf;
        return false;
#endif
    }

    void markTiled(lv_draw_buf_t* buf)
    {
#if MAPTILE_LVGL_TILED_BUFFERS
        lv_draw_buf_set_flag(buf, LV_IMAGE_FLAGS_TILED);
#else
        (void)buf;
#endif
    }
}

/* Microseconds as "ms.hh" for a printf of %u.%02u: the log does not take floats */
#define MS_FMT "%u.%02u"
#define MS_ARG(us) (unsigned)((us) / 1000), (unsigned)(((us) % 1000) / 10)

TileRaster::TileRaster(MapRenderer& renderer, const Style& style, const Options& options)
    : _renderer(renderer)
    , _style(style)
    , _opt(options)
{
    _lastMove = lv_tick_get();
    _entries.reserve((size_t)options.capacity);
}

TileRaster::~TileRaster()
{
    releaseObjects();
    if (_scratch)
        lv_draw_buf_destroy(_scratch);
    for (Entry& e : _entries)
        if (e.buf)
            lv_draw_buf_destroy(e.buf);
}

size_t TileRaster::bitmaps() const
{
    size_t n = 0;
    for (const Entry& e : _entries)
        n += e.level >= 0;
    return n;
}

size_t TileRaster::bitmapBytes() const
{
    size_t n = 0;
    for (const Entry& e : _entries)
        if (e.buf)
            n += e.buf->data_size;
    return n;
}

TileRaster::Entry* TileRaster::find(int level, int x, int y)
{
    for (Entry& e : _entries)
        if (e.level == level && e.x == x && e.y == y)
            return &e;
    return nullptr;
}

/* A slot for a tile to draw into: a free one; else one not on the screen lately, the oldest first; else a tile that stands in
 * for another of a different level, the oldest first, which the tile being drawn replaces anyway */
TileRaster::Entry* TileRaster::take()
{
    for (Entry& e : _entries)
        if (e.level < 0)
            return &e;
    if ((int)_entries.size() < _opt.capacity) {
        _entries.emplace_back();
        return &_entries.back();
    }
    Entry* best = nullptr;
    for (Entry& e : _entries) {
        const bool onScreen = e.used == _frame;
        if (onScreen && !e.stand_in)
            continue;
        if (!best || (best->used == _frame) > onScreen || ((best->used == _frame) == onScreen && e.stamp < best->stamp))
            best = &e;
    }
    return best;
}

bool TileRaster::renderTile(const MapRenderer::TileRef& t, LvglCanvas::FontResolver fonts)
{
    Entry* e = take();
    if (!e)
        return false;
    TileTiming tt;
    const bool logging = hasTimestampHandler() && logLevel() >= LogLevel::Info;
    const uint32_t t0Us = timestampUs();
    int32_t queueMs = -1;
    for (size_t i = 0; i < _missingSince.size(); i++) {
        if (_missingSince[i].level == t.level && _missingSince[i].x == t.x && _missingSince[i].y == t.y) {
            queueMs = (int32_t)lv_tick_elaps(_missingSince[i].tick);
            _missingSince.erase(_missingSince.begin() + (long)i);
            break;
        }
    }
    const int size = (int)std::ceil(TILE_PIXELS) + 2 * _opt.bleed;
    const bool tiled = MAPTILE_LVGL_TILED_BUFFERS && _opt.tiledBitmaps;
    if (e->buf && isTiled(e->buf) != tiled) {
        lv_draw_buf_destroy(e->buf);
        e->buf = nullptr;
    }
    if (!e->buf) {
        e->buf = lv_draw_buf_create(size, size, LV_COLOR_FORMAT_RGB565, 0);
        if (!e->buf)
            return false;
        if (tiled)
            markTiled(e->buf);
    }
    if (tiled && !_scratch) {
        _scratch = lv_draw_buf_create(size, size, LV_COLOR_FORMAT_RGB565, 0);
        if (!_scratch)
            return false;
    }
    /* the path rasteriser draws rows: into the bitmap of the slot, or into the scratch one that is then blitted into it */
    lv_draw_buf_t* drawInto = tiled ? _scratch : e->buf;
    e->level = -1;
    lv_layer_t layer;
    lv_layer_init(&layer);
    const lv_area_t area = { 0, 0, size - 1, size - 1 };
    layer.draw_buf = drawInto;
    layer.color_format = LV_COLOR_FORMAT_RGB565;
    layer.buf_area = area;
    layer._clip_area = area;
    layer.phy_clip_area = area;
    if (logging)
        _renderer.resetStats();
    g_tileTiming = logging ? &tt : nullptr;
    {
        LvglCanvas canvas(&layer, { 0, 0 }, fonts);
        RenderOptions ro;
        ro.labels = false;
        ro.pruneDecode = _opt.pruneDecode;
        ro.simplify = 2.0f; /* the rasteriser costs per vertex; detail finer than 2 px is not visible on a small screen */
        _renderer.drawBitmapTile(canvas, t.level, t.x, t.y, (float)t.level, _opt.bleed, ro);
    }
    const uint32_t tWait = segBegin();
    lv_display_t* disp = lv_display_get_default();
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch_layer(disp, &layer);
    }
    segEnd(tWait, &TileTiming::waitUs);
    g_tileTiming = nullptr;
    if (tiled && !toTiled(e->buf))
        return false;
    if (logging) {
        const uint32_t total = timestampUs() - t0Us;
        const uint32_t parts = tt.readUs + tt.gunzipUs + tt.decodeUs + tt.layersUs + tt.waitUs;
        const uint32_t other = total > parts ? total - parts : 0;
        const RenderStats& rs = _renderer.stats();
        MAPTILE_LOGI("tile %d/%d/%d %s total=" MS_FMT " queue=%dms | read=" MS_FMT " gunzip=" MS_FMT " decode=" MS_FMT " layers=" MS_FMT
                     " gpu_wait=" MS_FMT " other=" MS_FMT " | gz=%uB raw=%uB feats=%d verts=%d calls=%d",
            t.level, t.x, t.y, tt.bytesIn ? "load" : "cached", MS_ARG(total), (int)queueMs, MS_ARG(tt.readUs), MS_ARG(tt.gunzipUs),
            MS_ARG(tt.decodeUs), MS_ARG(tt.layersUs), MS_ARG(tt.waitUs), MS_ARG(other), (unsigned)tt.bytesIn, (unsigned)tt.bytesRaw,
            rs.features, rs.vertices, rs.drawCalls);
    }
    e->level = t.level;
    e->x = t.x;
    e->y = t.y;
    e->stamp = ++_stats.rendered;
    e->used = _frame;
    _placeDirty = true;
    _labelsDirty = true;
    return true;
}

/* Blit the scratch bitmap of rows into `dst`, which is tiled: the GPU writes the layout, the CPU never reads either of them */
bool TileRaster::toTiled(lv_draw_buf_t* dst)
{
    lv_layer_t out;
    lv_layer_init(&out);
    const lv_area_t area = { 0, 0, (int32_t)dst->header.w - 1, (int32_t)dst->header.h - 1 };
    out.draw_buf = dst;
    out.color_format = LV_COLOR_FORMAT_RGB565;
    out.buf_area = area;
    out._clip_area = area;
    out.phy_clip_area = area;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = _scratch;
    lv_draw_image(&out, &d, &area);
    lv_display_t* disp = lv_display_get_default();
    while (out.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch_layer(disp, &out);
    }
    return true;
}

void TileRaster::blit(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam, const MapRenderer::TileRef& t, const Entry& e)
{
    if (_sink) {
        _sink->push_back({ t, &e });
        return;
    }
    /* where the corner of the bitmap (bleed included) goes: from the camera's centre, turned by the bearing */
    const Matrix rot = Matrix::rotate(-cam.bearing);
    const float s = t.scale;
    const Vec2 p = rot.apply({ (float)t.ux - s * _opt.bleed, (float)t.uy - s * _opt.bleed });
    const int32_t x = coords.x1 + (int32_t)std::floor(cam.anchor.x + p.x + 0.5f);
    const int32_t y = coords.y1 + (int32_t)std::floor(cam.anchor.y + p.y + 0.5f);
    const int32_t size = (int32_t)e.buf->header.w;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = e.buf;
    d.rotation = (int32_t)std::lround(-cam.bearing * 10.0f);
    d.scale_x = d.scale_y = (int32_t)std::lround(256.0f * s);
    d.pivot = { 0, 0 };
    d.antialias = 1;
    const lv_area_t a = { x, y, x + size - 1, y + size - 1 };
    lv_draw_image(layer, &d, &a);
}

void TileRaster::plan(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam)
{
    const std::vector<MapRenderer::TileRef> tiles = _renderer.visibleTiles(cam);
    _stats.hits = _stats.misses = _stats.standIns = 0;
    std::vector<std::pair<const MapRenderer::TileRef*, Entry*>> present;
    std::vector<MapRenderer::TileRef> absent;
    for (const MapRenderer::TileRef& t : tiles) {
        if (Entry* e = find(t.level, t.x, t.y))
            present.push_back({ &t, e });
        else
            absent.push_back(t);
    }
    _stats.hits = (uint32_t)present.size();
    _stats.misses = (uint32_t)absent.size();
    for (const MapRenderer::TileRef& t : absent) {
        bool known = false;
        for (const Missing& m : _missingSince)
            known |= m.level == t.level && m.x == t.x && m.y == t.y;
        if (!known) {
            if (_missingSince.size() >= MISSING_SINCE_MAX)
                _missingSince.erase(_missingSince.begin());
            _missingSince.push_back({ t.level, t.x, t.y, lv_tick_get() });
        }
    }
    if (!absent.empty())
        drawStandIns(layer, coords, cam, absent);
    for (auto& p : present) {
        p.second->used = _frame;
        p.second->stand_in = false;
        blit(layer, coords, cam, *p.first, *p.second);
    }
    _missing = _stats.misses;
    if (_missing)
        _settled = false;
}

void TileRaster::draw(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam, LvglCanvas::FontResolver fonts, bool labels)
{
    const bool tilted = cam.tilt().tilted();
    /* in a tilted view the frame is the one of placeTilted(), which is what keeps the bitmaps that it shows from being reused */
    if (!tilted)
        _frame++;
    _labelCache.tick();
    const Color bg = _style.background();
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = lv_color_make(bg.r, bg.g, bg.b);
    rect.bg_opa = LV_OPA_COVER;
    lv_draw_rect(layer, &rect, &coords);
    if (tilted)
        return;
    plan(layer, coords, cam);
    if (labels) {
        _stats.labelsDrawn = 0;
        const bool still = !moving() && _missing == 0;
        if (still) {
            /* at rest: the full layout, which also reloads what a crop of the last one left out */
            layoutLabels(layer, coords, cam, fonts, false);
        } else if (_opt.labelsWhileMoving) {
            if (!_frozenValid || frozenDistance(cam) > FROZEN_REFRESH_PX) {
                if (_frozenValid)
                    _stats.relayouts++;
                layoutLabels(layer, coords, cam, fonts, true);
            } else {
                drawFrozenLabels(layer, coords, cam);
            }
        }
    }
}

bool TileRaster::placeTilted(lv_obj_t* parent, const lv_area_t& coords, const Camera& cam)
{
    const Tilt tilt = cam.tilt();
    if (!tilt.tilted()) {
        if (_poolShown == 0)
            return false;
        for (lv_obj_t* obj : _pool)
            tileObjSetBitmap(obj, nullptr);
        _poolShown = 0;
        _labelsTilted = false;
        _frozenValid = false;
        _placeDirty = true; /* draw() puts the bitmaps on the layer from now on, and this is a frame it has not seen */
        lv_obj_invalidate(parent);
        return true;
    }
    if (!_placeDirty)
        return false;
    _placeDirty = false;
    _frame++;
    std::vector<Placement> placements;
    _sink = &placements;
    plan(nullptr, coords, cam);
    _sink = nullptr;

    /* a quad of an object is set with the invalidation of the display off for all of them, and the map is invalidated once */
    lv_display_t* disp = lv_obj_get_display(parent);
    lv_display_enable_invalidation(disp, false);
    const Matrix rot = Matrix::rotate(-cam.bearing);
    size_t shown = 0;
    for (const Placement& p : placements) {
        const lv_draw_buf_t* buf = p.entry->buf;
        const float side = (float)buf->header.w * p.ref.scale;
        const Vec2 origin = { (float)p.ref.ux - p.ref.scale * (float)_opt.bleed, (float)p.ref.uy - p.ref.scale * (float)_opt.bleed };
        const Vec2 flat[4] = { origin, { origin.x + side, origin.y }, { origin.x + side, origin.y + side }, { origin.x, origin.y + side } };
        Vec2 quad[4];
        bool ok = true;
        for (int i = 0; i < 4 && ok; i++) {
            ok = tilt.project(rot.apply(flat[i]), quad[i]);
            quad[i] = { (float)coords.x1 + cam.anchor.x + quad[i].x, (float)coords.y1 + cam.anchor.y + quad[i].y };
        }
        if (!ok)
            continue;
        while (_pool.size() <= shown)
            _pool.push_back(tileObjCreate(parent));
        tileObjSetBitmap(_pool[shown], buf);
        if (tileObjSetQuad(_pool[shown], quad))
            shown++;
    }
    for (size_t i = shown; i < _pool.size(); i++)
        tileObjSetBitmap(_pool[i], nullptr);
    _poolShown = shown;
    lv_display_enable_invalidation(disp, true);
    lv_obj_invalidate(parent);
    return true;
}

bool TileRaster::updateTiltedLabels(const Camera& cam, LvglCanvas::FontResolver fonts)
{
    if (!_labelsTilted) {
        _labelsTilted = true;
        _frozenValid = false;
        _labelsDirty = true;
    }
    const bool still = !moving() && _missing == 0;
    /* the same as draw() does for a flat view: a full layout at rest, and while the camera moves the last one, until it is far */
    const bool relayout = still ? _labelsDirty : (!_frozenValid || frozenDistance(cam) > FROZEN_REFRESH_PX);
    if (!relayout)
        return false;
    _labelsDirty = false;
    layoutLabels(nullptr, lv_area_t {}, cam.groundView(), fonts, true);
    return true;
}

void TileRaster::drawTiltedLabels(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam)
{
    const Tilt tilt = cam.tilt();
    const float limitY = -TILT_LABEL_FAR * cam.viewH;
    const double k = cam.worldToPixel();
    const Matrix rot = Matrix::rotate(-cam.bearing);
    std::vector<Rect> taken;
    taken.reserve(_frozen.size() + _frozenIcons.size());
    /* where a thing of the ground goes on the screen, if it is in view and nothing placed before it is in the way */
    auto place = [&](double wx, double wy, float w, float h, Vec2& out) {
        const Vec2 rel = rot.apply({ (float)((wx - cam.center.x) * k), (float)((wy - cam.center.y) * k) });
        Vec2 s;
        if (rel.y < limitY || !tilt.project(rel, s))
            return false;
        const float x = cam.anchor.x + s.x, y = cam.anchor.y + s.y;
        const Rect box { x - w / 2, y - h / 2, x + w / 2, y + h / 2 };
        if (box.x1 < 0 || box.x0 > cam.viewW || box.y1 < 0 || box.y0 > cam.viewH)
            return false;
        for (const Rect& t : taken)
            if (t.intersects(box))
                return false;
        taken.push_back(box);
        out = { x, y };
        return true;
    };
    Vec2 at;
    uint32_t n = 0;
    for (const FrozenIcon& f : _frozenIcons) {
        if (place(f.wx, f.wy, f.size, f.size, at))
            LvglCanvas::drawIconImage(layer, { (float)coords.x1, (float)coords.y1 }, { at, f.icon, f.size, f.color });
    }
    for (const FrozenLabel& f : _frozen) {
        if (place(f.wx, f.wy, (float)f.size.x, (float)f.size.y, at) && _labelCache.draw(layer, f.key, (float)coords.x1 + at.x, (float)coords.y1 + at.y, f.size))
            n++;
    }
    _stats.labelsDrawn = n;
}

void TileRaster::releaseObjects()
{
    for (lv_obj_t* obj : _pool)
        lv_obj_delete(obj);
    _pool.clear();
    _poolShown = 0;
}

/* For each tile of the camera's level that has no bitmap: the bitmap of the tile of a coarser level that contains it (up to
 * three levels up), or failing that those of the four of the next finer level, if they exist. Each is drawn once. */
void TileRaster::drawStandIns(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam, const std::vector<MapRenderer::TileRef>& absent)
{
    struct Done {
        int level, x, y;
    };

    std::vector<Done> done;
    auto draw = [&](int level, int x, int y) {
        for (const Done& d : done)
            if (d.level == level && d.x == x && d.y == y)
                return true;
        Entry* e = find(level, x, y);
        if (!e)
            return false;
        e->used = _frame;
        e->stand_in = true;
        blit(layer, coords, cam, _renderer.tileRef(cam, level, x, y), *e);
        done.push_back({ level, x, y });
        return true;
    };
    for (const MapRenderer::TileRef& t : absent) {
        bool covered = false;
        for (int up = 1; up <= 3 && !covered && t.level - up >= 0; up++)
            covered = draw(t.level - up, t.x >> up, t.y >> up);
        if (!covered && t.level < 22)
            for (int i = 0; i < 4; i++)
                draw(t.level + 1, t.x * 2 + (i & 1), t.y * 2 + (i >> 1));
    }
    _stats.standIns = (uint32_t)done.size();
}

/* Screen distance from the camera's middle to where it was at the last layout */
float TileRaster::frozenDistance(const Camera& cam) const
{
    const Vec2 s = cam.toScreen(_frozenCenter);
    return std::hypot(s.x - cam.anchor.x, s.y - cam.anchor.y);
}

void TileRaster::layoutLabels(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam, LvglCanvas::FontResolver fonts, bool liveOnly)
{
    std::vector<LvglCanvas::LabelDraw> placed;
    std::vector<LvglCanvas::IconDraw> icons;
    {
        LvglCanvas canvas(layer, layer ? Vec2 { (float)coords.x1, (float)coords.y1 } : Vec2 {}, fonts);
        canvas.setRecordOnly(layer == nullptr);
        canvas.setLabelCache(&_labelCache);
        canvas.setLabelRecorder(&placed);
        canvas.setIcons(_icons);
        canvas.setIconRecorder(&icons);
        canvas.setCacheOnly(liveOnly);
        RenderOptions ro;
        ro.onlyCached = true;
        ro.pruneDecode = _opt.pruneDecode;
        _renderer.renderLabels(canvas, cam, ro);
    }
    _frozen.clear();
    _frozen.reserve(placed.size());
    for (const LvglCanvas::LabelDraw& p : placed) {
        const WorldPos w = cam.toWorld(p.center);
        _frozen.push_back({ w.x, w.y, p.key, p.size });
    }
    _frozenIcons.clear();
    _frozenIcons.reserve(icons.size());
    for (const LvglCanvas::IconDraw& i : icons) {
        const WorldPos w = cam.toWorld(i.center);
        _frozenIcons.push_back({ w.x, w.y, i.icon, i.size, i.color });
    }
    _frozenCenter = cam.center;
    _frozenValid = true;
    _stats.labelsDrawn = (uint32_t)placed.size();
}

void TileRaster::drawFrozenLabels(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam)
{
    /* the camera's own projection, with what does not change from label to label taken out of the loop */
    const double k = cam.worldToPixel();
    const Matrix rot = Matrix::rotate(-cam.bearing);
    const int pad = LabelCache::PAD;
    uint32_t n = 0;
    for (const FrozenIcon& f : _frozenIcons) {
        const Vec2 p = rot.apply({ (float)((f.wx - cam.center.x) * k), (float)((f.wy - cam.center.y) * k) });
        const float x = cam.anchor.x + p.x, y = cam.anchor.y + p.y;
        const float half = f.size / 2;
        if (x + half < 0 || x - half > cam.viewW || y + half < 0 || y - half > cam.viewH)
            continue;
        LvglCanvas::drawIconImage(layer, { (float)coords.x1, (float)coords.y1 }, { { x, y }, f.icon, f.size, f.color });
    }
    for (const FrozenLabel& f : _frozen) {
        const Vec2 p = rot.apply({ (float)((f.wx - cam.center.x) * k), (float)((f.wy - cam.center.y) * k) });
        const float x = cam.anchor.x + p.x, y = cam.anchor.y + p.y;
        if (x + f.size.x / 2 + pad < 0 || x - f.size.x / 2 - pad > cam.viewW || y + f.size.y / 2 + pad < 0 || y - f.size.y / 2 - pad > cam.viewH)
            continue;
        if (_labelCache.draw(layer, f.key, (float)coords.x1 + x, (float)coords.y1 + y, f.size))
            n++;
    }
    _stats.labelsDrawn = n;
}

int TileRaster::pump(const Camera& cam, LvglCanvas::FontResolver fonts)
{
    _stats.lastPumpTiles = _stats.lastPumpMs = _stats.lastPumpDecoded = _stats.lastPumpLabels = 0;
    const bool still = !moving();
    if (!still && !_opt.renderWhileMoving)
        return 0;
    if (still && _missing == 0 && _labelCache.pending()) {
        const uint32_t t0 = lv_tick_get();
        _stats.lastPumpLabels = (uint32_t)_labelCache.build(_opt.budgetMs);
        _stats.lastPumpMs = lv_tick_elaps(t0);
        _labelsDirty |= _stats.lastPumpLabels > 0;
        return 0;
    }
    if (_settled)
        return 0;
    std::vector<MapRenderer::TileRef> missing;
    for (const MapRenderer::TileRef& t : _renderer.visibleTiles(cam))
        if (!find(t.level, t.x, t.y))
            missing.push_back(t);
    const Vec2 mid = cam.anchor;
    std::sort(missing.begin(), missing.end(), [&](const MapRenderer::TileRef& a, const MapRenderer::TileRef& b) {
        const float da = (a.center.x - mid.x) * (a.center.x - mid.x) + (a.center.y - mid.y) * (a.center.y - mid.y);
        const float db = (b.center.x - mid.x) * (b.center.x - mid.x) + (b.center.y - mid.y) * (b.center.y - mid.y);
        return da < db;
    });
    std::vector<TileId> labelTiles;
    if (missing.empty()) {
        /* the tiles that only the labels want are decoded when the camera rests: a decode is as long as a bitmap */
        if (!still)
            return 0;
        for (const TileId& id : _renderer.uncachedTiles(cam.groundView(), _opt.pruneDecode)) {
            bool tried = false;
            for (const TileId& o : _labelsTried)
                tried |= o.z == id.z && o.x == id.x && o.y == id.y;
            if (!tried)
                labelTiles.push_back(id);
        }
        if (labelTiles.empty()) {
            _settled = true;
            return 0;
        }
    }
    const uint32_t start = lv_tick_get();
    int n = 0;
    for (const MapRenderer::TileRef& t : missing) {
        if (n > 0 && lv_tick_elaps(start) >= _opt.budgetMs)
            break;
        const bool ok = renderTile(t, fonts);
        if (!ok)
            break;
        n++;
    }
    /* nothing left to draw: decode the tiles the labels want, nearest first, each once per stop */
    for (const TileId& id : labelTiles) {
        if (lv_tick_elaps(start) >= _opt.budgetMs)
            break;
        {
            _labelsTried.push_back(id);
            _renderer.decodeTile(id, _opt.pruneDecode);
            _stats.lastPumpDecoded++;
        }
    }
    _stats.lastPumpTiles = (uint32_t)n;
    _stats.lastPumpMs = lv_tick_elaps(start);
    _labelsDirty |= _stats.lastPumpDecoded > 0;
    return n;
}

} // namespace MapTile
