# Open World Train Sim — Alpha 0.4

Open World Train Sim is an early alpha for Linux and Windows. Bugs are expected.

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

## What is new since alpha 0.3

- Missing UK stations are fixed: British station and platform tags now load
  across the corridor, including streamed stations in the route plan.
- Train wheels turn from each vehicle's own travel distance.
- Open World now works worldwide: OSM-only railway lines outside Britain
  plan and load without local map downloads.
- OpenBVE train import loads OpenBVE trains, including the bundled sample.
- Real-time is now the default driving mode.
- The HST has its 1:1 cab and exterior body.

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

This release is built from `release-0.4-alpha` at tag `v0.4-alpha`.
