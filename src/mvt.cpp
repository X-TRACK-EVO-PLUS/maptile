/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/mvt.h"
#include "maptile/log.h"
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string>

namespace MapTile {

namespace {
    /* Gives back the room that a vector has over what it holds, when that is over an eighth (a copy costs time, and a little room is
     * not worth it) */
    template <typename T>
    void trim(std::vector<T>& v)
    {
        if (v.capacity() - v.size() > v.size() / 8)
            v.shrink_to_fit();
    }

    /* Protocol buffers: a varint is groups of 7 bits, the lowest first, and a byte whose top bit is set is not the last */
    const uint8_t VARINT_PAYLOAD = 0x7f;
    const uint8_t VARINT_MORE = 0x80;
    const int VARINT_PAYLOAD_BITS = 7;
    const int VARINT_MAX_BITS = 64;
    /* The doubles that bound the numbers that a long long can hold: -2^63 is the first in range, 2^63 the first beyond it */
    const double LLONG_LOWER = (double)LLONG_MIN;
    const double LLONG_UPPER = -(double)LLONG_MIN;

    struct Reader {
        const uint8_t* p;
        const uint8_t* end;

        bool eof() const { return p >= end; }

        bool varint(uint64_t& v)
        {
            v = 0;
            for (int shift = 0; shift < VARINT_MAX_BITS; shift += VARINT_PAYLOAD_BITS) {
                if (p >= end)
                    return false;
                uint8_t b = *p++;
                v |= uint64_t(b & VARINT_PAYLOAD) << shift;
                if (!(b & VARINT_MORE))
                    return true;
            }
            return false;
        }

        bool bytes(uint64_t n, Reader& sub)
        {
            if (n > uint64_t(end - p))
                return false;
            sub = { p, p + n };
            p += n;
            return true;
        }

        /* Next field header. `payload` is set for length-delimited fields,
         * `value` for varints and fixed-width ones. */
        bool field(uint32_t& num, uint32_t& wire, uint64_t& value, Reader& payload)
        {
            uint64_t key = 0;
            if (!varint(key))
                return false;
            num = uint32_t(key >> 3);
            wire = uint32_t(key & 7);
            switch (wire) {
            case 0:
                return varint(value);
            case 1:
                if (end - p < 8)
                    return false;
                std::memcpy(&value, p, 8);
                p += 8;
                return true;
            case 2: {
                uint64_t n = 0;
                return varint(n) && bytes(n, payload);
            }
            case 5: {
                if (end - p < 4)
                    return false;
                uint32_t v32;
                std::memcpy(&v32, p, 4);
                value = v32;
                p += 4;
                return true;
            }
            default:
                return false;
            }
        }
    };

    int64_t unzigzag(uint64_t v) { return int64_t(v >> 1) ^ -int64_t(v & 1); }

    std::string numberText(double v)
    {
        /* A whole number is written as an integer, which is nearly all of them and does not need printf. The range test keeps
         * the cast defined: -2^63 is the first number in range, 2^63 the first beyond it, and NaN is in neither. */
        if (v >= LLONG_LOWER && v < LLONG_UPPER && v == (double)(long long)v)
            return std::to_string((long long)v);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", v);
        return buf;
    }

    bool decodeValue(Reader r, MvtValue& out)
    {
        uint32_t num = 0, wire = 0;
        uint64_t v = 0;
        Reader payload { nullptr, nullptr };
        while (!r.eof()) {
            if (!r.field(num, wire, v, payload))
                return false;
            switch (num) {
            case 1:
                out.kind = MvtValue::STRING;
                out.text.assign((const char*)payload.p, size_t(payload.end - payload.p));
                break;
            case 2: {
                float f;
                uint32_t b = uint32_t(v);
                std::memcpy(&f, &b, 4);
                out.kind = MvtValue::NUMBER;
                out.number = f;
                out.text = numberText(out.number);
                break;
            }
            case 3:
                out.kind = MvtValue::NUMBER;
                std::memcpy(&out.number, &v, 8);
                out.text = numberText(out.number);
                break;
            case 4:
                out.kind = MvtValue::NUMBER;
                out.number = (double)(int64_t)v;
                out.text = numberText(out.number);
                break;
            case 5:
                out.kind = MvtValue::NUMBER;
                out.number = (double)v;
                out.text = numberText(out.number);
                break;
            case 6:
                out.kind = MvtValue::NUMBER;
                out.number = (double)unzigzag(v);
                out.text = numberText(out.number);
                break;
            case 7:
                out.kind = MvtValue::BOOL;
                out.number = v ? 1 : 0;
                out.text = v ? "true" : "false";
                break;
            default:
                break;
            }
        }
        return true;
    }

