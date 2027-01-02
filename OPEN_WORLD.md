# Open World mode

Open World mode is a driving mode of Open World Train Sim with no fixed route
files. You pick any start and end on the railway network, pick a train, and
the game builds the world around the line from real open data while you
drive. The line can be any connected standard gauge line in
OpenStreetMap, in any country the map data covers.

The world is streamed in 500 m chunks along the line. Each chunk holds the
terrain and track under and beside the train, the nearby railway lines,
buildings, roads, walls and fences, street lamps, platforms, signals,
catenary and water. A chunk stays in memory for a while after the train
passes it.

In Britain, the Network Rail Track Model provides the route first when a
Track Model zip is chosen in Options. OpenStreetMap railway data fills gaps.
The OS Open Zoomstack layer is not read in this build. The loading screen
downloads the start-area map data and DEM tiles before driving. The other
route tiles are fetched on worker threads while driving, ahead of the train,
and are saved to the tile cache. A missing or empty Overpass reply does not
prevent the drive from starting. The full NWR graph is released after route
planning. NWR line features are then read in nearby windows, and map features
and chunks well behind the train are dropped.

## Start a drive

1. The map screen is the start screen. The map opens on the area of the last
   route you started (or on Scotland on the very first run).
2. Find a place: type in the search box and press Enter, or drag the map
   (mouse) and use the wheel to zoom.
3. Choose **Set start**, then click the map or a station. Choose **Set end**
   and do the same. Both points snap to the nearest standard gauge line.
4. The map shows the route preview: length, track count, OSM ways, how far
   each point snapped and how much of the line is tagged electrified.
   **Swap** swaps the two points; **Clear** removes them.
5. Pick a train from the list under the map. All trains in the game catalog
   can be used on any route.
6. Choose **Start Driving**. The game fetches the start-area map data and
   elevation data it needs (saved in a local cache), builds the first chunks
   and starts the session. The other route tiles are fetched while driving.
   The loading screen shows download progress, completed NWR records, route
   ground samples and initial chunks. Its spinner keeps moving while work
   runs.

Data sources: Network Rail Track Model in Britain;
OpenStreetMap (Overpass API) for other railway data and remaining gaps;
OpenStreetMap Nominatim for the search; Natural Earth for the map background;
Copernicus DEM GLO-30 for ground heights; Open-Meteo for live weather.

## Controls

The normal driving and camera keys work in Open World mode:

- `W` / `S` throttle up / down, `D` brake apply, `A` brake release,
  `R` reverser, `Space` horn, `O` mute.
- `1` cab, `2` chase, `3` side, `4` overhead, `5` trackside, `6` free
  camera. `C` switches cab / chase. `B` snaps the chase camera behind the
  train. Right mouse looks and orbits; the wheel zooms the free camera.
- `Esc` pauses. The pause menu has the content report (`F10`) and the
  key list (`F1`). `F12` hides or shows the on-screen display.

Map screen: mouse drag pans, wheel zooms, click sets the point that is
being picked; `Enter` in the search box runs the search. The top bar has
**Options**, **Key Commands** and **Quit**. Options has **General** and
**Stations** tabs. `Esc` closes Options (on the Stations tab, a focused text
box takes the first `Esc`). `F2` closes it from the General tab. `Tab` is not
bound.

## Settings

- **Time and date**: `F7` / `F8` move the time by 30 minutes. The sun,
  sky, shadows and ambient light follow it.
- **FPS counter**: `F3` turns the frame counter on or off.
- **Reflections**: planar water and glass reflections run when the renderer
  can draw the mirror pass. The **Graphics quality** row in Options is the
  switch: the reflection pass is off at Low and on at Medium and High; it
  reads the level when a drive starts, so start the drive again after a
  change. `OW_REFL_OFF=1` turns the mirror pass off. With the pass off the
  water uses a plain sky reflection.
