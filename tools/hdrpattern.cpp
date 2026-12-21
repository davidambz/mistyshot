// Test tool for MistyShot (Windows).
//   hdrpattern --list               monitors and their HDR info
//   hdrpattern --hdr <index> on|off toggle Windows HDR on a monitor
//   hdrpattern <monitor index>      borderless FP16 scRGB window covering that
//                                   monitor, drawing known values in nits
//   hdrpattern --analyze <jxr> <sdrWhiteNits>   HDR statistics of a capture
//   hdrpattern --check <png> <w> <h> <sdrWhiteNits>
//                                   samples patch centers of a capture of the
//                                   pattern (w x h) and prints them
//
// Layout (fractions of the window), 4 bands of equal height:
//   0: grey ramp, 0.1 -> 1000 nits, logarithmic left to right
//   1: SDR greys (8-bit sRGB 0,32,64,128,192,255 at the monitor's SDR white)
//   2: R,G,B at 50 nits, R,G,B at 200 nits, R,G,B at 800 nits
//   3: BT.2020 R,G,B at 100 nits, white 1000 nits, white 300 nits, black

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wincodec.h>
#include <winrt/base.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/core/tonemap.h"
#include "../src/win/capture.h"

using namespace misty;

namespace {

std::vector<HMONITOR> Monitors() {
    std::vector<HMONITOR> v;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
            reinterpret_cast<std::vector<HMONITOR>*>(lp)->push_back(m);
            return TRUE;
        },
        LPARAM(&v));
    return v;
}

struct Patch {
    float r, g, b;  // scRGB
};

// Patch colors per band (bands 1..3), in scRGB, given SDR white in nits.
std::vector<Patch> Band(int band, float white) {
    auto n = [](float nits) { return nits / 80.0f; };
    std::vector<Patch> p;
    if (band == 1) {
        for (int v : {0, 32, 64, 128, 192, 255}) {
            float l = SrgbToLinear(v / 255.0f) * white / 80.0f;
            p.push_back({l, l, l});
        }
    } else if (band == 2) {
        for (float nits : {50.0f, 200.0f, 800.0f}) {
            p.push_back({n(nits), 0, 0});
            p.push_back({0, n(nits), 0});
            p.push_back({0, 0, n(nits)});
        }
    } else if (band == 3) {
        // BT.2020 primaries expressed in BT.709 (scRGB) coordinates.
        const float m[9] = {1.6604910f,  -0.5876411f, -0.0728499f, -0.1245505f, 1.1328999f,
                            -0.0083494f, -0.0181508f, -0.1005789f, 1.1187297f};
        for (int c = 0; c < 3; ++c) {
            float k = n(100.0f) / (0.2126f * m[c] + 0.7152f * m[3 + c] + 0.0722f * m[6 + c]);
            p.push_back({m[c] * k, m[3 + c] * k, m[6 + c] * k});
        }
        p.push_back({n(1000), n(1000), n(1000)});
        p.push_back({n(300), n(300), n(300)});
        p.push_back({0, 0, 0});
    }
    return p;
}

float RampNits(int x, int w) { return 0.1f * std::pow(10.0f, 4.0f * x / float(w - 1)); }

std::vector<uint16_t> Pattern(int w, int h, float white) {
    std::vector<uint16_t> px(size_t(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        int band = y * 4 / h;
        auto patches = Band(band, white);
        for (int x = 0; x < w; ++x) {
            Patch c;
            if (band == 0) {
                float v = RampNits(x, w) / 80.0f;
                c = {v, v, v};
            } else {
                c = patches[size_t(x) * patches.size() / w];
            }
            uint16_t* d = &px[(size_t(y) * w + x) * 4];
            d[0] = FloatToHalf(c.r);
            d[1] = FloatToHalf(c.g);
            d[2] = FloatToHalf(c.b);
            d[3] = FloatToHalf(1.0f);
        }
    }
    return px;
}

// Finds the DisplayConfig target of a monitor.
bool TargetOf(HMONITOR mon, LUID& adapter, UINT32& id) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    UINT32 np = 0, nm = 0;
    GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm);
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr))
        return false;
    for (UINT32 i = 0; i < np; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof(src);
        src.header.adapterId = paths[i].sourceInfo.adapterId;
        src.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) || wcscmp(src.viewGdiDeviceName, mi.szDevice))
            continue;
        adapter = paths[i].targetInfo.adapterId;
        id = paths[i].targetInfo.id;
        return true;
    }
    return false;
}

