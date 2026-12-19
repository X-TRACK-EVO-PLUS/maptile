/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_BUILDINGS_H
#define MAPTILE_BUILDINGS_H
#include <cstdint>

namespace MapTile {
/*
 * Buildings raised over a tilted view: the footprints of the "buildings" layer of the tiles, drawn as walls and a roof by
 * MapRenderer::drawBuildings(). Only tiles that are decoded are used, so that a frame does not wait for one.
 */
struct BuildingOptions {
    /* Below this zoom there are none, as the style's own layer of buildings */
    float minZoom = 14.5f;
    /* The ground further up the screen than this, in heights of the view, is not raised; 0: as far as the ground is drawn
     * (Camera::tiltFar), where the fog is over the place that a building comes in at */
    float farFrac = 0.0f;
    /* Over this length under the far limit, in heights of the view, a building rises from the ground to its height as the camera comes
     * nearer: where they come in and where the bound cuts, they are flat, and do not show coming and going. 0: at once. */
    float growFrac = 0.35f;
    /* The nearest of the buildings in view that are drawn: a bound on the time of a frame. Where it cuts moves as the camera does,
     * and a building comes and goes there, so it is to be over the number that a view holds. */
    int maxBuildings = 250;
    /* Heights are multiplied by this: 1 is the height they have, in metres, on the ground of the map */
    float heightScale = 1.0f;
    /* A building with no height in its tile gets one from where it is and how big it is, the same on every frame. False: it is
     * left flat, which is how it is already drawn in the bitmap of the tile. */
    bool synthetic = true;
    /* 1: all walls are one colour; 2: the walls that face to the light are lighter, which costs one more fill for each building */
    int wallShades = 2;
    /*
     * The most buildings that share one fill of walls and one of roofs: a fill is the dearest part of a building (on a device, a
     * draw of its own). Buildings share one only where they do not overlap on the screen, so this is a bound on the size of a fill,
     * not something that the picture depends on. 1: a fill each.
     */
    int groupSize = 64;
    /* Corners of a footprint closer to the one before than this are left out, pixels of the flat view */
    float simplify = 1.2f;
    /* A footprint smaller than this on the screen is not raised, pixels */
    float minPixels = 3.0f;
    /* The plan of the zoom that the bitmaps of the tiles were decoded with, so that the tiles are found */
    bool pruneDecode = true;
};

struct BuildingStats {
    int tiles = 0; /* tiles with buildings that were used */
    int candidates = 0; /* buildings in view, before the bound */
    int drawn = 0;
    int walls = 0;
    int fills = 0;
    /* Where the time went, microseconds, when the application gave a timestamp (timing.h): the tiles of the view, the scan of the
     * buildings in them, the walls and roofs, and the fills of them into the canvas; 0 without */
    uint32_t tilesUs = 0, scanUs = 0, drawUs = 0, fillUs = 0;
};
} // namespace MapTile
#endif // MAPTILE_BUILDINGS_H
