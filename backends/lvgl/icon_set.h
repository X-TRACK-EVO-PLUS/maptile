/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_LVGL_ICON_SET_H
#define MAPTILE_LVGL_ICON_SET_H
#include "lvgl_api_map.h"
#include <memory>
#include <string>
#include <unordered_map>

namespace MapTile {
/*
 * The icons of a map: a directory of LVGL binary images (`<name>.bin`, as tools/make_icons.py or LVGLImage.py write them), named
 * by an LVGL file path (with its drive letter, e.g. "A:/icons"; "/icons" if the letter of the file system is "/"). The set keeps
 * the path and the header of each icon, which LVGL's image decoder gives; the pixels are read, aligned and cached by the decoder
 * when an icon is drawn. A name with no file is remembered too, so that a feature of a kind that has no icon costs one lookup,
 * not a file open.
 */
class IconSet {
public:
    struct Icon {
        std::string src; /* what lv_draw_image() is given; it must stay where it is until the frame is rendered */
        lv_image_header_t header;
    };

    /* False if `dir` is empty. The directory itself is not read until an icon is asked for. */
    bool open(const char* dir);

    bool isOpen() const { return !_dir.empty(); }

    /* The icon of `name`, or null if the set has none. Valid until the next open() or clear(). */
    const Icon* find(const char* name);

    size_t count() const { return _icons.size(); }

    void clear() { _icons.clear(); }

private:
    std::string _dir;
    std::unordered_map<std::string, std::unique_ptr<Icon>> _icons; /* null: no file of that name */
};
} // namespace MapTile
#endif // MAPTILE_LVGL_ICON_SET_H
