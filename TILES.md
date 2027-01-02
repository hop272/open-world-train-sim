# Editable tiles

An editable tile is one 500 m chunk along a route, the same streaming tile unit the world core already uses. The game holds the loader, this format document and schema copies; the tile content, index, authoritative docs, tools and validate workflow live in `https://github.com/hop272/owts-stations`.

## What the game does

- When a route loads, the tile store reads `https://raw.githubusercontent.com/hop272/owts-stations/main/tiles/index.json` (override with `OW_TILE_INDEX_URL`).
- It keeps only the catalog tiles that belong to the loaded route: a tile that names a station is kept for a route that visits that station (station names come from the whole planned route, not from the route start), and a tile without stations is kept when its `world_position` is within 600 m of the route. Each tile is mapped to the 500 m stream tile index of its anchor, and only the tile zip for the current route is downloaded.
- Zips are SHA-256 checked, unpacked under `<user data>/tiles/installed/<id>/`, and cached zips stay under `<user data>/tiles/cache/downloads/`. The index reply is cached under `<user data>/tiles/cache/indexes/` for offline repeat routes. Repeat routes reuse installed tiles without a download. `<user data>` is `$LINUX_TRAINSIM_OPENWORLD_DIR` when set, otherwise `$XDG_DATA_HOME/linux-trainsim/openworld` (`~/.local/share/linux-trainsim/openworld`).
- Each tile is placed at its anchor. A tile with a `station` entry is anchored where map data places that station: the station plugin placement rule from its own `station.json` (station name and platform from map data; no typed coordinates), so the tile stays in the 500 m chunk where that station is and never lands on the route start chunk when that is another station. On the route the tile was authored for this equals `world_position`; on another route the station placement can differ a little, because the platform stretch it uses depends on the route. The station map data may arrive with the route's start area or with a route map tile while driving; until it arrives the tile is not drawn and sets no override. Other tiles are placed at `world_position` (x east, y up, z south, game metres).
- For every layer entry present in the tile, the world core skips the generated layer for that 500 m tile and draws the tile entry instead. Layers without an entry keep generated map content from map data. A missing, invalid or offline tile never breaks the generated world; the normal generated content is drawn.
- `OW_TILES_OFF=1` switches editable tiles off for tests. `OW_TILE_CACHE_MB` bounds cached downloads (default 256 MB).

No location special cases exist in the engine. A missing or incompatible tile falls back to generated content.

## Tile zip format

Files sit at the top level of the zip (or inside one top-level folder):

| File | Purpose |
| --- | --- |
| `tile.json` | Manifest: schema, id, name, author, version, licence, game_version, world_position, entries, optional stations/description/preview/credits |
| `preview.png` | One PNG preview picture (at most 4 MiB) |
| `credits.txt` | Must name where the content and textures came from (not empty) |
| `station/` | Optional station plugin folder for a `station` entry: `station.json`, `station.glb`, `preview.png`, `credits.txt` |
| `*.glb` | Optional entry models for `buildings`, `roads`, `track_detail`, `ground` (binary glTF 2.0, each at most 64 MiB) |

Limits: zip at most 128 MiB, unpacked at most 384 MiB, at most 512 files, safe relative paths only. `tile.json` schema: `res://tiles/tile.schema.json`. Index schema: `res://tiles/index.schema.json`. Station plugin format and schema stay unchanged (`res://station_plugins/`).

### Entries

`entries` has at least one object, at most one per kind:

| `kind` | Field | Generated layers skipped in that 500 m tile |
| --- | --- | --- |
| `station` | `dir` (station plugin folder, e.g. `station`) | Loads the station plugin folder in the existing station plugin format and places it by station name and platform from map data. Station name boards stay. A normal OSM station building is skipped like a station plugin when the tile is installed before the route loads. |
| `buildings` | `file` (`.glb`) | Scenery buildings, walls/barriers and structures. |
| `roads` | `file` (`.glb`) | Road approaches, ramps, crossing decks and scenery roads. |
| `track_detail` | `file` (`.glb`) | Rails, sleepers, ballast, steelwork, buffer stops, platforms, safety lines, footbridges and subways. Station name boards stay. |
| `ground` | `file` (`.glb`) | Ground surface and ground shell. |

For a tile with a `station` entry, the non-station entry GLBs and the station entry share the map platform placement position as anchor (on the route the tile was authored for it equals `world_position`); a tile without a station entry places its GLBs with their origin at `world_position`. If the player has an enabled station plugin covering the same station, the installed station plugin is used instead of the tile's station model.

The world core exposes `set_tile_override(k, mask)` / `tile_override_mask(k)` / `route_s_near(x, z, max_dist)` / `stations_snapshot()`; masks are 1 ground, 2 buildings, 4 roads, 8 track detail. A changed override mask queues stream tile k for a rebuild, so a tile that anchors after its chunk was built replaces the generated layers there. `godot/tiles/tile_store.gd`, `tile_plugin.gd` and `tile_world.gd` implement the download, validation and drawing.

## Index file

`https://raw.githubusercontent.com/hop272/owts-stations/main/tiles/index.json`

Each entry: `id`, `name`, `author`, `version`, `licence`, `game_version`, optional `stations`, `description`, `world_position` (`x`, `y`, `z`), `zip` (release asset URL), `sha256`, `size`, optional `preview`. The content repo documents the full format in `TILES.md`, `schema/tile.schema.json` and `schema/tiles_index.schema.json`, with `tools/validate_tile.py`, `tools/package_tile.py` and the `.github/workflows/validate.yml` check.

## Stirling tile

The Stirling tile (`stirling` 1.0.0, `tiles/stirling/` in owts-stations, release `v1.2.0` asset `stirling-tile-1.0.0.zip`) has a `station` entry with the fixed Stirling station model (station plugin version 1.1.0; the repeated hanging "Stirling" canopy signs are removed, game platform name boards stay). Its `world_position` is `(-71.59, 14.40, -53.53)` on the Stirling–Dunblane route. Ground, roads, buildings, walls, track detail and scenery around the station remain generated map content because no entries exist for those layers yet; no unverified detail was invented. Credits for the station model and reference photos (Geof Sheppard CC BY-SA 4.0 and others) are in the tile's `credits.txt`.

## Proof

The proof results and tile contents below are from the `owts-stations`
releases and earlier proof runs; they were not re-run in this documentation pass.

`bash godot/tools/tile_online_proof.sh /path/to/godot OUT_DIR /path/to/NWR_TrackModel.zip` proves the Stirling tile end to end in two passes, each with a fresh temporary user data folder (removed on exit):

1. Headless pass: reads the tile index, builds the real Stirling–Dunblane route, downloads only `stirling-tile-1.0.0.zip` from the v1.2.0 release, checks the SHA-256, unpacks and validates the tile, checks the station model is placed at Stirling platform 7 with no `signs` material and 49,838 triangles, checks the generated ground, roads, buildings and track are still drawn, then rebuilds the route and checks the installed tile is reused with no second download.
2. Frame pass: fresh user folder, loads the tile through the online path again and saves frames of the platform, canopy, buildings, entrance and ground in `OUT_DIR/frames/`.

The proof uses the default `main` tile index URL. While the owts-stations tile PR is open, pass `OW_TILE_INDEX_URL=https://raw.githubusercontent.com/hop272/owts-stations/tiles-stirling/tiles/index.json` to use the PR branch index on the same online path. Station proofs (`station_online_proof.sh`, `station_proof.sh`) set `OW_TILES_OFF=1` to test station plugins alone.
