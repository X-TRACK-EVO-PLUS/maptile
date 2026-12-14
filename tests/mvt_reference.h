#ifndef MVT_REFERENCE_H
#define MVT_REFERENCE_H
#include "maptile/mvt.h"

namespace MapTileRef {

/* The decoder of src/mvt.cpp at 06848f6, unchanged: what decodeMvt() has to give the same answer as */
bool decodeMvtReference(const uint8_t* data, size_t size, MapTile::MvtTile& out);

} // namespace MapTileRef

#endif // MVT_REFERENCE_H
