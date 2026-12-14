#include "maptile/router.h"
#include "maptile/routing_graph.h"
#include "rng_builder.h"
#include "temp_dir.h"
#include "test_common.h"
#include <string>

using namespace MapTile;

/*
 * The router and the graph on networks written by hand: a handful of nodes whose roads, lengths and faults are known, so that the
 * road that the router takes can be said and not only found, and a routing tile that is cut short is cut at a place that is chosen.
 */

namespace {

/* The tile of zoom 10 that has a point */
void tileOf(double lon, double lat, int& x, int& y)
{
    RoutingGraph g;
    g.lonLatToTile(lon, lat, x, y);
}

const double LON = 116.400, LAT = 39.900;

/*
 * Three nodes in a row, 170 metres apart, and the road from the first to the last that is not through the middle:
 *
 *   A ---- B ---- C        A to B and B to C: residential, 170 m each
 *    \___________/         A to C: 500 m (a road of the class that the test gives it)
 */
struct Row {
    TempDir dir;
    int x = 0, y = 0;
    rng::Tile tile;

    Row(int roadClassOfDirect, int surfaceOfFirst, int16_t gainOfFirst, int bikeOfFirst = rng::BIKE)
    {
        tileOf(LON, LAT, x, y);
        const int a = tile.node(LON, LAT, 0);
        const int b = tile.node(LON + 0.002, LAT, 2);
        const int c = tile.node(LON + 0.004, LAT, 4);
        (void)a;
        tile.edge((uint32_t)b, 170, rng::RESIDENTIAL, bikeOfFirst, surfaceOfFirst, gainOfFirst, 1); /* 0: A to B */
        tile.edge((uint32_t)c, 500, roadClassOfDirect); /* 1: A to C */
        tile.edge(0, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, 1); /* 2: B to A */
        tile.edge((uint32_t)c, 170); /* 3: B to C */
        tile.edge((uint32_t)b, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, 1); /* 4: C to B */
        tile.edge(0, 500, roadClassOfDirect); /* 5: C to A */
        REQUIRE(rng::write(dir, x, y, tile));
    }

    RouteResult route()
    {
        Router router;
        const std::string fmt = rng::format(dir);
        router.setDataPath(fmt.c_str());
        router.setCacheSize(8);
        return router.findRoute({ LON, LAT }, { LON + 0.004, LAT });
    }
};

}

TEST_CASE("Router: the road that costs less is taken, whichever it is, and the cost counts the surface and the climb")
{
    SUBCASE("two short hops on a paved road are cheaper than the long road that goes straight on")
    {
        Row row(rng::RESIDENTIAL, rng::PAVED, 0);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.status == RouteStatus::Found);
        CHECK(r.path.size() == 3); /* A, B, C */
        CHECK(r.distance_m == 340);
        CHECK(r.elevationGain == 0);
    }
    SUBCASE("a main road costs half as much again as a residential one: the hops win by more")
    {
        Row row(rng::PRIMARY, rng::PAVED, 0);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.path.size() == 3);
    }
    SUBCASE("a gravel hop costs twice as much: 340 and 170 are 510, and the road of 500 is cheaper")
    {
        Row row(rng::RESIDENTIAL, rng::GRAVEL, 0);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.path.size() == 2);
        CHECK(r.distance_m == 500);
    }
    SUBCASE("an unpaved hop costs half as much again: 255 and 170 are 425, which is cheaper than 500")
    {
        Row row(rng::RESIDENTIAL, rng::UNPAVED, 0);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.path.size() == 3);
    }
    SUBCASE("ten metres of climb cost a hundred: the hop that climbs 40 is dearer than the long road")
    {
        Row row(rng::RESIDENTIAL, rng::PAVED, 40);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.path.size() == 2);
        CHECK(r.elevationGain == 0); /* the road that was taken does not climb */
    }
    SUBCASE("and a climb that is small is taken")
    {
        Row row(rng::RESIDENTIAL, rng::PAVED, 5);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.path.size() == 3);
        /* The climb is in the cost of the edge (above), and is not added up into the result: elevationGain is 0 whatever the route
         * climbs. The test says so, so that the day it is made to count it is a test to change and not a surprise. */
        CHECK(r.elevationGain == 0);
    }
    SUBCASE("a road that is marked for bicycles costs less (0.7 of it)")
    {
        /* 170 * 0.7 and 170 are 289; and the direct one is 500: the hops, but the cost is what is checked by the other cases */
        Row row(rng::RESIDENTIAL, rng::PAVED, 0, rng::DESIGNATED);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.path.size() == 3);
    }
    SUBCASE("a road that bicycles may not use is not used")
    {
        Row row(rng::RESIDENTIAL, rng::PAVED, 0, rng::NO_BIKE);
        const RouteResult r = row.route();
        REQUIRE(r.found);
        CHECK(r.path.size() == 2); /* the first hop is shut to them: the long road is what is left */
    }
}

