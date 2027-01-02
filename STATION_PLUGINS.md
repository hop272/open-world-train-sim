# Station plugins

Station plugins let players download realistic station buildings for real
places as separate content. The game repository holds only the game: the
loader, the Stations menu tab and the downloads. No station models are bundled
with the game, and the game never depends on a second game repository. The
station content lives in one separate repository (`hop272/owts-stations`). The
game repository holds no copy of it. The game reads the station index from
there and downloads a station only when the player installs it.

Full design background: see `station-plugins.md` if it is present in the
working folder; the rules below are what the code implements.

## Plugin format

A plugin is a folder or zip with four files at its top level:

| File | Rule |
| --- | --- |
| `station.json` | Manifest, schema 1. Fields below. |
| `station.glb` | Binary glTF 2.0 (`glTF` magic, version 2), at most 64 MiB. |
| `preview.png` | PNG picture (8-byte PNG signature), at most 4 MiB. |
| `credits.txt` | Must not be empty: sources and licence of model and textures. |

Model and preview are embedded in the `.glb` / `.png`; loading is done at
runtime (`GLTFDocument`), no editor import of downloaded files is needed.

### station.json

The JSON Schema is [`godot/station_plugins/station.schema.json`](godot/station_plugins/station.schema.json)
(the station content repository keeps the same copy in `schema/station.schema.json`).
Required fields:
`schema` (1), `id` (lower-case `a-z0-9._-`, 2 to 64 characters, also the
plugin folder name), `name`, `author`, `version` (X.Y.Z), `licence`,
`game_version` (needed game version), `stations` (non-empty list of station
names as written on the map) and `placement`. Optional: `description`,
`model` (default `station.glb`), `preview` (default `preview.png`), `credits`
(default `credits.txt`). Unknown fields are errors; file names must be plain
names inside the plugin folder (no `/`, `\` or `..`).

`game_version` is one or more comparators (`>=`, `<=`, `>`, `<`, `=`, `==`)
with X.Y.Z, separated by spaces or commas, for example `>=0.6.0`,
`>=0.6.0 <1.0.0` or `=0.6.0`. The game compares against
`application/config/version` (currently 0.6.0). A plugin that does not match
is shown as not compatible and cannot be installed or switched on.

### placement

Placement uses only station and platform data the world core builds from the
map. No coordinates are typed in:

| Field | Meaning |
| --- | --- |
| `platform` | Platform index (`0`, `1`, ...) or `"longest"` (default). |
| `offset_m` | Metres outward from the platform back edge along the platform side. Distance from the platform carrier track centre = platform edge + platform width + `offset_m`. Negative moves onto the platform. Range -20 to 200. |
| `along_m` | Shift along the platform in metres, positive in the direction of travel from the platform midpoint (default 0). |
| `height_m` | Shift above the platform top in metres (default 0). |
| `follow_track` | True (default): turn model +Z along the track direction and bend the model along the platform carrier track curve over its placed length, so platform edges stay parallel to curved rails with one constant gap and heights follow the rails. Long model triangles are split along the track before the bend, so roofs, columns and small parts keep their shape. False keeps the model straight and axis aligned. |
| `rotation_deg` | Extra turn about vertical, clockwise seen from above (default 0; `180` faces a platform on the other side of the track). |

Model frame: origin at the ground contact point on the platform top level,
+Y up, +Z along the direction of travel, +X to the left of travel (right
handed, `Basis(x, y, z)` with `z = tangent`, `x = UP × z`).

```
anchor  = platform midpoint on the carrier track at platform top height
pos     = anchor + lateral * (edge + width + offset_m)
               + tangent * along_m
               + UP * height_m
basis   = follow_track ? Basis(UP × tangent, UP, tangent) : identity
basis   = basis.rotated(UP, deg_to_rad(-rotation_deg))
```

With `follow_track` on, the engine also samples the platform carrier track
centreline every 1 m from the platform midpoint over the placed station length
(at most 150 m either side of the midpoint; `OWWorld::station_curve`). The
graphics side bends the placed model through one shared path
(`StationPlugin.bend_model`) along that curve: model +Z becomes distance along
the curve, model +X becomes lateral distance from the track centre, and model
+Y stays height above the platform top, where the platform top follows the
rail height. The node keeps the placement transform above. When the curve is
not available (for example a test station without route samples), the model
uses the straight placement transform only.

### Validation errors

`godot/station_plugins/station_plugin.gd` checks manifests, folders and zips
and returns plain-word errors that start with the field path, for example:

- `author: missing`
- `version: '1.0' must be X.Y.Z (for example 1.0.0)`
- `placement.offset_m: missing (metres out from the platform back edge)`
- `station.glb: not a binary glTF (.glb) file (bad magic)`
- `preview.png: not a PNG picture`
- `credits.txt: file is empty; say where the model and textures came from`
- `<zip>: unsafe path in zip: ../evil.txt`
- `<zip>: station.json missing at the zip top level`

Zips are checked for absolute paths, `..`, drive letters, more than 128 files
and an unpacked size over 256 MiB before anything is written. `station.json`
may sit at the zip top level or inside one top-level folder.

`tools/validate_station.py` in `hop272/owts-stations` mirrors the same rules
for the stations repository pull-request check.

## Loader and user data folder

Everything lives under the user data folder (never the game repository):

```
<user data>/stations/
  state.json                enabled ids, extra index URLs, install records
  plugins/<id>/             installed plugins (station.json, glb, png, credits)
  <name>.zip                a plugin zip dropped in by hand (unpacked to cache/extracted)
  <folder>/                 a plugin folder dropped in by hand (with station.json)
  cache/downloads/          downloaded plugin zips, hash checked (sha256)
  cache/indexes/            cached index.json replies, reused offline
  cache/previews/           cached preview pictures for the cards
  cache/extracted/          unpacked hand-dropped zips
```

`<user data>` is `$LINUX_TRAINSIM_OPENWORLD_DIR` when set, otherwise
`$XDG_DATA_HOME/linux-trainsim/openworld` (`~/.local/share/...`).

At route build the enabled, installed and compatible plugins give their
station names to the world core as `opts.station_replace`. The world core
skips the normal OSM `building=station|train_station|transportation` within
150 m of each covered station (counted in `buildings_skipped_station`).
Platforms, safety lines, station name boards and footbridges stay in both
modes. `godot/station_plugins/station_world.gd` then loads the GLB and adds a
`StationPlugin_<id>` node under the world at each matching station using the
placement rule. With no plugin, or the plugin switched off, `station_replace`
is empty, nothing is skipped and the normal station is drawn as before.
Switching a plugin on or off takes effect on the next route load.

## Index and downloads

The Stations tab reads `index.json` from one fixed URL
(`DEFAULT_INDEX_URL` in `godot/station_plugins/station_store.gd`, default
`https://raw.githubusercontent.com/hop272/owts-stations/main/index.json`,
overridable with `OW_STATION_INDEX_URL` for tests) plus any extra index URLs
the player adds (stored in `state.json`). `file://` URLs and plain paths work.
Index replies are cached in `cache/indexes/` and reused when offline.

