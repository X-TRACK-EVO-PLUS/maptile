/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_TILE_OBJ_H
#define MAPTILE_TILE_OBJ_H
#include "lvgl_api_map.h"
#include "maptile/geom.h"

namespace MapTile {
/*
 * An object that shows a bitmap on a quad of the screen: a tile on the ground of a map that is tilted, which is a trapezoid.
 * The object draws nothing but the bitmap, with one lv_draw_image(), and the quad is its transform matrix, a projective one:
 * lv_obj_set_transform() takes it as it is, and the refresh puts it on the layer, so the clip, the invalidated area and the
 * scissor of the draw unit are those of any transformed object.
 *
 * What the LVGL below it has to do: LV_DRAW_TRANSFORM_USE_MATRIX, and a draw unit that maps an image with a perspective
 * matrix (the VG-Lite unit does, with vg_lite_blit()). A draw unit that can only do an affine transform draws a quad that is
 * not a parallelogram wrong. Nothing else is to go in the object, or on its layer with its matrix: a rectangle, a border or a
 * text is a path, and the hardware transforms a path with an affine matrix only. Put the labels and the background in sibling
 * objects, and keep the opacity of the object full, since an opacity below it makes the object a layer that is blended whole,
 * with the affine matrix of the layer blend.
 *
 * The object is as big as the bitmap and at the top left corner of its parent, and the quad is given in the coordinates of the
 * display, so setQuad() is to be called again when the parent has moved.
 *
 * Setting the quad of many tiles invalidates two areas for each. A caller that sets all the tiles of a frame can turn the
 * invalidation of the display off with lv_display_enable_invalidation() for the time, and invalidate the map once.
 */
lv_obj_t* tileObjCreate(lv_obj_t* parent);

/* The bitmap to show, which has to stay where it is while it is shown; nullptr shows nothing. The object takes its size. */
void tileObjSetBitmap(lv_obj_t* obj, const lv_draw_buf_t* bitmap);

/*
 * Put the bitmap on the quad with the corners `corners`, in display pixels, in the order of the corners of the bitmap: top left,
 * top right, bottom right, bottom left. Returns false, and hides the object, if the bitmap can not be put there: there is no
 * bitmap, the quad is not convex, or a corner is on or behind the vanishing line (a tile that reaches the horizon of a tilted
 * map: the caller is to cut it off, or not to show it).
 */
bool tileObjSetQuad(lv_obj_t* obj, const Vec2 corners[4]);
} // namespace MapTile
#endif // MAPTILE_TILE_OBJ_H
