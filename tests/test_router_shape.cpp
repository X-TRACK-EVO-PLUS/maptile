#include "maptile/router.h"
#include "maptile/routing_graph.h"
#include "rng_builder.h"
#include "temp_dir.h"
#include "test_common.h"
#include <cstring>
#include <string>
using namespace MapTile;

/*
 * Version 2 routing tiles carry the bends of a road between two nodes. The roads here are written by hand so that the points that
 * a route must pass are known to the last unit.
 */
namespace {
const double LON = 116.400, LAT = 39.900;

/* the position of a point `du` units of RNG_SHAPE_UNIT from the node A, in degrees */
double lonOf(int32_t units) { return (int32_t)(LON * 1e7) * 1e-7 + units * RNG_SHAPE_UNIT * RNG_UNIT_DEGREES; }

double latOf(int32_t units) { return (int32_t)(LAT * 1e7) * 1e-7 + units * RNG_SHAPE_UNIT * RNG_UNIT_DEGREES; }

/*
 *   A ---- B ---- C       A to B: bends through two points (one block, shared by both directions)
 *                         B to C: straight
 */
struct Bent {
    TempDir dir;
    int x = 0, y = 0;
    rng::Tile tile;

    Bent()
    {
        RoutingGraph g;
        g.lonLatToTile(LON, LAT, x, y);
        tile.node(LON, LAT, 0); /* A */
        tile.node(LON + 0.002, LAT, 2); /* B */
        tile.node(LON + 0.004, LAT, 4); /* C */
        tile.edge(1, 170); /* 0: A to B */
        tile.edge(0, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, 1); /* 1: B to A */
        tile.edge(2, 170); /* 2: B to C */
        tile.edge(1, 170); /* 3: C to B */
        tile.nodes[0].firstEdge = 0;
        tile.nodes[1].firstEdge = 1;
        tile.edges[1].nextEdge = 1;
        tile.nodes[2].firstEdge = 3;
        /* from A: up 5 units, along 100; then up 3 and along 100 */
        const uint32_t at = tile.block({ { 100, 5 }, { 100, -8 } });
        tile.shape(0, at);
        tile.shape(1, at | RNG_SHAPE_REVERSED);
    }

    RouteResult route(double fromLon, double toLon)
    {
        REQUIRE(rng::write(dir, x, y, tile));
        Router router;
        const std::string fmt = rng::format(dir);
        router.setDataPath(fmt.c_str());
        router.setCacheSize(8);
        return router.findRoute({ fromLon, LAT }, { toLon, LAT });
    }
};
}

TEST_CASE("RoutingGraph: the shape of an edge is read from a version 2 tile")
{
    Bent b;
    REQUIRE(rng::write(b.dir, b.x, b.y, b.tile));
    RoutingGraph g;
    const std::string fmt = rng::format(b.dir);
    g.setDataPath(fmt.c_str());
    TileBlock* t = g.getTile(b.x, b.y);
    REQUIRE(t != nullptr);
    CHECK(t->header.version == 2);
    CHECK(t->shapeRef.size() == t->edges.size());
    std::vector<RngShapePoint> pts;
    SUBCASE("forward: the steps are added up from the node the edge leaves")
    {
        REQUIRE(t->edgeShape(0, 0, pts));
        REQUIRE(pts.size() == 2);
        CHECK(pts[0].lon == t->nodes[0].lon + 100 * RNG_SHAPE_UNIT);
        CHECK(pts[0].lat == t->nodes[0].lat + 5 * RNG_SHAPE_UNIT);
        CHECK(pts[1].lon == t->nodes[0].lon + 200 * RNG_SHAPE_UNIT);
        CHECK(pts[1].lat == t->nodes[0].lat - 3 * RNG_SHAPE_UNIT);
    }
    SUBCASE("the other direction shares the block and gives the same points the other way round")
    {
        REQUIRE(t->edgeShape(1, 1, pts));
        REQUIRE(pts.size() == 2);
        CHECK(pts[0].lon == t->nodes[0].lon + 200 * RNG_SHAPE_UNIT);
        CHECK(pts[1].lon == t->nodes[0].lon + 100 * RNG_SHAPE_UNIT);
    }
    SUBCASE("a straight edge adds nothing and is not a fault")
    {
        CHECK(t->edgeShape(2, 1, pts));
        CHECK(pts.empty());
    }
    SUBCASE("an edge or a node that does not exist is refused")
    {
        CHECK_FALSE(t->edgeShape(99, 0, pts));
        CHECK_FALSE(t->edgeShape(0, 99, pts));
        CHECK(pts.empty());
    }
    SUBCASE("a tile without shape has none to give")
    {
        TileBlock plain = *t;
        plain.shapeRef.clear();
        CHECK_FALSE(plain.edgeShape(0, 0, pts));
    }
    SUBCASE("a block that runs past the end of the blob is refused and appends nothing")
    {
        TileBlock cut = *t;
        cut.shapeBlob.resize(cut.shapeBlob.size() - 1);
        CHECK_FALSE(cut.edgeShape(0, 0, pts));
        CHECK(pts.empty());
        cut.shapeRef[0] = 1000; /* an offset out of the blob */
        CHECK_FALSE(cut.edgeShape(0, 0, pts));
    }
    SUBCASE("a target that is not a node is refused")
    {
        TileBlock bad = *t;
        bad.edges[1].target = 77;
        CHECK_FALSE(bad.edgeShape(1, 1, pts));
    }
}

