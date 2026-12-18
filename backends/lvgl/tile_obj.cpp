/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "tile_obj.h"
#include "maptile/homography.h"
#include <cstring>

namespace MapTile {
namespace {
    struct TileObj {
        lv_obj_t obj;
        const lv_draw_buf_t* bitmap;
    };

    void eventCb(const lv_obj_class_t* cls, lv_event_t* e)
    {
        if (lv_obj_event_base(cls, e) != LV_RESULT_OK)
            return;
        if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN)
            return;
        lv_obj_t* obj = lv_event_get_current_target_obj(e);
        const TileObj* t = reinterpret_cast<const TileObj*>(obj);
        if (!t->bitmap)
            return;
        lv_draw_image_dsc_t dsc;
        lv_draw_image_dsc_init(&dsc);
        dsc.src = t->bitmap;
        dsc.antialias = 1;
        lv_area_t coords;
        lv_obj_get_coords(obj, &coords);
        lv_draw_image(lv_event_get_layer(e), &dsc, &coords);
    }

    const lv_obj_class_t* tileObjClass()
    {
        static lv_obj_class_t cls;
        static bool ready = false;
        if (!ready) {
            std::memset(&cls, 0, sizeof(cls));
            cls.base_class = &lv_obj_class;
            cls.event_cb = eventCb;
            cls.instance_size = sizeof(TileObj);
            cls.name = "maptile_tile";
            ready = true;
        }
        return &cls;
    }
} // namespace

lv_obj_t* tileObjCreate(lv_obj_t* parent)
{
    lv_obj_t* obj = lv_obj_class_create_obj(tileObjClass(), parent);
    lv_obj_class_init_obj(obj);
    reinterpret_cast<TileObj*>(obj)->bitmap = nullptr;
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    /* the place is the top left corner of the parent, and the layout and the scrolling of the parent leave it there */
    lv_obj_add_flag(obj, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_pos(obj, 0, 0);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    return obj;
}

void tileObjSetBitmap(lv_obj_t* obj, const lv_draw_buf_t* bitmap)
{
    if (bitmap && reinterpret_cast<TileObj*>(obj)->bitmap == bitmap)
        return; /* the size and the place are those of the last time, and a map sets a thousand quads for each such call */
    reinterpret_cast<TileObj*>(obj)->bitmap = bitmap;
    if (!bitmap) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_set_size(obj, static_cast<int32_t>(bitmap->header.w), static_cast<int32_t>(bitmap->header.h));
    /* the place of the corner of the object is needed by setQuad(), and it is known after the layout */
    lv_obj_update_layout(obj);
}

#if LV_DRAW_TRANSFORM_USE_MATRIX
bool tileObjSetQuad(lv_obj_t* obj, const Vec2 corners[4])
{
    const TileObj* t = reinterpret_cast<const TileObj*>(obj);
    Homography h;
    if (!t->bitmap || !Homography::rectToQuad((float)t->bitmap->header.w, (float)t->bitmap->header.h, corners, h)) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        return false;
    }
    /*
     * The transform of an object is in the coordinates of the object: from its corner, to the place that the corner of the
     * bitmap would be drawn at. Its corner is where the object is in the display, so the quad is moved by minus that.
     */
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    h = h.thenTranslate((float)-coords.x1, (float)-coords.y1);
    lv_matrix_t m;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            m.m[r][c] = h.m[r][c];
    lv_obj_set_transform(obj, &m);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    return true;
}
#else
bool tileObjSetQuad(lv_obj_t* obj, const Vec2[4])
{
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    return false;
}
#endif
} // namespace MapTile
