#!/usr/bin/env python3
"""
Extract the cycling routing network from OpenStreetMap data and write the .rng tiles the router reads.

    extract_routing.py <input.osm | input.osm.pbf>... <output_dir> [--zoom 10] [--bbox W,S,E,N]

The input is OSM XML or a PBF extract (a PBF needs pyosmium: pip install osmium). --bbox keeps
only the roads inside a box; a road that leaves it is cut where it does. The output is
<output_dir>/<zoom>/<x>/<y>.rng (more than one input is for a box that crosses the border of the extracts: a road that is in two of them is
taken once), and the output of the same input is always the same bytes.
A tile (version 2) also keeps the bends of every road between two junctions, so that a route follows the road and not the chord
between its junctions; --no-shape writes version 1 tiles without them.
"""

import argparse
import math
import os
import struct
import sys
import xml.etree.ElementTree as ET
from collections import defaultdict

# --- Constants ---

TILE_SIZE = 256

HIGHWAY_CLASS = {
    "motorway": 0, "motorway_link": 0,
    "trunk": 1, "trunk_link": 1,
    "primary": 2, "primary_link": 2,
    "secondary": 3, "secondary_link": 3,
    "tertiary": 4, "tertiary_link": 4,
    "residential": 5, "living_street": 5, "unclassified": 5, "service": 5,
    "cycleway": 6,
    "path": 7, "track": 7, "pedestrian": 7,
}

SURFACE_MAP = {
    "paved": 0, "asphalt": 0, "concrete": 0, "concrete:plates": 0,
    "concrete:lanes": 0, "paving_stones": 0, "sett": 0, "cobblestone": 0,
    "metal": 0, "wood": 0,
    "unpaved": 1, "compacted": 1, "fine_gravel": 1, "dirt": 1,
    "earth": 1, "mud": 1, "sand": 1, "grass": 1,
    "gravel": 2, "pebblestone": 2,
}

BICYCLE_ACCESS = {
    "no": 0, "dismount": 1, "yes": 2, "designated": 3, "permissive": 2,
}


# --- Tile math (Web Mercator) ---

def lat_lon_to_pixel(lat, lon, zoom):
    """Convert lat/lon to pixel XY at given zoom level."""
    map_size = TILE_SIZE << zoom
    x = (lon + 180.0) / 360.0
    sin_lat = math.sin(lat * math.pi / 180.0)
    y = 0.5 - math.log((1 + sin_lat) / (1 - sin_lat)) / (4 * math.pi)
    px = int(min(max(x * map_size + 0.5, 0), map_size - 1))
    py = int(min(max(y * map_size + 0.5, 0), map_size - 1))
    return px, py


def pixel_to_tile(px, py):
    return px // TILE_SIZE, py // TILE_SIZE


def haversine_m(lat1, lon1, lat2, lon2):
    """Haversine distance in meters."""
    R = 6371000
    dlat = math.radians(lat2 - lat1)
    dlon = math.radians(lon2 - lon1)
    a = (math.sin(dlat / 2) ** 2 +
         math.cos(math.radians(lat1)) * math.cos(math.radians(lat2)) *
         math.sin(dlon / 2) ** 2)
    return R * 2 * math.atan2(math.sqrt(a), math.sqrt(1 - a))


SHAPE_TOLERANCE_M = 1.5  # a bend that deviates less than this from the line between its neighbours is dropped
def simplify(points, tolerance=SHAPE_TOLERANCE_M):
    """Douglas-Peucker on a list of (lat, lon); the first and the last point are kept. Returns the points that stay."""
    n = len(points)
    if n <= 2:
        return list(points)
    lat0 = points[0][0]
    kx = math.cos(math.radians(lat0)) * 111320.0
    ky = 110574.0
    xy = [(lon * kx, lat * ky) for lat, lon in points]
    keep = [False] * n
    keep[0] = keep[-1] = True
    stack = [(0, n - 1)]
    while stack:
        a, b = stack.pop()
        ax, ay = xy[a]
        bx, by = xy[b]
        dx, dy = bx - ax, by - ay
        length2 = dx * dx + dy * dy
        far, far_d = -1, tolerance
        for i in range(a + 1, b):
            px, py = xy[i]
            if length2 == 0.0:
                d = math.hypot(px - ax, py - ay)
            else:
                t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / length2))
                d = math.hypot(px - (ax + t * dx), py - (ay + t * dy))
            if d > far_d:
                far, far_d = i, d
        if far >= 0:
            keep[far] = True
            stack.append((a, far))
            stack.append((far, b))
    return [p for p, k in zip(points, keep) if k]