- **Weather**: live weather comes from Open-Meteo for the place and time
  you drive. `Y` cycles live, clear, cloudy, rain, fog, snow, then back to
  live. A manual state blends in over 8 seconds, as does a new live report.
  The engine asks Open-Meteo at route start, every 12 minutes, and when the
  train moves more than 15 km from the last request. The request carries the
  player's latitude and longitude and asks for current conditions plus the
  hourly forecast: cloud cover, precipitation, rain, showers, snowfall,
  temperature, visibility, humidity, wind speed, wind direction and the WMO
  weather code. The request runs on one worker thread (`ow-weather`), so the
  frame and the UI never wait for it. The last good report is kept in memory
  and in `<cache>/weather/last.json`; a failed or offline fetch keeps the
  weather on screen. The engine turns the weather code into one of eight
  types (clear, cloud, drizzle, rain, showers, snow, thunder, fog).
  - **Wetness and snow**: rain wets and darkens ballast, soil, platforms,
    concrete, roads and roofs, and makes rail heads and metal shine. The
    wetness builds over about 30 seconds in heavy rain, then dries over a
    few minutes after rain stops (faster in warm wind). Snow settles while
    it falls in cold air and melts when the temperature rises. Ground snow
    is drawn by the terrain shader and catches on ballast, platforms, roads
    and roofs; the material handles are shared by every chunk, so all
    chunks change together.
  - **Wind**: wind speed and direction from the report set the sway of
    trees, bushes and grass, and a gust envelope moves them in calm spells
    and gusts. The same wind and gusts push rain streaks, falling snow and
    the short diesel smoke trail behind the train.
  - **Thunder**: a storm code makes lightning strikes: the sky, clouds and
    ground flash, a jagged bolt is drawn in the sky, and a generated thunder
    clap plays after the delay that fits the strike distance (about 3
    seconds per kilometre). Strikes come every few seconds while the storm
    lasts.
  - **Sky and light**: night skies show stars on clear nights; the moon disc
    with its phase, moon light and shadows follow the real moon position for
    the report time and place. Sunrise and sunset add a warm horizon and a
    rose upper sky. Cloud cover, rain and fog dim and tint the light.
  - **Rain and snow strength**: the reported mm/h and cm/h rates set the
    drop and flake sizes, fall speeds and how many are shown. Heavy rain
    adds splash ripples on the ground near the camera.
  - **Cost**: all network work is on the worker thread. Material uniforms
    are quantised and only uploaded when they change, so steady weather
    leaves the material assets alone.
  The traction weather enum and the HUD follow the displayed weather.
  Open-Meteo data credit: **Weather data by Open-Meteo.com (CC BY 4.0)**.
  Test hooks: `OW_WEATHER=clear|cloudy|drizzle|rain|showers|thunder|fog|snow`
  injects a fixed state and skips the network; `OW_WEATHER_OFFLINE=1` skips
  the network and keeps the last cached report.
- **Graphics quality**: the **Graphics quality** row in Options on the map
  screen (Low, Medium, High). FSR upscaling, RCAS sharpening and Sharpen
  strength are also rows in Options.

Other environment variables: `OW_CACHE` sets the world cache.
`LINUX_TRAINSIM_OPENWORLD_DIR` sets the user data root and the world cache
fallback. `OW_TILES_OFF=1` switches editable tiles off. `OW_TILE_CACHE_MB`
and `OW_STATION_CACHE_MB` set the tile and station cache limits (default
256 MB each). `OW_TILE_INDEX_URL` and `OW_STATION_INDEX_URL` replace the
default `owts-stations` index URLs.

## Graphics features

- **Terrain**: Copernicus DEM height inside the corridor, shaped around
  the line so the track sits on a cutting or an embankment with a gentle
  slope, never a wall. The natural ground comes from the raw Copernicus
  DEM once per route area: a 10 m grid over the corridor is smoothed by
  three passes: a 3 x 3 grey opening (lowest of the neighbours, then
  highest, edge clamped) that removes single-cell spikes from tree clumps
  and roofs, then a Gaussian roll with sigma 25 m. Both passes are
  symmetric, so a slope keeps its height (a plane stays the same plane):
  the ground is not pulled downhill the way the old three-ring filter did
  (it lowered the land by 4.3 m on average and by up to 53 m on slopes).
  The rail profile still follows the raw DEM with its own 90 m smooth and
  2.5 % grade limit, and the ground is levelled to it: flat formation
  under the track, cuttings and embankments at 1 : 2.5 beside it.
  Lakes get a flat water level and a carved bed; rivers follow the valley.
  Land under a still-water outline is carved from the water's bounding
  circle: inside 0.9 of the radius the bed sits 0.8 m below the water
  level, then a 9 m lip sits 0.12 m below it, then a bank rises at 0.45
  rise/run back to the natural ground, so a pond is never buried by grass
  and a high terrace beside a low pond gets a long steady bank. Each
  terrain chunk picks its building pads and water beds by world overlap
  with its own terrain rectangle, so a neighbouring chunk that also draws
  ground over a pond carves it the same way. Roads, street furniture,
  walls, fences, guard rails, gantries and vegetation use the same carved
  surface, so nothing stands on the raw DEM height above a carved shore,
  and a bridge deck gets abutment blocks down to the ground at both ends. A terrain chunk builds
  its height field from DEM sub-tiles held as a flat slot list with no
  header copy, so the 360 m width and the dense height ring stay cheap:
  52 to 73 ms per chunk in a debug build on the test machine (147 to
  158 ms per chunk at 420 m before this change). The ground material
  blends five photo layers (grass, meadow, soil, rock, gravel) by
  OpenStreetMap land cover and slope.
