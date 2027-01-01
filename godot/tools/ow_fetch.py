#!/usr/bin/env python3
"""Fetch and cache Open World source data for one area.

Sources (both open data, cached in the user cache folder):
  * OpenStreetMap rail ways, roads, platforms, stations and rail nodes, through
    the Overpass API (ODbL 1.0).
  * Copernicus DEM GLO-30 elevation tiles (DLR/Airbus/ESA), decoded from the
    public Cloud Optimized GeoTIFF into a small flat cache file (.owdem).

Usage:
  ow_fetch.py --cache DIR --name NAME --lat LAT --lon LON [--span-km 2.4]
  ow_fetch.py --cache DIR --name NAME --bbox SOUTH,WEST,NORTH,EAST

The C++ core only reads the cache; this tool is the only part that uses the
network.  A second run with the same arguments reuses the cache.
"""
import argparse
import io
import json
import math
import os
import re
import struct
import sys
import time
import urllib.parse
import urllib.request

USER_AGENT = "OpenWorldTrainSim/0.6 (Godot C++ core; open data cache)"
OVERPASS = [
    "https://overpass-api.de/api/interpreter",
    "https://overpass.kumi.systems/api/interpreter",
]
DEM_ROOT = "https://copernicus-dem-30m.s3.amazonaws.com"