# --- OSM Parsing ---

def parse_osm(filepath):
    """Parse OSM XML, return nodes dict and ways list."""
    print(f"Parsing {filepath}...")
    tree = ET.parse(filepath)
    root = tree.getroot()

    nodes = {}
    for elem in root.findall("node"):
        nid = int(elem.get("id"))
        lat = float(elem.get("lat"))
        lon = float(elem.get("lon"))
        nodes[nid] = (lat, lon)

    ways = []
    for elem in root.findall("way"):
        tags = {t.get("k"): t.get("v") for t in elem.findall("tag")}
        # refs whose node is missing are dropped
        nd_refs = [int(nd.get("ref")) for nd in elem.findall("nd")]
        way = _way_record(tags, [r for r in nd_refs if r in nodes])
        if way:
            ways.append(way)
    print(f"  Parsed {len(nodes)} nodes, {len(ways)} ways")
    return nodes, ways


# service roads that lead nowhere a rider is going
SKIP_SERVICE = {"parking_aisle", "drive-through", "driveway", "emergency_access", "alley_unused"}


def _way_record(tags, refs):
    """The routing record of a highway way from its tags, or None if it is not for bicycles."""
    hw = tags.get("highway")
    if hw not in HIGHWAY_CLASS or len(refs) < 2:
        return None
    if hw == "service" and tags.get("service") in SKIP_SERVICE:
        return None
    # closed to the public, unless the bicycle is let in by name
    if tags.get("access") in ("private", "no", "customers", "delivery") and tags.get("bicycle") not in ("yes", "designated", "permissive"):
        return None
    if tags.get("bicycle") == "no" and hw not in ("motorway", "motorway_link"):
        return None
    oneway = tags.get("oneway", "no") in ("yes", "true", "1", "-1")
    reverse = tags.get("oneway") == "-1"
    surface = SURFACE_MAP.get(tags.get("surface", ""), 3)
    bicycle = tags.get("bicycle", "")
    if bicycle in BICYCLE_ACCESS:
        bike_access = BICYCLE_ACCESS[bicycle]
    elif hw in ("motorway", "motorway_link"):
        bike_access = 0
    elif hw == "cycleway":
        bike_access = 3
    else:
        bike_access = 2
    return {
        "nodes": refs,
        "road_class": HIGHWAY_CLASS[hw],
        "oneway": oneway,
        "reverse": reverse,
        "surface": surface,
        "bicycle_access": bike_access,
        "bridge": 1 if tags.get("bridge", "no") != "no" else 0,
        "tunnel": 1 if tags.get("tunnel", "no") != "no" else 0,
    }


def _runs_inside(points, bbox):
    """Cut a list of (ref, lat, lon) into the runs that lie inside bbox = (west, south, east, north)."""
    if bbox is None:
        return [points]
    w, s_, e, n = bbox
    runs, cur = [], []
    for pt in points:
        _, lat, lon = pt
        if w <= lon <= e and s_ <= lat <= n:
            cur.append(pt)
        else:
            if len(cur) >= 2:
                runs.append(cur)
            cur = []
    if len(cur) >= 2:
        runs.append(cur)
    return runs