- **Track**: real rail profile, sleepers, ballast shoulder, catenary masts,
  wires and droppers, signals, platforms, and switch rails where another
  line joins the driven line. Every other railway line near the route is
  drawn too: loops, sidings and yards in a duller tone, disused lines rusty
  and overgrown, each with textured ballast, sleepers and rails. Weathered
  track look: timber sleepers are matte dark creosoted wood with a tone and
  grain per sleeper, grey bleaching on the top face and damp dark patches;
  only the flat top of the rail head is polished worn steel, while the head
  sides, web and foot are brown-orange rust that darkens to dirt at the
  foot; base plates and clips are dark rusty steel; a dark oil and dirt
  stain runs down the four foot on the ballast and fades to the shoulders.
- **Buildings**: each building stands flat on a levelled pad under its own
  OpenStreetMap footprint, with windows, doors, roofs and chimneys. The pad
  takes the middle of the natural ground range under the footprint (outer
  rings of one multipolygon building share one level) and blends back to the
  natural slope over an apron of 5 m plus 2.2 m per metre of cut or fill, at
  most about 0.6 rise/run; water and road carving fades out under the pad rim
  so a road or shore beside a raised pad blends into the apron, and a road
  blends over its shoulder (3 m plus 2 m per metre of cut or fill, at most
  about 0.75 rise/run); road shelves, water shores and
  bridge approach ramps beside the footprint do not set its level, and the
  pad cuts a ramp that passes through the footprint. Walls reach below the
  pad to the lowest footprint ground. A
  building whose footprint contains the line becomes an over-track shed
  with its ends open toward the platforms, so the line stays in sight.
- **Streets and lineside**: roads with width from `width` or `lanes`,
  surface from `surface`, footpaths and cycleways, bridges, walls,
  retaining walls, fences, guard rails, hedges, street lamps, benches,
  shelters, bins, cycle stands, post boxes, fountains, gantries, a
  crossing deck where a road crosses the line, and shop buildings. Posts,
  poles, fences, walls, signals, masts and plants use the lowest ground
  around their own base position and bury their feet below it. Road bridge
  and underpass approach ramps follow the bends of the actual road centre
  line, not the straight crossing tangent, and the ground is graded to the
  road bed on the approaches but left natural across the span.
- **Vegetation**: trees, bushes, shrubs and grass tufts drawn as instanced
  alpha-tested cards through one shader (`godot/core/shaders/tree.gdshader`),
  with linear filtering only (no TAA, FSR or blur). Trees: two shared
  prototypes (broadleaf, conifer) with bark and leaf cards, three LOD levels
  and a distance fade; they come from mapped trees, tree rows, woods, scrub
  and orchards. Bushes and shrubs: three shared prototypes (leafy shrub,
  gorse, bramble clump) with small woody stems, twigs and leaf cards, three
  LOD levels, per-instance colour tint and a distance fade (LOD 42/115 m,
  fade 240..320 m). They grow in mapped hedges, scrub and waste ground,
  field boundaries, along fences, on steep embankments beside the line, at
  woodland edges and in the lineside scatter. Grass: two shared prototypes
  (a small tuft and a wider clump), each with three LOD levels in one mesh
  and a smooth cross-fade instead of a hard switch. The near level is the
  detailed blades (5 crossed cards for a tuft, 11 for a clump, 10/22
  triangles). It shrinks into the ground over 26..46 m while a few wider
  cards (2 or 3 cards, 4/6 triangles) grow in over the same band; those hand
  over over 86..122 m to one wide card (2 triangles) that turns to face the
  camera about the vertical axis. The far card fades out over 140..210 m.
  Tufts grow dense just past the ballast shoulder on both sides of the line
  in six lateral rows out to about 110 m, with fewer tufts in the outer rows,
  and in fields and open green ground. Field grass reaches 220 m from the
  line and steps down in density: dense to 70 m, thinner to 140 m, sparse
  far cards beyond that. Bushes and grass share the
  tree shader, the leaf/bark shader path, the per-instance tint and the
  quality backlight control. They stay off the track and ballast shoulder,
  platforms, roads, water, buildings, and inside tunnels and bridge spans.
  Wind sway of all cards is off together for now (see the limits below).
