#include "maptile/geom.h"
#include "test_common.h"

using namespace MapTile;

TEST_CASE("Color::parse: the three forms, in either case, and what is not a colour")
{
    Color c;
    REQUIRE(Color::parse("#abc", c));
    CHECK(c == Color { 0xaa, 0xbb, 0xcc, 255 });
    REQUIRE(Color::parse("#ABC", c));
    CHECK(c == Color { 0xaa, 0xbb, 0xcc, 255 });
    REQUIRE(Color::parse("#1a2B3c", c));
    CHECK(c == Color { 0x1a, 0x2b, 0x3c, 255 });
    REQUIRE(Color::parse("#FFEEDD80", c));
    CHECK(c == Color { 0xff, 0xee, 0xdd, 0x80 });
    REQUIRE(Color::parse("#00000000", c));
    CHECK(c.a == 0);

    /* a refusal leaves the colour as it was */
    c = Color { 1, 2, 3, 4 };
    CHECK_FALSE(Color::parse(nullptr, c));
    CHECK_FALSE(Color::parse("", c));
    CHECK_FALSE(Color::parse("abc", c)); /* no # */
    CHECK_FALSE(Color::parse("#", c));
    CHECK_FALSE(Color::parse("#ab", c));
    CHECK_FALSE(Color::parse("#abcd", c));
    CHECK_FALSE(Color::parse("#abcde", c));
    CHECK_FALSE(Color::parse("#abcdefg", c));
    CHECK_FALSE(Color::parse("#abcdefabc", c));
    CHECK_FALSE(Color::parse("#ggg", c));
    CHECK_FALSE(Color::parse("#12345g", c));
    CHECK(c == Color { 1, 2, 3, 4 });
}

TEST_CASE("Color::rgb and Matrix: the colour of a number, and a matrix and its inverse")
{
    CHECK(Color::rgb(0x336699) == Color { 0x33, 0x66, 0x99, 255 });
    CHECK_FALSE(Color::rgb(0x336699) == Color::rgb(0x336698));

    const Matrix m = Matrix::translate(10, -5) * Matrix::rotate(30) * Matrix::scale(2, 3);
    const Vec2 p = m.apply({ 4, 7 });
    const Vec2 back = m.inverse().apply(p);
    CHECK(back.x == doctest::Approx(4).epsilon(1e-4));
    CHECK(back.y == doctest::Approx(7).epsilon(1e-4));

    /* a matrix that squashes everything to a line has no inverse: it gives a matrix that sends everything to the same place */
    const Matrix flat = Matrix::scale(0, 1);
    const Vec2 a = flat.inverse().apply({ 3, 4 }), b = flat.inverse().apply({ -9, 8 });
    CHECK(a.x == b.x);
    CHECK(a.y == b.y);
}

TEST_CASE("Rect: rectangles that touch only at an edge do not intersect")
{
    const Rect r { 0, 0, 10, 10 };
    CHECK(r.intersects({ 5, 5, 15, 15 }));
    CHECK(r.intersects({ -5, -5, 1, 1 }));
    CHECK_FALSE(r.intersects({ 10, 0, 20, 10 }));
    CHECK_FALSE(r.intersects({ 0, 10, 10, 20 }));
    CHECK_FALSE(r.intersects({ -10, 0, 0, 10 }));
    CHECK_FALSE(r.intersects({ 11, 11, 12, 12 }));
}