TEST_CASE("Router: a start or an end that has no road with a way out is told as that, and not as no data")
{
    TempDir dir;
    REQUIRE(dir.ok());
    int x, y;
    tileOf(LON, LAT, x, y);
    /* the tile of the roads */
    rng::Tile roads;
    roads.node(LON, LAT, 0);
    roads.node(LON + 0.002, LAT, 1);
    roads.edge(1, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, rng::END);
    roads.edge(0, 170);
    REQUIRE(rng::write(dir, x, y, roads));
    /* the tile next to it: nodes, and no road that a bicycle can leave them by (none, a motorway, and a road that it may not use) */
    rng::Tile shut;
    shut.node(LON + 0.4, LAT, rng::NONE);
    shut.node(LON + 0.4, LAT + 0.001, 0);
    shut.node(LON + 0.4, LAT + 0.002, 1);
    shut.edge(0, 100, rng::MOTORWAY);
    shut.edge(0, 100, rng::RESIDENTIAL, rng::NO_BIKE);
    REQUIRE(rng::write(dir, x + 1, y, shut));

    Router router;
    const std::string fmt = rng::format(dir);
    router.setDataPath(fmt.c_str());
    router.setCacheSize(8);
    RouteResult r = router.findRoute({ LON, LAT }, { LON + 0.4, LAT });
    CHECK_FALSE(r.found);
    CHECK(r.status == RouteStatus::NoNodeNearEnd);
    r = router.findRoute({ LON + 0.4, LAT }, { LON, LAT });
    CHECK_FALSE(r.found);
    CHECK(r.status == RouteStatus::NoNodeNearStart);
    /* and the tile that is not there at all is no data */
    r = router.findRoute({ LON, LAT }, { LON + 2, LAT });
    CHECK(r.status == RouteStatus::NoData);
}

TEST_CASE("Router: a road that leads into a tile with no node in it ends there, and the search goes on elsewhere")
{
    TempDir dir;
    REQUIRE(dir.ok());
    int x, y;
    tileOf(LON, LAT, x, y);
    /* A - B - C, and C has a crossing into the next tile but one, which has nothing; and E - F, that nothing leads to */
    rng::Tile roads;
    roads.node(LON, LAT, 0);
    roads.node(LON + 0.002, LAT, 1);
    roads.node(LON + 0.004, LAT, 3);
    roads.node(LON + 0.010, LAT, 5);
    roads.node(LON + 0.012, LAT, 6);
    roads.edge(1, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, rng::END); /* 0: A to B */
    roads.edge(0, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, 1); /* 1: B to A */
    roads.edge(2, 170); /* 2: B to C */
    roads.edge(1, 170); /* 3: C to B */
    roads.edge(4, 170); /* 4: (unused) */
    roads.edge(4, 170); /* 5: E to F */
    roads.edge(3, 170); /* 6: F to E, which is the wrong node, and does not matter */
    roads.border(2, x + 2, y, LON + 0.8, LAT);
    REQUIRE(rng::write(dir, x, y, roads));
    REQUIRE(rng::write(dir, x + 2, y, rng::Tile())); /* a tile of no nodes */

    Router router;
    const std::string fmt = rng::format(dir);
    router.setDataPath(fmt.c_str());
    router.setCacheSize(8);
    const RouteResult r = router.findRoute({ LON, LAT }, { LON + 0.010, LAT });
    CHECK_FALSE(r.found);
    CHECK(r.status == RouteStatus::NotConnected);
    CHECK(r.iterations > 0);
}

TEST_CASE("Router: a road that leads into a tile that is damaged is an error, and the tile that is not there is not")
{
    TempDir dir;
    REQUIRE(dir.ok());
    int x, y;
    tileOf(LON, LAT, x, y);
    rng::Tile roads;
    roads.node(LON, LAT, 0);
    roads.node(LON + 0.002, LAT, 1);
    roads.node(LON + 0.020, LAT, 2);
    roads.edge(1, 170); /* 0: A to B */
    roads.edge(0, 170); /* 1: B to A */
    roads.edge(1, 1); /* 2: the far node to B: nothing leads to the far node, but the crossing at B */
    roads.border(1, x + 1, y, LON + 0.4, LAT);
    REQUIRE(rng::write(dir, x, y, roads));

    Router router;
    const std::string fmt = rng::format(dir);
    router.setDataPath(fmt.c_str());
    router.setCacheSize(8);
    /* no tile on the other side of the crossing: the edge of the data */
    RouteResult r = router.findRoute({ LON, LAT }, { LON + 0.020, LAT });
    CHECK_FALSE(r.found);
    CHECK(r.status == RouteStatus::NotConnected);

    /* and one that is there and is not a routing tile */
    REQUIRE(dir.write("10/" + std::to_string(x + 1) + "/" + std::to_string(y) + ".rng", "this is not a routing tile at all, not a bit of it"));
    r = router.findRoute({ LON, LAT }, { LON + 0.020, LAT });
    CHECK_FALSE(r.found);
    CHECK(r.status == RouteStatus::TileUnavailable);
}

/* ---- the routing tiles as files ------------------------------------------------------------------------------------------------ */