def http_get(url, data=None, timeout=90):
    req = urllib.request.Request(url, data=data, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def fetch_osm(cache, name, south, west, north, east):
    path = os.path.join(cache, "osm_%s.json" % name)
    if os.path.exists(path):
        if os.path.getsize(path) <= 100:
            print("osm cache is empty or too small; fetching again:", path)
        else:
            try:
                with open(path, "r", encoding="utf-8") as f:
                    cached = json.load(f)
                if isinstance(cached, dict) and isinstance(cached.get("elements"), list):
                    print("osm cache hit:", path, os.path.getsize(path), "bytes")
                    return path
                print("osm cache has no elements list; fetching again:", path)
            except Exception as e:  # noqa: BLE001
                print("osm cache is cut short or not JSON (%s); fetching again: %s" % (e, path))
    bbox = "%.6f,%.6f,%.6f,%.6f" % (south, west, north, east)
    # Same layers as the corridor query in godot/data/src/osm.cpp:
    # rail, stations, platforms, rail nodes, buildings, roads, water, land
    # use, barriers, trees, lamps and small street furniture.
    query = (
        "[out:json][timeout:90];("
        'way["railway"~"^(rail|light_rail|narrow_gauge|tram|subway|disused|abandoned|dismantled|razed|preserved|construction)$"](%s);'
        'way["railway"="platform"](%s);'
        'way["railway"~"^(station|halt)$"](%s);'
        'way["public_transport"~"^(station|platform)$"](%s);'
        'node["railway"~"^(station|halt|platform|signal|catenary_mast|buffer_stop|crossing|level_crossing|switch|derail|milestone|signal_box|trainee_signal)$"](%s);'
        'node["public_transport"~"^(station|platform)$"](%s);'
        'way["building"](%s);'
        'way["building:part"](%s);'
        'relation["building"](%s);'
        'relation["building:part"](%s);'
        'way["highway"](%s);'
        'way["waterway"](%s);'
        'way["natural"="water"](%s);'
        'way["landuse"="reservoir"](%s);'
        'way["natural"~"^(wood|scrub|heath|grassland|wetland|tree_row|sand|beach|bare_rock|scree|shingle)$"](%s);'
        'way["barrier"~"^(hedge|fence|wall|retaining_wall|guard_rail|city_wall|hedge_bank|ditch)$"](%s);'
        'way["man_made"="gantry"](%s);'
        'way["landuse"~"^(forest|grass|meadow|farmland|farmyard|residential|industrial|commercial|retail|recreation_ground|orchard|vineyard|village_green|cemetery|quarry|brownfield|greenfield|railway|allotments|construction|landfill)$"](%s);'
        'way["leisure"~"^(park|garden|pitch|golf_course|nature_reserve|common)$"](%s);'
        'node["natural"="tree"](%s);'
        'node["highway"~"^(street_lamp|traffic_signals)$"](%s);'
        'node["power"="catenary_mast"](%s);'
        'node["amenity"~"^(bench|waste_basket|bins|shelter|shelters|bicycle_parking|post_box|fountain|drinking_water)$"](%s);'
        'node["shop"](%s);'
        ");"
        "out body geom;"
    ) % ((bbox,) * 24)
    body = urllib.parse.urlencode({"data": query}).encode()
    last = None
    for url in OVERPASS:
        for attempt in range(2):
            try:
                raw = http_get(url, body, timeout=120)
                doc = json.loads(raw)
                if isinstance(doc, dict) and isinstance(doc.get("elements"), list) and doc.get("elements"):
                    tmp = path + ".part"
                    with open(tmp, "wb") as f:
                        f.write(raw)
                    os.replace(tmp, path)
                    print("osm fetched:", path, len(raw), "bytes,", len(doc["elements"]), "elements")
                    return path
                last = "empty or bad reply"
            except Exception as e:  # noqa: BLE001
                last = repr(e)
            time.sleep(2)
    raise SystemExit("Overpass failed: %s" % last)


def dem_tile_name(lat, lon):
    ns = "N" if lat >= 0 else "S"
    ew = "E" if lon >= 0 else "W"
    return "Copernicus_DSM_COG_10_%s%02d_00_%s%03d_00_DEM" % (ns, abs(lat), ew, abs(lon))


def fetch_dem_tile(cache, lat, lon):
    name = dem_tile_name(lat, lon)
    out = os.path.join(cache, name + ".owdem")
    if os.path.exists(out):
        if os.path.getsize(out) > 1000:
            with open(out, "rb") as f:
                if f.read(8) == b"OWDEM001":
                    return out
            print("dem cache is cut short or not an OWDEM001 file; rebuilding:", out)
        else:
            print("dem cache is empty or too small; rebuilding:", out)
    tif = os.path.join(cache, name + ".tif")
    if not (os.path.exists(tif) and os.path.getsize(tif) > 1000):
        url = "%s/%s/%s.tif" % (DEM_ROOT, name, name)
        print("dem download:", url)
        raw = http_get(url, timeout=240)
        if len(raw) <= 1000 or raw[:4] not in (b"II*\x00", b"MM\x00*"):
            raise SystemExit("DEM download is empty, cut short or not a TIFF file: %s" % url)
        with open(tif + ".part", "wb") as f:
            f.write(raw)
        os.replace(tif + ".part", tif)
    import numpy as np  # decode tool only
    import tifffile
    with tifffile.TiffFile(tif) as tf:
        page = tf.pages[0]
        arr = page.asarray().astype("<f4")
        scale = page.tags["ModelPixelScaleTag"].value
        tie = page.tags["ModelTiepointTag"].value
    h, w = arr.shape
    # ModelTiepointTag: i, j, k, x, y, z of the upper-left corner of the first pixel.
    # The COG stores row 0 at the north edge, which is the order the core wants.
    x0, y0 = float(tie[3]), float(tie[4])
    dx, dy = float(scale[0]), float(scale[1])
    with open(out + ".part", "wb") as f:
        f.write(b"OWDEM001")
        f.write(struct.pack("<dddii", x0, y0, dx, w, h))
        f.write(struct.pack("<d", dy))
        f.write(arr.tobytes())
    os.replace(out + ".part", out)
    os.remove(tif)
    print("dem tile cached:", out, w, "x", h, "origin", x0, y0, "step", dx, dy)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--lat", type=float)
    ap.add_argument("--lon", type=float)
    ap.add_argument("--span-km", type=float, default=2.4)
    ap.add_argument("--bbox", help="south,west,north,east")
    a = ap.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", a.name) or ".." in a.name:
        ap.error("--name must be a simple file name (letters, digits, '_', '-', '.')")
    if not math.isfinite(a.span_km) or a.span_km <= 0:
        ap.error("--span-km must be a positive number")
    os.makedirs(a.cache, exist_ok=True)
    if a.bbox:
        parts = a.bbox.split(",")
        if len(parts) != 4:
            ap.error("--bbox needs four numbers: south,west,north,east")
        try:
            south, west, north, east = [float(x) for x in parts]
        except ValueError:
            ap.error("--bbox values must be numbers: south,west,north,east")
    else:
        if a.lat is None or a.lon is None:
            ap.error("need --lat/--lon or --bbox")
        if not (math.isfinite(a.lat) and math.isfinite(a.lon)):
            ap.error("--lat and --lon must be finite numbers")
        dlat = (a.span_km / 2.0) / 111.0
        dlon = dlat / max(0.2, math.cos(math.radians(a.lat)))
        south, north = a.lat - dlat, a.lat + dlat
        west, east = a.lon - dlon, a.lon + dlon
    vals = (south, west, north, east)
    if not all(math.isfinite(v) for v in vals):
        ap.error("bounding box values must be finite numbers")
    if south < -90 or north > 90 or west < -180 or east > 180 or south >= north or west >= east:
        ap.error("bounding box must be south<north within +-90 and west<east within +-180")
    fetch_osm(a.cache, a.name, south, west, north, east)
    for lat in (math.floor(south), math.floor(north)):
        for lon in (math.floor(west), math.floor(east)):
            fetch_dem_tile(a.cache, lat, lon)


if __name__ == "__main__":
    main()