TEST_CASE("RoutingGraph: a version 2 tile whose shape section is wrong is refused")
{
    Bent b;
    std::vector<uint8_t> data = rng::bytes(b.tile);
    TempDir dir;
    REQUIRE(dir.ok());
    RoutingGraph g;
    const std::string fmt = rng::format(dir);
    g.setDataPath(fmt.c_str());
    TileLoadStatus status = TileLoadStatus::Ok;
    SUBCASE("cut in the blob")
    {
        data.resize(data.size() - 3);
        REQUIRE(rng::write(dir, 1, 1, data));
        CHECK(g.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::Corrupt);
    }
    SUBCASE("a size that cannot hold a reference per edge")
    {
        const uint32_t tooSmall = 4;
        std::memcpy(data.data() + sizeof(RngHeader), &tooSmall, 4);
        REQUIRE(rng::write(dir, 1, 1, data));
        CHECK(g.getTile(1, 1, &status) == nullptr);
        CHECK(status == TileLoadStatus::Corrupt);
    }
    SUBCASE("a size of zero says there is no shape")
    {
        const uint32_t none = 0;
        std::memcpy(data.data() + sizeof(RngHeader), &none, 4);
        data.resize(data.size() - (b.tile.edges.size() * 4 + b.tile.shapeBlob.size()));
        REQUIRE(rng::write(dir, 1, 1, data));
        TileBlock* t = g.getTile(1, 1, &status);
        REQUIRE(t != nullptr);
        CHECK(t->shapeRef.empty());
    }
}

TEST_CASE("Router: the route follows the bends of the road, and says which points are nodes")
{
    Bent b;
    SUBCASE("A to C")
    {
        const RouteResult r = b.route(LON, LON + 0.004);
        REQUIRE(r.found);
        REQUIRE(r.path.size() == 5); /* A, two bends, B, C */
        REQUIRE(r.onNode.size() == r.path.size());
        const uint8_t expect[5] = { 1, 0, 0, 1, 1 };
        for (size_t i = 0; i < 5; i++)
            CHECK(r.onNode[i] == expect[i]);
        CHECK(r.path[1].lon == doctest::Approx(lonOf(100)).epsilon(1e-12));
        CHECK(r.path[1].lat == doctest::Approx(latOf(5)).epsilon(1e-12));
        CHECK(r.path[2].lon == doctest::Approx(lonOf(200)).epsilon(1e-12));
        CHECK(r.distance_m == 340); /* the length of the roads, not of the points */
    }
    SUBCASE("C to A: the same bends, the other way round")
    {
        const RouteResult r = b.route(LON + 0.004, LON);
        REQUIRE(r.found);
        REQUIRE(r.path.size() == 5);
        const uint8_t expect[5] = { 1, 1, 0, 0, 1 };
        for (size_t i = 0; i < 5; i++)
            CHECK(r.onNode[i] == expect[i]);
        CHECK(r.path[2].lon == doctest::Approx(lonOf(200)).epsilon(1e-12));
        CHECK(r.path[3].lon == doctest::Approx(lonOf(100)).epsilon(1e-12));
    }
    SUBCASE("a tile without shape gives only nodes, as before")
    {
        b.tile.shapeRef.clear();
        b.tile.shapeBlob.clear();
        const RouteResult r = b.route(LON, LON + 0.004);
        REQUIRE(r.found);
        CHECK(r.path.size() == 3);
        REQUIRE(r.onNode.size() == 3);
        CHECK(r.onNode[0] + r.onNode[1] + r.onNode[2] == 3);
    }
    SUBCASE("a shape that cannot be read leaves the straight line")
    {
        b.tile.shape(0, 5000);
        const RouteResult r = b.route(LON, LON + 0.004);
        REQUIRE(r.found);
        CHECK(r.path.size() == 3);
    }
}

TEST_CASE("Router: of two roads between the same nodes the shape is the one of the road that was taken")
{
    /* A and B joined by a short road with a bend and a long one with another; the cheaper is taken */
    Bent b;
    b.tile.edges.clear();
    b.tile.edge(1, 400, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, 1); /* 0: A to B, long */
    b.tile.edge(1, 170); /* 1: A to B, short */
    b.tile.edge(0, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, 1); /* 2: B to A */
    b.tile.edge(2, 170); /* 3: B to C */
    b.tile.edge(1, 170); /* 4: C to B */
    b.tile.nodes[0].firstEdge = 0;
    b.tile.nodes[1].firstEdge = 2;
    b.tile.nodes[2].firstEdge = 4;
    b.tile.shapeRef.clear();
    b.tile.shapeBlob.clear();
    const uint32_t longRoad = b.tile.block({ { 0, 50 }, { 0, 50 }, { 0, 50 } });
    const uint32_t shortRoad = b.tile.block({ { 90, 7 } });
    b.tile.shape(0, longRoad);
    b.tile.shape(1, shortRoad);
    const RouteResult r = b.route(LON, LON + 0.004);
    REQUIRE(r.found);
    REQUIRE(r.path.size() == 4); /* A, the one bend of the short road, B, C */
    CHECK(r.path[1].lon == doctest::Approx(lonOf(90)).epsilon(1e-12));
    CHECK(r.onNode[1] == 0);
}