    int16_t clamp16(int64_t v) { return (int16_t)std::max<int64_t>(INT16_MIN, std::min<int64_t>(INT16_MAX, v)); }

    /* The words of a feature's geometry, read from the bytes as they are wanted. A feature may carry the geometry field more than
     * once: the words of the fields run on as one stream, a command and its coordinates may be split between them. */
    struct GeometryWords {
        std::vector<Reader> parts;
        size_t at = 0;

        void reset()
        {
            parts.clear();
            at = 0;
        }

        bool eof()
        {
            while (at < parts.size() && parts[at].eof())
                at++;
            return at >= parts.size();
        }

        /* False at the end of the stream, or on a varint that does not end */
        bool next(uint32_t& word)
        {
            if (eof())
                return false;
            uint64_t v = 0;
            if (!parts[at].varint(v))
                return false;
            word = (uint32_t)v;
            return true;
        }
    };

    /* Geometry command stream -> parts. Polygons are rings without the
     * repeated closing point (ClosePath is implied by the feature type). */
    bool decodeGeometry(GeometryWords& g, MvtFeature& f, MvtLayer& layer)
    {
        int64_t x = 0, y = 0;
        bool open = false;
        auto closePart = [&]() {
            if (open)
                f.partN++;
            open = false;
        };
        f.minX = f.minY = INT16_MAX;
        f.maxX = f.maxY = INT16_MIN;
        while (!g.eof()) {
            uint32_t word = 0;
            if (!g.next(word))
                return false;
            const uint32_t cmd = word & 7, count = word >> 3;
            if (cmd == 1 || cmd == 2) {
                for (uint32_t n = 0; n < count; n++) {
                    uint32_t dx = 0, dy = 0;
                    if (!g.next(dx) || !g.next(dy))
                        return false;
                    x += unzigzag(dx);
                    y += unzigzag(dy);
                    if (cmd == 1) {
                        /* MoveTo opens a new part; points of a POINT feature each get their own */
                        closePart();
                        layer.partStart.push_back((uint32_t)layer.points.size());
                        open = true;
                    }
                    const MvtPoint pt { clamp16(x), clamp16(y) };
                    layer.points.push_back(pt);
                    f.minX = std::min(f.minX, pt.x);
                    f.minY = std::min(f.minY, pt.y);
                    f.maxX = std::max(f.maxX, pt.x);
                    f.maxY = std::max(f.maxY, pt.y);
                }
            } else if (cmd == 7) {
                closePart();
            } else {
                return false;
            }
        }
        closePart();
        return true;
    }

    /* How many varints end inside `r`: the bytes without the continuation bit */
    size_t varintsIn(const Reader& r)
    {
        return (size_t)std::count_if(r.p, r.end, [](uint8_t b) { return (b & VARINT_MORE) == 0; });
    }

