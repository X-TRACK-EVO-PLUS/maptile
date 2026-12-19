#!/usr/bin/env python3
"""
make_icons: icons for the LVGL backend (backends/lvgl/icon_set.h) from a directory of SVG files, and the label rules of a style
that use them, both from one configuration file.

  tools/make_icons.py CONFIG --svg-dir DIR --out DIR [--style IN.json --style-out OUT.json]

CONFIG (see tools/icons-osm-carto.json):
  size        pixels of an icon on the screen at 1:1, and of the picture that is drawn (default 24)
  align       bytes that a row of pixels is padded to (default 1: LVGL's decoder aligns what it needs)
  format      "a8": a mask, drawn in the colour of the style (`icon_color`), so a theme can recolour it; 1 byte a pixel
              "i8": the picture with its colour baked in (the colour of its category), 1 byte a pixel and a 1 KB palette
  min_zoom    first zoom at which the rules draw icons
  icon_size   the icon size as [[zoom, pixels], ...], as in the style
  categories  [{"id", "source", "key", "color", "palette", "icons": {"<name>": "<svg path under --svg-dir>"}}]: the icons of one
              colour. A feature gets the icon whose name is the value of `key`, so the names are the values of the tag. With
              "palette" (a name of the style's palette) the rule's `icon_color` is "$<palette>", so that a theme recolours it;
              without it the rule gets "color" as it is
  alias       {"<name>": "<name of an icon>"}: tag values that use the icon of another; the file of the icon is written again under
              the name of the alias, so that the device needs no table of names

Writes <name>.bin (an LVGL binary image) for each icon and each alias to --out. With --style the label rules of the
categories are put in the "labels" of the style, in place of the ones with the same id, and written to --style-out.
"""
import argparse
import io
import json
import os
import shutil
import struct
import sys

try:
    import cairosvg
    from PIL import Image
except ImportError:
    sys.exit("make_icons.py needs cairosvg and Pillow: pip install cairosvg pillow")

LV_IMAGE_HEADER_MAGIC = 0x19
CF_I8 = 0x0A
CF_A8 = 0x0E


def hex_rgb(text):
    text = text.lstrip("#")
    return int(text[0:2], 16), int(text[2:4], 16), int(text[4:6], 16)


def render_alpha(svg_path, size):
    """The shape of an icon as 8-bit coverage, size x size"""
    png = cairosvg.svg2png(url=svg_path, output_width=size, output_height=size)
    return Image.open(io.BytesIO(png)).convert("RGBA").getchannel("A")


def header(cf, size, stride):
    # magic, cf, flags | width, height | stride, reserved
    return struct.pack("<BBHHHHH", LV_IMAGE_HEADER_MAGIC, cf, 0, size, size, stride, 0)


def rows(alpha, size, stride):
    """The pixels with each row padded to `stride` bytes"""
    raw = alpha.tobytes()
    pad = bytes(stride - size)
    return b"".join(raw[y * size:(y + 1) * size] + pad for y in range(size))


def write_a8(path, alpha, size, align):
    stride = -(-size // align) * align
    with open(path, "wb") as f:
        f.write(header(CF_A8, size, stride))
        f.write(rows(alpha, size, stride))


def write_i8(path, alpha, size, rgb, align):
    stride = -(-size // align) * align
    # the index of a pixel is its coverage, and the palette turns coverage into the alpha of one colour
    palette = b"".join(struct.pack("<BBBB", rgb[2], rgb[1], rgb[0], a) for a in range(256))
    with open(path, "wb") as f:
        f.write(header(CF_I8, size, stride))
        f.write(palette)
        f.write(rows(alpha, size, stride))


def rule(cat, cfg):
    names = sorted(cat["icons"])
    r = {
        "id": cat["id"],
        "source": cat.get("source", "pois"),
        "filter": {cat["key"]: names},
        "icon_from": cat["key"],
        "icon_only": True,
        "icon_size": cfg.get("icon_size", [[14, 12], [17, 16]]),
        "min_zoom": cfg.get("min_zoom", 14),
    }
    if cfg.get("format", "a8") == "a8":
        r["icon_color"] = "$" + cat["palette"] if cat.get("palette") else cat["color"]
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("config")
    ap.add_argument("--svg-dir", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--style")
    ap.add_argument("--style-out")
    args = ap.parse_args()
    with open(args.config) as f:
        cfg = json.load(f)
    size = int(cfg.get("size", 24))
    fmt = cfg.get("format", "a8")
    align = int(cfg.get("align", 1))
    if fmt not in ("a8", "i8"):
        sys.exit("format must be a8 or i8")
    os.makedirs(args.out, exist_ok=True)
    made, missing, total = {}, [], 0
    for cat in cfg["categories"]:
        rgb = hex_rgb(cat["color"])
        for name, svg in cat["icons"].items():
            src = os.path.join(args.svg_dir, svg)
            if not os.path.isfile(src):
                missing.append(src)
                continue
            if name in made:
                sys.exit("icon name %s is in two categories" % name)
            alpha = render_alpha(src, size)
            out = os.path.join(args.out, name + ".bin")
            write_a8(out, alpha, size, align) if fmt == "a8" else write_i8(out, alpha, size, rgb, align)
            made[name] = out
            total += os.path.getsize(out)
    alias = {}
    for a, t in cfg.get("alias", {}).items():
        if t not in made:
            missing.append("alias %s -> %s" % (a, t))
        elif a in made:
            sys.exit("alias %s is the name of an icon" % a)
        else:
            out = os.path.join(args.out, a + ".bin")
            shutil.copyfile(made[t], out)
            alias[a] = t
            total += os.path.getsize(out)
    print("%d icons and %d aliases, %d bytes (%s, %dx%d)" % (len(made), len(alias), total, fmt, size, size))
    if missing:
        print("missing:", *missing, sep="\n  ", file=sys.stderr)
    if args.style:
        with open(args.style) as f:
            style = json.load(f)
        ids = {c["id"] for c in cfg["categories"]}
        labels = [l for l in style.get("labels", []) if l.get("id") not in ids]
        # after the names of places and streets: what is earlier in the list has the better place, and a name matters more
        icons = []
        for c in cfg["categories"]:
            r = rule(c, cfg)
            r["filter"] = {c["key"]: sorted(set(c["icons"]) | {a for a, t in alias.items() if t in c["icons"]})}
            icons.append(r)
        labels = labels + icons
        style["labels"] = labels
        with open(args.style_out or args.style, "w") as f:
            json.dump(style, f, indent=1, ensure_ascii=False)
        print("style: %d icon rules" % len(cfg["categories"]))


if __name__ == "__main__":
    main()
