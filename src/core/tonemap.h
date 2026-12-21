// HDR (scRGB) -> SDR (sRGB) conversion. Platform-independent.
//
// Input is linear scRGB as Windows composes it: BT.709 primaries, 1.0 == 80
// nits, values may exceed 1.0 (HDR highlights) or go negative (colors outside
// BT.709, e.g. from BT.2020 game output).
#pragma once

#include <cstdint>
#include <vector>

namespace misty {

float HalfToFloat(uint16_t h);
uint16_t FloatToHalf(float f);

// ST 2084 (PQ): nits <-> [0,1] signal.
float PqFromNits(float nits);
float NitsFromPq(float e);

// Piecewise sRGB (IEC 61966-2-1). Windows uses this curve to place SDR content
// on an HDR desktop, so encoding with it gives SDR pixels back bit-exact.
float SrgbToLinear(float v);
float LinearToSrgb(float v);

struct ImageF {
    int w = 0, h = 0;
    std::vector<float> px;  // RGBA scRGB, row-major, w*h*4

    ImageF Crop(int x, int y, int cw, int ch) const;
};

struct ToneMapOptions {
    // Windows "SDR content brightness" in nits (80 on an SDR display).
    float sdrWhiteNits = 80.0f;
    // Peak = maxRGB at this percentile, so a few specular pixels clip
    // instead of darkening the whole picture.
    float peakPercentile = 0.999f;
    // Peak <= sdrWhite * this counts as plain SDR (absorbs histogram binning).
    float hdrThreshold = 1.03f;
    // How far below SDR white the roll-off starts, as a fraction of the
    // highlight range above it, in PQ (perceptual) units.
    float kneeSpread = 0.5f;
    // How much strongly compressed highlights drift towards white (0..1).
    float desaturate = 0.3f;
    // Multiplies the result (1 = what the screen showed).
    float exposure = 1.0f;
    // Dither 8-bit output of the pixels the curve changed (TPDF, +-1 LSB).
    bool dither = true;
};

// maxRGB peak in nits at opt.peakPercentile.
float EstimatePeakNits(const ImageF& img, const ToneMapOptions& opt);

// Per-pixel mapper, anchored on the SDR white the screen was showing:
//  * Everything is divided by SDR white, the exact inverse of what Windows
//    did to SDR content, so shadows and midtones stay exactly as seen.
//  * If the image has highlights above SDR white, maxRGB is rolled off in
//    PQ space from a knee below white up to the peak (hue preserved, slight
//    drift to white for the brightest). The knee adapts: a peak barely above
//    white barely changes anything; a far peak starts the roll-off lower.
//  * Colors outside BT.709 are desaturated towards their own luminance.
class Tonemapper {
   public:
    Tonemapper(const ToneMapOptions& opt, float peakNits);
    bool IsHdr() const { return hdr_; }
    // in: scRGB triple. out: linear sRGB in [0,1]. Returns true if the
    // pixel was changed beyond the plain SDR inverse.
    bool Map(const float* in, float* out) const;

   private:
    ToneMapOptions opt_;
    bool hdr_;
    float whiteNits_, invWhite_;  // scRGB -> SDR relative
    float kneeRel_, peakRel_;      // in SDR-white units
    float ek_, d_, c_;            // PQ roll-off: e' = ek + x / (1 + c x)
};

// Whole-image conversion, multithreaded. peakNits <= 0 means estimate it.
// bgra: 8-bit sRGB with alpha 255.
void ToSrgb8(const ImageF& img, const ToneMapOptions& opt, float peakNits,
             std::vector<uint8_t>& bgra);
// rgb: 16-bit sRGB, 3 channels.
void ToSrgb16(const ImageF& img, const ToneMapOptions& opt, float peakNits,
              std::vector<uint16_t>& rgb);

}  // namespace misty
