/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "lvgl_canvas.h"
#include "maptile/timing.h"
#include <algorithm>
#include <cstring>

namespace MapTile {

namespace {
    lv_color_t lvColor(const Color& c) { return lv_color_make(c.r, c.g, c.b); }
}

void LvglCanvas::beginFrame(float width, float height, const Color& background)
{
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = lvColor(background);
    rect.bg_opa = LV_OPA_COVER;
    lv_area_t area;
    area.x1 = (int32_t)_origin.x;
    area.y1 = (int32_t)_origin.y;
    area.x2 = (int32_t)(_origin.x + width) - 1;
    area.y2 = (int32_t)(_origin.y + height) - 1;
    lv_draw_rect(_layer, &rect, &area);
}

/* One big path makes VG-Lite draw a grey block over the map (z11 secondary-casing, ~9.5k outline polygons). Strokes are
 * opaque, so cutting between sub-paths keeps the picture. Fills are never cut: a hole ring must stay in the path of its
 * outer ring, and PathBatch does not tell where a polygon ends. */
void LvglCanvas::addBatch(const PathBatch& b, bool split)
{
    const size_t n = b.ends.size();
    uint32_t i = 0;
    size_t s = 0;
    while (s < n) {
        lv_vector_path_t* path = lv_vector_path_create(LV_VECTOR_PATH_QUALITY_MEDIUM);
        uint32_t subs = 0, bytes = 0;
        for (; s < n; s++) {
            const uint32_t from = i;
            for (bool first = true; i < b.ends[s]; i++, first = false) {
                lv_fpoint_t p = { b.pts[i].x + _origin.x, b.pts[i].y + _origin.y };
                if (first)
                    lv_vector_path_move_to(path, &p);
                else
                    lv_vector_path_line_to(path, &p);
            }
            if (b.closed[s])
                lv_vector_path_close(path);
            subs++;
            bytes += (i - from) * (uint32_t)(sizeof(lv_fpoint_t) + 1) + 1;
            if (split && s + 1 < n && ((_splitSubpaths && subs >= _splitSubpaths) || (_splitBytes && bytes >= _splitBytes))) {
                s++;
                break;
            }
        }
        lv_vector_dsc_add_path(_dsc, path);
        lv_vector_path_delete(path);
        _pathsAdded++;
    }
}

void LvglCanvas::fill(const PathBatch& rings, const Color& color)
{
    if (!_dsc)
        _dsc = lv_vector_dsc_create(_layer);
    lv_vector_dsc_set_fill_color(_dsc, lvColor(color));
    lv_vector_dsc_set_fill_opa(_dsc, color.a);
    lv_vector_dsc_set_fill_rule(_dsc, LV_VECTOR_FILL_NONZERO);
    lv_vector_dsc_set_stroke_opa(_dsc, LV_OPA_TRANSP);
    addBatch(rings, false);
}

void LvglCanvas::stroke(const PathBatch& paths, const LineStyle& s)
{
    if (!_dsc)
        _dsc = lv_vector_dsc_create(_layer);
    lv_draw_vector_dsc_t* dsc = _dsc;
    lv_vector_dsc_set_fill_opa(dsc, LV_OPA_TRANSP);
    lv_vector_dsc_set_stroke_color(dsc, lvColor(s.color));
    lv_vector_dsc_set_stroke_opa(dsc, s.color.a);
    lv_vector_dsc_set_stroke_width(dsc, s.width);
    lv_vector_dsc_set_stroke_cap(dsc, s.cap == Cap::BUTT ? LV_VECTOR_STROKE_CAP_BUTT : s.cap == Cap::SQUARE ? LV_VECTOR_STROKE_CAP_SQUARE
                                                                                                            : LV_VECTOR_STROKE_CAP_ROUND);
    lv_vector_dsc_set_stroke_join(dsc, s.join == Join::MITER ? LV_VECTOR_STROKE_JOIN_MITER : s.join == Join::BEVEL ? LV_VECTOR_STROKE_JOIN_BEVEL
                                                                                                                   : LV_VECTOR_STROKE_JOIN_ROUND);
    /* the dsc is shared by the batches of a frame: a solid line must not inherit the dash of the one before */
    if (s.dash && s.dashCount > 0)
        lv_vector_dsc_set_stroke_dash(dsc, const_cast<float*>(s.dash), (uint16_t)s.dashCount);
    else
        lv_vector_dsc_set_stroke_dash(dsc, nullptr, 0);
    /* cutting a translucent stroke would blend the overlaps of two pieces twice */
    addBatch(paths, s.color.a == 255);
}

LvglCanvas::~LvglCanvas()
{
    submit();
}

/* The shapes of a frame are handed to ThorVG together: it prepares the shapes of one canvas on its worker threads, and every
 * lv_draw_vector() starts a canvas of its own. Text goes on top of the shapes, so it submits first. */
void LvglCanvas::submit()
{
    if (!_dsc)
        return;
    lv_draw_vector(_dsc);
    lv_vector_dsc_delete(_dsc);
    _dsc = nullptr;
}

Vec2 LvglCanvas::measureText(const char* utf8, const TextStyle& style)
{
    const lv_font_t* font = _fonts(style);
    lv_point_t size;
    lv_text_get_size(&size, utf8, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return { (float)size.x, (float)size.y };
}

Vec2 LvglCanvas::measureIcon(const char* name, float size)
{
    const IconSet::Icon* icon = _icons ? _icons->find(name) : nullptr;
    if (!icon)
        return { 0, 0 };
    const float k = size / (float)std::max<int>(icon->header.w, icon->header.h);
    return { (float)icon->header.w * k, (float)icon->header.h * k };
}

void LvglCanvas::drawIcon(Vec2 c, const char* name, float size, const Color& color)
{
    const IconSet::Icon* icon = _icons ? _icons->find(name) : nullptr;
    if (!icon)
        return;
    submit();
    const IconDraw draw { c, icon, size, color };
    if (_iconRecorder)
        _iconRecorder->push_back(draw);
    if (_recordOnly)
        return;
    drawIconImage(_layer, _origin, draw);
}

void LvglCanvas::drawIconImage(lv_layer_t* layer, Vec2 origin, const IconDraw& draw)
{
    const lv_image_header_t& header = draw.icon->header;
    const int32_t w = header.w, h = header.h;
    lv_draw_image_dsc_t dsc;
    lv_draw_image_dsc_init(&dsc);
    dsc.src = draw.icon->src.c_str();
    /* the image is placed at its own size and scaled about its centre, which is where the icon is wanted */
    dsc.scale_x = dsc.scale_y = (int32_t)(256.0f * draw.size / (float)std::max(w, h) + 0.5f);
    dsc.pivot = { w / 2, h / 2 };
    switch (header.cf) {
    case LV_COLOR_FORMAT_A8:
    case LV_COLOR_FORMAT_A4:
    case LV_COLOR_FORMAT_A2:
    case LV_COLOR_FORMAT_A1:
        dsc.recolor = lvColor(draw.color);
        dsc.recolor_opa = LV_OPA_COVER;
        dsc.opa = draw.color.a;
        break;
    default:
        break;
    }
    lv_area_t area;
    area.x1 = (int32_t)(draw.center.x + origin.x) - w / 2;
    area.y1 = (int32_t)(draw.center.y + origin.y) - h / 2;
    area.x2 = area.x1 + w - 1;
    area.y2 = area.y1 + h - 1;
    lv_draw_image(layer, &dsc, &area);
}

void LvglCanvas::drawLabel(Vec2 c, const char* utf8, const lv_font_t* font, const Color& color, lv_point_t size)
{
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.color = lvColor(color);
    dsc.opa = color.a;
    dsc.font = font;
    dsc.text = utf8;
    dsc.text_local = 1; /* the draw task may outlive the caller's string */
    lv_area_t area;
    area.x1 = (int32_t)(c.x + _origin.x - size.x / 2.0f);
    area.y1 = (int32_t)(c.y + _origin.y - size.y / 2.0f);
    area.x2 = area.x1 + size.x - 1;
    area.y2 = area.y1 + size.y - 1;
    lv_draw_label(_layer, &dsc, &area);
}

void LvglCanvas::drawText(Vec2 c, const char* utf8, const TextStyle& style)
{
    submit();
    const lv_font_t* font = _fonts(style);
    lv_point_t size;
    lv_text_get_size(&size, utf8, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (_labelCache && style.halo.a) {
        const uint64_t k = LabelCache::key(utf8, font, lvColor(style.color), style.color.a, lvColor(style.halo), style.halo.a);
        if (_recorder)
            _recorder->push_back({ c, k, size });
        if (_recordOnly) {
            if (!_labelCache->find(k))
                _labelCache->want(k, utf8, font, lvColor(style.color), style.color.a, lvColor(style.halo), style.halo.a, size);
            return;
        }
        const bool drawn = _labelCache->draw(_layer, k, c.x + _origin.x, c.y + _origin.y, size);
        if (drawn)
            return;
        _labelCache->want(k, utf8, font, lvColor(style.color), style.color.a, lvColor(style.halo), style.halo.a, size);
        if (_cacheOnly)
            return;
    }
    if (_recordOnly)
        return;
    if (style.halo.a) {
        static const float off[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
        for (const auto& o : off)
            drawLabel({ c.x + o[0], c.y + o[1] }, utf8, font, style.halo, size);
    }
    drawLabel(c, utf8, font, style.color, size);
}

} // namespace MapTile

namespace MapTile {

uint64_t LabelCache::key(const char* text, const lv_font_t* font, lv_color_t color, lv_opa_t opa, lv_color_t halo, lv_opa_t haloOpa)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        for (size_t i = 0; i < n; i++) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    };
    mix(text, std::strlen(text));
    mix(&font, sizeof font);
    const uint8_t rest[8] = { color.red, color.green, color.blue, opa, halo.red, halo.green, halo.blue, haloOpa };
    mix(rest, sizeof rest);
    return h;
}

const LabelCache::Entry* LabelCache::find(uint64_t k)
{
    auto it = _map.find(k);
    if (it == _map.end())
        return nullptr;
    it->second.used = _frame;
    return &it->second;
}

bool LabelCache::draw(lv_layer_t* layer, uint64_t k, float cx, float cy, lv_point_t size)
{
    const Entry* e = find(k);
    if (!e)
        return false;
    lv_draw_image_dsc_t img;
    lv_draw_image_dsc_init(&img);
    img.src = e->buf;
    lv_area_t a;
    a.x1 = (int32_t)(cx - size.x / 2.0f) - PAD;
    a.y1 = (int32_t)(cy - size.y / 2.0f) - PAD;
    a.x2 = a.x1 + (int32_t)e->buf->header.w - 1;
    a.y2 = a.y1 + (int32_t)e->buf->header.h - 1;
    lv_draw_image(layer, &img, &a);
    return true;
}

void LabelCache::want(uint64_t k, const char* text, const lv_font_t* font, lv_color_t color, lv_opa_t opa, lv_color_t halo, lv_opa_t haloOpa,
    lv_point_t size)
{
    for (const Job& j : _pending)
        if (j.key == k)
            return;
    if (_pending.size() >= 256)
        return;
    _pending.push_back({ k, text, font, color, halo, opa, haloOpa, size });
}

void LabelCache::clear()
{
    for (auto& e : _map)
        lv_draw_buf_destroy(e.second.buf);
    _map.clear();
    _pending.clear();
    _bytes = 0;
}

/* The ones not on the screen lately go first */
void LabelCache::evict()
{
    while (_bytes > _maxBytes) {
        auto victim = _map.end();
        for (auto it = _map.begin(); it != _map.end(); ++it)
            if (it->second.used + 2 < _frame && (victim == _map.end() || it->second.used < victim->second.used))
                victim = it;
        if (victim == _map.end())
            return;
        _bytes -= victim->second.buf->data_size;
        lv_draw_buf_destroy(victim->second.buf);
        _map.erase(victim);
    }
}

int LabelCache::build(uint32_t budgetMs)
{
    const uint32_t start = lv_tick_get();
    int n = 0;
    lv_display_t* disp = lv_display_get_default();
    while (!_pending.empty() && (n == 0 || lv_tick_elaps(start) < budgetMs)) {
        const Job j = _pending.back();
        _pending.pop_back();
        if (_map.count(j.key))
            continue;
        const int w = j.size.x + 2 * PAD, h = j.size.y + 2 * PAD;
        lv_draw_buf_t* buf = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_ARGB8888, 0);
        if (!buf)
            break;
        lv_draw_buf_clear(buf, nullptr);
        lv_layer_t layer;
        lv_layer_init(&layer);
        const lv_area_t area = { 0, 0, w - 1, h - 1 };
        layer.draw_buf = buf;
        layer.color_format = LV_COLOR_FORMAT_ARGB8888;
        layer.buf_area = area;
        layer._clip_area = area;
        layer.phy_clip_area = area;
        auto label = [&](int dx, int dy, lv_color_t color, lv_opa_t opa) {
            lv_draw_label_dsc_t d;
            lv_draw_label_dsc_init(&d);
            d.color = color;
            d.opa = opa;
            d.font = j.font;
            d.text = j.text.c_str();
            d.text_local = 1;
            const lv_area_t a = { PAD + dx, PAD + dy, PAD + dx + j.size.x - 1, PAD + dy + j.size.y - 1 };
            lv_draw_label(&layer, &d, &a);
        };
        static const int off[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
        for (const auto& o : off)
            label(o[0], o[1], j.halo, j.haloOpa);
        label(0, 0, j.color, j.opa);
        while (layer.draw_task_head) {
            lv_draw_dispatch_wait_for_request();
            lv_draw_dispatch_layer(disp, &layer);
        }
        Entry e;
        e.buf = buf;
        e.used = _frame;
        _bytes += buf->data_size;
        _map[j.key] = e;
        n++;
    }
    evict();
    return n;
}

} // namespace MapTile
