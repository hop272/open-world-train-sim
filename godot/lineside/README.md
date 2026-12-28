# Lineside: level crossings and stations

C++17 library in `godot/lineside/` on top of `godot/data/`. It builds meshes and
JSON for level crossings and stations from map tags along a driven line.

## Build

```sh
cd godot/lineside
make            # build/libow_lineside.so (GDExtension) and build/ow_lineside_probe
```

`OW_PROJ_LIBDIR`, `OW_PROJ_DATADIR` and `LD_LIBRARY_PATH` are needed only when
PROJ is not installed as system development packages.

## Public C++ API (`include/ow/lineside.hpp`)

- `ow::build_lineside(const DataWorld& world, double lat, double lon, double half_m, uint64_t rail_id, bool allow_network)`
  returns a `LinesideScene` with crossings, stations and `MeshData`
  (deck, ramp, road, platform, safety_line, board, bridge, subway).
- `ow::LinesideScene::to_json()` gives the scene as JSON. The GDExtension
  method `OWData.build_lineside(lat, lon, half_m, rail_id, allow_network)`
  returns the same JSON plus `context` (rail ways, roads, DEM ground grid,
  driven line points and rail-top heights) for the proof renderer.
- Crossings: `Crossing` has `world`, `road_dir`, `deck_length_m`,
  `deck_width_m`, `deck_top_y`, `rail_top_y`, `flush_error_m`, `ramp_length_a_m`,
  `ramp_length_b_m`, `max_ramp_grade`, `track_count`, `rail_ids`,
  `road_id`, `road_name`, `road_kind`, `road_joined_both_sides`,
  `road_centre_world`, `angle_deg`.
- Stations: `Station` has `name`, `platforms` (side, offset, width, s0, s1),
  `board_count`, `board_world`, `board_facing`, `footbridges`, `subways`.

## Rules

- Crossings only where a drivable road (not footway, cycleway, path, steps,
  track) meets the driven rail line at grade without a bridge or tunnel tag on
  either. One deck spans all at-grade tracks crossed. Deck top equals the rail
  top; ramps descend at 4% (1 in 25) or gentler to DEM ground; the road strip
  continues past both ramps.
- Stations only from mapped `railway=station` and `public_transport=platform` /
  `railway=platform` tags on the driven line. Platform top = rail top + 0.90 m,
  platform edge = 1.60 m from the track centre line, white safety line near the
  edge, platform kept on the mapped side and to the mapped width, shrunk where
  needed to stay clear of other tracks and roads. One name board per station.
  Footbridges/subways only from tagged ways, cleared against the loading gauge.

## Proof project

`proof/` is a small Godot 4.4 project that draws the real scene from
`OWData.build_lineside` and saves five PNG frames plus `proof_summary.json`:

```sh
cd godot/lineside
make
GODOT_BIN=/path/to/godot bash proof/run_proof.sh --offline
```

or without `--offline` to download live data. Default location: Wainfleet
station and High Street / Brewster Lane crossings (53.105157, 0.2345795, half
500 m). Override with `--lat`, `--lon`, `--half`. Output goes to
`OW_PROOF_OUT` (default `proof/shots/`). Frames from the last run are kept in
`proof/frames/`.

Frames: `frame_road.png`, `frame_above.png`, `frame_cab.png`,
`frame_station_platform.png`, `frame_station_above.png`.
