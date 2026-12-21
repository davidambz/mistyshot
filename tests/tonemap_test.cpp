#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../src/core/tonemap.h"

using namespace misty;

static int g_failed = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        if (!(cond)) {                                         \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);   \
            std::printf(__VA_ARGS__);                          \
            std::printf("\n");                                 \
            ++g_failed;                                        \
        }                                                      \
    } while (0)

// Simulate what Windows' compositor does: 8-bit sRGB -> linear * white/80,
// stored as FP16.
static float Composite(int v8, float whiteNits) {
    float lin = SrgbToLinear(v8 / 255.0f) * whiteNits / 80.0f;
    return HalfToFloat(FloatToHalf(lin));
}

static void TestHalfRoundTrip() {
    for (uint32_t h = 0; h < 0x7c00; ++h) {
        uint16_t back = FloatToHalf(HalfToFloat(uint16_t(h)));
        CHECK(back == h, "half 0x%04x -> 0x%04x", h, back);
        if (back != h) return;
    }
    CHECK(std::fabs(HalfToFloat(FloatToHalf(1.0f / 3.0f)) - 1.0f / 3.0f) < 1e-3f, "1/3");
}

// SDR content on an HDR desktop must come back bit-exact, at every common
// "SDR content brightness" level.
static void TestSdrPassthroughExact() {
    for (float white : {80.0f, 120.0f, 200.0f, 240.0f, 300.0f, 480.0f}) {
        ImageF img;
        img.w = 256 * 3;
        img.h = 1;
        for (int v = 0; v < 256; ++v)
            for (int ch = 0; ch < 3; ++ch) {  // grey, then pure primaries
                float c[3] = {0, 0, 0};
                if (ch == 0) c[0] = c[1] = c[2] = Composite(v, white);
                else c[ch] = Composite(v, white);
                img.px.insert(img.px.end(), {c[0], c[1], c[2], 1.0f});
            }
        ToneMapOptions opt;
        opt.sdrWhiteNits = white;
        std::vector<uint8_t> out;
        ToSrgb8(img, opt, 0, out);
        int bad = 0;
        for (int v = 0; v < 256; ++v) {
            const uint8_t* g = &out[size_t(v * 3) * 4];
            if (g[0] != v || g[1] != v || g[2] != v) ++bad;
        }
        CHECK(bad == 0, "white %.0f: %d grey levels changed", white, bad);
    }
}

static ImageF Ramp(float maxNits, int n) {
    ImageF img;
    img.w = n;
    img.h = 1;
    for (int i = 0; i < n; ++i) {
        float v = maxNits / 80.0f * std::pow(float(i) / (n - 1), 3.0f);
        img.px.insert(img.px.end(), {v, v, v, 1.0f});
    }
    return img;
}

static void TestHdrMonotonicAndFull() {
    for (float peak : {400.0f, 1000.0f, 4000.0f, 10000.0f}) {
        ImageF img = Ramp(peak, 4096);
        ToneMapOptions opt;
        opt.sdrWhiteNits = 200;
        opt.dither = false;
        opt.peakPercentile = 1.0f;
        std::vector<uint8_t> out;
        ToSrgb8(img, opt, 0, out);
        int prev = 0, nonmono = 0;
        for (int i = 0; i < img.w; ++i) {
            int v = out[size_t(i) * 4 + 1];
            if (v < prev) ++nonmono;
            prev = v;
        }
        CHECK(nonmono == 0, "peak %.0f: ramp not monotonic", peak);
        CHECK(out[size_t(img.w - 1) * 4 + 1] >= 250, "peak %.0f: top is %d, not white",
              peak, out[size_t(img.w - 1) * 4 + 1]);
        CHECK(out[1] == 0, "peak %.0f: black lifted to %d", peak, out[1]);
    }
}

