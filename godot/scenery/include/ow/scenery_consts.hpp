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
// Tunnel bore (Rust route_build.rs): half width at the feet, floor drop below the rail
// top, arch centre above the rail top and arch radius. Apex = 3.7 + 3.2 = 6.9 m.
constexpr double kTunnelBoreHalfW = 3.2;
constexpr double kTunnelFloorDrop = 1.25;
constexpr double kTunnelArchC = 3.7;
constexpr double kTunnelArchR = 3.2;
constexpr double kTunnelArchApex = kTunnelArchC + kTunnelArchR;
constexpr double kTunnelRoofCover = 0.9;    // soil kept over the bore roof
// Ground over a bore: raised to at least rail + apex + roof cover within kTunnelCoverHalfW
// of the track, then blended back to the natural hillside over kTunnelCoverBlend metres.
constexpr double kTunnelCover = kTunnelArchApex + kTunnelRoofCover;  // 7.8 m above rail top
constexpr double kTunnelCoverHalfW = kTunnelBoreHalfW + 1.0;         // 4.2 m
constexpr double kTunnelCoverBlend = 5.0;
constexpr double kTunnelOpeningHalf = 4.6;  // open ground quads across the tunnel mouth
constexpr double kTunnelPortalCover = 5.8;  // natural ground must cover the bore this far to be tunnel

// Tunnel sizes follow the tracks that run through. A single track uses the base
// bore (half 3.2 m, arch radius 3.2 m, apex 6.9 m above rail). A wider bore keeps
// the arch springing height and makes the arch a half circle of radius = half
// width, so every track keeps the full clearance at the walls and at the roof.
constexpr double tunnelHalf(double half_w) { return half_w > 0.0 ? half_w : kTunnelBoreHalfW; }
constexpr double tunnelArchRadius(double half_w) { return tunnelHalf(half_w); }
constexpr double tunnelArchApex(double half_w) { return kTunnelArchC + tunnelArchRadius(half_w); }
constexpr double tunnelCover(double half_w) { return tunnelArchApex(half_w) + kTunnelRoofCover; }
constexpr double tunnelCoverHalf(double half_w) { return tunnelHalf(half_w) + 1.0; }
constexpr double tunnelOpeningHalf(double half_w) { return tunnelHalf(half_w) + 1.4; }
constexpr double tunnelPortalOuterHalf(double half_w) { return tunnelHalf(half_w) + 1.8; }
}  // namespace scenery_const
}  // namespace ow
