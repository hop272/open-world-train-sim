# godot/data - C++ data layer

Reads the real Open World sources and projects them into Godot world space:

- **OpenStreetMap (Overpass API)**: rail ways, stations, platforms, crossings
  and roads. Cached zstd-compressed under `<cache_dir>/corridor/`.
- **Copernicus DEM GLO-30**: ground heights. Reads the COG header and only the
  sub-tiles that touch the corridor; caches them zstd-compressed under
  `<cache_dir>/dem/`.
- **Network Rail Track Model** zip (`localdata/nwr`): Railway Links and
  Railway Nodes shapefiles, read in place with miniz and converted from
  British National Grid to WGS84 with PROJ.
- **PROJ**: EPSG:4326 to a local transverse Mercator centred on the world
  origin. World axes: x = east, y = up, z = -north (Godot).

## Build

    cd godot/data && make          # libow_data.a and build/ow_probe
    make OW_PROJ_LIBDIR=/path/to/proj/lib   # when PROJ has no pkg-config

Needs PROJ, libcurl and libzstd at runtime. The headers are vendored in
`third_party/` (nlohmann/json, miniz, earcut, zstd, PROJ, libcurl).

## C++ API (include/ow/data.hpp)

- `ow::Projection(origin)` - PROJ projection: `to_local`, `from_local`,
  `to_world(latlon, height)`.
- `ow::CorridorStore(cfg).load(bbox)` - cached Overpass corridor.
  `load_rail(bbox)` for a rail-only window.
- `ow::DemCache(cfg).height(latlon, &m)` - bilinear DEM height, downloads and
  caches sub-tiles. `warm_bbox`, `retain_bbox`.
- `ow::load_nwr_dir(nwr_dir, model, err)` - Track Model links and nodes.
- `ow::CorridorStreamer(cfg, origin, tile_m, radius_m, ahead_m, half_width_m)`:
  `load_around(start)`, `update(train_pos, heading_rad)`, `merged()`.
  Loads tiles around the train and ahead along the heading, drops tiles out
  of the window.
- `ow::DataWorld(cfg, origin)` - owns all of the above.
- `ow::parse_overpass_corridor(json, bbox)` - pure parser for tests/fixtures.

## Probe

    ow_probe project 52.5 -1.9
    ow_probe corridor 52.5 -1.9 1500 /tmp/cache
    ow_probe dem 52.5 -1.9 500 /tmp/cache
    ow_probe nwr
    ow_probe stream 52.5 -1.9

Set `LINUX_TRAINSIM_OPENWORLD_DIR` to choose the cache root, and
`PROJ_DATA_DIR` to point PROJ at a `proj.db` folder when PROJ has no system
data.

## Credits

Contains OpenStreetMap data (c) OpenStreetMap contributors (ODbL).
Copernicus DEM GLO-30 (c) DLR e.V. / Airbus Defence and Space GmbH.
Network Rail Track Model (c) Network Rail (Open Government Licence v3.0).