// Not washed out: a mid grey in HDR (e.g. 20 nits) must stay dark-ish,
// and colors must keep their saturation.
static void TestNotWashedOut() {
    ToneMapOptions opt;
    opt.sdrWhiteNits = 200;
    Tonemapper tm(opt, 1000.0f);
    CHECK(tm.IsHdr(), "1000 nits should be HDR");
    float grey[3] = {20.0f / 80, 20.0f / 80, 20.0f / 80}, o[3];
    tm.Map(grey, o);
    float s = LinearToSrgb(o[1]) * 255;
    CHECK(s > 60 && s < 150, "20-nit grey maps to sRGB %.0f", s);

    float red[3] = {300.0f / 80, 20.0f / 80, 20.0f / 80};
    tm.Map(red, o);
    float sat = (o[0] - o[1]) / o[0];
    CHECK(sat > 0.8f, "saturated red lost saturation: %.2f", sat);
    CHECK(o[0] > o[1] && o[0] > o[2], "red not red");
}

// Shadows and midtones must look exactly like the SDR inverse, whatever the
// peak, and a peak just past the SDR/HDR threshold must not jump.
static void TestShadowsAnchoredAndContinuous() {
    for (float white : {200.0f, 240.0f}) {
        ToneMapOptions opt;
        opt.sdrWhiteNits = white;
        Tonemapper sdr(opt, white);
        CHECK(!sdr.IsHdr(), "peak == white should be SDR");
        for (float peak : {white * 1.04f, white * 1.3f, 1000.0f}) {
            Tonemapper hdr(opt, peak);
            CHECK(hdr.IsHdr(), "peak %.0f should be HDR", peak);
            float limit = peak < white * 1.5f ? white * 0.9f : white * 0.25f;
            for (float n = 0.05f; n < limit; n *= 1.2f) {
                float in[3] = {n / 80, n / 80 * 0.7f, n / 80 * 0.3f}, a[3], b[3];
                sdr.Map(in, a);
                hdr.Map(in, b);
                int va = int(LinearToSrgb(a[0]) * 255 + .5f), vb = int(LinearToSrgb(b[0]) * 255 + .5f);
                CHECK(va == vb, "white %.0f peak %.0f: %.2f nits %d vs %d", white, peak, n, va, vb);
            }
            float w[3] = {white / 80, white / 80, white / 80}, o[3];
            hdr.Map(w, o);
            int v = int(LinearToSrgb(o[0]) * 255 + .5f);
            int minWhite = peak < white * 1.5f ? 245 : 215;
            CHECK(v >= minWhite, "white %.0f peak %.0f: SDR white became %d", white, peak, v);
        }
    }
}

static void TestWideGamutNoHueFlip() {
    ToneMapOptions opt;
    opt.sdrWhiteNits = 200;
    Tonemapper tm(opt, 1000.0f);
    // BT.2020 pure green expressed in scRGB has negative R and B.
    float g2020[3] = {-0.5876411f * 3, 1.1328999f * 3, -0.1005789f * 3}, o[3];
    tm.Map(g2020, o);
    CHECK(o[0] >= 0 && o[1] >= 0 && o[2] >= 0, "negative output");
    CHECK(o[1] > o[0] && o[1] > o[2], "green not green: %f %f %f", o[0], o[1], o[2]);
}

static void TestPeakIgnoresSpecks() {
    ImageF img;
    img.w = 10000;
    img.h = 1;
    for (int i = 0; i < img.w; ++i) {
        float v = i < 5 ? 10000.0f / 80 : 150.0f / 80;
        img.px.insert(img.px.end(), {v, v, v, 1.0f});
    }
    ToneMapOptions opt;
    float p = EstimatePeakNits(img, opt);
    CHECK(p > 140 && p < 160, "peak %.1f should ignore 5 specks", p);
}

int main() {
    TestHalfRoundTrip();
    TestSdrPassthroughExact();
    TestHdrMonotonicAndFull();
    TestNotWashedOut();
    TestShadowsAnchoredAndContinuous();
    TestWideGamutNoHueFlip();
    TestPeakIgnoresSpecks();
    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("all tests passed\n");
    return 0;
}
