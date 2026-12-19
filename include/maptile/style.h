/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#ifndef MAPTILE_STYLE_H
#define MAPTILE_STYLE_H
#include "maptile/canvas.h"
#include "maptile/sky.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace MapTile {

/* A value that follows the zoom: `[[zoom, value], ...]` interpolated linearly,
 * or a single number. */
struct Stops {
    std::vector<std::pair<float, float>> stops;
    float constant = 1.0f;

    float at(float zoom) const;
};

/* Colour as written in the style: a literal, or "$name" looked up in the palette. */
struct ColorRef {
    std::string name;
    Color value;
};

/* feature properties must match every term; a term matches when the property
 * text is one of `values` (or, with `negate`, is none of them / missing) */
struct Filter {
    struct Term {
        std::string key;
        bool negate = false;
        std::vector<std::string> values;
    };

    std::vector<Term> terms;
};

struct StyleLayer {
    enum Kind { FILL,
        LINE };

    std::string id;
    std::string source; /* tile layer name */
    Kind kind = FILL;
    Filter filter;
    ColorRef color;
    Stops width; /* LINE only, pixels */
    Stops opacity;
    float minZoom = 0, maxZoom = 99;
    Cap cap = Cap::ROUND;
    Join join = Join::ROUND;
    std::vector<float> dash;
};

struct StyleLabel {
    std::string id;
    std::string source;
    Filter filter;
    std::string field = "name";
    ColorRef color;
    ColorRef halo;
    Stops size;
    int weight = 500;
    float minZoom = 0, maxZoom = 99;
    float repeat = 220; /* pixels between repeats of a line label */
    /* An icon with the label (docs/04-icons-design.md). `icon` is a name written in the style, `iconFrom` the property of the feature
     * whose value is the name; when both are given the property wins, and `icon` is what a feature without that property gets. */
    std::string icon;
    std::string iconFrom;
    /* No text: the feature needs no name, and `field` is not read */
    bool iconOnly = false;
    Stops iconSize; /* pixels */
    ColorRef iconColor; /* the colour of the text when the style does not give one */
    bool iconColorSet = false;

    bool hasIcon() const { return !icon.empty() || !iconFrom.empty(); }
};

/*
 * A map style. Layers are drawn in array order, labels in array order with
 * earlier ones winning collisions. Colours that start with '$' come from the
 * palette, so one style serves several themes: override with setColor().
 */
class Style {
public:
    bool loadFile(const char* path);
    bool loadString(const char* json, size_t size);

    bool loadString(const std::string& json) { return loadString(json.data(), json.size()); }

    const std::string& error() const { return _error; }

    const std::string& name() const { return _name; }

    Color background() const { return _background.value; }

    /* The sky of a tilted view: "sky": {"zenith", "horizon", "cloud", "cover"}, each one optional. The horizon is the background
     * when the style does not say one, and the zenith and the clouds are those of a day sky, or of a night one over a dark
     * background. */
    SkyStyle sky() const;

    const std::vector<StyleLayer>& layers() const { return _layers; }

    const std::vector<StyleLabel>& labels() const { return _labels; }

    /* Changes whenever a style is loaded: what is derived from the layers' filters is valid for one revision */
    uint32_t revision() const { return _revision; }

    /* Palette entries as loaded, plus any override. Takes effect immediately. */
    void setColor(const std::string& name, const Color& color);
    bool color(const std::string& name, Color& out) const;

    const std::map<std::string, Color>& palette() const { return _palette; }

private:
    void resolve();
    void resolve(ColorRef& ref);

    uint32_t _revision = 0;
    std::string _name;
    std::string _error;
    ColorRef _background;
    ColorRef _skyZenith, _skyHorizon, _skyCloud;
    bool _hasZenith = false, _hasHorizon = false, _hasCloud = false;
    float _skyCover = -1; /* less than 0: the default of SkyStyle */
    std::map<std::string, Color> _palette;
    std::vector<StyleLayer> _layers;
    std::vector<StyleLabel> _labels;
};

} // namespace MapTile

#endif // MAPTILE_STYLE_H
