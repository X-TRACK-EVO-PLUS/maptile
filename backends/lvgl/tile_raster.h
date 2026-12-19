/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_TILE_RASTER_H
#define MAPTILE_TILE_RASTER_H
#include "lvgl_api_map.h"
#include "lvgl_canvas.h"
#include "maptile/renderer.h"
#include "tile_obj.h"
#include <vector>

namespace MapTile {

/*
 * Tiles kept as bitmaps (RGB565, 256 px and `bleed` px more on each side), put on the screen with a transform each frame.
 * While the camera moves a frame is only that: the bitmaps that exist, the background where one does not. Once it has
 * stood still for `debounceMs`, pump() draws the missing tiles, nearest to the middle first, as many as fit in `budgetMs`
 * (at least one) per call, so that a view fills in over several frames and no frame waits for all of it.
 * A tile of the level the camera is at that has no bitmap yet is covered by a bitmap of another level that does exist, the
 * coarser one first (scaled up, so soft), or else the finer ones, and the bitmaps of the level itself are drawn over those as
 * they come in. Nothing is drawn for a tile that has one. Such a bitmap is the first to go when a slot is needed.
 * Labels are not in the bitmaps. At rest they are laid out (collision, filter, text sizes) from the tiles that are decoded,
 * and each placed label is kept with its world anchor. While the camera moves, and while the tiles it uncovered are drawn,
 * only those anchors are projected and the label bitmaps put at them, upright: no layout, no collision. The layout is done
 * again when the camera has stood still, and once during a gesture that has gone far from where the last one was made.
 * Everything runs on the thread that calls it.
 */
class TileRaster {
public:
    struct Options {
        uint32_t debounceMs = 150;
        uint32_t budgetMs = 40;
        int capacity = 24;
        int bleed = 2;
        bool pruneDecode = true;
        /* The bitmaps are kept in the tiled layout of the GPU (4 x 4 pixels together) and not in rows: the GPU that puts a bitmap on a
         * tilted map reads it along the lines of the screen, which are the columns of the bitmap when the map is turned a quarter, and
         * on rows a column is a cache line for each pixel. A tile is drawn into a bitmap of rows, and a blit (the GPU can write tiled
         * for a rectangle, not for a path) puts it into the one that is kept. Only with an LVGL that has tiled draw buffers
         * (MAPTILE_LVGL_TILED_BUFFERS, lvgl_api_map.h); on another it is ignored. */
        bool tiledBitmaps = false;
        bool renderWhileMoving = false; /* pump() draws the missing bitmaps while the camera moves too, at least one a call: a drive */
        bool labelsWhileMoving = true; /* the kept layout, drawn while the camera moves; false: no labels then */
    };

    struct Stats {
        uint32_t hits = 0, misses = 0; /* of the last draw() */
        uint32_t rendered = 0; /* tiles drawn, in all */
        uint32_t lastPumpTiles = 0, lastPumpMs = 0, lastPumpDecoded = 0, lastPumpLabels = 0;
        uint32_t standIns = 0; /* tiles of other levels drawn in the last draw() for tiles that are not there yet */
        uint32_t labelsDrawn = 0, relayouts = 0; /* of the last draw(); layouts made while the camera moved, in all */
    };

    TileRaster(MapRenderer& renderer, const Style& style, const Options& options);
    ~TileRaster();
    TileRaster(const TileRaster&) = delete;
    TileRaster& operator=(const TileRaster&) = delete;

    void setOptions(const Options& o)
    {
        /* what is in the slots is in the other layout */
        if (o.tiledBitmaps != _opt.tiledBitmaps)
            clear();
        _opt = o;
    }

    /* The camera moved, zoomed or turned */
    void touch()
    {
        _placeDirty = true;
        _labelsDirty = true;
        _lastMove = lv_tick_get();
        _labelsTried.clear();
        _settled = false;
    }

    bool moving() const { return lv_tick_elaps(_lastMove) < _opt.debounceMs; }

    /* Background, bitmaps, labels, onto `layer`; `coords` is the map's area on it */
    void draw(lv_layer_t* layer, const lv_area_t& coords, const Camera& camera, LvglCanvas::FontResolver fonts, bool labels);
    /* Draw what the last draw() found missing, if the camera stands still. Returns the tiles drawn. */
    int pump(const Camera& camera, LvglCanvas::FontResolver fonts);

    bool complete() const { return _missing == 0; }

    /*
     * A camera with a pitch: the bitmaps are shown by objects of `parent` (a tile object each, see tile_obj.h), since an image
     * on a layer takes an affine transform only. Call it from the timer, not from a draw: it moves objects. It does nothing if
     * nothing changed since the last call; with a camera that is not tilted it hides the objects, and draw() draws the bitmaps.
     * Put `parent` under what is to be over the map, and over what is under it: draw() puts the background below it, and no
     * labels while the camera is tilted. Returns whether the objects moved.
     */
    bool placeTilted(lv_obj_t* parent, const lv_area_t& coords, const Camera& camera);

