// Constants shared between the scenery builder and the world core's ground
// builder (kept free of other headers so both sides can include it).
#pragma once

namespace ow {
namespace scenery_const {
constexpr double kClearanceHalf = 3.15;   // ballast half 2.35 + clearance margin 0.8
constexpr double kClearanceTop = 5.5;     // contact wire 5.3 + 0.2
constexpr double kDeckHalfW = 3.65;
constexpr double kDeckTopDrop = 0.72;     // deck top below rail top (ballast bottom is 0.67 below)
constexpr double kDeckThick = 0.9;
constexpr double kTunnelCover = 8.1;      // ground at least this far above rail top over a tunnel
constexpr double kTunnelOpeningHalf = 4.6;
constexpr double kTunnelPortalCover = 5.8;  // natural ground must cover the bore this far to be tunnel
constexpr double kTunnelArchApex = 6.9;
constexpr double kTunnelBoreHalfW = 3.2;
constexpr double kTunnelFloorDrop = 1.25;
}  // namespace scenery_const
}  // namespace ow
