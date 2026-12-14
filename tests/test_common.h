#ifndef TEST_COMMON_H
#define TEST_COMMON_H
#include "doctest.h"

/*
 * The centre of the test data (tests/data/beijing-mini.mbtiles, 34 tiles of levels 13 and 14): between Jingshan and Beihai, a little
 * north-west of the Shenwu gate of the Forbidden City. The tiles that the tests draw are the ones around it, so a test that draws
 * "the city centre" looks here.
 */
constexpr double FIXTURE_LON = 116.3895;
constexpr double FIXTURE_LAT = 39.9225;

#endif // TEST_COMMON_H