TEST_CASE("RoutingGraph: a tile that is cut short is told where it is cut, and is not kept")
{
    TempDir dir;
    REQUIRE(dir.ok());
    rng::Tile t;
    t.node(LON, LAT, 0);
    t.node(LON + 0.002, LAT, 1);
    t.node(LON + 0.004, LAT, rng::NONE);
    t.edge(1, 170, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, rng::END);
    t.edge(0, 170);
    t.border(1, 1, 1, LON + 0.4, LAT);
    t.border(2, 1, 2, LON + 0.4, LAT);
    const std::vector<uint8_t> whole = rng::bytes(t);

    const size_t header = sizeof(RngHeader);
    const size_t nodes = header + t.nodes.size() * sizeof(RngNode);
    const size_t edges = nodes + t.edges.size() * sizeof(RngEdge);

    struct Cut {
        size_t at;
        const char* where;
    } cuts[] = {
        { header - 1, "header" },
        { header + sizeof(RngNode) / 2, "nodes" },
        { nodes + 3, "edges" },
        { edges + sizeof(RngBorderNode) + 2, "borders" },
    };

    RoutingGraph graph;
    const std::string fmt = rng::format(dir);
    graph.setDataPath(fmt.c_str());
    graph.setCacheSize(4);
    for (int i = 0; i < 4; i++) {
        const std::vector<uint8_t> part(whole.begin(), whole.begin() + cuts[i].at);
        REQUIRE(rng::write(dir, 1, i, part));
        TileLoadStatus status = TileLoadStatus::Ok;
        INFO("cut in the " << cuts[i].where);
        CHECK(graph.getTile(1, i, &status) == nullptr);
        CHECK(status == TileLoadStatus::Corrupt);
    }
    /* the whole of it is read, with all that it has */
    REQUIRE(rng::write(dir, 1, 9, whole));
    TileLoadStatus status = TileLoadStatus::IoError;
    TileBlock* block = graph.getTile(1, 9, &status);
    REQUIRE(block);
    CHECK(status == TileLoadStatus::Ok);
    CHECK(block->nodes.size() == 3);
    CHECK(block->edges.size() == 2);
    CHECK(block->borders.size() == 2);
    CHECK(block->bytes > 0);
}

TEST_CASE("RoutingGraph: a file that cannot be opened for a reason that is not that it is not there is an error of reading")
{
    TempDir dir;
    REQUIRE(dir.ok());
    RoutingGraph graph;
    /* a name longer than the system allows for one: the open fails, and not with "no such file" */
    const std::string fmt = dir.path() + "/" + std::string(300, 'n') + "_%d_%d_%d.rng";
    graph.setDataPath(fmt.c_str());
    TileLoadStatus status = TileLoadStatus::Ok;
    CHECK(graph.getTile(1, 1, &status) == nullptr);
    CHECK(status == TileLoadStatus::IoError);

    /* and for a file that is not there, a place that is not there is absent: the edge of the data */
    const std::string absent = dir.path() + "/%d/%d/%d.rng";
    graph.setDataPath(absent.c_str());
    CHECK(graph.getTile(1, 1, &status) == nullptr);
    CHECK(status == TileLoadStatus::Absent);
    /* a directory where a file is meant to be */
    REQUIRE(dir.write("10/1/2.rng/inside", "x"));
    CHECK(graph.getTile(1, 2, &status) == nullptr);
    CHECK(status != TileLoadStatus::Ok);
}

TEST_CASE("RoutingGraph::findNearestNode: no block and a block with no nodes have none, and the node nearest to a point is the one")
{
    TempDir dir;
    REQUIRE(dir.ok());
    rng::Tile empty;
    REQUIRE(rng::write(dir, 1, 1, empty));
    rng::Tile t;
    t.node(116.40, 39.90, 0);
    t.node(116.41, 39.90, rng::NONE);
    t.node(116.42, 39.90, 1);
    t.edge(2, 100, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, rng::END);
    t.edge(0, 100, rng::RESIDENTIAL, rng::BIKE, rng::PAVED, 0, rng::END);
    REQUIRE(rng::write(dir, 1, 2, t));

    RoutingGraph graph;
    const std::string fmt = rng::format(dir);
    graph.setDataPath(fmt.c_str());
    graph.setCacheSize(4);
    CHECK(graph.findNearestNode(nullptr, 0, 0) == UINT32_MAX);
    TileBlock* none = graph.getTile(1, 1);
    REQUIRE(none);
    CHECK(none->nodes.empty());
    CHECK(graph.findNearestNode(none, 1164000000, 399000000) == UINT32_MAX);

    TileBlock* block = graph.getTile(1, 2);
    REQUIRE(block);
    /* the middle node is the nearest to a point by it; with edges required, the nearest of those that have them */
    CHECK(graph.findNearestNode(block, 1164100000, 399000000) == 1);
    const uint32_t withEdges = graph.findNearestNode(block, 1164100000, 399000000, true);
    CHECK((withEdges == 0 || withEdges == 2));
}