// supported: panel can do HDR. mode: 0 SDR, 1 WCG (auto color management), 2 HDR.
void AdvancedColor(HMONITOR mon, int& supported, int& mode) {
    supported = mode = -1;
    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 info{};
    info.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2;
    info.header.size = sizeof(info);
    if (!TargetOf(mon, info.header.adapterId, info.header.id)) return;
    if (DisplayConfigGetDeviceInfo(&info.header)) return;
    supported = info.highDynamicRangeSupported;
    mode = int(info.activeColorMode);
}

int SetHdr(int index, bool on) {
    auto mons = Monitors();
    if (index < 0 || size_t(index) >= mons.size()) return 1;
    DISPLAYCONFIG_SET_HDR_STATE st{};
    st.header.type = DISPLAYCONFIG_DEVICE_INFO_SET_HDR_STATE;
    st.header.size = sizeof(st);
    if (!TargetOf(mons[size_t(index)], st.header.adapterId, st.header.id)) return 2;
    st.enableHdr = on ? 1 : 0;
    LONG r = DisplayConfigSetDeviceInfo(&st.header);
    wprintf(L"set hdr %d -> %ld\n", on, r);
    return r ? 3 : 0;
}

int List() {
    auto mons = Monitors();
    for (size_t i = 0; i < mons.size(); ++i) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mons[i], &mi);
        DisplayInfo di = QueryDisplay(mons[i]);
        int sup, en;
        AdvancedColor(mons[i], sup, en);
        wprintf(L"%zu %s hdrSupported %d colorMode %d (0 SDR, 1 WCG, 2 HDR)\n", i, mi.szDevice, sup, en);
        wprintf(L"%zu %s rect %ld,%ld %ldx%ld primary %d hdr %d sdrWhite %.1f maxNits %.1f\n", i,
                mi.szDevice, mi.rcMonitor.left, mi.rcMonitor.top,
                mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                (mi.dwFlags & MONITORINFOF_PRIMARY) != 0, di.hdr, di.sdrWhiteNits, di.maxNits);
    }
    return 0;
}

struct Window {
    winrt::com_ptr<ID3D11Device> dev;
    winrt::com_ptr<ID3D11DeviceContext> ctx;
    winrt::com_ptr<IDXGISwapChain1> chain;
    std::vector<uint16_t> px;
    int w, h;

    void Present() {
        winrt::com_ptr<ID3D11Texture2D> back;
        chain->GetBuffer(0, IID_PPV_ARGS(back.put()));
        ctx->UpdateSubresource(back.get(), 0, nullptr, px.data(), UINT(w) * 8, 0);
        chain->Present(1, 0);
    }
};
Window* g_win;

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
        case WM_PAINT:
            ValidateRect(hwnd, nullptr);
            if (g_win && g_win->chain) g_win->Present();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int Show(int index) {
    auto mons = Monitors();
    if (index < 0 || size_t(index) >= mons.size()) return 1;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mons[size_t(index)], &mi);
    DisplayInfo di = QueryDisplay(mons[size_t(index)]);
    Window win;
    g_win = &win;
    win.w = mi.rcMonitor.right - mi.rcMonitor.left;
    win.h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    win.px = Pattern(win.w, win.h, di.hdr ? di.sdrWhiteNits : 80.0f);

    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"HdrPattern";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"HDR Pattern", WS_POPUP | WS_VISIBLE,
                                mi.rcMonitor.left, mi.rcMonitor.top, win.w, win.h, nullptr,
                                nullptr, wc.hInstance, nullptr);

    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                      D3D11_SDK_VERSION, win.dev.put(), nullptr, win.ctx.put());
    winrt::com_ptr<IDXGIFactory2> factory;
    CreateDXGIFactory1(IID_PPV_ARGS(factory.put()));
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = UINT(win.w);
    sd.Height = UINT(win.h);
    sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    HRESULT hr = factory->CreateSwapChainForHwnd(win.dev.get(), hwnd, &sd, nullptr, nullptr,
                                                 win.chain.put());
    if (FAILED(hr)) return 2;
    win.chain.as<IDXGISwapChain3>()->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
    win.Present();
    SetTimer(hwnd, 1, 100, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    return 0;
}

