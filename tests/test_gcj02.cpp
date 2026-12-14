#include "maptile/gcj02.h"
#include "test_common.h"
#include <cmath>

/*
 * gcj02_to_wgs84() is named for the way it is meant to go, but the function takes a WGS-84 position and gives the GCJ-02 one: in
 * Beijing the answer is about half a kilometre east and a little north of the question. The tests fix what it does, with the
 * values of the published algorithm worked out again outside of the C code (a script that has the same formulae), and they say
 * so; a name that is the other way round is no reason to change a function that its callers use as it is.
 */

namespace {

struct Case {
    const char* where;
    double lat, lon; /* in: WGS-84 */
    double outLat, outLon; /* out: GCJ-02 */
};

const Case CASES[] = {
    { "Tiananmen", 39.9087, 116.3975, 39.910103499345, 116.403743572652 },
    { "Shanghai", 31.2304, 121.4737, 31.228457737577, 121.478223059277 },
    { "Kashgar", 39.4704, 75.9898, 39.470627026038, 75.992754990230 },
    { "the origin of the formulae", 35.0, 105.0, 34.999098632235, 105.003286241457 },
};

}

TEST_CASE("gcj02_to_wgs84: the answers of the published formulae, in four places")
{
    for (const Case& c : CASES) {
        double lat = 0, lon = 0;
        gcj02_to_wgs84(&lat, &lon, c.lat, c.lon);
        INFO(c.where);
        CHECK(std::fabs(lat - c.outLat) < 1e-9);
        CHECK(std::fabs(lon - c.outLon) < 1e-9);
    }
}

TEST_CASE("gcj02_to_wgs84: the position moves some hundreds of metres, east in these places")
{
    for (const Case& c : CASES) {
        double lat = 0, lon = 0;
        gcj02_to_wgs84(&lat, &lon, c.lat, c.lon);
        const double north = (lat - c.lat) * 111320.0;
        const double east = (lon - c.lon) * 111320.0 * std::cos(c.lat * 3.14159265358979 / 180.0);
        INFO(c.where);
        CHECK(east > 100);
        CHECK(east < 700);
        CHECK(std::fabs(north) < 300);
    }
}

TEST_CASE("gcj02_to_wgs84: the output does not depend on what the output variables held")
{
    double lat = -999, lon = 999;
    gcj02_to_wgs84(&lat, &lon, 39.9087, 116.3975);
    double lat2 = 0, lon2 = 0;
    gcj02_to_wgs84(&lat2, &lon2, 39.9087, 116.3975);
    CHECK(lat == lat2);
    CHECK(lon == lon2);
}
