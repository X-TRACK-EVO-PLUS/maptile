/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "json.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace MapTile {

namespace {
    /* UTF-8 (RFC 3629): the code points that take 1, 2, 3 and 4 bytes, the top bits of the first byte of each, and of the others */
    const unsigned UTF8_2_BYTE_FROM = 0x80;
    const unsigned UTF8_3_BYTE_FROM = 0x800;
    const unsigned UTF8_4_BYTE_FROM = 0x10000;
    const unsigned UTF8_LEAD_2 = 0xc0, UTF8_LEAD_3 = 0xe0, UTF8_LEAD_4 = 0xf0;
    const unsigned UTF8_CONTINUATION = 0x80;
    const unsigned UTF8_PAYLOAD = 0x3f;
    /* UTF-16 (RFC 2781): a high surrogate (10 bits) and a low one (10 bits) make a code point beyond the first 65536 */
    const unsigned SURROGATE_HIGH_FROM = 0xd800;
    const unsigned SURROGATE_LOW_FROM = 0xdc00;
    const unsigned SURROGATE_BITS = 10;

    struct Parser {
        const char* p;
        const char* end;
        std::string err;
        int depth = 0;

        bool fail(const char* what)
        {
            if (err.empty()) {
                char buf[64];
                std::snprintf(buf, sizeof buf, "%s at byte offset %d", what, (int)(p - start));
                err = buf;
            }
            return false;
        }

        const char* start = nullptr;

        void ws()
        {
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
                p++;
        }

        bool lit(const char* word)
        {
            size_t n = std::strlen(word);
            if ((size_t)(end - p) >= n && std::memcmp(p, word, n) == 0) {
                p += n;
                return true;
            }
            return false;
        }

        static void utf8(std::string& out, unsigned cp)
        {
            if (cp < UTF8_2_BYTE_FROM) {
                out += (char)cp;
            } else if (cp < UTF8_3_BYTE_FROM) {
                out += (char)(UTF8_LEAD_2 | (cp >> 6));
                out += (char)(UTF8_CONTINUATION | (cp & UTF8_PAYLOAD));
            } else if (cp < UTF8_4_BYTE_FROM) {
                out += (char)(UTF8_LEAD_3 | (cp >> 12));
                out += (char)(UTF8_CONTINUATION | ((cp >> 6) & UTF8_PAYLOAD));
                out += (char)(UTF8_CONTINUATION | (cp & UTF8_PAYLOAD));
            } else {
                out += (char)(UTF8_LEAD_4 | (cp >> 18));
                out += (char)(UTF8_CONTINUATION | ((cp >> 12) & UTF8_PAYLOAD));
                out += (char)(UTF8_CONTINUATION | ((cp >> 6) & UTF8_PAYLOAD));
                out += (char)(UTF8_CONTINUATION | (cp & UTF8_PAYLOAD));
            }
        }

        bool hex4(unsigned& v)
        {
            if (end - p < 4)
                return false;
            v = 0;
            for (int i = 0; i < 4; i++) {
                char c = *p++;
                v <<= 4;
                if (c >= '0' && c <= '9')
                    v |= c - '0';
                else if (c >= 'a' && c <= 'f')
                    v |= c - 'a' + 10;
                else if (c >= 'A' && c <= 'F')
                    v |= c - 'A' + 10;
                else
                    return false;
            }
            return true;
        }

        bool string(std::string& out)
        {
            if (p >= end || *p != '"')
                return fail("expected string");
            p++;
            while (p < end && *p != '"') {
                if (*p != '\\') {
                    out += *p++;
                    continue;
                }
                p++;
                if (p >= end)
                    break;
                char c = *p++;
                switch (c) {
                case 'n':
                    out += '\n';
                    break;
                case 't':
                    out += '\t';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 'b':
                    out += '\b';
                    break;
                case 'f':
                    out += '\f';
                    break;
                case 'u': {
                    unsigned cp;
                    if (!hex4(cp))
                        return fail("bad \\u escape");
                    if (cp >= SURROGATE_HIGH_FROM && cp < SURROGATE_LOW_FROM && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        unsigned lo;
                        if (!hex4(lo))
                            return fail("bad \\u escape");
                        cp = UTF8_4_BYTE_FROM + ((cp - SURROGATE_HIGH_FROM) << SURROGATE_BITS) + (lo - SURROGATE_LOW_FROM);
                    }
                    utf8(out, cp);
                    break;
                }
                default:
                    out += c; /* " \ / */
                }
            }
            if (p >= end)
                return fail("unterminated string");
            p++;
            return true;
        }

        bool value(Json& v)
        {
            ws();
            if (p >= end)
                return fail("unexpected end");
            if (++depth > 64)
                return fail("nesting too deep");
            bool ok = false;
            char c = *p;
            if (c == '{') {
                p++;
                v.type = Json::OBJ;
                ws();
                if (p < end && *p == '}') {
                    p++;
                    ok = true;
                } else {
                    for (;;) {
                        ws();
                        std::string key;
                        if (!string(key))
                            break;
                        ws();
                        if (p >= end || *p++ != ':') {
                            fail("expected ':'");
                            break;
                        }
                        v.o.emplace_back(std::move(key), Json());
                        if (!value(v.o.back().second))
                            break;
                        ws();
                        if (p < end && *p == ',') {
                            p++;
                            continue;
                        }
                        if (p < end && *p == '}') {
                            p++;
                            ok = true;
                        } else {
                            fail("expected ',' or '}'");
                        }
                        break;
                    }
                }
            } else if (c == '[') {
                p++;
                v.type = Json::ARR;
                ws();
                if (p < end && *p == ']') {
                    p++;
                    ok = true;
                } else {
                    for (;;) {
                        v.a.emplace_back();
                        if (!value(v.a.back()))
                            break;
                        ws();
                        if (p < end && *p == ',') {
                            p++;
                            continue;
                        }
                        if (p < end && *p == ']') {
                            p++;
                            ok = true;
                        } else {
                            fail("expected ',' or ']'");
                        }
                        break;
                    }
                }
            } else if (c == '"') {
                v.type = Json::STR;
                ok = string(v.s);
            } else if (lit("true")) {
                v.type = Json::BOOL;
                v.b = true;
                ok = true;
            } else if (lit("false")) {
                v.type = Json::BOOL;
                ok = true;
            } else if (lit("null")) {
                ok = true;
            } else {
                char* e = nullptr;
                v.n = std::strtod(p, &e);
                if (e && e != p) {
                    v.type = Json::NUM;
                    p = e;
                    ok = true;
                } else {
                    fail("unexpected character");
                }
            }
            depth--;
            return ok;
        }
    };

} // namespace

bool parseJson(const char* text, size_t size, Json& out, std::string& error)
{
    Parser ps;
    ps.p = ps.start = text;
    ps.end = text + size;
    if (!ps.value(out)) {
        error = ps.err;
        return false;
    }
    ps.ws();
    if (ps.p != ps.end) {
        error = "trailing data";
        return false;
    }
    return true;
}

} // namespace MapTile