int Check(const wchar_t* path, int w, int h, float white) {
    winrt::com_ptr<IWICImagingFactory> wic;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()));
    winrt::com_ptr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                              WICDecodeMetadataCacheOnDemand, dec.put())))
        return 1;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    dec->GetFrame(0, frame.put());
    UINT fw, fh;
    frame->GetSize(&fw, &fh);
    winrt::com_ptr<IWICFormatConverter> conv;
    wic->CreateFormatConverter(conv.put());
    conv->Initialize(frame.get(), GUID_WICPixelFormat24bppRGB, WICBitmapDitherTypeNone, nullptr, 0,
                     WICBitmapPaletteTypeCustom);
    std::vector<uint8_t> rgb(size_t(fw) * fh * 3);
    conv->CopyPixels(nullptr, fw * 3, UINT(rgb.size()), rgb.data());
    wprintf(L"image %ux%u (pattern %dx%d)\n", fw, fh, w, h);
    if (int(fw) != w || int(fh) != h) return 2;

    auto sample = [&](int cx, int cy, int& r, int& g, int& b) {
        long s[3] = {};
        for (int y = cy - 4; y < cy + 4; ++y)
            for (int x = cx - 4; x < cx + 4; ++x)
                for (int c = 0; c < 3; ++c) s[c] += rgb[(size_t(y) * fw + x) * 3 + c];
        r = int(s[0] / 64), g = int(s[1] / 64), b = int(s[2] / 64);
    };
    const wchar_t* names[4] = {L"ramp", L"SDR greys", L"RGB 50/200/800", L"2020 RGB, W1000, W300, K"};
    for (int band = 0; band < 4; ++band) {
        int cy = h * band / 4 + h / 8;
        wprintf(L"%s:\n", names[band]);
        if (band == 0) {
            for (float nits : {0.5f, 5.0f, 50.0f, 150.0f, 240.0f, 300.0f, 600.0f, 999.0f}) {
                int x = int(std::log10(nits / 0.1f) / 4.0f * (w - 1));
                int r, g, b;
                sample(std::min(std::max(x, 4), w - 5), cy, r, g, b);
                float sdr = LinearToSrgb(nits / white) * 255;
                wprintf(L"  %6.1f nits -> %3d (SDR inverse would be %3.0f)\n", nits, g, sdr);
            }
        } else {
            auto patches = Band(band, white);
            for (size_t i = 0; i < patches.size(); ++i) {
                int cx = int((i + 0.5) * w / patches.size());
                int r, g, b;
                sample(cx, cy, r, g, b);
                wprintf(L"  patch %zu -> %3d %3d %3d\n", i, r, g, b);
            }
        }
    }
    return 0;
}

// Loads a .jxr (scRGB FP16) and reports its HDR statistics.
int Analyze(const wchar_t* path, float white) {
    winrt::com_ptr<IWICImagingFactory> wic;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()));
    winrt::com_ptr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                              WICDecodeMetadataCacheOnDemand, dec.put())))
        return 1;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    dec->GetFrame(0, frame.put());
    UINT w, h;
    frame->GetSize(&w, &h);
    winrt::com_ptr<IWICFormatConverter> conv;
    wic->CreateFormatConverter(conv.put());
    if (FAILED(conv->Initialize(frame.get(), GUID_WICPixelFormat128bppRGBAFloat,
                                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return 2;
    ImageF img;
    img.w = int(w);
    img.h = int(h);
    img.px.resize(size_t(w) * h * 4);
    conv->CopyPixels(nullptr, w * 16, UINT(img.px.size() * 4), reinterpret_cast<BYTE*>(img.px.data()));
    size_t above = 0, neg = 0;
    float mx = 0;
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        float* p = &img.px[i * 4];
        float m = std::max({p[0], p[1], p[2]}) * 80.0f;
        mx = std::max(mx, m);
        if (m > white * 1.03f) ++above;
        if (std::min({p[0], p[1], p[2]}) < -0.001f) ++neg;
    }
    ToneMapOptions opt;
    opt.sdrWhiteNits = white;
    for (float pct : {0.5f, 0.9f, 0.99f, 0.999f}) {
        opt.peakPercentile = pct;
        wprintf(L"p%.1f %.1f nits\n", pct * 100, EstimatePeakNits(img, opt));
    }
    wprintf(L"%ux%u max %.1f nits, above SDR white %.3f%%, out of BT.709 %.3f%%\n", w, h, mx,
            100.0 * above / (double(w) * h), 100.0 * neg / (double(w) * h));
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    if (argc >= 2 && !wcscmp(argv[1], L"--list")) return List();
    if (argc >= 4 && !wcscmp(argv[1], L"--hdr")) return SetHdr(_wtoi(argv[2]), argv[3][1] == L'n');
    if (argc >= 6 && !wcscmp(argv[1], L"--check"))
        return Check(argv[2], _wtoi(argv[3]), _wtoi(argv[4]), float(_wtof(argv[5])));
    if (argc >= 4 && !wcscmp(argv[1], L"--analyze")) return Analyze(argv[2], float(_wtof(argv[3])));
    if (argc >= 2) return Show(_wtoi(argv[1]));
    return 1;
}
