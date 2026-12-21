#pragma once

#include <windows.h>

#include <string>

#include "../core/tonemap.h"

namespace misty {

struct DisplayInfo {
    bool hdr = false;
    float sdrWhiteNits = 80.0f;  // Windows "SDR content brightness"
    float maxNits = 0.0f;        // panel peak reported by the driver, 0 = unknown
};

DisplayInfo QueryDisplay(HMONITOR mon);

// Both return linear scRGB (FP16 from Windows.Graphics.Capture, so HDR
// highlights and wide-gamut colors survive). On failure, err is set.
bool CaptureWindow(HWND hwnd, ImageF& out, std::wstring& err);
bool CaptureMonitor(HMONITOR mon, ImageF& out, std::wstring& err);

}  // namespace misty
