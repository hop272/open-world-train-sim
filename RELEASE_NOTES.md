# Open World Train Sim — Alpha 0.5

Open World Train Sim is an early alpha for Linux and Windows. Bugs are expected.

**The Windows build is untested and probably broken. Linux is the tested platform.**

You need:
- A Vulkan capable graphics card and driver (Mesa RADV or the vendor driver)
- X11 or Wayland on Linux
- ALSA sound on Linux

The Linux AppImage contains only the game binary, assets, desktop entry and
icon. It does not bundle system libraries and sets no `LD_LIBRARY_PATH`. It
expects the desktop system to provide the Vulkan driver, ALSA, and X11 or
Wayland libraries.

The Windows zip contains `OpenWorldTrainSim.exe` with the `assets/` folder
beside it. It expects the system to provide the Vulkan driver.

## What is new since alpha 0.4

- The Open World scene now has layered UK trees, hedges, grass, wildflowers
  and reeds placed from Open Street Map data.
- Trees change colour with the season.
- Far scenery fades smoothly into haze instead of popping in and out.
- Everything from Alpha 0.4 is included.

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

This release is built from `release-0.5-alpha` at tag `v0.5-alpha`.
