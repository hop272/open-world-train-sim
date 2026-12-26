# Open World Train Sim — Alpha 0.3

Open World Train Sim is an early alpha for Linux. Bugs are expected.

You need:
- A Vulkan capable graphics card and driver (Mesa RADV or the vendor driver)
- X11 or Wayland
- ALSA sound

The AppImage contains only the game binary, assets, desktop entry and icon.
It does not bundle system libraries and sets no `LD_LIBRARY_PATH`. It expects
the desktop system to provide the Vulkan driver, ALSA, and X11 or Wayland
libraries.

## What is new since alpha 0.2

- Ground cover and field patches along the route, clear-sky clouds, and new
  page screenshots.
- The rebuilt 1:1 InterCity 125 HST exterior body and 3D cab, with the real
  Class 43 shape and cab layout.
- OpenBVE train import is in progress.

## What works now

- Drive real railway lines from the map
- OpenRails routes and trains
- A small set of British trains, including the rebuilt HST
- Views, live sky and weather
- Save and resume

This is early work. Bugs are expected.

The game is free. Donations are welcome.

The source is on GitHub under the repository licence:
https://github.com/hop272/open-world-train-sim

This release is built from `main` at tag `v0.3-alpha` (commit `7d2c6f11`).
