/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_LVGL_CANVAS_H
#define MAPTILE_LVGL_CANVAS_H
#include "icon_set.h"
#include "lvgl_api_map.h"
#include "maptile/canvas.h"
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace MapTile {

/*
 * Labels with a halo drawn once into small ARGB bitmaps and put on the screen as images afterwards: a halo is four more
 * draws of the text, and the same names are on the screen frame after frame. A label that is not here yet is drawn the
 * long way and asked for with want(); build() draws what was asked for, from a timer and not from a frame.
 */
class LabelCache {
public:
    static constexpr int PAD = 2; /* room for the halo around the text */

    struct Entry {
        lv_draw_buf_t* buf = nullptr;
        uint32_t used = 0;
    };

    ~LabelCache() { clear(); }

    static uint64_t key(const char* text, const lv_font_t* font, lv_color_t color, lv_opa_t opa, lv_color_t halo, lv_opa_t haloOpa);

    void tick() { _frame++; }

    const Entry* find(uint64_t k);
    /* The image of label `k`, centred on (cx, cy) of the layer, which `size` is the text size of; false if there is none yet */
    bool draw(lv_layer_t* layer, uint64_t k, float cx, float cy, lv_point_t size);
    void want(uint64_t k, const char* text, const lv_font_t* font, lv_color_t color, lv_opa_t opa, lv_color_t halo, lv_opa_t haloOpa,
        lv_point_t size);

    bool pending() const { return !_pending.empty(); }

    /* Draws the labels asked for, at least one, until `budgetMs` is used; returns how many */
    int build(uint32_t budgetMs);

    size_t bytes() const { return _bytes; }

    size_t size() const { return _map.size(); }

    void clear();

private:
    struct Job {
        uint64_t key;
        std::string text;
        const lv_font_t* font;
        lv_color_t color, halo;
        lv_opa_t opa, haloOpa;
        lv_point_t size;
    };

    void evict();
    std::unordered_map<uint64_t, Entry> _map;
    std::vector<Job> _pending;
    uint32_t _frame = 0;
    size_t _bytes = 0;
    size_t _maxBytes = 768 * 1024;
};

/*
 * Draws onto an LVGL 9.6 layer with lv_draw_vector (ThorVG on the software
 * renderer) and lv_draw_label. Create one inside a draw event handler (or
 * wherever you hold an lv_layer_t) and pass it to MapRenderer::render().
 *
 * `origin` is where the map viewport's top-left corner sits in layer
 * coordinates. fill() and stroke() collect their shapes in one lv_draw_vector_dsc_t that is drawn at endFrame() or before
 * the first text, so that ThorVG gets a frame's shapes at once. The font for each text role is chosen by the application,
 * which is where font families, variable weights and theme changes live.
 */
class LvglCanvas : public Canvas {
public:
    using FontResolver = std::function<const lv_font_t*(const TextStyle&)>;

    LvglCanvas(lv_layer_t* layer, Vec2 origin, FontResolver fonts)
        : _layer(layer)
        , _origin(origin)
        , _fonts(std::move(fonts))
    {
    }

    void beginFrame(float width, float height, const Color& background) override;
    void fill(const PathBatch& rings, const Color& color) override;
    void stroke(const PathBatch& paths, const LineStyle& style) override;
    Vec2 measureText(const char* utf8, const TextStyle& style) override;
    void drawText(Vec2 center, const char* utf8, const TextStyle& style) override;

    /* The icons the labels may use, by name. Without a set no icon is known, and a label with an icon is laid out as text only.
     * A one-colour icon (A8) is drawn in the colour the style gives; any other format keeps its own colours. */
    void setIcons(IconSet* icons) { _icons = icons; }

    /* An icon that drawIcon() is given is noted here, so that a layout can be drawn again at another place without being made again */
    struct IconDraw {
        Vec2 center;
        const IconSet::Icon* icon;
        float size;
        Color color;
    };

    void setIconRecorder(std::vector<IconDraw>* out) { _iconRecorder = out; }

    /* Puts an icon on the layer; `origin` is where the viewport's top-left corner is in layer coordinates */
    static void drawIconImage(lv_layer_t* layer, Vec2 origin, const IconDraw& icon);
    Vec2 measureIcon(const char* name, float size) override;
    void drawIcon(Vec2 center, const char* name, float size, const Color& color) override;

    void endFrame() override { submit(); }

    void setLabelCache(LabelCache* cache) { _labelCache = cache; }

    /* A label that is drawn from the label cache, where it was asked to be and which bitmap */
    struct LabelDraw {
        Vec2 center;
        uint64_t key;
        lv_point_t size;
    };

    /* Every label drawText() is given that has a halo is noted here, drawn or not */
    void setLabelRecorder(std::vector<LabelDraw>* out) { _recorder = out; }

    /* Labels that are not in the label cache yet are asked for and left out, instead of being drawn the long way */
    void setCacheOnly(bool on) { _cacheOnly = on; }

    /* A layout that is to be drawn elsewhere: the labels and icons are noted by the recorders, asked for if they are not in the
     * cache, and nothing is drawn, so the canvas needs no layer (null) and may be used outside a draw event */
    void setRecordOnly(bool on) { _recordOnly = on; }

    ~LvglCanvas() override;

    static constexpr uint32_t DEFAULT_SPLIT_SUBPATHS = 512;
    static constexpr uint32_t DEFAULT_SPLIT_BYTES = 128 * 1024;

    /* A stroke batch is handed to the vector layer as several paths once it holds this many sub-paths or this many bytes of
     * path data, whichever comes first (0 disables the limit). The cut is always between two sub-paths. */
    void setSplit(uint32_t subpaths, uint32_t bytes)
    {
        _splitSubpaths = subpaths;
        _splitBytes = bytes;
    }

    uint32_t pathsAdded() const { return _pathsAdded; }

private:
    void addBatch(const PathBatch& b, bool split);
    void submit();
    lv_draw_vector_dsc_t* _dsc = nullptr;
    void drawLabel(Vec2 center, const char* utf8, const lv_font_t* font, const Color& color, lv_point_t size);

    LabelCache* _labelCache = nullptr;
    IconSet* _icons = nullptr;
    std::vector<IconDraw>* _iconRecorder = nullptr;
    std::vector<LabelDraw>* _recorder = nullptr;
    bool _cacheOnly = false;
    bool _recordOnly = false;
    uint32_t _splitSubpaths = DEFAULT_SPLIT_SUBPATHS;
    uint32_t _splitBytes = DEFAULT_SPLIT_BYTES;
    uint32_t _pathsAdded = 0;
    lv_layer_t* _layer;
    Vec2 _origin;
    FontResolver _fonts;
};

} // namespace MapTile

#endif // MAPTILE_LVGL_CANVAS_H
