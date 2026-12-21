#include "tonemap.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace misty {

// ---------------------------------------------------------------- half

float HalfToFloat(uint16_t h) {
    uint32_t sign = (h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1f;
    uint32_t man = h & 0x3ffu;
    uint32_t bits;
    if (exp == 0) {
        if (man == 0) {
            bits = sign;
        } else {  // subnormal: renormalize
            int e = -1;
            do {
                ++e;
                man <<= 1;
            } while ((man & 0x400u) == 0);
            bits = sign | uint32_t(127 - 15 - e) << 23 | (man & 0x3ffu) << 13;
        }
    } else if (exp == 31) {
        bits = sign | 0x7f800000u | man << 13;
    } else {
        bits = sign | (exp + 127 - 15) << 23 | man << 13;
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

uint16_t FloatToHalf(float f) {
    uint32_t x;
    std::memcpy(&x, &f, 4);
    uint32_t sign = (x >> 16) & 0x8000u;
    int32_t exp = int32_t((x >> 23) & 0xff) - 127 + 15;
    uint32_t man = x & 0x7fffffu;
    if (((x >> 23) & 0xff) == 0xff) return uint16_t(sign | 0x7c00u | (man ? 0x200u : 0));
    if (exp >= 31) return uint16_t(sign | 0x7c00u);
    if (exp <= 0) {
        if (exp < -10) return uint16_t(sign);
        man |= 0x800000u;
        uint32_t shift = uint32_t(14 - exp);
        uint32_t half = man >> shift;
        uint32_t rem = man & ((1u << shift) - 1);
        uint32_t mid = 1u << (shift - 1);
        if (rem > mid || (rem == mid && (half & 1))) ++half;
        return uint16_t(sign | half);
    }
    uint32_t half = sign | uint32_t(exp) << 10 | man >> 13;
    uint32_t rem = man & 0x1fffu;
    if (rem > 0x1000u || (rem == 0x1000u && (half & 1))) ++half;  // may carry into exp: fine
    return uint16_t(half);
}

// ---------------------------------------------------------------- curves

float SrgbToLinear(float v) {
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float LinearToSrgb(float v) {
    if (v <= 0.0f) return 0.0f;
    if (v >= 1.0f) return 1.0f;
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

namespace {
constexpr float kM1 = 0.1593017578125f, kM2 = 78.84375f;
constexpr float kC1 = 0.8359375f, kC2 = 18.8515625f, kC3 = 18.6875f;
}  // namespace

float PqFromNits(float nits) {
    float y = std::clamp(nits / 10000.0f, 0.0f, 1.0f);
    float p = std::pow(y, kM1);
    return std::pow((kC1 + kC2 * p) / (1.0f + kC3 * p), kM2);
}

float NitsFromPq(float e) {
    float p = std::pow(std::clamp(e, 0.0f, 1.0f), 1.0f / kM2);
    float y = std::max(p - kC1, 0.0f) / (kC2 - kC3 * p);
    return std::pow(y, 1.0f / kM1) * 10000.0f;
}

// ---------------------------------------------------------------- image

ImageF ImageF::Crop(int x, int y, int cw, int ch) const {
    x = std::clamp(x, 0, w);
    y = std::clamp(y, 0, h);
    cw = std::clamp(cw, 0, w - x);
    ch = std::clamp(ch, 0, h - y);
    ImageF out;
    out.w = cw;
    out.h = ch;
    out.px.resize(size_t(cw) * ch * 4);
    for (int r = 0; r < ch; ++r)
        std::memcpy(&out.px[size_t(r) * cw * 4], &px[(size_t(y + r) * w + x) * 4],
                    size_t(cw) * 4 * sizeof(float));
    return out;
}

// ---------------------------------------------------------------- helpers

namespace {

inline float MaxRgb(const float* p) { return std::max({p[0], p[1], p[2]}); }

template <typename F>
void ParallelRows(int h, F&& fn) {
    unsigned n = std::max(1u, std::thread::hardware_concurrency());
    n = std::min<unsigned>(n, unsigned(std::max(1, h / 16)));
    if (n <= 1) {
        fn(0, h);
        return;
    }
    std::vector<std::thread> ts;
    int step = (h + int(n) - 1) / int(n);
    for (unsigned i = 0; i < n; ++i) {
        int a = int(i) * step, b = std::min(h, a + step);
        if (a < b) ts.emplace_back([&fn, a, b] { fn(a, b); });
    }
    for (auto& t : ts) t.join();
}

// Cheap per-pixel hash -> uniform [0,1).
inline float Hash01(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return float(x >> 8) * (1.0f / 16777216.0f);
}

}  // namespace

// ---------------------------------------------------------------- peak

float EstimatePeakNits(const ImageF& img, const ToneMapOptions& opt) {
    // Log histogram of maxRGB from 2^-10 to 2^14 nits, 32 bins per stop.
    constexpr int kLo = -10, kStops = 24, kPer = 32, kBins = kStops * kPer;
    std::vector<uint32_t> hist(kBins, 0);
    size_t n = size_t(img.w) * img.h;
    size_t counted = 0;
    for (size_t i = 0; i < n; ++i) {
        float m = MaxRgb(&img.px[i * 4]) * 80.0f;
        if (!(m > 0.0f)) continue;  // also skips NaN
        int b = int((std::log2(m) - kLo) * kPer);
        hist[std::clamp(b, 0, kBins - 1)]++;
        ++counted;
    }
    if (counted == 0) return 0.0f;
    uint64_t target = uint64_t(double(counted) * opt.peakPercentile);
    uint64_t acc = 0;
    for (int b = 0; b < kBins; ++b) {
        acc += hist[b];
        if (acc >= target && acc > 0) return std::exp2(float(b + 1) / kPer + kLo);
    }
    return std::exp2(float(kStops + kLo));
}

// ---------------------------------------------------------------- mapper

Tonemapper::Tonemapper(const ToneMapOptions& opt, float peakNits) : opt_(opt) {
    whiteNits_ = std::max(opt.sdrWhiteNits, 1.0f);
    invWhite_ = 80.0f / whiteNits_ * opt.exposure;
    float peak = std::max(peakNits * opt.exposure, 0.0f);
    hdr_ = peak > whiteNits_ * opt.hdrThreshold;
    kneeRel_ = 1.0f;
    peakRel_ = 1.0f;
    ek_ = d_ = c_ = 0.0f;
    if (!hdr_) return;
    float ew = PqFromNits(whiteNits_), ep = PqFromNits(peak);
    ek_ = std::max(ew - opt.kneeSpread * (ep - ew), 0.05f);
    d_ = ew - ek_;
    float l = ep - ek_;
    c_ = 1.0f / d_ - 1.0f / l;  // f(0)=0, f'(0)=1, f(l)=d, monotonic
    kneeRel_ = NitsFromPq(ek_) / whiteNits_;
    peakRel_ = peak / whiteNits_;
}

bool Tonemapper::Map(const float* in, float* out) const {
    float c[3] = {in[0] * invWhite_, in[1] * invWhite_, in[2] * invWhite_};
    bool changed = false;

    // Outside BT.709 (negative component): desaturate towards luminance.
    float mn = std::min({c[0], c[1], c[2]});
    if (mn < 0.0f) {
        float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        float s = y > 0.0f ? y / (y - mn) : 0.0f;
        for (int i = 0; i < 3; ++i) c[i] = std::max(0.0f, y + s * (c[i] - y));
        changed = true;
    }

    float m = MaxRgb(c);
    if (hdr_ && m > kneeRel_) {
        float x = PqFromNits(m * whiteNits_) - ek_;
        float e = ek_ + x / (1.0f + c_ * x);
        float ratio = NitsFromPq(e) / whiteNits_ / m;
        for (int i = 0; i < 3; ++i) c[i] *= ratio;
        if (m > 1.0f && opt_.desaturate > 0.0f) {  // brightest drift to white
            float t = std::min((m - 1.0f) / (peakRel_ - 1.0f), 1.0f);
            float a = opt_.desaturate * t * t;
            float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
            for (int i = 0; i < 3; ++i) c[i] += a * (y - c[i]);
        }
        changed = true;
        m = MaxRgb(c);
    }
    if (m > 1.0f) {  // beyond the peak: clip keeping hue
        for (int i = 0; i < 3; ++i) c[i] /= m;
        changed = changed || m > 1.002f;
    }
    out[0] = c[0];
    out[1] = c[1];
    out[2] = c[2];
    return changed;
}

// ---------------------------------------------------------------- output

void ToSrgb8(const ImageF& img, const ToneMapOptions& opt, float peakNits,
             std::vector<uint8_t>& bgra) {
    if (peakNits <= 0.0f) peakNits = EstimatePeakNits(img, opt);
    Tonemapper tm(opt, peakNits);
    bgra.resize(size_t(img.w) * img.h * 4);
    ParallelRows(img.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < img.w; ++x) {
                size_t i = size_t(y) * img.w + x;
                float o[3];
                bool dither = tm.Map(&img.px[i * 4], o) && opt.dither;
                uint8_t* d = &bgra[i * 4];
                for (int ch = 0; ch < 3; ++ch) {
                    float v = LinearToSrgb(o[ch]) * 255.0f;
                    if (dither) {
                        uint32_t seed = uint32_t(i) * 3u + uint32_t(ch);
                        v += Hash01(seed * 2u) + Hash01(seed * 2u + 1u) - 1.0f;
                    }
                    d[2 - ch] = uint8_t(std::clamp(std::lround(v), 0L, 255L));
                }
                d[3] = 255;
            }
        }
    });
}

void ToSrgb16(const ImageF& img, const ToneMapOptions& opt, float peakNits,
              std::vector<uint16_t>& rgb) {
    if (peakNits <= 0.0f) peakNits = EstimatePeakNits(img, opt);
    Tonemapper tm(opt, peakNits);
    rgb.resize(size_t(img.w) * img.h * 3);
    ParallelRows(img.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < img.w; ++x) {
                size_t i = size_t(y) * img.w + x;
                float o[3];
                tm.Map(&img.px[i * 4], o);
                for (int ch = 0; ch < 3; ++ch)
                    rgb[i * 3 + ch] = uint16_t(std::lround(LinearToSrgb(o[ch]) * 65535.0f));
            }
        }
    });
}

}  // namespace misty
