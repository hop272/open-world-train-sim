# Open World Train Sim - release packages

Release packages are built from `main-rc-cpp` (or `main`) with Godot 4.5 and
published on GitHub Releases:
<https://github.com/hop272/open-world-train-sim/releases>

Assets of a release `v<version>`:

| Platform | File | Contents |
| --- | --- | --- |
| Linux x86-64 | `Open-World-Train-Sim-v<version>-<commit>-linux-x86_64.AppImage` | AppImage: game, `game/open-world-train-sim.pck`, `libow_native.so`, `libtrain_core.linux.template_release.x86_64.so` |
| Windows x64 | `Open-World-Train-Sim-v<version>-<commit>-windows-x64.zip` | `Open-World-Train-Sim.exe`, `.pck` and the two GDExtension DLLs |

## Run the Linux AppImage

```sh
chmod +x Open-World-Train-Sim-v*-linux-x86_64.AppImage
./Open-World-Train-Sim-v*-linux-x86_64.AppImage
```

The AppImage is self-contained: it holds the Godot 4.5 runtime, the game data
and both native cores. You can move it to any folder or run it from a file
manager. On a system without FUSE, start it with
`APPIMAGE_EXTRACT_AND_RUN=1 ./Open-World-Train-Sim-*.AppImage`.

## Run the Windows package

Unpack the zip and keep all four files in one folder, then start
`Open-World-Train-Sim.exe`. Do not move the `.exe` away from the `.pck` and the
two `.dll` files.

## What users need to know

- **Vulkan graphics driver.** The game uses Godot's Forward+ renderer, which
  needs Vulkan 1.0 or later. Up-to-date drivers from AMD, Intel and NVIDIA work.
  If the window stays black or the game does not start, update the graphics
  driver first.
- **Internet for map data.** The game does not ship map data. On the loading
  screen it downloads the start-area OpenStreetMap data and Copernicus DEM
  elevation tiles for the chosen route. The other route tiles are downloaded
  while driving when missing. The data is kept in the cache folder
  (`$XDG_DATA_HOME/open-world-train-sim/cache`, usually
  `~/.local/share/open-world-train-sim/cache` on Linux, and
  `%LOCALAPPDATA%\open-world-train-sim\cache` on Windows). Later runs of a
  fully cached route work offline. The Windows cache path was not checked on a
  real Windows machine.
- **Network Rail Track Model ZIP is not included.** It is Crown copyright data
  with its own licence and release packages do not include it. The repository
  tracks Track Model ZIP files under `localdata/nwr/`. The player downloads a
  zip from raildata.org.uk and adds it in **Options** on the map screen.
  Without it, Britain uses OpenStreetMap rail. The Track Model is read in
  place; it is not unpacked or copied into the package.
- **No saves or settings are baked in.** Saves and settings go to the user's
  own home folder (`~/.config/linux-trainsim` on Linux, `%APPDATA%` on
  Windows).

## Build the packages

```sh
# Linux + Windows cores and the Godot 4.5 release templates are needed.
export GODOT_BIN=/path/to/Godot_v4.5-stable_linux.x86_64
bash packaging/release/build_release.sh all      # or: linux / windows
```

`packaging/release/build_release.sh` builds or reuses:

1. `godot/bin/libow_native.so` and
   `godot/trains/native/bin/libtrain_core.linux.template_release.x86_64.so`
   (CMake/g++ via `godot/tools/build_native.sh`, then `godot/trains/native/build.sh`).
2. Windows DLLs with mingw-w64 cross-compilation:
   `godot/bin/libow_native.windows.release.x86_64.dll` and
   `godot/trains/native/bin/libtrain_core.windows.template_release.x86_64.dll`.
   godot-cpp is built for Windows in `godot/native/build-windows`; both DLLs
   link only `KERNEL32.dll` and `msvcrt.dll`.
3. Godot project import (`--headless --import`) and export with the presets
   `Linux` and `Windows Desktop` from `godot/export_presets.cfg`.
4. The AppImage with `appimagetool` (AppDir, desktop entry and icon
   `godot/icon.png`), and the Windows zip with the `.exe`, `.pck` and DLLs.

The script needs these on the machine, none are committed:

- Godot 4.5 editor binary (`GODOT_BIN`) and the Godot 4.5-stable export
  templates (`linux_release.x86_64`, `windows_release_x86_64.exe`) in
  `$XDG_DATA_HOME/godot/export_templates/4.5.stable/`.
- `appimagetool` (`APPIMAGETOOL`) and `zip`.
- `x86_64-w64-mingw32-gcc-posix` and `x86_64-w64-mingw32-g++-posix` for the
  Windows cores.

Build folders (`build/`, `dist/`, `godot/native/build*`, caches) are not
committed. The packages contain no `.cache`, build folders, proof frames, saves,
localdata or other user files.

## Checks done for a release

These results were recorded for earlier releases and were not re-run in this
documentation pass.

- The Linux AppImage was started from an empty folder with software Vulkan
  (Mesa llvmpipe) under Xvfb: it opened the map, planned Stirling to Dunblane
  (NWR Track Model, 7.98 km), loaded and built the line, drove the HST under
  power and braked to a stop, and saved frames. No file was missing.
- The Windows `.exe` was started under Wine 9.0 with software Vulkan: both
  GDExtension DLLs loaded and Godot started on Vulkan Forward+.
- Not tested: a real Windows machine, a real graphics card (only software
  Vulkan was used), and sound output.
