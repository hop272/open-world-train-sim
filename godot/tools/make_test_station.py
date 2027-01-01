#!/usr/bin/env python3
"""Make test station plugins for the station plugin proof (no network needed).

Usage: make_test_station.py <out_dir> [--repo-out <dir>]

Creates in <out_dir>:
  plugin/<id>/            stirling-test and cache-victim test plugins
  <id>-1.0.0.zip          plugin zips
  index.json              local test index (zip and preview are relative to it)
  previews/*.png          preview pictures for the index cards
  extra_index.json        index with one plugin that needs a newer game (>=9.0.0)
  bad_sha_index.json      index whose sha256 does not match the zip
  fixtures/               broken plugins/zips for the validation checks
  fixtures/local_bad/     a broken plugin folder to drop in the user stations folder

The test station model is a small made-up station building (cream walls, teal
roof, windows, doors, chimneys) built here in code as a binary glTF 2.0 (.glb).
It is NOT bundled with the game: it lives only in the generated test folder.

--repo-out <dir> writes only the example station folder that the stations
repository ships (station.json, station.glb, preview.png, credits.txt); the
example points at a GitHub release URL in index.json instead of a local zip.
"""

import hashlib
import json
import math
import os
import struct
import sys
import zipfile
import zlib

PLUGIN_ID = "stirling-test"
PLUGIN_NAME = "Stirling Test Station"
VICTIM_ID = "cache-victim"
VICTIM_NAME = "Cache Victim Test Station"
EXTRAS_ID = "stuart-bad-version"
BADSHA_ID = "bad-sha-test"
AUTHOR = "Open World Train Sim test"
LICENCE = "CC0-1.0"

MATERIALS = [
    ("walls", (0.93, 0.86, 0.70, 1.0)),
    ("roof", (0.10, 0.34, 0.37, 1.0)),
    ("trim", (0.96, 0.95, 0.92, 1.0)),
    ("glass", (0.08, 0.13, 0.19, 1.0)),
    ("door", (0.10, 0.28, 0.18, 1.0)),
    ("stone", (0.55, 0.52, 0.48, 1.0)),
]


# ------------------------------------------------------------------ GLB model