- **Water**: lake, pond and river surfaces with ripples, sheen, sun
  glitter and a teal depth colour; from above the surface adds a soft sky
  sheen, so steep views read as blue-green water; rivers flow down the
  valley. The water material is two-sided like glass; with a single-sided
  pipeline the sheet never drew at all.
- **Sky**: physical sky colour, sun direction, fog and shadows for the set
  time and date.

## Texture credits

- Surface textures, normal maps and roughness maps: our own work.
  The world core generates them at load time, so no texture image files
  are shipped.
- Leaf, needle, bush and grass cards, and bark: generated by the same code
  in `godot/core/tree_mesh.gd`, our own work.
- Map background: Natural Earth (public domain).
- Map and line data: © OpenStreetMap contributors, ODbL 1.0.
- Search: OpenStreetMap Nominatim.
- Elevation: Copernicus DEM GLO-30 © DLR e.V. 2010-2014, Airbus DS GmbH,
  ESA.
- Weather: **Open-Meteo.com** (https://open-meteo.com/), CC BY 4.0. Data
  credit: "Weather data by Open-Meteo.com".

See `CREDITS.md` for the libraries, shaders and fonts.

## Build and run

See [README.md](README.md) for the Godot 4 and C++ build steps.

World cache: `$OW_CACHE` when set, else `$LINUX_TRAINSIM_OPENWORLD_DIR`,
else `$XDG_DATA_HOME/open-world-train-sim/cache` or
`~/.local/share/open-world-train-sim/cache`: corridor data, route tiles, DEM
tiles and the NWR index.

Map cache: `$XDG_CACHE_HOME/linux-trainsim/openworld/map` (usually
`~/.cache/linux-trainsim/openworld/map`), with
`$XDG_DATA_HOME/linux-trainsim/openworld/map` as fallback: map rail tiles,
the station index, search results and the map rail cache.

User data: `$LINUX_TRAINSIM_OPENWORLD_DIR`, else
`$XDG_DATA_HOME/linux-trainsim/openworld`: `stations/`, `tiles/` and
`map/last_area.txt`. Settings and saves go to `$LINUX_TRAINSIM_CONFIG_DIR`,
else `$XDG_CONFIG_HOME/linux-trainsim`.

Nothing is written into the repository.

## Limits

The measured times and counts below come from earlier proof runs. The rules
were checked against the code; the measurements were not re-run.

- The world core builds track and scenery within `track_half` (default
  330 m; 340 m for the Stirling scenario) and terrain within `ground_half`
  (default 420 m) each side of the line; beyond that only fog and sky remain.
- In dense woodland and dense city the DEM can sit at canopy or roof
  height. The 3 x 3 opening cuts single-cell canopy and roof spikes back
  toward the true ground, but a wide clump of tall trees can still lift a
  small pond or a clearing by a few metres.
- The first drive over an area needs network access (Overpass, Nominatim,
  DEM and map tiles) unless the cache already holds that area.
- Other railway lines are drawn as fixed tracks. Junctions and crossovers
  where they meet the driven line show switch rails in the world, but the
  points are not movable.
- The automatic water shot places the eye over the largest still water in
  the corridor. At Stirling to Dunblane that is a 22 x 34 m pond at s 7570.
  The pond sheet shows in the level 04_water view as a flat blue sheet with
  ripple sheen and a sun glint, and from overhead inside the carved bowl.
  Mapped walls, fences, guard rails, gantries and plants that fall inside a
  still water outline (or within 2 m of its shore) are dropped: the fence
  and guard rail break on the dry parts and carry on across the water, wall
  blocks in water are left out. The wall line that used to stand in the
  pond is gone; the remaining walls stand on the grass outside it.
- Still water shore: a small pond (radius up to 30 m) is carved by its
  bounding circle, so a coarse grid cannot slip between its outline points.
  A long lake is carved by its own outline: bed inside the outline, a flat
  lip 9 m wide just below the water, then the bank rises at 0.45 back to
  the ground. The Rannoch to Corrour lake (398 m radius) overhead view
  at s 3358 now shows the lake sheet following the real shore with grass
  banks; the steep dark pit and the circular bowl with its straight rim
  are gone.
- Vegetation: trees, bushes and grass all use instanced prototypes and one
  shader (`tree.gdshader`, alpha-test cut in the opaque pass). The older
  baked bush blobs and the separate foliage material are gone; the old
  bush material stays only as an unused fallback for tiles from an older
  build. The pale blue-white half of each tree came from a wind vertex
  displacement shader: with its displacement running, part of every tree
  was drawn a second time at the undisplaced position in pale sky colour
  (magenta test fragment, hidden kinds, a plain StandardMaterial and a
  default vertex shader were tried one by one; the pale part disappeared
  with the default vertex shader and with the displacement switched off).
  Wind sway of the cards is off for trees, bushes and grass together
  until the second draw is found.
- The choose-route map: `OW_MAP_SHOTS=<dir>` opens the map screen itself, the
  basemap loads on a worker thread, and the map image is painted on a
  worker thread (`ow-mappaint`): the UI thread hands over a scene shot
  (view, basemap, rail data, preview, pins) and takes the newest finished
  buffer; one paint is in flight at a time and the 20 fps drag limit is
  only a fallback. Town labels keep 7 px and 5 px gaps, and a label slides
  inward or moves to the other side so it stays inside the canvas. The
  zoom 13 shot (the zoom the map opens on for Stirling to Dunblane) shows
  the rail overlay and town labels, none touching and none cut. Pan
  smoothness was not measured (software renderer, no pan input in a shot).
- Start screen load: the rail data is fetched in tiles of 0.25 degrees
  (about 28 x 17 km), one tile around the centre of the map view and the
  tile(s) that hold the chosen route. The same place always maps to the
  same tile, so each tile is stored as small JSON files in the map cache
  folder (`$XDG_CACHE_HOME/linux-trainsim/openworld/map/rail`, usually
  `~/.cache/linux-trainsim/openworld/map/rail`; fallback below
  `$XDG_DATA_HOME/linux-trainsim/openworld/map/rail`), with the map rail
  cache in `rail_cache.owmc` beside it; the basemap and the DEM cache stay
  where they were. The map and the route preview ask for the
  same tile, so a route inside the view needs no second fetch, and the
  preview/route job runs on a high lane ahead of map tiles. The route
  preview is planned as soon as its tiles are in the merged rail data, and
  START DRIVING depends only on that plan. Overpass requests have a 10 s
  limit and a short connect limit; the mirrors are tried one after the
  other (overpass-api.de first, where the other mirrors often time out or
  answer with an error page), an empty `elements` reply counts as a failed
  mirror, and only the first two mirrors get a second try after a 1 s
  pause, so a dead mirror costs one timeout and not minutes.
  Measured with the release binary on this VM (software Vulkan, map screen
  opened by `OW_MAP_SHOTS`; times from the `OW_TIMING=1`
  log): cold cache, Stirling to Dunblane: map open 0.00 s, basemap ready
  0.00 s, rail tile asked at 0.23 s, Overpass reply after 0.76 s, rails on
  the map 1.02 s, route preview ready and START DRIVING on 1.02 s. Warm
  cache, same route: rail cache hit 0.41 s, route ready 0.60 s. Second
  corridor, cold cache, Zürich HB to Winterthur (27.6 km rail, two tiles,
  a town-dense tile of 4.9 MB): first tile 1.15 s, second mirror answered
  the second tile in 2.61 s after mirror 1 gave HTTP 502, route ready
  5.12 s. Before this change one launch fetched a bbox of the whole
  visible view (up to about 500 km wide at zoom 8.5) for the map and a
  second, different bbox for the route preview, in one queue, with a 70 s
  limit and up to eight tries, and a bbox that changed with the view
  missed the cache: minutes of grey START DRIVING.
- Route snap: a click snaps to the nearest point ON the track, not to a
  vertex. Each segment of the nearby edges is projected on a local flat
  grid, the projection is clamped to the segment, and that point is
  inserted as a real vertex by splitting the edge. Up to eight nearby
  edges are tried for each click (nearest first) and the pair with the
  smallest snap distance wins; path cost only breaks ties (one kilometre
  of track counts as one metre of snap). The route starts and ends
  exactly at the two snapped points. The station node gives the map
  search its name but never moves the click; snap distance is the true
  distance from the click to the snapped point. Start Driving needs both
  ends within 250 m of a standard gauge track; a farther click gives the
  real distance and the limit in the message. Measured on the real map
  data (release binary): a click at (56.3920, -3.4345) at
  Perth gave snap 240 m with the old vertex snap and 66 m with the new
  one, which is the true distance to the track; a click on the Perth
  station platform to the Stirling platform gives snap 22 m / 3 m,
  53.07 km, 5 stations (Perth, Gleneagles, Dunblane, Bridge of Allan,
  Stirling) and START DRIVING on. A route that runs through tiles beside
  the straight line between the clicks (as Perth to Stirling does at the
  tile corner near 56.25, -3.75) is found by a fallback: after the tiles
  along the line are in, the other tiles of the box around the route are
  fetched until a path exists. Load times with the new snap code: warm
  cache Stirling to Dunblane 0.65 s (rail cache hit 0.44 s), warm Perth
  to Stirling (five tiles) 0.74 s; cold one-tile load 1.02 s when the
  first mirror answered, and 10.6 s on a later run when the first mirror
  said "at capacity" (HTTP 502) and the second mirror took 9.8 s.
- Dead lines never load. One shared filter in `map_data`
  (`rail_feature_is_live` for raw OSM tags, `RailTags::is_live` for a way)
  sits in front of every entry point of OSM rail data: the map rail tiles
  (`fetch::parse_overpass_rail`), the corridor fetch for the world builder
  (`corridor::parse_overpass_corridor`), the map painter, the world
  project (`world::project_features`), junction/turnout detection
  (`junction::detect` and `route_build::build_alignment`) and route
  planning (`graph::plan_route`, through `is_drivable`). A way is dropped
  when `railway` is `abandoned`, `disused`, `dismantled`, `razed`,
  `removed`, `lifted`, `proposed` or `construction`, when it carries
  `abandoned:railway=*`, `disused:railway=*`, `razed:railway=*`,
  `construction:railway=*`, `proposed:railway=*`, `dismantled:railway=*`
  or `removed:railway=*`, or when `abandoned=yes` / `disused=yes` and the
  like is set. Kept: `rail`, `light_rail`, `narrow_gauge`, `preserved`,
  `tram`, `subway`, sidings, loops, yards and depots with a live
  `railway` tag, and tunnels and bridges in use. A node with a dead tag
  (`railway=disused`, `disused:railway=station`, ...) is not a live track
  or station. Features hanging off a dropped way are dropped too: a
  signal, switch, buffer stop, catenary mast or platform within reach of a
  dead line (12 m for rail nodes, 15 m for platforms) and not within the
  same reach of a live track, and a station label within 250 m of a dead
  line with no live track within 250 m. An open station with a live track
  in reach is unchanged. Real counts, from the cached Overpass rail tile
  replies for Stirling, Perth and Luzern (7 tiles, counted with the old
  rule "keep every fetched rail way" and the new rule): 3056 rail ways
  before, 2227 after, 829 dropped (abandoned 127, razed 64, dismantled 4,
  disused 49, plus the key forms abandoned:railway 331, razed:railway 159,
  disused:railway 93, abandoned:railway with razed:railway 2); in the
  Luzern tile 1366 ways became 1262, in the Perth tile 2122 became 1209
  across its four tiles. Station counts stayed the same except one Luzern
  label ("Kriens (Sonnenbergbahn)", the valley halt of a funicular with
  no live track within 1.9 km), which is dropped. The live track is the
  same: Perth to Stirling still plans 53.07 km, 5 stations, snap 22 m /
  3 m, START DRIVING on; Luzern to Emmenbrücke plans 4.91 km, 4 stations,
  snap 11 m / 12 m. Load times with the filter: warm cache Perth to
  Stirling (5 tiles) 0.88 s; Luzern tile cold (1.17 MB, mirror 1) rails
  on the map at 1.53 s, route ready 1.63 s; cold Perth to Stirling 21 s
  on a run where mirror 1 said "at capacity" and mirror 2 timed out.
- Bridges and tunnels come from the tags on the rail ways, everywhere (no
  place names): a rail way is a bridge when its `bridge` tag is set (any
  value other than `no`, `false` or `0`), and a tunnel when its `tunnel`
  tag is set (any value other than `no`, `false` or `0`) or `covered` is
  `yes`, `true` or `1`. A lower `layer` alone does not make a tunnel. Cuts
  and banks come from the graded terrain between natural ground and rail
  level; `cutting` and `embankment` tags are not read in this build. Dead
  lines with these tags never load (shared dead-line filter). Only standard
  gauge rail ways (or ways with no gauge tag) become structures.
  The structure finder (`find_structures` / `find_rail_spans`) finds the
  runs of tagged ways along the driven line. A rail bridge is kept when its
  median rail top is at least 2.5 m above natural ground and no road above
  it takes the crossing; its span runs from end to end of the tagged way.
  A tunnel runs from portal to portal over the whole tagged stretch, and
  its rail profile is locked to a straight chord between the ends. The
  terrain keeps the raw DEM under a bridge and raises the hill cover over a
  tunnel; an open tunnel mouth is left through the ground at each portal.
  The scenery builder adds the geometry: a concrete deck under the rails
  with parapets, an abutment at each end and piers where the span is clear
  of the ground; a dark arched bore with a stone portal ring, reveal and
  wing walls at each end; no masts inside a tunnel. The map paints a dark
  casing under a rail across a bridge and a darker dashed line for a
  tunnel (`map::dashed_polyline`).
  Real OSM data used for the proof runs, Perth to Stirling (53.07 km
  corridor, 17.23 km Luzern to Kussnacht): 42 structures on Perth to
  Stirling (40 bridges, 2 tunnels: Moncrieffe Tunnel 740 m at 2.14-2.88 km
  and Kippenross Tunnel at 46.14-46.22 km; the tallest viaduct 7.3 m at
  22.44-22.60 km, the longest bridge 13.2 m at 46.34-46.42 km over water)
  and 20 structures on Luzern to Kussnacht (bridges up to 14.3 m high and
  3 tunnels up to 1.84 km). These counts and the frame-cost numbers below
  were recorded during proof runs and were not re-measured in this documentation
  pass. Frame average in the software renderer (lavapipe, 1280x720,
  reflections off): 670-850 ms, the same range as chunks without structures;
  that is the software renderer, not the geometry.
- Tunnels in the C++ world core follow the map data, everywhere (no place
  names). A rail way is a tunnel when `tunnel` is set (including
  `building_passage`), or `covered` is `yes`, `true` or `1`, unless
  `tunnel=no`; a lower `layer` alone does not make a tunnel. Parallel OSM
  tunnel ways on each track merge into one span. The DEM does not gate a
  tunnel: a tunnel runs from portal to portal over the whole tagged stretch,
  and the rail profile is locked to a straight chord between the ends. The
  bore width is measured from every corridor track that runs through at
  the bore rail level: single track keeps the 3.2 m half width, two or
  more tracks widen it to `max |offset| + 3.2 m` (at most 14 m) and the arch
  becomes a half circle of radius = half width, so walls, roof, overhead
  line gear and train keep clearance. The ground field raises the hill
  cover over the full cover width, lowers the terrain underside below the
  tunnel floor, opens the ground only across the mouth at each portal, and
  the bore cuts through the hill. Portals have a stone headwall ring,
  projecting arch ring with keystone, coping course, reveal, sill and
  splayed wing walls with coping. The lining, floor, ballast, sleepers and
  rails inside the bore are a separate unshaded dark mesh (`sc_tunnel`), so
  no sun or ambient light leaks inside. Open-air track, sleepers, masts,
  wires, signals, barriers, buildings and trees stay out of the bore; water
  is clipped out of the bore footprint; roads over a tunnel stay on the hill
  surface. Checked on the real NWR Stirling - Dunblane route: Kippenross
  Tunnel is one 577 m span with 2 tracks, half width 8.59 m, 2 portals
  and 31.7k tunnel lining triangles; the surrounding streamed tiles carry
  the hill and track without a gap (recorded during a proof run).
- Bridge width and road/rail layering follow the map data, everywhere (no
  place names). A rail bridge deck is measured from the tracks that share
  its level: driven and other tracks within the span (+-1 m), within 12 m
  of the line and within 1.2 m of the bridge rail height, where the rail
  top is at least 2.0 m above the natural ground (a ground-level line
  beside the bridge does not count). The deck half width is
  `max(3.65, max |offset| + 3.65)` m, at most 18 m; a single-track bridge
  keeps the old 3.65 m half width, and parapets, coping, wing walls,
  abutments and piers follow the wider deck (`bridge_wide`,
  `bridge_tracks_max` stats). Which way round a crossing is comes from
  `decide_crossing_above`: effective level = `layer` + 0.5 for a bridge tag
  or - 0.5 for a tunnel tag; the higher level is on top. If both are
  bridges at the same level, or neither is tagged, a major road class
  (motorway to tertiary and their links) is above the rail. A rail span
  is dropped when a crossing road is above it, and a level crossing is
  not built when the rail top is more than 1.5 m above the road. A road
  way tagged `bridge` (or with layer above 0) that passes over the
  railway within 5 m gets a concrete road bridge: asphalt deck at max rail
  top + 5.8 m clearance + 0.85 m slab, concrete slab, parapets, coping,
  abutments with wing walls, piers that stay clear of the track corridor,
  centre dashes, and 8 % ramps that follow the connected road ways down to
  the ground. A road that goes under a rail bridge is drawn as a ground
  road when it is tagged `tunnel`, `covered` or a layer other than 0 and
  has a sample under a driven-line rail span (`road_under_bridge`,
  `road_bridges`, `road_bridge_piers`, `road_bridge_abutments` stats).
  checks: the Stirling OSM probe gives two double-track rail spans (half
  widths 6.62 m and 6.97 m) and the two road bridges over the line (Kerse
  Road primary with its rail way at layer 0, Seaforth Place tertiary over
  the main line); the Causewayhead Road bridge over the river has no rail
  within 5 m and is not built. The NWR Stirling to Dunblane world reports
  `bridge_wide=1` (the double-track viaduct north of Stirling), keeps the
  single-track bridge by Dunblane narrow, and builds `road_bridges=1`
  (Seaforth Place) with parapets, abutments and ramps; proof frames show
  the wide deck with piers under both tracks, the narrow single deck, and
  the concrete road bridge over the station tracks at 5.2 GB RAM.
- Luzern to Küssnacht am Rigi (Switzerland, 16.91 km planned with 8
  stations) was built from network data with no manual setup: track,
  ground, buildings on levelled pads, green trees on both sides, a lake
  sheet by the line and flat-roofed town buildings were seen. The first
  chase shot (s 40) sat inside a building beside the track at Luzern; the
  chase view at s 3000 and the lineside view at s 5000 were taken.
- The Paris Nord shed interior and a shaded London view were not shot:
  the Paris Nord to La Plaine corridor planned (4.71 km, 6 stations) but
  the Overpass feature fetch failed with HTTP 504 (gateway timeout), and
  no retry or London run fit in the remaining time.
- Planar reflections (water and wet or glass surfaces) use a mirror camera
  rendered into a SubViewport. The Graphics quality row controls them: off
  at Low and with `OW_REFL_OFF=1`, on at Medium and High; `OW_LOOK_NOPLANAR=1`
  also turns the mirror pass off. No graphics card was tested, so the pass
  is not verified on a GPU; the proof shots used software Vulkan.
- Live weather limits: Open-Meteo gives forecast model data on a grid
  (about 11 km), not a station observation. `visibility` is an hourly field,
  not a current field, and Open-Meteo has no `fog` field: fog is worked out
  from visibility and humidity. Rain and snow strength are derived from the
  mm/h and cm/h rates. The snow layer starts from snowfall in the past 24
  hours and the air temperature, then builds while snow falls and melts when
  it is warm; it is remembered only for the current drive, not across
  sessions. Thunder uses the weather code: strike distance, azimuth and
  timing are generated, not detected. The moon uses a low-precision lunar
  model (good to a few degrees); the model year is 2026. Open-Meteo free
  access is for non-commercial use and needs the credit line, which is on
  the map screen, in the content report and in `CREDITS.md`.
- Frame-cost numbers for the weather system were measured on the CPU
  software Vulkan renderer (llvmpipe), not on a graphics card. They show
  the relative cost of the weather changes, not expected frame rates on an
  RX 7600.

## Licence

Open World Train Sim is released under the Anti-Capitalist Software License
v1.4. See [LICENSE](LICENSE).