def parse_pbf(filepath, bbox=None):
    """Read the highways of a PBF extract. Same result as parse_osm()."""
    try:
        import osmium
    except ImportError:
        sys.exit("reading a .pbf needs pyosmium: pip install osmium")
    print(f"Reading {filepath}...")
    nodes = {}
    ways = []

    class Highways(osmium.SimpleHandler):
        def way(self, w):
            if w.tags.get("highway") not in HIGHWAY_CLASS:
                return
            pts = []
            for n in w.nodes:
                if n.location.valid():
                    pts.append((n.ref, n.location.lat, n.location.lon))
            for run in _runs_inside(pts, bbox):
                rec = _way_record(dict((t.k, t.v) for t in w.tags), [r for r, _, _ in run])
                if rec is None:
                    continue
                rec["osm_id"] = w.id
                for ref, lat, lon in run:
                    nodes[ref] = (lat, lon)
                ways.append(rec)

    Highways().apply_file(filepath, locations=True, idx="flex_mem")
    print(f"  Read {len(nodes)} nodes, {len(ways)} ways")
    return nodes, ways


def _clip_ways(nodes, ways, bbox):
    """The XML reader's counterpart of _runs_inside: cut every way at the box."""
    if bbox is None:
        return nodes, ways
    out = []
    for way in ways:
        pts = [(r, nodes[r][0], nodes[r][1]) for r in way["nodes"]]
        for run in _runs_inside(pts, bbox):
            rec = dict(way)
            rec["nodes"] = [r for r, _, _ in run]
            out.append(rec)
    used = {r for w in out for r in w["nodes"]}
    return {r: nodes[r] for r in used}, out


# --- Graph Building ---
def build_graph(nodes, ways):
    """
    Build a routing graph. Split ways at intersections.
    Returns: graph_nodes dict {node_id: (lat, lon)}, edges list.
    """
    # Count how many ways reference each node -> intersections have count > 1
    node_usage = defaultdict(int)
    for way in ways:
        for nid in way["nodes"]:
            node_usage[nid] += 1
        # Endpoints are always graph nodes
        node_usage[way["nodes"][0]] += 1
        node_usage[way["nodes"][-1]] += 1

    # Graph nodes = intersections + endpoints
    graph_node_ids = set()
    for way in ways:
        graph_node_ids.add(way["nodes"][0])
        graph_node_ids.add(way["nodes"][-1])
        for nid in way["nodes"][1:-1]:
            if node_usage[nid] > 1:
                graph_node_ids.add(nid)

    # Build edges by splitting ways at graph nodes
    edges = []
    for way in ways:
        wnodes = way["nodes"]
        seg_start = 0

        for i in range(1, len(wnodes)):
            if wnodes[i] in graph_node_ids:
                # Compute segment distance
                dist = 0.0
                for j in range(seg_start, i):
                    lat1, lon1 = nodes[wnodes[j]]
                    lat2, lon2 = nodes[wnodes[j + 1]]
                    dist += haversine_m(lat1, lon1, lat2, lon2)

                dist_m = int(min(dist, 65535))
                flags = _make_flags(way)

                # Forward edge
                # The bends between the two junctions, from the first to the last (the junctions themselves are not in it)
                inner = tuple(simplify([nodes[wnodes[j]] for j in range(seg_start, i + 1)])[1:-1])
                back = inner[::-1]
                edges.append((wnodes[seg_start], wnodes[i], dist_m, flags, inner))

                # Reverse edge (if not oneway)
                if not way["oneway"]:
                    edges.append((wnodes[i], wnodes[seg_start], dist_m, flags, back))
                elif way["reverse"]:
                    # oneway=-1: reverse direction only
                    edges.pop()  # remove forward
                    edges.append((wnodes[i], wnodes[seg_start], dist_m, flags, back))

                seg_start = i

    graph_nodes = {nid: nodes[nid] for nid in graph_node_ids}
    print(f"  Graph: {len(graph_nodes)} nodes, {len(edges)} edges")
    return graph_nodes, edges


def _make_flags(way):
    flags = 0
    if way["oneway"]:
        flags |= (1 << 0)
    flags |= (way["road_class"] & 0x7) << 1
    flags |= (way["surface"] & 0x3) << 4
    if way["bridge"]:
        flags |= (1 << 6)
    if way["tunnel"]:
        flags |= (1 << 7)
    flags |= (way["bicycle_access"] & 0x3) << 8
    return flags


