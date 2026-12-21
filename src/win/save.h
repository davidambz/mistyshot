#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../core/tonemap.h"

namespace misty {

// PNG tagged sRGB. bgra: 8-bit, written as 24-bit (alpha dropped).
bool EncodePng8(const std::vector<uint8_t>& bgra, int w, int h, std::vector<uint8_t>& png);
// rgb: 16-bit per channel.
bool EncodePng16(const std::vector<uint16_t>& rgb, int w, int h, std::vector<uint8_t>& png);
// Lossless JPEG XR with the raw scRGB (FP16), the same HDR format the Game Bar uses.
bool SaveJxr(const std::wstring& path, const ImageF& img);

bool WriteFileBytes(const std::wstring& path, const std::vector<uint8_t>& bytes);

// Puts both a 24-bit DIB and the PNG bytes on the clipboard.
bool CopyToClipboard(HWND owner, const std::vector<uint8_t>& bgra, int w, int h,
                     const std::vector<uint8_t>& png);

}  // namespace misty
