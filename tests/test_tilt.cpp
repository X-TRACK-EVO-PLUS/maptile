#include "maptile/tilt.h"
#include "test_common.h"
#include <cmath>
#include <initializer_list>
using namespace MapTile;

namespace {
Tilt make(float pitch, float eye = 720)
{
    Tilt t;
    t.pitch = pitch;
    t.eye = eye;
    return t;
}
} // namespace

TEST_CASE("Tilt: pitch 0 leaves every point where it is")
{
    const Tilt t = make(0);
    CHECK_FALSE(t.tilted());
    for (Vec2 p : { Vec2 { 0, 0 }, Vec2 { 100, -200 }, Vec2 { -240, 240 } }) {
        Vec2 s;
        REQUIRE(t.project(p, s));
        CHECK(s.x == doctest::Approx(p.x));
        CHECK(s.y == doctest::Approx(p.y));
    }
}

TEST_CASE("Tilt: the centre stays, the far side gets smaller, the near side larger")
{
    const Tilt t = make(45);
    Vec2 s;
    REQUIRE(t.project({ 0, 0 }, s));
    CHECK(s.x == doctest::Approx(0));
    CHECK(s.y == doctest::Approx(0));
    Vec2 farP, nearP;
    REQUIRE(t.project({ 100, -200 }, farP));
    REQUIRE(t.project({ 100, 200 }, nearP));
    CHECK(farP.x < 100);
    CHECK(nearP.x > 100);
    /* the far point is nearer to the centre than it was, by more than the near point is further: the view is foreshortened */
    CHECK(std::fabs(farP.y) < 200);
}

TEST_CASE("Tilt: a point that is behind the eye has no place")
{
    const Tilt t = make(60, 100);
    Vec2 s;
    CHECK_FALSE(t.project({ 0, 200 }, s)); /* depth = 100 - 200 sin 60 < 0 */
    CHECK(t.project({ 0, -200 }, s));
}

TEST_CASE("Tilt: unproject undoes project")
{
    for (float pitch : { 10.0f, 45.0f, 70.0f }) {
        const Tilt t = make(pitch);
        for (Vec2 p : { Vec2 { 0, 0 }, Vec2 { 120, -300 }, Vec2 { -200, 150 }, Vec2 { 30, 200 } }) {
            Vec2 s, back;
            REQUIRE(t.project(p, s));
            REQUIRE(t.unproject(s, back));
            CHECK(back.x == doctest::Approx(p.x).epsilon(1e-3).scale(1));
            CHECK(back.y == doctest::Approx(p.y).epsilon(1e-3).scale(1));
        }
    }
}

TEST_CASE("Tilt: there is nothing at or above the horizon")
{
    const Tilt t = make(60);
    const float horizon = t.horizonY();
    CHECK(horizon == doctest::Approx(-720.0f / std::tan(60.0f * (float)DEG_TO_RAD)));
    Vec2 g;
    CHECK_FALSE(t.unproject({ 0, horizon }, g));
    CHECK_FALSE(t.unproject({ 0, horizon - 10 }, g));
    CHECK(t.unproject({ 0, horizon + 10 }, g));
    /* a point of the ground that is very far is just below the horizon */
    Vec2 s;
    REQUIRE(t.project({ 0, -1e6f }, s));
    CHECK(s.y > horizon);
    CHECK(s.y == doctest::Approx(horizon).epsilon(1e-2).scale(1));
    CHECK(make(0).horizonY() < -1e30f);
}

TEST_CASE("Tilt: a point over the ground is seen higher up the screen, and nearer")
{
    /* no tilt: straight over the centre it is still at the centre, and over any point it is bigger by the distance */
    const Tilt flat = make(0);
    Vec2 s;
    REQUIRE(flat.project({ 0, 0 }, 100, s));
    CHECK(s.x == doctest::Approx(0));
    CHECK(s.y == doctest::Approx(0));
    REQUIRE(flat.project({ 100, 50 }, 360, s));
    CHECK(s.x == doctest::Approx(100.0f * 720 / 360));
    CHECK(s.y == doctest::Approx(50.0f * 720 / 360));
    /* at height 0 it is the point of the ground */
    const Tilt t = make(50);
    Vec2 ground, raised;
    REQUIRE(t.project({ 30, -40 }, ground));
    REQUIRE(t.project({ 30, -40 }, 0, raised));
    CHECK(raised.x == doctest::Approx(ground.x));
    CHECK(raised.y == doctest::Approx(ground.y));
    /* raised, it is higher on the screen */
    REQUIRE(t.project({ 30, -40 }, 40, raised));
    CHECK(raised.y < ground.y);
    /* and past the plane of the eye it is nowhere */
    CHECK_FALSE(t.project({ 0, 0 }, 720 / std::cos(50.0f * (float)DEG_TO_RAD) + 1, raised));
    /* the eye is over the ground at the distance times the sine of the pitch, from the centre, and no side */
    const Vec2 eye = t.eyeOnGround();
    CHECK(eye.x == 0);
    CHECK(eye.y == doctest::Approx(720 * std::sin(50.0f * (float)DEG_TO_RAD)));
    CHECK(t.depthAt(0) == doctest::Approx(720));
    CHECK(t.depthAt(-100) > t.depthAt(100));
}