Index format: `{schema: 1, name, updated, plugins: [...]}`; each entry has
`id`, `name`, `author`, `version`, `licence`, `game_version`, `stations`,
`description` (optional), `zip`, `sha256`, `size`, `preview`. Relative `zip`
and `preview` paths resolve against the index URL. Schema:
[`godot/station_plugins/index.schema.json`](godot/station_plugins/index.schema.json).

Station files are downloaded only on demand:

- when the player presses **Install** (or **Update**) in Options > Stations;
- when a route loads and an enabled plugin that covers a station of the route
  is not installed yet. That download runs in the background on a worker
  thread; the route load never waits for it, and the plugin is used on the
  next route load.

Downloads go to `cache/downloads/` first (`*.part` then rename); the SHA-256
must match the index entry or the file is deleted and the install refused. The
zip is validated and unpacked to `plugins/<id>/`. A file whose manifest id or
version differs from the index entry is refused too.

Cache bound: the whole `stations` folder is kept within 256 MB by default
(`OW_STATION_CACHE_MB` overrides it). When over the limit, old downloads that
are not the zip of an installed plugin and cached previews are dropped first,
then installed plugins that are switched off (least recently used first).
Switched-on plugins and hand-dropped folders/zips are never removed.

## Stations menu tab

Options (open it with the **Options** button on the map screen; `Esc` closes
it and `F2` closes it from the General tab) has two tabs: **General** (the
existing options) and **Stations** (`godot/ui/station_tab.gd`). The Stations tab has:

