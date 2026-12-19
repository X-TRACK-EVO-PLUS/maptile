/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_RENDERER_H
#define MAPTILE_RENDERER_H
#include "maptile/buildings.h"
#include "maptile/camera.h"
#include "maptile/canvas.h"
#include "maptile/mvt.h"
#include "maptile/style.h"
#include "maptile/tile_source.h"
#include "maptile/tile_store.h"
#include <map>
#include <memory>
#include <utility>

namespace MapTile {

struct RenderOptions {
    /* Screen rectangles labels must stay clear of (UI panels, the rider marker) */
    std::vector<Rect> labelKeepOut;
    int maxLabels = 48;
    /* Screen-space simplification of geometry, pixels */
    float simplify = 0.6f;
    /* Tiles to decode per frame; 0 = no limit. Tiles over the budget are left
     * out and counted in RenderStats::tilesPending, so the caller can draw
     * again on the next frame instead of stalling this one. */
    int loadBudget = 0;
    bool labels = true;
    /* Do not read and decode a tile that is not in the store: it is left out and counted in RenderStats::tilesPending.
     * For a frame that must not wait (another thread is decoding what it needs). */
    bool onlyCached = false;
    /* Decode only what the style reads at this zoom (see DecodePlan). The tiles of a store are kept for one plan: a renderer that
     * changes this, or shares the store with one that draws at another zoom range, decodes them again. */
    bool pruneDecode = false;
};

/* A tile of the source */
struct TileId {
    int z, x, y;
};

struct RenderStats {
    int tileZoom = 0;
    int tilesDrawn = 0;
    int tilesMissing = 0; /* not in the source */
    int tilesPending = 0; /* over the load budget */
    int features = 0;
    int vertices = 0;
    int drawCalls = 0;
    int labelsPlaced = 0; /* places that got a text, an icon, or both */
    int iconsPlaced = 0; /* of them, those with an icon */
};

/*
 * Draws the map seen by a Camera onto a Canvas: every visible tile of the
 * source, through the style, in one pass over the whole viewport. Zoom and
 * bearing are continuous; geometry is projected per frame, so nothing is
 * rasterised until the canvas does it.
 */
class MapRenderer {
public:
    /* A renderer with the decoded tiles of its own */
    MapRenderer(TileSource& source, const Style& style);
    /* A renderer that shares the decoded tiles of `store` with others, on other threads too. Each thread has a renderer of
     * its own: one renderer is not for two threads. */
    MapRenderer(TileStore& store, const Style& style);

    void setTileCacheLimit(size_t tiles) { _store->setLimit(tiles); }

    void clearCache() { _store->clear(); }

    size_t cacheBytes() const { return _store->bytes(); }

    size_t cachedTiles() const { return _store->size(); }

    /* The tile level used for a zoom: nearest integer, kept inside the source's range */
    int tileLevel(float zoom) const;

    void render(Canvas& canvas, const Camera& camera, const RenderOptions& options = RenderOptions());
    /* Only the labels of the tiles the camera sees, over what the canvas has already: for a map whose tiles are
     * drawn as bitmaps (drawBitmapTile) and kept, labels being the part that has to be laid out again for every
     * frame, since where they go depends on what else is in the view */
    void renderLabels(Canvas& canvas, const Camera& camera, const RenderOptions& options = RenderOptions());
    /* One tile of the grid of `level` (not above 22; the source's last level is drawn larger) as a bitmap, without
     * labels: `zoom` is the zoom it is drawn for, which sets its size, bitmapPixels(level, zoom) pixels across the tile,
     * and `bleed` pixels more are drawn on each side, so that the bitmaps of neighbours overlap. The canvas is
     * bitmapPixels rounded up plus twice the bleed, square. False if `level` is out of range (nothing drawn); a tile
     * the source does not have is the background. */
    bool drawBitmapTile(Canvas& canvas, int level, int x, int y, float zoom, int bleed, const RenderOptions& options = RenderOptions());
    static float bitmapPixels(int level, float zoom);
    /* The tiles of the source that renderLabels() would use for `camera` and that are not decoded yet: for a frame that
     * draws with onlyCached, what to have decoded elsewhere */
    std::vector<TileId> uncachedTiles(const Camera& camera, bool prune = false);

    /* The tile of the grid of display level `level` that a camera shows, with where it is: for a map that keeps tiles as
     * bitmaps and puts them on the screen itself. (ux, uy) is the tile's top-left corner from the camera's centre in screen
     * pixels before the bearing is applied, `scale` the screen pixels of a tile pixel of 256 per tile. */
    struct TileRef {
        int level, x, y;
        double ux, uy;
        float scale;
        Vec2 center; /* of the tile on the screen */
    };

    /* nearest integer zoom, from the source's first level to 22 */
    int displayLevel(float zoom) const;
    std::vector<TileRef> visibleTiles(const Camera& camera, float pad = 24.0f) const;
    /* Where one tile of any level is for this camera, whether or not the camera shows it */
    TileRef tileRef(const Camera& camera, int level, int x, int y) const;
    /* Read and decode a tile of the source into the store, as renderLabels() will want it (nothing drawn). False if the source
     * has none. */
    bool decodeTile(const TileId& tile, bool prune = false);

    /*
     * The buildings of the tiles that are decoded, as prisms over the ground of a tilted view (nothing for a view that is not
     * tilted): walls that face the eye, then a roof, the farthest first. For the canvas of an object over the bitmaps of the
     * tiles; labels go over it. The colour is that of the style's layer of "buildings".
     */
    void drawBuildings(Canvas& canvas, const Camera& camera, const BuildingOptions& options = BuildingOptions());

    const BuildingStats& buildingStats() const { return _buildingStats; }

    void resetStats() { _stats = RenderStats(); }

    const RenderStats& stats() const { return _stats; }

private:
    BuildingStats _buildingStats;

    /* The layers of drawBuildings(), kept from one frame to the next so that their buffers are not grown from nothing on every one */
    struct BuildingLayer {
        PathBatch roof, lit, dark;
        std::vector<Rect> boxes;
    };

    std::vector<BuildingLayer> _buildingLayers;

    struct FrameTile {
        int x, y;
        std::shared_ptr<const MvtTile> tile;
        Matrix toScreen; /* tile units -> screen pixels */
    };

    std::shared_ptr<const MvtTile> loadTile(int z, int x, int y, bool& decoded, const DecodePlan* plan);
    const DecodePlan* planFor(float zoomLo, float zoomHi);
    const DecodePlan* planForLevel(int level);
    std::vector<FrameTile> collectTiles(const Camera& camera, const RenderOptions& options);
    void drawLayer(Canvas& canvas, const StyleLayer& layer, const std::vector<FrameTile>& tiles, const Camera& cam,
        const RenderOptions& opt);
    void drawLabels(Canvas& canvas, const std::vector<FrameTile>& tiles, const Camera& cam, const RenderOptions& opt);

    std::unique_ptr<TileStore> _own;
    TileStore* _store;
    const Style& _style;
    RenderStats _stats;
    std::vector<TileId> _pending; /* what collectTiles left out, the last time */
    PathBatch _batch;
    std::map<std::pair<float, float>, std::shared_ptr<const DecodePlan>> _plans;
    uint32_t _planRevision = 0;
};

} // namespace MapTile

#endif // MAPTILE_RENDERER_H
