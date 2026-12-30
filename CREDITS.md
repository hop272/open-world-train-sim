# Credits and licences

Open World Train Sim is released under the Anti-Capitalist Software License
v1.4. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
Copyright © 2026 Struan (hop272).

Some third-party parts keep their own licences. They are listed below.

## Code and libraries

| Project | Licence | Use |
| --- | --- | --- |
| [godot-cpp](https://github.com/godotengine/godot-cpp) 4.5 | MIT | GDExtension C++ bindings, cloned by `godot/tools/get_godot_cpp.sh` |
| [nlohmann/json](https://github.com/nlohmann/json) 3.11.3 | MIT | JSON read and write in the world core |
| [miniz](https://github.com/richgel999/miniz) 3.0.0 | Public domain / Unlicense, with an MIT-style notice in the source | Zip and deflate read/write |
| earcut | Vendored header, no licence text included in the repo | Polygon triangulation |
| zstd 1.5.6, PROJ 9.5.1, libcurl headers | zstd: BSD-3-Clause or GPLv2; PROJ: MIT; libcurl: curl licence | Headers under `godot/data/third_party` |

The game links against system libraries (Vulkan loader, X11, Wayland, ALSA,
libxkbcommon). These are not bundled with this repository.

## Development tools

`tools/openworld_proof.py`, `tools/test_openworld_proof.py`,
`tools/proof_display.sh`, `tools/make_appimage.sh` and
`tools/openworld/build_basemap.py` are our own code. `tools/proof_display.sh`
downloads Ubuntu packages into a private temp folder to provide a headless
display and software Vulkan for proof runs; those packages keep their own
licences and are not redistributed with this repository.

## Fonts

- `godot/ui/fonts/LiberationSans-Regular.ttf`
- `godot/ui/fonts/LiberationSans-Bold.ttf`

Liberation Sans, version 2.1.5. Licence: SIL Open Font License 1.1.
Copyright (c) 2010 Google Corporation. Copyright (c) 2012 Red Hat, Inc.
Liberation is a trademark of Red Hat, Inc. The font files stay under the SIL
Open Font License. The full licence text is in `godot/ui/fonts/OFL.txt`.

## Map and track data

The credit lines below are the exact text shown by the game where the data
is used.

- **Network Rail Track Model**: Contains Network Rail Track Model data © Network Rail (Open Government Licence v3.0), https://www.nationalarchives.gov.uk/doc/open-government-licence/version/3/. The player downloads the Shapefile zip from raildata.org.uk and picks it in Options, or puts it in `localdata/nwr/`. The game reads the zip read-only, never unpacks it, and does not ship it.
- **OS Open Zoomstack**: Contains OS data © Crown copyright and database right. Licensed under the Open Government Licence v3.0, https://www.nationalarchives.gov.uk/doc/open-government-licence/version/3/. The player downloads the GeoPackage through Options, or puts it in `localdata/os/`. The game reads it read-only and does not ship it.
- **OpenStreetMap**: Map data © OpenStreetMap contributors, ODbL 1.0, https://opendatacommons.org/licenses/odbl/.
- **Copernicus DEM GLO-30**: Elevation: Copernicus DEM GLO-30 © DLR e.V. 2010-2014, Airbus DS GmbH, ESA, https://doi.org/10.5270/ESA-c5d3d65.
- **Natural Earth**: map background, public domain, https://www.naturalearthdata.com.
- **Open-Meteo**: Weather data by Open-Meteo.com (CC BY 4.0), https://creativecommons.org/licenses/by/4.0/. Free access is for non-commercial use.

## Game content

Routes, trains, sounds, textures, shapes and scenery in `godot/` and
`assets/openworld/basemap.bin` were made for this project, by hand or by
generated code. They are part of
Open World Train Sim, copyright © 2026 Struan (hop272), under the Anti-Capitalist
Software License v1.4, except where a different licence is stated above.

- **Train models, routes, shapes and scenery**: built in code or written as
  data for this project. Class figures come from public references such as
  Wikipedia class pages and Railway Performance Society data. Facts are not
  copyrightable and no text was copied from those sources. Liveries are
  approximate; no trade marks or logos are included.
- **Sounds** (`godot/trains/assets/sounds/*.wav`): eight 16-bit WAV files
  made for this project by our own generator code. No recorded or
  third-party samples.

## OpenRails and MSTS

OpenRails and MSTS content is not shipped with the game. No MSTS or OpenRails
routes, trains, sounds, shapes, textures or other assets are included or
downloaded. The loader only reads files the user already has on their own
computer.

Our code follows OpenRails behaviour and formulas. No OpenRails GPL code is
copied or linked into this game, and the game is not derived from OpenRails
source. The OpenRails source (`github.com/openrails/openrails`, GPL-3.0) was
read as a format and behaviour reference, for example `SBR.cs`, `TokenID.cs`,
`STFReader.cs`, `ShapeFile.cs`, `AceFile.cs`, `WorldFile.cs`, `EngineFile.cs`,
`WagonFile.cs`, `MSTSWagon.cs`, `MSTSLocomotive.cs`, `Simulator.cs`,
`CabViewFile.cs`, `CabViewDigitalRenderer.cs` and the sound and terrain
file readers.

Microsoft Train Simulator, OpenRails and railway company names and logos are
the property of their owners. They are used here only as factual references
(class names, numbers and specifications).

## Open World Mode data and sources

Open World Mode fetches its world data live on the player's machine. No
OpenStreetMap, elevation, model or texture data is stored in this repository.

- **OpenStreetMap** (https://www.openstreetmap.org): railway lines, stations,
  platforms, buildings, roads, paths, water, land use, woodland and trees,
  fetched on demand from the Overpass API and cached under the user's data
  folder. Data © OpenStreetMap contributors, available under the Open
  Database License (ODbL) 1.0, https://opendatacommons.org/licenses/odbl/.
  Derived caches keep the ODbL notice and the OSM data date.
- **Nominatim** (https://nominatim.openstreetmap.org): place and station
  search, on explicit search only. Search by OpenStreetMap Nominatim. Data ©
  OpenStreetMap contributors, ODbL 1.0.
- **Natural Earth** (https://www.naturalearthdata.com): the map background
  (land, lakes, country borders). Public domain.
  `assets/openworld/basemap.bin` is built from the Natural Earth 1:50m
  Cultural and Physical vectors by `tools/openworld/build_basemap.py`.
- **Copernicus DEM GLO-30** (https://doi.org/10.5270/ESA-c5d3d65): ground
  height for the terrain and the rail profile. © DLR e.V. 2010-2014 and ©
  Airbus Defence and Space GmbH 2014-2018, provided under COPERNICUS by the
  European Union and ESA; all rights reserved.
- **Open-Meteo** (https://open-meteo.com/): live Open World weather
  (current conditions and hourly forecast: cloud cover, precipitation, rain,
  showers, snowfall, temperature, visibility, humidity, wind, weather code),
  fetched on demand by latitude and longitude and cached under the user's
  data folder. Weather data by Open-Meteo.com, licence CC BY 4.0
  (https://creativecommons.org/licenses/by/4.0/). Free access is for
  non-commercial use; the credit line is shown on the map screen and in the
  content report.
- **OS Open Zoomstack** (https://osdatahub.os.uk/downloads/open/OpenZoomstack):
  optional Great Britain rail, stations, roads, buildings, woodland, contours
  and surface water. Contains OS data © Crown copyright and database right,
  licensed under the Open Government Licence v3.0. The player downloads the
  GeoPackage through Options or puts it in `localdata/os/`; the game reads it
  read-only and does not ship it. Credit line: `Contains OS data © Crown
  copyright and database right`.
- **Network Rail Track Model** (https://raildata.org.uk): optional Great
  Britain Railway Links and Railway Nodes. Contains Network Rail Track Model
  data © Network Rail (Open Government Licence v3.0). The player downloads
  the Shapefile zip and picks it in Options, or puts it in `localdata/nwr/`;
  the game reads the zip read-only, never unpacks it and does not ship it.
  Credit line: `Contains Network Rail Track Model data © Network Rail (Open
  Government Licence v3.0)`.
- **Open World PBR textures**: all Open World albedo, normal and roughness maps and the foliage and grass alpha cards are our own work. The world core generates them at load time from our own periodic noise and pattern code, so no texture image files are shipped. No third-party texture packs, photo scans or GPL assets are used and no textures.com content is used.