    bool decodeLayer(Reader r, MvtLayer& layer)
    {
        uint32_t num = 0, wire = 0;
        uint64_t v = 0;
        Reader payload { nullptr, nullptr };
        std::vector<Reader> featureData;
        while (!r.eof()) {
            if (!r.field(num, wire, v, payload))
                return false;
            switch (num) {
            case 1:
                layer.name.assign((const char*)payload.p, size_t(payload.end - payload.p));
                break;
            case 2:
                featureData.push_back(payload);
                break;
            case 3:
                layer.keys.emplace_back((const char*)payload.p, size_t(payload.end - payload.p));
                break;
            case 4: {
                MvtValue val;
                if (!decodeValue(payload, val))
                    return false;
                layer.values.push_back(std::move(val));
                break;
            }
            case 5:
                layer.extent = (uint32_t)v;
                break;
            default:
                break;
            }
        }
        /* What the features hold, counted before they are read: the arrays are made once, not grown. A tag is a varint, a point
         * two of them, and a part has a command of its own besides. */
        size_t tagWords = 0, geometryWords = 0;
        for (Reader fr : featureData) {
            while (!fr.eof()) {
                if (!fr.field(num, wire, v, payload))
                    return false;
                if (num == 2 && wire == 2)
                    tagWords += varintsIn(payload);
                else if (num == 4 && wire == 2)
                    geometryWords += varintsIn(payload);
            }
        }
        layer.features.reserve(featureData.size());
        layer.tags.reserve(tagWords);
        layer.points.reserve(geometryWords / 2);
        layer.partStart.reserve(featureData.size() + 1);
        GeometryWords geometry;
        size_t tagsDropped = 0;
        for (Reader fr : featureData) {
            MvtFeature f;
            f.part0 = (uint32_t)layer.partStart.size();
            f.tag0 = (uint32_t)layer.tags.size();
            geometry.reset();
            while (!fr.eof()) {
                if (!fr.field(num, wire, v, payload))
                    return false;
                if (num == 2 && wire == 2) {
                    Reader t = payload;
                    uint64_t k, val;
                    while (!t.eof()) {
                        if (!t.varint(k) || !t.varint(val))
                            return false;
                        if (k >= layer.keys.size() || val >= layer.values.size())
                            return false;
                        if (k > UINT16_MAX || val > UINT16_MAX) {
                            tagsDropped++;
                            continue;
                        }
                        layer.tags.push_back((uint16_t)k);
                        layer.tags.push_back((uint16_t)val);
                    }
                } else if (num == 3 && wire == 0) {
                    f.type = v >= 1 && v <= 3 ? (MvtFeature::Type)v : MvtFeature::UNKNOWN;
                } else if (num == 4 && wire == 2) {
                    geometry.parts.push_back(payload);
                }
            }
            f.tagN = (uint32_t)layer.tags.size() - f.tag0;
            f.tagN /= 2;
            f.tag0 /= 2;
            if (!decodeGeometry(geometry, f, layer))
                return false;
            if (f.partN == 0)
                continue;
            layer.features.push_back(f);
        }
        layer.partStart.push_back((uint32_t)layer.points.size());
        if (tagsDropped) {
            MAPTILE_LOGW("mvt layer \"%s\": %u tags name a key or a value beyond the 65536th and are dropped", layer.name.c_str(),
                (unsigned)tagsDropped);
        }
        /* the counts that the arrays were made for are upper bounds; what is left over is memory that a kept tile holds for good */
        trim(layer.points);
        trim(layer.partStart);
        trim(layer.features);
        return true;
    }

} // namespace

int MvtLayer::keyIndex(const char* key) const
{
    for (size_t i = 0; i < keys.size(); i++)
        if (keys[i] == key)
            return (int)i;
    return -1;
}

int MvtLayer::valueOf(const MvtFeature& f, int keyIdx) const
{
    for (uint32_t i = 0; i < f.tagN; i++) {
        uint32_t t = (f.tag0 + i) * 2;
        if ((int)tags[t] == keyIdx)
            return (int)tags[t + 1];
    }
    return -1;
}

const std::string& MvtLayer::text(const MvtFeature& f, int keyIdx) const
{
    static const std::string none;
    int v = keyIdx < 0 ? -1 : valueOf(f, keyIdx);
    return v < 0 ? none : values[v].text;
}

const MvtLayer* MvtTile::find(const std::string& name) const
{
    for (const auto& l : layers)
        if (l.name == name)
            return &l;
    return nullptr;
}

size_t MvtTile::memoryBytes() const
{
    size_t n = sizeof(*this);
    for (const auto& l : layers) {
        n += l.points.capacity() * sizeof(MvtPoint) + l.features.capacity() * sizeof(MvtFeature)
            + l.partStart.capacity() * 4 + l.tags.capacity() * sizeof(uint16_t) + l.values.capacity() * sizeof(MvtValue)
            + l.keys.capacity() * sizeof(std::string);
    }
    return n;
}

bool decodeMvt(const uint8_t* data, size_t size, MvtTile& out)
{
    Reader r { data, data + size };
    uint32_t num = 0, wire = 0;
    uint64_t v = 0;
    Reader payload { nullptr, nullptr };
    while (!r.eof()) {
        if (!r.field(num, wire, v, payload))
            return false;
        if (num == 3 && wire == 2) {
            out.layers.emplace_back();
            if (!decodeLayer(payload, out.layers.back())) {
                out.layers.pop_back();
                return false;
            }
        }
    }
    return true;
}

} // namespace MapTile
