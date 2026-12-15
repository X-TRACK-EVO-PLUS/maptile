/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "icon_set.h"

namespace MapTile {
bool IconSet::open(const char* dir)
{
    clear();
    _dir = dir ? dir : "";
    while (_dir.size() > 1 && _dir.back() == '/')
        _dir.pop_back();
    return !_dir.empty();
}

const IconSet::Icon* IconSet::find(const char* name)
{
    if (_dir.empty() || !name || !*name)
        return nullptr;
    const std::string key = name;
    auto it = _icons.find(key);
    if (it != _icons.end())
        return it->second.get();
    std::unique_ptr<Icon> icon;
    if (key.find('/') == std::string::npos) {
        icon.reset(new Icon());
        icon->src = _dir + "/" + key + ".bin";
        if (lv_image_decoder_get_info(icon->src.c_str(), &icon->header) != LV_RESULT_OK || icon->header.w == 0 || icon->header.h == 0)
            icon.reset();
    }
    const Icon* found = icon.get();
    _icons[key] = std::move(icon);
    return found;
}
} // namespace MapTile