# --- Islands ---

def edge_is_rideable(flags):
    """What the router's edgeCost() accepts: not a motorway, and bicycles may enter (the flags of _make_flags)."""
    return ((flags >> 8) & 0x3) != 0 and ((flags >> 1) & 0x7) != 0
def strong_components(nodes, edges):
    """The strongly connected components of the directed graph: {node: component number}, the number of components.
    Iterative Tarjan, so a long road does not hit the recursion limit."""
    adj = defaultdict(list)
    for edge in edges:
        adj[edge[0]].append(edge[1])
    index, low, comp = {}, {}, {}
    on_stack, stack = set(), []
    counter = 0
    ncomp = 0
    for root in nodes:
        if root in index:
            continue
        index[root] = low[root] = counter
        counter += 1
        stack.append(root)
        on_stack.add(root)
        work = [(root, iter(adj[root]))]
        while work:
            v, it = work[-1]
            descended = False
            for w in it:
                if w not in index:
                    index[w] = low[w] = counter
                    counter += 1
                    stack.append(w)
                    on_stack.add(w)
                    work.append((w, iter(adj[w])))
                    descended = True
                    break
                if w in on_stack:
                    low[v] = min(low[v], index[w])
            if descended:
                continue
            work.pop()
            if work:
                u = work[-1][0]
                low[u] = min(low[u], low[v])
            if low[v] == index[v]:
                while True:
                    w = stack.pop()
                    on_stack.discard(w)
                    comp[w] = ncomp
                    if w == v:
                        break
                ncomp += 1
    return comp, ncomp
def prune_islands(graph_nodes, edges, min_nodes):
    """Keep only the parts of the network where every junction can be reached from every other by bicycle, and that have min_nodes junctions or more.
    Two things are dropped. Parts that are cut off from the rest: a destination that snaps to a road of such an island can never be
    reached, and the router would search the whole network to find that out. And the junctions a rider can enter but not leave, or
    leave but not enter, such as the end of a oneway street: the router starts from the junction nearest to the rider, and from
    a dead end there is nowhere to go. Without them the nearest junction is one that leads somewhere."""
    if min_nodes <= 0:
        return graph_nodes, edges
    comp, ncomp = strong_components(graph_nodes, [e for e in edges if edge_is_rideable(e[3])])
    size = defaultdict(int)
    for n in graph_nodes:
        size[comp[n]] += 1
    keep = {n for n in graph_nodes if size[comp[n]] >= min_nodes}
    pruned_nodes = {n: graph_nodes[n] for n in sorted(keep)}
    pruned_edges = [e for e in edges if e[0] in keep and e[1] in keep]
    parts = len({comp[n] for n in keep})
    print(f"  Islands: kept {len(keep)} of {len(graph_nodes)} nodes in {parts} network(s); dropped {ncomp - parts} smaller than {min_nodes}")
    return pruned_nodes, pruned_edges
# --- Tile Splitting ---
def split_into_tiles(graph_nodes, edges, zoom):
    """Split graph into tiles at given zoom level."""
    # Assign each node to a tile
    node_tile = {}
    for nid, (lat, lon) in graph_nodes.items():
        px, py = lat_lon_to_pixel(lat, lon, zoom)
        tx, ty = pixel_to_tile(px, py)
        node_tile[nid] = (tx, ty)

    # Group nodes and edges by tile
    tile_nodes = defaultdict(set)
    tile_edges = defaultdict(list)
    border_edges = []  # (from_tile, to_tile, from_node, to_node, dist, flags)

    for nid, tile in node_tile.items():
        tile_nodes[tile].add(nid)

    for src, dst, dist, flags, shape in edges:
        src_tile = node_tile.get(src)
        dst_tile = node_tile.get(dst)
        if src_tile is None or dst_tile is None:
            continue
        if src_tile == dst_tile:
            tile_edges[src_tile].append((src, dst, dist, flags, shape))
        else:
            # Cross-tile edge: add to source tile as border
            tile_edges[src_tile].append((src, dst, dist, flags, shape))
            tile_nodes[src_tile].add(dst)  # need dst node coords in src tile too
            border_edges.append((src_tile, dst_tile, src, dst, dist, flags))

    print(f"  Split into {len(tile_nodes)} tiles, {len(border_edges)} cross-tile edges")
    return tile_nodes, tile_edges, border_edges, node_tile


