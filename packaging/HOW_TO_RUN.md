# Open World Train Sim - How to run (alpha 0.6)

## Linux (folder release with a launcher)

Build the release folder from the repository root:

```sh
bash packaging/build_linux.sh
```

If Godot 4.4 is not on your `PATH`, point the script at it:
`GODOT_BIN=/path/to/godot bash packaging/build_linux.sh`.
Without `pkg-config` PROJ packages, also pass `OW_PROJ_LIBDIR` (directory with
`libproj.so`) and `OW_PROJ_DATADIR` (directory with `proj.db`); the script copies
those libraries and data into the release folder.

Run the game:

```sh
dist/open-world-train-sim-linux/open-world-train-sim
```

Add `-- --offline` after the command to use only cached tiles (no network).
The script also works before the main `godot/` project exists: it then packages
the lineside proof project (`godot/lineside/proof`) as a demo.

The release folder contains:

- `open-world-train-sim` - launcher (sets library path, PROJ data and cache directory)
- `game/` - Godot project, including `bin/libow_lineside.so` and any bundled libraries
- `runtime/godot` - Godot binary, copied from `GODOT_BIN` (skip with `OW_SKIP_BUNDLE_GODOT=1`)
- `README.txt` - short run note

## Windows (UNTESTED)

```sh
bash packaging/build_windows.sh
```

The output folder `dist/open-world-train-sim-windows/` is **untested**: it was
never built or run on Windows. It contains `game/`, `run-untested.bat` and
`README-UNTESTED.txt`. A real `OpenWorldTrainSim.exe` is produced only when a
Godot Windows export template and a `Windows Desktop` export preset exist.
`game/bin/libow_lineside.dll` must be built on Windows; the Linux build cannot
make it.

## First run and data

The game downloads OpenStreetMap data (Overpass API) and Copernicus DEM GLO-30
heights for the corridor around the train start, caches them, and streams more
corridor ahead as the train moves. Rail data comes from the Network Rail Track
Model zip when present in `localdata/nwr/`.

Cache location: `$LINUX_TRAINSIM_OPENWORLD_DIR`, default
`~/.local/share/open-world-train-sim/cache` on Linux. Set it to a writable
folder to reuse downloaded tiles between runs.

## Known limits

- The Windows package is not verified.
- The Linux folder needs internet access on the first run of a new corridor.
- `libcurl.so.4` and `libzstd.so.1` are expected on the system.