- a search box (name, station, author, id);
- Refresh, Add URL (extra index URLs) and Clear extras;
- a card per plugin with preview picture, name, author, version, licence,
  stations covered, game version compatibility and state;
- buttons **Install**, **Update** (installed version differs from the index),
  **Switch on / Switch off** and **Remove**; incompatible entries have no
  Install button;
- skipped local folders/zips and index fetch notes shown as plain messages;
- a cache line (size, limit, installed count, folder).

A route started while a published plugin for one of its stations is not
installed or switched off shows a short non-blocking note at the bottom left
of the screen after loading, naming the plugins.

## Stations repository content

All station and tile content lives in `https://github.com/hop272/owts-stations`.
That repository holds `index.json`, the example station
`stations/stirling-test/` (534 triangles), the detailed `stations/stirling/`
plugin, the editable tile index `tiles/index.json` and `tiles/stirling/`,
copies of the schemas in `schema/`, `tools/validate_station.py`,
`tools/package_station.py`, `tools/validate_tile.py`, `tools/package_tile.py`,
`tools/check_zips.py`, `.github/workflows/validate.yml`, `README.md`,
`PUBLISHING.md` and `TILES.md`. The game repository holds none of these files;
it holds only the loaders, tools, docs and schema copies. Editable tiles are
documented in `TILES.md` and their code is in `godot/tiles/`.

The release sizes and hashes below are as published in `owts-stations`; the
assets live there, so they were not re-checked in this repository.

Release `v1.0.0` holds `stirling-test-1.0.0.zip` (8532 bytes, sha256
`cf15b7d79edc169abce7505797184fed97c7833b25ccc135bad73f966f70e4cc`). Release
`v1.1.0` holds `stirling-1.0.0.zip` (2611255 bytes, sha256
`d91111ac5408a3be6e672892ae3b22494e2c78dae81de5ea7dde13688d6c6800`). Release
`v1.2.0` holds `stirling-1.1.0.zip` (2611272 bytes, sha256
`20543440719d760321d3bb8332116805fd9a43a2846a5882a9f121ad54a523ee`, hanging
canopy name signs removed) and `stirling-tile-1.0.0.zip` (4467536 bytes,
sha256 `850c58f69db60ea5c3be5a250aa715154d7c56b1cd39e099f7ed5da78372a7c5`).
The game's default index URLs read `index.json` and `tiles/index.json` from
there, and the Install button downloads only the zip of the station the player
picked.

## Proof and tests

`godot/tools/station_proof.sh <godot> <out_dir> <NWR_TrackModel.zip>` makes a
temporary local test index and test station with
`godot/tools/make_test_station.py` in a temp folder (the game repository
holds no station content), runs the game on a temporary display
(`tools/proof_display.sh`), and drives Options > Stations by simulated clicks:
validation errors, bad hash refusal, game version check, extra index URL,
install, switch on, cache bound, switch off, remove. Then it builds the real
Stirling - Dunblane route (NWR only) with the plugin on, checks the plugin
model at Stirling (`StationPlugin_stirling-test`, triangles, placement,
`buildings_skipped_station >= 1`), saves frames, repeats with the plugin off
and checks the normal drawing is back (`buildings_skipped_station == 0`, no
plugin node, the same normal buildings and station boards; the OSM station
building at Stirling falls back to the normal skip rules, because its outline
touches the station tracks in the normal game too).
Output frames go to a gitignored folder; the test data, user folder and caches
are deleted when the run ends.

`godot/tools/station_online_proof.sh <godot> <out_dir> <NWR_TrackModel.zip>`
is the real network proof. It uses the default GitHub index URL with no
override and a fresh empty user folder, downloads the index, preview and the
current `stirling` release zip (station plugin 1.1.0) over the network,
installs and switches on by Stations tab clicks, builds the Stirling -
Dunblane route and checks the model at Stirling platform 7, then switches off,
rebuilds and checks the normal station is back. HTTPS GET follows redirects
(GitHub release assets answer 302 to a content host), and cached previews
decode as PNG by signature. The station proofs set `OW_TILES_OFF=1` so they
check station plugins alone; editable tiles are checked by `tile_online_proof.sh`.