# --- .rng Binary Output ---

RNG_MAGIC = b"RNG1"
RNG_VERSION = 1  # no road shape
RNG_VERSION_SHAPE = 2
RNG_HEADER_SIZE = 36  # 4 + 2+2 + 4+4+4 + 4+4+4+4
RNG_HEADER_SIZE_SHAPE = 40  # and the size of the shape section
RNG_NO_SHAPE = 0xFFFFFFFF
RNG_SHAPE_REVERSED = 0x80000000
SHAPE_UNIT = 10  # a step of a shape is this many units of 1e-7 degree (1e-6 degree, about 0.1 m)
SHAPE_STEP_MAX = 32767
SHAPE_POINTS_MAX = 0xFFFF
def e7(degrees):
    """A coordinate as the tile writes it, for a node."""
    return int(degrees * 1e7)
def shape_steps(start, points):
    """The steps from `start` (lon, lat in 1e-7 degrees) through the points ((lat, lon) in degrees), each in SHAPE_UNIT and
    from where the one before ended, so that the rounding does not add up. A point further than a step can say is reached in
    several. None when there are too many to count."""
    lon, lat = start
    steps = []
    for plat, plon in points:
        tlon, tlat = round(plon * 1e7), round(plat * 1e7)
        dlon = round((tlon - lon) / SHAPE_UNIT)
        dlat = round((tlat - lat) / SHAPE_UNIT)
        parts = max(1, -(-max(abs(dlon), abs(dlat)) // SHAPE_STEP_MAX))
        done_lon = done_lat = 0
        for k in range(1, parts + 1):
            want_lon, want_lat = round(dlon * k / parts), round(dlat * k / parts)
            steps.append((want_lon - done_lon, want_lat - done_lat))
            done_lon, done_lat = want_lon, want_lat
        lon += dlon * SHAPE_UNIT
        lat += dlat * SHAPE_UNIT
        if len(steps) > SHAPE_POINTS_MAX:
            return None
    return steps
def shape_section(edge_shapes, graph_nodes):
    """The shape section of a tile: a reference per edge, then the blocks. `edge_shapes` is, per edge of the table, (source node,
    target node, the points from the source to the target). The two directions of a road share a block, which starts at the
    node that sorts first (then the points are in the order of that direction); the reference of the other has the bit
    RNG_SHAPE_REVERSED. A road with no bend has no block."""
    refs = []
    blob = bytearray()
    seen = {}
    for src, dst, points in edge_shapes:
        if not points:
            refs.append(RNG_NO_SHAPE)
            continue
        fwd = (src, points)
        rev = (dst, tuple(reversed(points)))
        reversed_edge = rev < fwd
        start, pts = rev if reversed_edge else fwd
        lat, lon = graph_nodes[start]
        steps = shape_steps((e7(lon), e7(lat)), pts)
        if steps is None:
            refs.append(RNG_NO_SHAPE)
            continue
        block = struct.pack("<H", len(steps)) + b"".join(struct.pack("<hh", dx, dy) for dx, dy in steps)
        at = seen.get(block)
        if at is None:
            at = seen[block] = len(blob)
            blob += block
        refs.append(at | (RNG_SHAPE_REVERSED if reversed_edge else 0))
    return refs, bytes(blob)


def write_rng(filepath, graph_nodes, tile_node_ids, tile_edge_list,
              border_list, node_tile_map, tile_xy, shape=True):
    """Write a single .rng file for one tile (version 2, with the bends of the roads; version 1 without)."""
    # Build local node index
    local_nodes = sorted(tile_node_ids)
    node_to_local = {nid: i for i, nid in enumerate(local_nodes)}

    # Build adjacency: for each local node, list of edges
    adj = defaultdict(list)
    for src, dst, dist, flags, bends in tile_edge_list:
        if src in node_to_local and dst in node_to_local:
            adj[node_to_local[src]].append((node_to_local[dst], dist, flags, (src, dst, bends)))

    # Build edge table with next_edge linked list
    edge_table = []  # (target, dist, flags, elev_gain, next_edge_offset)
    node_first_edge = [0xFFFFFFFF] * len(local_nodes)
    edge_shapes = []  # per edge of the table: (source node, target node, the bends between them)

    for local_id in range(len(local_nodes)):
        edges_for_node = adj.get(local_id, [])
        for i, (target, dist, flags, bends) in enumerate(edges_for_node):
            edge_shapes.append(bends)
            edge_idx = len(edge_table)
            if node_first_edge[local_id] == 0xFFFFFFFF:
                node_first_edge[local_id] = edge_idx
            else:
                # Link previous edge to this one
                prev_idx = edge_idx - 1
                # Find the last edge for this node and update its next
                # Walk back to set next_edge
                pass
            edge_table.append([target, dist, flags, 0, 0xFFFF])

        # Set up linked list
        node_edges_start = node_first_edge[local_id]
        if node_edges_start != 0xFFFFFFFF:
            count = len(edges_for_node)
            for j in range(count - 1):
                edge_table[node_edges_start + j][4] = 1  # offset to next
            edge_table[node_edges_start + count - 1][4] = 0xFFFF  # end

    # Build border node entries
    # For cross-tile edges, we store the local source node index,
    # the destination tile coords, and the destination node's lon/lat
    # (encoded as int32 * 1e7) so the router can find it in the remote tile.
    border_entries = []
    for src_tile, dst_tile, src_node, dst_node, dist, flags in border_list:
        if src_tile == tile_xy and src_node in node_to_local:
            dst_lat, dst_lon = graph_nodes[dst_node]
            border_entries.append((
                node_to_local[src_node],
                dst_tile[0], dst_tile[1],
                int(dst_lon * 1e7),  # remote node lon
                int(dst_lat * 1e7),  # remote node lat
            ))

    # Compute bbox
    lats = []
    lons = []
    for nid in local_nodes:
        lat, lon = graph_nodes[nid]
        lats.append(lat)
        lons.append(lon)

    if not lats:
        return

    min_lon = int(min(lons) * 1e7)
    min_lat = int(min(lats) * 1e7)
    max_lon = int(max(lons) * 1e7)
    max_lat = int(max(lats) * 1e7)

    node_count = len(local_nodes)
    edge_count = len(edge_table)
    border_count = len(border_entries)

    if shape:
        refs, blob = shape_section(edge_shapes, graph_nodes)
    os.makedirs(os.path.dirname(filepath), exist_ok=True)

    with open(filepath, "wb") as f:
        # Header (32 bytes)
        f.write(RNG_MAGIC)
        f.write(struct.pack("<HH", RNG_VERSION_SHAPE if shape else RNG_VERSION,
                            RNG_HEADER_SIZE_SHAPE if shape else RNG_HEADER_SIZE))
        f.write(struct.pack("<III", node_count, edge_count, border_count))
        f.write(struct.pack("<iiii", min_lon, min_lat, max_lon, max_lat))
        if shape:
            f.write(struct.pack("<I", len(refs) * 4 + len(blob)))

        # Node table (12 bytes each)
        for i, nid in enumerate(local_nodes):
            lat, lon = graph_nodes[nid]
            f.write(struct.pack("<iiI",
                                int(lon * 1e7),
                                int(lat * 1e7),
                                node_first_edge[i]))

        # Edge table (12 bytes each)
        for target, dist, flags, elev, next_off in edge_table:
            f.write(struct.pack("<IHHhH",
                                target,
                                min(dist, 65535),
                                flags,
                                elev,
                                next_off))

        # Border nodes (20 bytes each: local_node_id, tile_x, tile_y, remote_lon, remote_lat)
        for node_id, tx, ty, remote_lon, remote_lat in border_entries:
            f.write(struct.pack("<IHHI",
                                node_id,
                                tx, ty,
                                remote_lon & 0xFFFFFFFF))
            f.write(struct.pack("<i", remote_lat))
        if shape:
            f.write(struct.pack(f"<{len(refs)}I", *refs))
            f.write(blob)


def main():
    parser = argparse.ArgumentParser(description="Extract the cycling routing network from OSM XML or a PBF extract")
    parser.add_argument("paths", nargs="+", metavar="input... output_dir",
                        help="Input OSM XML (.osm) or PBF (.osm.pbf) files, then the output directory for the .rng files")
    parser.add_argument("--zoom", type=int, default=10, help="Tile zoom level (default: 10)")
    parser.add_argument("--bbox", help="west,south,east,north: keep only the roads inside")
    parser.add_argument("--min-component", type=int, default=500,
                        help="drop the parts of the network smaller than this many junctions that are cut off from the rest (default 500; 0 keeps all)")
    parser.add_argument("--no-shape", action="store_true",
                        help="write version 1 tiles: the roads between junctions are straight lines (smaller files)")
    args = parser.parse_args()
    bbox = tuple(float(v) for v in args.bbox.split(",")) if args.bbox else None
    if bbox is not None and (len(bbox) != 4 or bbox[0] >= bbox[2] or bbox[1] >= bbox[3]):
        sys.exit("--bbox is west,south,east,north")

    if len(args.paths) < 2:
        sys.exit("give an input and an output directory")
    *inputs, args.output_dir = args.paths
    nodes, ways = {}, []
    seen = set()
    for path in inputs:
        if path.endswith(".pbf"):
            more_nodes, more_ways = parse_pbf(path, bbox)
        else:
            more_nodes, more_ways = parse_osm(path)
            more_nodes, more_ways = _clip_ways(more_nodes, more_ways, bbox)
        nodes.update(more_nodes)
        for way in more_ways:
            key = (way.get("osm_id"), tuple(way["nodes"]))
            if way.get("osm_id") is not None and len(inputs) > 1:
                if key in seen:
                    continue
                seen.add(key)
            ways.append(way)
    if not ways:
        sys.exit("no roads found in the input")
    graph_nodes, edges = build_graph(nodes, ways)
    graph_nodes, edges = prune_islands(graph_nodes, edges, args.min_component)
    if not graph_nodes:
        sys.exit("no network of that size in the input (see --min-component)")
    tile_nodes, tile_edges, border_edges, node_tile = split_into_tiles(
        graph_nodes, edges, args.zoom)

    total_nodes = 0
    total_edges = 0
    total_files = 0
    total_bytes = 0

    borders_by_tile = defaultdict(list)
    for b in border_edges:
        borders_by_tile[b[0]].append(b)

    for (tx, ty), node_ids in sorted(tile_nodes.items()):
        edge_list = tile_edges.get((tx, ty), [])
        borders = borders_by_tile.get((tx, ty), [])
        filepath = os.path.join(args.output_dir, str(args.zoom), str(tx), f"{ty}.rng")
        write_rng(filepath, graph_nodes, node_ids, edge_list,
                  borders, node_tile, (tx, ty), shape=not args.no_shape)

        if os.path.exists(filepath):
            size = os.path.getsize(filepath)
            total_bytes += size
            total_nodes += len(node_ids)
            total_edges += len(edge_list)
            total_files += 1
            print(f"  {filepath}: {len(node_ids)} nodes, {len(edge_list)} edges, {size} bytes")

    print(f"\nSummary:")
    print(f"  Files: {total_files}")
    print(f"  Total nodes: {total_nodes}")
    print(f"  Total edges: {total_edges}")
    print(f"  Total size: {total_bytes / 1024:.1f} KB")


if __name__ == "__main__":
    main()
