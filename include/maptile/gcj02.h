#ifndef __GCJ_02_H
#define __GCJ_02_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Takes a WGS-84 position (wgs_lat, wgs_lon) and gives the GCJ-02 one (gcj_lat, gcj_lon): in Beijing about half a kilometre east of
 * where it was. That is the way the name does not say; the function is used as it is, so the name stays. To go the other way, from
 * GCJ-02 to WGS-84, there is no function: the transformation has no closed form, and is found by trying (take the position as the
 * first guess, and correct it by the difference).
 */
void gcj02_to_wgs84(double* gcj_lat, double* gcj_lon, double wgs_lat, double wgs_lon);

#ifdef __cplusplus
}
#endif

#endif
