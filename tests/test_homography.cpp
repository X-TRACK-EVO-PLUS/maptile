#include "maptile/homography.h"
#include "test_common.h"
using namespace MapTile;

namespace {
/* a 100 x 100 bitmap onto a trapezoid, as the far edge of a tile looks when the map is tilted */
const Vec2 TRAPEZOID[4] = { { 30, 0 }, { 70, 0 }, { 100, 100 }, { 0, 100 } };

void checkPoint(const Homography& h, Vec2 p, float ex, float ey)
{
    const Vec2 r = h.apply(p);
    CHECK(r.x == doctest::Approx(ex).epsilon(1e-4).scale(1));
    CHECK(r.y == doctest::Approx(ey).epsilon(1e-4).scale(1));
}
} // namespace

TEST_CASE("Homography: the corners of the rectangle go to the corners of the quad")
{
    Homography h;
    REQUIRE(Homography::rectToQuad(100, 100, TRAPEZOID, h));
    checkPoint(h, { 0, 0 }, 30, 0);
    checkPoint(h, { 100, 0 }, 70, 0);
    checkPoint(h, { 100, 100 }, 100, 100);
    checkPoint(h, { 0, 100 }, 0, 100);
}

TEST_CASE("Homography: the middle of the rectangle is not the middle of the quad")
{
    /* solved on paper: x = (40 u - 30 v + 30) / (1 - 0.6 v), y = 40 v / (1 - 0.6 v) */
    Homography h;
    REQUIRE(Homography::rectToQuad(100, 100, TRAPEZOID, h));
    checkPoint(h, { 50, 50 }, 35.0f / 0.7f, 20.0f / 0.7f);
    /* a straight line stays straight: the middle of an edge goes to the point of the edge that the division gives */
    checkPoint(h, { 50, 0 }, 50, 0);
    checkPoint(h, { 0, 50 }, 15.0f / 0.7f, 20.0f / 0.7f);
}

TEST_CASE("Homography: the size of the rectangle scales the matrix")
{
    Homography a, b;
    REQUIRE(Homography::rectToQuad(100, 100, TRAPEZOID, a));
    REQUIRE(Homography::rectToQuad(256, 128, TRAPEZOID, b));
    const Vec2 pa = a.apply({ 40, 25 });
    const Vec2 pb = b.apply({ 40 * 2.56f, 25 * 1.28f });
    CHECK(pb.x == doctest::Approx(pa.x).epsilon(1e-4));
    CHECK(pb.y == doctest::Approx(pa.y).epsilon(1e-4));
}

TEST_CASE("Homography: a parallelogram is an affine transform")
{
    const Vec2 q[4] = { { 10, 20 }, { 110, 20 }, { 130, 70 }, { 30, 70 } };
    Homography h;
    REQUIRE(Homography::rectToQuad(100, 50, q, h));
    CHECK(h.m[2][0] == 0);
    CHECK(h.m[2][1] == 0);
    CHECK(h.m[2][2] == 1);
    checkPoint(h, { 50, 25 }, 70, 45);
}

TEST_CASE("Homography: a quad that turns the other way is the mirror image")
{
    const Vec2 q[4] = { { 100, 0 }, { 0, 0 }, { 0, 100 }, { 100, 100 } };
    Homography h;
    REQUIRE(Homography::rectToQuad(100, 100, q, h));
    checkPoint(h, { 0, 0 }, 100, 0);
    checkPoint(h, { 100, 100 }, 0, 100);
}

TEST_CASE("Homography: no transform for a quad that is not a quad")
{
    Homography h;
    /* the same corner twice, three corners in a line */
    const Vec2 same[4] = { { 0, 0 }, { 0, 0 }, { 100, 100 }, { 0, 100 } };
    CHECK_FALSE(Homography::rectToQuad(100, 100, same, h));
    const Vec2 line[4] = { { 0, 0 }, { 50, 0 }, { 100, 0 }, { 100, 100 } };
    CHECK_FALSE(Homography::rectToQuad(100, 100, line, h));
    /* a bow tie, and a quad with a dent */
    const Vec2 bow[4] = { { 0, 0 }, { 100, 100 }, { 100, 0 }, { 0, 100 } };
    CHECK_FALSE(Homography::rectToQuad(100, 100, bow, h));
    const Vec2 dent[4] = { { 0, 0 }, { 100, 0 }, { 50, 20 }, { 0, 100 } };
    CHECK_FALSE(Homography::rectToQuad(100, 100, dent, h));
    /* no size */
    CHECK_FALSE(Homography::rectToQuad(0, 100, TRAPEZOID, h));
    CHECK_FALSE(Homography::rectToQuad(100, -1, TRAPEZOID, h));
    /* not a number */
    const Vec2 nan[4] = { { 0, 0 }, { std::nanf(""), 0 }, { 100, 100 }, { 0, 100 } };
    CHECK_FALSE(Homography::rectToQuad(100, 100, nan, h));
}

TEST_CASE("Homography: a quad that reaches the vanishing line has no transform")
{
    /* the far edge is a point nearly (a twenty thousandth of the near one): the far side of the bitmap is stretched without end */
    const Vec2 far[4] = { { 49.9975f, 0 }, { 50.0025f, 0 }, { 100, 100 }, { 0, 100 } };
    Homography h;
    CHECK_FALSE(Homography::rectToQuad(100, 100, far, h));
    /* a trapezoid with a far edge a tenth of the near edge is fine */
    const Vec2 ok[4] = { { 45, 0 }, { 55, 0 }, { 100, 100 }, { 0, 100 } };
    CHECK(Homography::rectToQuad(100, 100, ok, h));
}

TEST_CASE("Homography: a failed transform leaves the result as it was")
{
    Homography h;
    REQUIRE(Homography::rectToQuad(100, 100, TRAPEZOID, h));
    const float m00 = h.m[0][0];
    const Vec2 bow[4] = { { 0, 0 }, { 100, 100 }, { 100, 0 }, { 0, 100 } };
    CHECK_FALSE(Homography::rectToQuad(100, 100, bow, h));
    CHECK(h.m[0][0] == m00);
}

TEST_CASE("Homography: thenTranslate moves the result, also with a perspective")
{
    Homography h;
    REQUIRE(Homography::rectToQuad(100, 100, TRAPEZOID, h));
    const Homography moved = h.thenTranslate(-12, 7);
    const Vec2 pts[] = { { 0, 0 }, { 100, 0 }, { 50, 50 }, { 20, 90 }, { 100, 100 } };
    for (const Vec2& p : pts) {
        const Vec2 a = h.apply(p);
        const Vec2 b = moved.apply(p);
        CHECK(b.x == doctest::Approx(a.x - 12).epsilon(1e-4).scale(1));
        CHECK(b.y == doctest::Approx(a.y + 7).epsilon(1e-4).scale(1));
    }
    /* adding to the third column instead would move the points by w times too little, which is the mistake to avoid */
    CHECK(moved.m[0][2] == doctest::Approx(h.m[0][2] + (-12) * h.m[2][2]));
    CHECK(moved.m[0][1] == doctest::Approx(h.m[0][1] + (-12) * h.m[2][1]));
    CHECK(moved.m[2][1] == h.m[2][1]);
}

TEST_CASE("Homography: the default is the identity")
{
    const Homography h;
    checkPoint(h, { 12, 34 }, 12, 34);
    CHECK(h.w({ 5, 6 }) == 1);
}
