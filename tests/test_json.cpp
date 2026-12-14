#include "json.h"
#include "test_common.h"
#include <string>

using namespace MapTile;

namespace {

bool parse(const std::string& text, Json& out, std::string& error) { return parseJson(text.data(), text.size(), out, error); }

/* The error that parsing `text` gives; the test fails if there is none */
std::string errorOf(const std::string& text)
{
    Json j;
    std::string error;
    INFO("text: " << text.substr(0, 40));
    REQUIRE_FALSE(parse(text, j, error));
    return error;
}

}

TEST_CASE("parseJson: numbers, words, strings and the containers of them")
{
    Json j;
    std::string err;
    REQUIRE(parse(R"({"n": -12.5e1, "i": 7, "t": true, "f": false, "z": null, "s": "x", "a": [1, [2]], "o": {"k": {}}})", j, err));
    REQUIRE(j.isObj());
    REQUIRE(j.o.size() == 8);
    CHECK(j.get("n")->isNum());
    CHECK(j.get("n")->n == doctest::Approx(-125));
    CHECK(j.get("i")->n == 7);
    CHECK(j.get("t")->type == Json::BOOL);
    CHECK(j.get("t")->b);
    CHECK(j.get("f")->type == Json::BOOL);
    CHECK_FALSE(j.get("f")->b);
    CHECK(j.get("z")->type == Json::NUL);
    CHECK(j.get("s")->isStr());
    CHECK(j.get("s")->s == "x");
    REQUIRE(j.get("a")->isArr());
    REQUIRE(j.get("a")->a.size() == 2);
    CHECK(j.get("a")->a[1].a[0].n == 2);
    CHECK(j.get("o")->get("k")->isObj());
    CHECK(j.get("o")->get("k")->o.empty());
    CHECK(j.get("nothing") == nullptr);
    /* the order of the keys is the order of the text */
    CHECK(j.o[0].first == "n");
    CHECK(j.o[7].first == "o");
}

TEST_CASE("parseJson: an empty object and an empty array, and every kind of white space between the tokens")
{
    Json j;
    std::string err;
    REQUIRE(parse("{}", j, err));
    CHECK(j.isObj());
    CHECK(j.o.empty());
    Json a;
    REQUIRE(parse("[]", a, err));
    CHECK(a.isArr());
    CHECK(a.a.empty());
    Json w;
    REQUIRE(parse(" \t\r\n{ \n\"a\"\t:\r[ 1 ,\n2 ] }\r\n ", w, err));
    CHECK(w.get("a")->a.size() == 2);
}

TEST_CASE("parseJson: the escapes of a string")
{
    Json j;
    std::string err;
    REQUIRE(parse(R"("a\nb\tc\rd\be\ff\"g\\h\/i")", j, err));
    CHECK(j.s == std::string("a\nb\tc\rd\be\ff\"g\\h/i"));
    /* \u: one byte, two, three, and a pair of surrogates for four; the hex digits in either case */
    Json u;
    REQUIRE(parse(R"("\u0041\u00e9\u00E9\u20AC\ud83d\ude00")", u, err));
    CHECK(u.s == std::string("A\xC3\xA9\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80"));
    /* a high surrogate with no low one after it is written as it is (three bytes), and the text goes on */
    Json lone;
    REQUIRE(parse(R"("\ud83dx")", lone, err));
    CHECK(lone.s.size() == 4);
    CHECK(lone.s.back() == 'x');
}

TEST_CASE("parseJson: what is wrong is refused, and the message says what")
{
    const struct {
        const char* text;
        const char* says;
    } bad[] = {
        { "", "unexpected end" },
        { "   ", "unexpected end" },
        { "[", "unexpected end" },
        { "{", "expected string" },
        { "{1:2}", "expected string" },
        { "{\"a\"", "expected ':'" },
        { "{\"a\" 1}", "expected ':'" },
        { "{\"a\":1 \"b\":2}", "expected ',' or '}'" },
        { "{\"a\":1", "expected ',' or '}'" },
        { "[1 2]", "expected ',' or ']'" },
        { "[1", "expected ',' or ']'" },
        { "\"abc", "unterminated string" },
        { "\"abc\\", "unterminated string" },
        { "\"\\u12\"", "bad \\u escape" },
        { "\"\\u12zz\"", "bad \\u escape" },
        { "\"\\ud83d\\uZZZZ\"", "bad \\u escape" },
        { "@", "unexpected character" },
        { "tru", "unexpected character" },
        { "nul", "unexpected character" },
    };

    for (const auto& b : bad) {
        INFO(b.text);
        CHECK(errorOf(b.text).find(b.says) != std::string::npos);
    }
}

TEST_CASE("parseJson: the message has the place of the fault, and what follows the value is refused")
{
    CHECK(errorOf("[1, @]") == "unexpected character at byte offset 4");
    CHECK(errorOf("1 2") == "trailing data");
    CHECK(errorOf("{} {}") == "trailing data");
    Json j;
    std::string err;
    CHECK(parse("{}  \n", j, err)); /* white space after it is not data */
}

TEST_CASE("parseJson: nesting has a limit, and the limit is the same for arrays and objects")
{
    auto nested = [](int depth, const char* open, const char* close) {
        std::string s;
        for (int i = 0; i < depth; i++)
            s += open;
        for (int i = 0; i < depth; i++)
            s += close;
        return s;
    };
    Json j;
    std::string err;
    CHECK(parse(nested(64, "[", "]"), j, err));
    CHECK(errorOf(nested(65, "[", "]")).find("nesting too deep") != std::string::npos);
    /* each level of an object is a key and a value: {"a":{"a": ... */
    std::string objects;
    for (int i = 0; i < 65; i++)
        objects += "{\"a\":";
    objects += "1";
    for (int i = 0; i < 65; i++)
        objects += "}";
    CHECK(errorOf(objects).find("nesting too deep") != std::string::npos);
}

TEST_CASE("parseJson: the first fault is the one that is reported")
{
    /* the object is not closed and the array in it is not either: the message is of the array, which comes first */
    const std::string e = errorOf("{\"a\": [1 2");
    CHECK(e.find("expected ',' or ']'") != std::string::npos);
}