    /*
     * The labels of a tilted view are laid out on the flat ground (Camera::groundView()), where nothing is drawn and the layout is
     * only noted, and each is put at the place that its anchor has on the tilted screen, upright and as big as it is: the labels
     * that would cover one another there are left out. updateTiltedLabels() is for the timer, since the layout is the slow
     * part; it returns whether there is a new layout to draw. drawTiltedLabels() is for the draw event of an object that is over
     * the tile objects and under what is to be over the labels.
     */
    bool updateTiltedLabels(const Camera& camera, LvglCanvas::FontResolver fonts);
    void drawTiltedLabels(lv_layer_t* layer, const lv_area_t& coords, const Camera& camera);

    size_t tiltedShown() const { return _poolShown; }

    /* Delete the objects of placeTilted(), if the parent is still there to have them */
    void releaseObjects();

    /* Forget every bitmap (the memory is kept for the next ones) */
    void clear()
    {
        _placeDirty = true;
        _labelsDirty = true;
        _frozen.clear();
        _frozenIcons.clear();
        _frozenValid = false;
        for (Entry& e : _entries)
            e.level = -1;
        _labelsTried.clear();
        _settled = false;
    }

    /* The icons that labels may use; null for none. Whoever frees or reopens the set must clear() the raster first, which holds
     * pointers into it. */
    void setIcons(IconSet* icons)
    {
        _icons = icons;
        clear();
    }

    const Stats& stats() const { return _stats; }

    size_t bitmapBytes() const;

    size_t labelBytes() const { return _labelCache.bytes(); }

    size_t labelBitmaps() const { return _labelCache.size(); }

    size_t bitmaps() const;

private:
    struct Entry {
        int level = -1, x = 0, y = 0;
        lv_draw_buf_t* buf = nullptr;
        uint32_t used = 0; /* frame it was last put on the screen in */
        uint32_t stamp = 0;
        bool stand_in = false; /* put on the screen last time in place of a tile of another level */
    };

    Entry* find(int level, int x, int y);
    Entry* take(); /* a slot to draw into */
    bool renderTile(const MapRenderer::TileRef& t, LvglCanvas::FontResolver fonts);
    /* Lay the labels out on this camera and keep where they went, as world positions. `liveOnly`: leave out those whose bitmap
     * is not made yet, instead of drawing them the long way. */
    void layoutLabels(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam, LvglCanvas::FontResolver fonts, bool liveOnly);
    float frozenDistance(const Camera& cam) const;
    void drawStandIns(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam, const std::vector<MapRenderer::TileRef>& absent);
    void drawFrozenLabels(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam);

    struct Placement {
        MapRenderer::TileRef ref;
        const Entry* entry;
    };

    /* What of the view is to be put on the screen, as blit()s, or as `_sink` collects them */
    void plan(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam);
    bool toTiled(lv_draw_buf_t* dst);
    void blit(lv_layer_t* layer, const lv_area_t& coords, const Camera& cam, const MapRenderer::TileRef& t, const Entry& e);

    MapRenderer& _renderer;
    const Style& _style;
    Options _opt;
    std::vector<Entry> _entries;
    uint32_t _frame = 0;
    uint32_t _lastMove = 0;
    uint32_t _missing = 0;
    std::vector<Placement>* _sink = nullptr; /* when set, blit() collects instead of drawing */
    lv_draw_buf_t* _scratch = nullptr; /* a tile as it is drawn, in rows, before it is put into the tiled bitmap of its slot */
    std::vector<lv_obj_t*> _pool; /* the tile objects of placeTilted(), the first `_poolShown` of them in use */
    size_t _poolShown = 0;
    bool _labelsDirty = true; /* a tile, a label bitmap or the camera changed since the last layout of a tilted view */
    bool _labelsTilted = false; /* the layout in `_frozen` is the one of a tilted view */
    bool _placeDirty = true; /* the camera moved or a bitmap was made since the last placeTilted() */
    bool _settled = false; /* pump() found nothing to do since the camera last moved */
    std::vector<TileId> _labelsTried;

    /* When each tile of the view was first found without a bitmap, for the log of how long it took to come */
    struct Missing {
        int level, x, y;
        uint32_t tick;
    };

    std::vector<Missing> _missingSince;

    /* The labels of the last layout */
    struct FrozenLabel {
        double wx, wy; /* world position of the middle of the text */
        uint64_t key; /* of its bitmap in the label cache */
        lv_point_t size;
    };

    std::vector<FrozenLabel> _frozen;

    struct FrozenIcon {
        double wx, wy; /* world position of the middle of the icon */
        const IconSet::Icon* icon;
        float size;
        Color color;
    };

    std::vector<FrozenIcon> _frozenIcons;
    IconSet* _icons = nullptr;
    bool _frozenValid = false; /* a layout was made, whether or not it placed anything */
    WorldPos _frozenCenter;
    Stats _stats;
    LabelCache _labelCache;
};

} // namespace MapTile

#endif // MAPTILE_TILE_RASTER_H
