#pragma once

#include <windows.h>

#include <cstdint>
#include <vector>

namespace misty {

// Shows the frozen, already tone-mapped monitor image full screen over
// `monitor` (physical pixels) and lets the user pick:
//   drag            -> rectangle
//   click           -> the window under the cursor (highlighted on hover)
//   Enter / Space   -> the whole monitor
//   Esc / right btn -> cancel
// `windows` are candidate rectangles in image coordinates, topmost first.
// Returns false on cancel; `sel` is in image coordinates.
bool SelectRegion(const RECT& monitor, const std::vector<uint8_t>& bgra, int w, int h,
                  const std::vector<RECT>& windows, RECT& sel);

// Visible top-level windows on `monitor`, topmost first, clipped to it and
// translated into its coordinates.
std::vector<RECT> WindowsOnMonitor(const RECT& monitor);

}  // namespace misty
