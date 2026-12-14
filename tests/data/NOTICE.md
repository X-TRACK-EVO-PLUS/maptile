# The test data

The code of this repository is under the MIT licence (`LICENSE`). **Not everything in this directory is code**: the map data is
from OpenStreetMap and stays under the licence of OpenStreetMap, which is not MIT.

| File | What it is | Where it comes from | Licence |
| --- | --- | --- | --- |
| `beijing-mini.mbtiles` | 34 vector tiles of central Beijing (level 13: 9, level 14: 25), bounds 116.35,39.90,116.43,39.94, in the Shortbread schema | OpenStreetMap data, cut from a larger sample of tiles; the file does not say who made the sample | ODbL 1.0 |
| `places.pidx` | The place search index, built from the tiles above and `landmarks.csv` by `tools/build_places.py` | OpenStreetMap data (through the tiles) | ODbL 1.0 |
| `routing/10/*/*.rng` | The cycling routing graph, four tiles of level 10 (842/387, 842/388, 843/387, 843/388), made by `tools/extract_routing.py` | OpenStreetMap data | ODbL 1.0 |
| `landmarks.csv` | Seven well-known places that the tiles do not label, typed in by hand for the tests (see its first line) | This project | MIT |
| `style-light.json` | The map style used by the tests: colours, widths, which tile layers to draw. It holds no map data | This project | MIT |
| `regions/beijing-mini/region.json` | The manifest of a region pack made of the files above | This project | MIT |
| `regions/beijing-mini/{tiles.mbtiles,places.pidx,routing}` | Symbolic links to the files above, not copies | | |

## OpenStreetMap

The files marked ODbL contain data from OpenStreetMap.

> © OpenStreetMap contributors. The data is available under the Open Database License 1.0
> (https://opendatacommons.org/licenses/odbl/1-0/). See https://www.openstreetmap.org/copyright.

If you pass these files on, or a database made from them, keep this notice and the attribution above with them, and leave them under
the ODbL: the MIT licence of the code does not cover them. A tile or an index you make with `tools/` from your own OpenStreetMap
extract is a database of its own and is yours to licence as the ODbL allows; `tools/download_tiles.py` and `region.json` write the
attribution into what they make.
