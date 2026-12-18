/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_LVGL_API_MAP_H
#define MAPTILE_LVGL_API_MAP_H
/*
 * The LVGL header of the backend. The backend is written for the names of the newest LVGL it supports, and this header gives them
 * to an older one, as LVGL's own src/lv_api_map_*.h give the old names to a newer one. Every other file of the backend includes
 * this and not "lvgl/lvgl.h".
 *
 *   LVGL before 9.4   lv_draw_vector_dsc_t is called lv_vector_dsc_t. The functions that take it have the same names in both.
 *   LVGL from 9.2     lv_obj_t is an opaque type in lvgl.h; the object class of tile_obj.cpp embeds it, so the private header is
 *                     included as well.
 */
#include "lvgl/lvgl.h"
#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR < 4
typedef lv_vector_dsc_t lv_draw_vector_dsc_t;
#endif
#if LVGL_VERSION_MAJOR > 9 || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 2)
/* where the private header is depends on the version: next to lvgl.h in src/ (9.2 to 9.5), or in an include directory of its own (9.6) */
#if __has_include("lvgl/src/lvgl_private.h")
#include "lvgl/src/lvgl_private.h"
#elif __has_include("lvgl_private/lvgl_private.h")
#include "lvgl_private/lvgl_private.h"
#elif __has_include("lvgl/lvgl_private.h")
#include "lvgl/lvgl_private.h"
#else
#error "lvgl_api_map.h: where is lvgl_private.h of this LVGL? Add it here."
#endif
#endif
#endif // MAPTILE_LVGL_API_MAP_H