def _mesh():
    m = {name: ([], [], []) for name, _ in MATERIALS}

    def quad(mat, p0, p1, p2, p3, n):
        v, nr, idx = m[mat]
        base = len(v) // 3
        for p in (p0, p1, p2, p3):
            v.extend((float(p[0]), float(p[1]), float(p[2])))
            nr.extend((float(n[0]), float(n[1]), float(n[2])))
        idx.extend((base, base + 1, base + 2, base, base + 2, base + 3))

    def tri(mat, p0, p1, p2, n):
        v, nr, idx = m[mat]
        base = len(v) // 3
        for p in (p0, p1, p2):
            v.extend((float(p[0]), float(p[1]), float(p[2])))
            nr.extend((float(n[0]), float(n[1]), float(n[2])))
        idx.extend((base, base + 1, base + 2))

    def box(mat, x0, x1, y0, y1, z0, z1):
        quad(mat, (x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (1, 0, 0))
        quad(mat, (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (-1, 0, 0))
        quad(mat, (x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), (0, 1, 0))
        quad(mat, (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), (0, -1, 0))
        quad(mat, (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (0, 0, 1))
        quad(mat, (x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (0, 0, -1))

    # Plinth, walls (6 m deep along X, 16 m long along Z, eaves at 4.2 m).
    box("stone", -3.35, 3.35, 0.0, 0.5, -8.25, 8.25)
    box("walls", -3.0, 3.0, 0.5, 4.2, -8.0, 8.0)

    # Gable roof: ridge along Z at x = 0, y = 6.2; eaves at x = +-3.4, y = 4.2.
    ly = math.hypot(2.0, 3.4)
    n_l = (-2.0 / ly, 3.4 / ly, 0.0)
    n_r = (2.0 / ly, 3.4 / ly, 0.0)
    quad("roof", (-3.4, 4.2, -8.5), (-3.4, 4.2, 8.5), (0.0, 6.2, 8.5), (0.0, 6.2, -8.5), n_l)
    quad("roof", (3.4, 4.2, 8.5), (3.4, 4.2, -8.5), (0.0, 6.2, -8.5), (0.0, 6.2, 8.5), n_r)
    tri("trim", (-3.0, 4.2, 8.02), (3.0, 4.2, 8.02), (0.0, 6.2, 8.02), (0, 0, 1))
    tri("trim", (3.0, 4.2, -8.02), (-3.0, 4.2, -8.02), (0.0, 6.2, -8.02), (0, 0, -1))
    box("trim", -0.14, 0.14, 6.2, 6.34, -8.55, 8.55)
    box("trim", -0.06, 0.06, 4.2, 4.32, -8.55, 8.55)

    # Windows on both long sides (+X and -X) and the two gable ends.
    for side in (-1.0, 1.0):
        for zc in (-6.0, -2.0, 2.0, 6.0):
            xa, xb = (3.0, 3.08) if side > 0 else (-3.08, -3.0)
            box("glass", xa, xb, 1.65, 3.45, zc - 0.65, zc + 0.65)
            xc, xd = (3.0, 3.12) if side > 0 else (-3.12, -3.0)
            box("trim", xc, xd, 1.47, 1.63, zc - 0.82, zc + 0.82)
            box("trim", xc, xd, 3.47, 3.63, zc - 0.82, zc + 0.82)
        # Door in the middle of each long side, with a white surround.
        xa, xb = (3.0, 3.08) if side > 0 else (-3.08, -3.0)
        box("trim", xa, xb, 0.5, 3.05, -0.95, 0.95)
        xc, xd = (3.0, 3.14) if side > 0 else (-3.14, -3.0)
        box("door", xc, xd, 0.5, 2.85, -0.72, 0.72)
    for zs in (-1.0, 1.0):
        za, zb = (8.0, 8.08) if zs > 0 else (-8.08, -8.0)
        box("glass", -0.95, 0.95, 2.0, 3.5, za, zb)
        zc, zd = (8.0, 8.12) if zs > 0 else (-8.12, -8.0)
        box("trim", -1.12, 1.12, 1.82, 1.98, zc, zd)
        box("trim", -1.12, 1.12, 3.52, 3.68, zc, zd)

    # Two stone chimneys through the roof.
    for zc in (-5.2, 5.2):
        box("stone", 1.5, 2.2, 4.4, 6.9, zc - 0.45, zc + 0.45)
        box("trim", 1.4, 2.3, 6.9, 7.08, zc - 0.55, zc + 0.55)

    # Low stone platform canopy wall along both long sides (reads as a station
    # from a distance, symmetric so it fits either platform side).
    for side in (-1.0, 1.0):
        xa, xb = (3.5, 3.95) if side > 0 else (-3.95, -3.5)
        box("stone", xa, xb, 0.0, 1.05, -7.0, 7.0)

    return m


def build_glb(path):
    mesh = _mesh()
    mat_index = {name: i for i, (name, _) in enumerate(MATERIALS)}
    bin_parts = []
    offset = 0
    buffer_views = []
    accessors = []
    primitives = []

    def add_view(data, target):
        nonlocal offset
        pad = (4 - (offset % 4)) % 4
        if pad:
            bin_parts.append(b"\x00" * pad)
            offset += pad
        buffer_views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(data), "target": target})
        bin_parts.append(data)
        offset += len(data)
        return len(buffer_views) - 1

    for name, color in MATERIALS:
        verts, normals, indices = mesh[name]
        if not indices:
            continue
        pos_bytes = struct.pack("<%df" % len(verts), *verts)
        nrm_bytes = struct.pack("<%df" % len(normals), *normals)
        idx_bytes = struct.pack("<%dI" % len(indices), *indices)
        pv = add_view(pos_bytes, 34962)
        nv = add_view(nrm_bytes, 34962)
        iv = add_view(idx_bytes, 34963)
        xs = verts[0::3]
        ys = verts[1::3]
        zs = verts[2::3]
        pi = len(accessors)
        accessors.append({"bufferView": pv, "componentType": 5126, "count": len(verts) // 3, "type": "VEC3",
                          "min": [min(xs), min(ys), min(zs)], "max": [max(xs), max(ys), max(zs)]})
        ni = len(accessors)
        accessors.append({"bufferView": nv, "componentType": 5126, "count": len(normals) // 3, "type": "VEC3"})
        ii = len(accessors)
        accessors.append({"bufferView": iv, "componentType": 5125, "count": len(indices), "type": "SCALAR"})
        primitives.append({"attributes": {"POSITION": pi, "NORMAL": ni}, "indices": ii, "material": mat_index[name], "mode": 4})

    blob = b"".join(bin_parts)
    pad = (4 - (len(blob) % 4)) % 4
    if pad:
        blob += b"\x00" * pad
    doc = {
        "asset": {"version": "2.0", "generator": "Open World Train Sim make_test_station.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "TestStationBuilding", "mesh": 0}],
        "meshes": [{"name": "TestStationMesh", "primitives": primitives}],
        "materials": [
            {"name": name, "doubleSided": True,
             "pbrMetallicRoughness": {"baseColorFactor": list(color), "metallicFactor": 0.0, "roughnessFactor": 0.85}}
            for name, color in MATERIALS
        ],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": buffer_views,
        "accessors": accessors,
    }
    jbytes = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    jpad = (4 - (len(jbytes) % 4)) % 4
    jbytes += b" " * jpad
    total = 12 + 8 + len(jbytes) + 8 + len(blob)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<I4s", len(jbytes), b"JSON"))
        f.write(jbytes)
        f.write(struct.pack("<I4s", len(blob), b"BIN\x00"))
        f.write(blob)
    tris = sum(len(mesh[n][2]) // 3 for n, _ in MATERIALS)
    return tris


# ------------------------------------------------------------------ preview PNG

def build_preview(path):
    w, h = 640, 360
    img = [bytearray([0] * (w * 3)) for _ in range(h)]

    def put(x, y, c):
        if 0 <= x < w and 0 <= y < h:
            r = img[y]
            r[x * 3] = c[0]
            r[x * 3 + 1] = c[1]
            r[x * 3 + 2] = c[2]

    def rect(x0, y0, x1, y1, c):
        for y in range(max(0, int(y0)), min(h, int(y1))):
            for x in range(max(0, int(x0)), min(w, int(x1))):
                put(x, y, c)

    def poly(pts, c):
        ys = [p[1] for p in pts]
        n = len(pts)
        for y in range(max(0, int(min(ys))), min(h, int(max(ys)) + 1)):
            yc = y + 0.5
            xs = []
            for i in range(n):
                x1, y1 = pts[i]
                x2, y2 = pts[(i + 1) % n]
                if (y1 <= yc < y2) or (y2 <= yc < y1):
                    xs.append(x1 + (yc - y1) * (x2 - x1) / (y2 - y1))
            if len(xs) >= 2:
                xa, xb = int(min(xs)), int(max(xs)) + 1
                for x in range(max(0, xa), min(w, xb)):
                    put(x, y, c)

    # Sky gradient, distant hills, grass.
    for y in range(0, 215):
        t = y / 215.0
        c = (int(120 + 70 * t), int(168 + 52 * t), int(222 + 22 * t))
        rect(0, y, w, y + 1, c)
    poly([(0, 215), (120, 168), (260, 200), (420, 158), (560, 196), (640, 174), (640, 232), (0, 232)], (86, 112, 92))
    rect(0, 215, w, h, (92, 122, 72))
    # Platform and track across the foreground.
    rect(60, 272, 580, 300, (168, 166, 160))
    rect(60, 270, 580, 274, (205, 203, 196))
    rect(0, 306, w, 332, (88, 84, 80))
    rect(0, 318, w, 323, (120, 118, 114))
    rect(0, 326, w, 332, (190, 190, 188))
    # Building: walls, roof, gable, windows, doors, chimneys.
    wall = (237, 219, 178)
    teal = (26, 87, 94)
    teal_dark = (18, 64, 70)
    trim = (245, 242, 235)
    glass = (20, 33, 48)
    door = (26, 71, 46)
    rect(196, 132, 444, 268, wall)
    rect(190, 132, 450, 138, trim)
    poly([(176, 132), (464, 132), (404, 74), (236, 74)], teal)
    poly([(236, 74), (404, 74), (392, 82), (248, 82)], teal_dark)
    rect(320, 132, 324, 268, teal_dark) if False else None
    rect(328, 60, 348, 88, (140, 132, 122))
    for x in (220, 274, 342, 396):
        rect(x, 160, x + 32, 206, glass)
        rect(x - 3, 206, x + 35, 212, trim)
        rect(x - 3, 154, x + 35, 160, trim)
        rect(x + 13, 160, x + 19, 206, trim)
    rect(292, 214, 348, 268, trim)
    rect(298, 218, 342, 268, door)
    rect(336, 242, 341, 246, (220, 190, 80))
    for x in (190, 430):
        rect(x, 252, x + 18, 268, (140, 132, 122))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    raw = b"".join(b"\x00" + bytes(row) for row in img)

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


# ------------------------------------------------------------------ plugins

def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(65536), b""):
            h.update(block)
    return h.hexdigest()


def write_plugin_folder(folder, plugin_id, name, stations, game_version=">=0.6.0", description="", glb=None, png=None):
    os.makedirs(folder, exist_ok=True)
    if glb is None:
        glb = os.path.join(folder, "station.glb")
        build_glb(glb)
    if png is None:
        png = os.path.join(folder, "preview.png")
        build_preview(png)
    manifest = {
        "schema": 1,
        "id": plugin_id,
        "name": name,
        "author": AUTHOR,
        "version": "1.0.0",
        "licence": LICENCE,
        "game_version": game_version,
        "description": description,
        "stations": stations,
        "placement": {
            "platform": "longest",
            "offset_m": 5.0,
            "along_m": 0.0,
            "height_m": 0.0,
            "follow_track": True,
            "rotation_deg": 0.0,
        },
        "model": "station.glb",
        "preview": "preview.png",
        "credits": "credits.txt",
    }
    with open(os.path.join(folder, "station.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    with open(os.path.join(folder, "credits.txt"), "w", encoding="utf-8") as f:
        f.write("%s\nModel and preview drawn in code by godot/tools/make_test_station.py (CC0-1.0).\nNo third-party textures or models.\n" % name)


def zip_folder(folder, zip_path, top=None):
    files = sorted(os.listdir(folder))
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for name in files:
            arc = (top + "/" + name) if top else name
            z.write(os.path.join(folder, name), arc)


def make_bad_fixtures(fix):
    os.makedirs(fix, exist_ok=True)
    # 1. Broken JSON.
    d = os.path.join(fix, "bad_json")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "station.json"), "w", encoding="utf-8") as f:
        f.write('{ "id": "bad", "name": ')
    # 2. Bad fields.
    d = os.path.join(fix, "bad_fields")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "station.json"), "w", encoding="utf-8") as f:
        json.dump({
            "schema": 1, "id": "bad-fields", "name": "Bad Fields",
            "version": "1.0", "licence": "CC0-1.0", "game_version": ">=0.6.0",
            "stations": [], "extra_thing": 1,
            "placement": {"platform": -1, "along_m": 1.0},
            "model": "../station.glb",
        }, f, indent=2)
    # 3. Missing files.
    d = os.path.join(fix, "missing_files")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "station.json"), "w", encoding="utf-8") as f:
        json.dump({
            "schema": 1, "id": "missing-files", "name": "Missing Files", "author": AUTHOR,
            "version": "1.0.0", "licence": LICENCE, "game_version": ">=0.6.0",
            "stations": ["Dunblane"], "placement": {"platform": 0, "offset_m": 4.0},
        }, f, indent=2)
    # Good files for the next fixtures.
    good_glb = os.path.join(fix, "_good_station.glb")
    good_png = os.path.join(fix, "_good_preview.png")
    build_glb(good_glb)
    build_preview(good_png)

    def copy_manifest_and_files(name, glb_bytes=None, png_bytes=None, credits_text="Credits: test.\n", include=True):
        dd = os.path.join(fix, name)
        os.makedirs(dd, exist_ok=True)
        with open(os.path.join(dd, "station.json"), "w", encoding="utf-8") as f:
            json.dump({
                "schema": 1, "id": name, "name": "Fixture " + name, "author": AUTHOR,
                "version": "1.0.0", "licence": LICENCE, "game_version": ">=0.6.0",
                "stations": ["Dunblane"],
                "placement": {"platform": "longest", "offset_m": 4.0},
            }, f, indent=2)
        if include:
            with open(os.path.join(dd, "station.glb"), "wb") as f:
                f.write(glb_bytes if glb_bytes is not None else open(good_glb, "rb").read())
            with open(os.path.join(dd, "preview.png"), "wb") as f:
                f.write(png_bytes if png_bytes is not None else open(good_png, "rb").read())
            with open(os.path.join(dd, "credits.txt"), "w", encoding="utf-8") as f:
                f.write(credits_text)
        return dd

    copy_manifest_and_files("bad_glb", glb_bytes=b"not a glb file at all")
    copy_manifest_and_files("bad_png", png_bytes=b"not a png picture")
    copy_manifest_and_files("bad_credits", credits_text="   \n")
    copy_manifest_and_files("local_bad_copy")
    # 4. Unsafe zip path.
    z = os.path.join(fix, "bad_zip.zip")
    with zipfile.ZipFile(z, "w") as zf:
        zf.writestr("station.json", "{}")
        zf.writestr("../evil.txt", "nope")
    # 5. station.json too deep.
    z2 = os.path.join(fix, "bad_top_zip.zip")
    with zipfile.ZipFile(z2, "w") as zf:
        zf.writestr("deep/a/station.json", "{}")
        zf.writestr("deep/a/station.glb", b"glTF")
    for tmp in (good_glb, good_png):
        if os.path.exists(tmp):
            os.remove(tmp)


def main():
    if len(sys.argv) < 2:
        print("usage: make_test_station.py <out_dir> [--repo-out <dir>]", file=sys.stderr)
        return 2
    out = os.path.abspath(sys.argv[1])
    repo_out = None
    if len(sys.argv) >= 4 and sys.argv[2] == "--repo-out":
        repo_out = os.path.abspath(sys.argv[3])
    os.makedirs(out, exist_ok=True)
    os.makedirs(os.path.join(out, "plugin"), exist_ok=True)
    os.makedirs(os.path.join(out, "previews"), exist_ok=True)

    if repo_out is not None:
        tris = build_glb(os.path.join(repo_out, "station.glb"))
        build_preview(os.path.join(repo_out, "preview.png"))
        with open(os.path.join(repo_out, "credits.txt"), "w", encoding="utf-8") as f:
            f.write("Stirling example station model and preview drawn in code for Open World Train Sim.\n"
                    "Licence: CC0-1.0 (public domain dedication).\nNo third-party textures or models.\n")
        manifest = {
            "schema": 1,
            "id": PLUGIN_ID,
            "name": PLUGIN_NAME,
            "author": AUTHOR,
            "version": "1.0.0",
            "licence": LICENCE,
            "game_version": ">=0.6.0",
            "description": "Example station building for Stirling: cream walls, teal gable roof, platform canopy wall. Replace with a realistic model for the real station.",
            "stations": ["Stirling"],
            "placement": {
                "platform": "longest",
                "offset_m": 5.0,
                "along_m": 0.0,
                "height_m": 0.0,
                "follow_track": True,
                "rotation_deg": 0.0,
            },
            "model": "station.glb",
            "preview": "preview.png",
            "credits": "credits.txt",
        }
        with open(os.path.join(repo_out, "station.json"), "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2)
            f.write("\n")
        print("[make_test_station] repo example: %s (%d triangles)" % (repo_out, tris))
        return 0

    # --- plugin folders and zips ---
    d1 = os.path.join(out, "plugin", PLUGIN_ID)
    build_glb(os.path.join(d1, "station.glb"))
    build_preview(os.path.join(d1, "preview.png"))
    write_plugin_folder(d1, PLUGIN_ID, PLUGIN_NAME, ["Stirling"], description="Local test station for Stirling (teal roof, cream walls).")
    z1 = os.path.join(out, "%s-1.0.0.zip" % PLUGIN_ID)
    zip_folder(d1, z1)

    d2 = os.path.join(out, "plugin", VICTIM_ID)
    build_glb(os.path.join(d2, "station.glb"))
    build_preview(os.path.join(d2, "preview.png"))
    write_plugin_folder(d2, VICTIM_ID, VICTIM_NAME, ["Cache Victim Halt"], description="Small second test plugin used to check the cache size limit.")
    z2 = os.path.join(out, "%s-1.0.0.zip" % VICTIM_ID)
    zip_folder(d2, z2)

    pv1 = os.path.join(out, "previews", "%s.png" % PLUGIN_ID)
    pv2 = os.path.join(out, "previews", "%s.png" % VICTIM_ID)
    with open(os.path.join(d1, "preview.png"), "rb") as f:
        open(pv1, "wb").write(f.read())
    with open(os.path.join(d2, "preview.png"), "rb") as f:
        open(pv2, "wb").write(f.read())

    def entry(pid, name, stations, zip_rel, sha, size, preview_rel, gv=">=0.6.0", desc=""):
        return {
            "id": pid, "name": name, "author": AUTHOR, "version": "1.0.0",
            "licence": LICENCE, "game_version": gv, "stations": stations,
            "description": desc, "zip": zip_rel, "sha256": sha, "size": size,
            "preview": preview_rel,
        }

    s1 = os.path.getsize(z1)
    s2 = os.path.getsize(z2)
    index = {
        "schema": 1,
        "name": "Open World Train Sim station plugins (local test index)",
        "updated": "2027-01-01",
        "plugins": [
            entry(PLUGIN_ID, PLUGIN_NAME, ["Stirling"], "%s-1.0.0.zip" % PLUGIN_ID, sha256_of(z1), s1,
                  "previews/%s.png" % PLUGIN_ID, desc="Local test station for Stirling (teal roof, cream walls)."),
            entry(VICTIM_ID, VICTIM_NAME, ["Cache Victim Halt"], "%s-1.0.0.zip" % VICTIM_ID, sha256_of(z2), s2,
                  "previews/%s.png" % VICTIM_ID, desc="Small second test plugin used to check the cache size limit."),
        ],
    }
    with open(os.path.join(out, "index.json"), "w", encoding="utf-8") as f:
        json.dump(index, f, indent=2)
        f.write("\n")
    extra = {
        "schema": 1, "name": "Local extra test index", "updated": "2027-01-01",
        "plugins": [
            entry(EXTRAS_ID, "Stuart Future Station", ["Stirling"], "%s-1.0.0.zip" % PLUGIN_ID, sha256_of(z1), s1,
                  "previews/%s.png" % PLUGIN_ID, gv=">=9.0.0", desc="Needs a newer game version."),
        ],
    }
    with open(os.path.join(out, "extra_index.json"), "w", encoding="utf-8") as f:
        json.dump(extra, f, indent=2)
        f.write("\n")
    badsha = {
        "schema": 1, "name": "Local bad checksum test index", "updated": "2027-01-01",
        "plugins": [
            entry(BADSHA_ID, "Bad Checksum Station", ["Stirling"], "%s-1.0.0.zip" % PLUGIN_ID, "0" * 64, s1,
                  "previews/%s.png" % PLUGIN_ID, desc="Index checksum is wrong; install must refuse it."),
        ],
    }
    with open(os.path.join(out, "bad_sha_index.json"), "w", encoding="utf-8") as f:
        json.dump(badsha, f, indent=2)
        f.write("\n")
    make_bad_fixtures(os.path.join(out, "fixtures"))
    print("[make_test_station] test index: %s (%d entries, %d and %d bytes zips)" % (out, len(index["plugins"]), s1, s2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
