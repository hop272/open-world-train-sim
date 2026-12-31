# Security policy

Open World Train Sim is an early alpha game. It is a hobby project. This page
says how to report a security problem and what the project covers.

## Supported versions

Only the latest alpha release and the current `main` branch get security
fixes. Older releases do not get fixes. The game is an early alpha, so the
code changes often.

## How to report a vulnerability

Use GitHub private vulnerability reporting on this repository:

1. Open the repository page on GitHub.
2. Click the **Security** tab.
3. Click **Report a vulnerability**.
4. Fill in the private report form.

Do not open a public issue for a security problem. A public issue shows the
problem to everyone before a fix is ready.

## What to include in a report

Please include:

- What is wrong.
- How to reproduce it, step by step.
- The affected version or commit.
- The impact: what an attacker could do, or what data or files could be
  harmed.

## What to expect

This is a hobby project run by Struan Mountford. See
[AI_DISCLOSURE.md](AI_DISCLOSURE.md). Reports are handled on a best-effort
basis. There is no bug bounty. I will try to reply and fix real problems,
but I cannot promise a set time.

## Scope

In scope:

- The game source code in this repository.
- The released AppImage from this repository.

Out of scope:

- Third-party OpenRails or MSTS content. This content is not part of this
  project.
- Map data from OpenStreetMap, Network Rail, Copernicus DEM, Natural Earth
  or Open-Meteo. Report problems with that data to its source.
- Vulnerabilities in dependencies (crates). Report those to the dependency
  project upstream. If a dependency problem affects this game, you can
  still tell us.

The separate GPLv3 community repository `hop272/linux-trainsim-community`
has its own security contact. Report problems there to that repository.

## How the game handles data

This section matches the code:

- There is no account, no server and no telemetry. The game does not send
  usage data or crash reports.
- The game makes outbound HTTPS requests only to fetch map and weather
  data:
  - OpenStreetMap Overpass API mirrors for rail and station data. The
    mirror list is in `godot/data/src/osm.cpp`.
  - OpenStreetMap Nominatim for place search.
  - The OpenStreetMap tile server `tile.openstreetmap.org` for map
    background tiles.
  - Open-Meteo for live weather.
  - Copernicus DEM GLO-30 on the AWS Open Data bucket
    `copernicus-dem-30m.s3.amazonaws.com` for ground heights.
- These requests include the map area or place the player is looking at.
  For example, a weather request includes the player's latitude and
  longitude.
- The game reads local route, train, zip and cache files from folders the
  player chooses. It writes settings, saves and map caches to the user's
  config, data and cache folders.
- When the player clicks the rail data site button, the game opens
  `https://raildata.org.uk` in the default browser. It does not download
  anything from that site.

## Loading content safely

The game reads route and train files from folders the player picks. Only
load content from sources you trust. A route or train folder can hold many
files, and the game parses them.
