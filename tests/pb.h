#ifndef TEST_PB_H
#define TEST_PB_H
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

/* The tests that need a tile the test data does not have write it by hand: just enough protobuf for that */
namespace pb {

struct Pb {
    std::vector<uint8_t> b;

    Pb& varint(uint64_t v)
    {
        while (v >= 0x80) {
            b.push_back((uint8_t)(v | 0x80));
            v >>= 7;
        }
        b.push_back((uint8_t)v);
        return *this;
    }

    Pb& key(uint32_t num, uint32_t wire) { return varint((uint64_t)num << 3 | wire); }

    Pb& number(uint32_t num, uint64_t v) { return key(num, 0).varint(v); }

    Pb& bytes(uint32_t num, const std::vector<uint8_t>& payload)
    {
        key(num, 2).varint(payload.size());
        b.insert(b.end(), payload.begin(), payload.end());
        return *this;
    }

    Pb& text(uint32_t num, const std::string& s) { return bytes(num, std::vector<uint8_t>(s.begin(), s.end())); }

    Pb& fixed64(uint32_t num, double d)
    {
        key(num, 1);
        uint8_t raw[8];
        std::memcpy(raw, &d, 8);
        b.insert(b.end(), raw, raw + 8);
        return *this;
    }

    Pb& fixed32(uint32_t num, float f)
    {
        key(num, 5);
        uint8_t raw[4];
        std::memcpy(raw, &f, 4);
        b.insert(b.end(), raw, raw + 4);
        return *this;
    }
};

inline uint64_t zigzag(int64_t v) { return ((uint64_t)v << 1) ^ (uint64_t)(v < 0 ? -1 : 0); }

inline std::vector<uint8_t> packed(std::initializer_list<uint64_t> words)
{
    Pb p;
    for (uint64_t w : words)
        p.varint(w);
    return p.b;
}

} // namespace pb

#endif // TEST_PB_H
