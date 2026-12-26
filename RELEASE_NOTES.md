# Open World Train Sim — Alpha 0.2

Open World Train Sim is an early alpha for Linux.

You need:
- A Vulkan capable graphics card and driver (Mesa RADV or the vendor driver)
- X11 or Wayland
- ALSA sound

The AppImage no longer bundles system libraries. It expects the desktop
system to provide the Vulkan driver, ALSA, and X11 or Wayland libraries.

## Fix for alpha 0.1

Alpha 0.1 could stop at startup with `Unable to find a GPU!` from
`bevy_render`. The AppImage bundled system libraries, including `libudev`,
and put them first on `LD_LIBRARY_PATH`. That broke the AMD Vulkan driver
load, so Vulkan found no surface or driver. Alpha 0.2 stops bundling those
system libraries and uses the system copies instead.

## What is new

- Better daylight: sun, sky, haze, shadows, water, and materials
- A smoother track profile along the whole route
- The AppImage contains only the game binary, assets, desktop entry, and icon

## What works now

- Drive real railway lines from the map
- OpenRails routes and trains
- A small set of British trains, including the HST
- Views, live sky and weather
- Save and resume

This is early work. Bugs are expected.

The game is free. Donations are welcome.

The source is on GitHub under the repository licence:
https://github.com/hop272/open-world-train-sim

This release is built from `main` at tag `v0.2-alpha` (commit `8c293a5`).
