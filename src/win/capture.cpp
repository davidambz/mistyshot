#include "capture.h"

#include <d3d11.h>
#include <dxgi1_6.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>

#include <algorithm>
#include <vector>

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgd = winrt::Windows::Graphics::DirectX;

namespace misty {

// ---------------------------------------------------------------- display

static float QuerySdrWhite(HMONITOR mon) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return 80.0f;

    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS)
        return 80.0f;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(),
                           nullptr) != ERROR_SUCCESS)
        return 80.0f;

    for (UINT32 i = 0; i < np; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof(src);
        src.header.adapterId = paths[i].sourceInfo.adapterId;
        src.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;
        if (wcscmp(src.viewGdiDeviceName, mi.szDevice) != 0) continue;

        DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
        white.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
        white.header.size = sizeof(white);
        white.header.adapterId = paths[i].targetInfo.adapterId;
        white.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&white.header) != ERROR_SUCCESS) continue;
        // SDRWhiteLevel is in units of 80 nits / 1000.
        return float(white.SDRWhiteLevel) / 1000.0f * 80.0f;
    }
    return 80.0f;
}

DisplayInfo QueryDisplay(HMONITOR mon) {
    DisplayInfo info;
    winrt::com_ptr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) return info;
    winrt::com_ptr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, adapter.put()) != DXGI_ERROR_NOT_FOUND; ++a) {
        winrt::com_ptr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, output.put()) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC desc{};
            output->GetDesc(&desc);
            if (desc.Monitor == mon) {
                if (auto o6 = output.try_as<IDXGIOutput6>()) {
                    DXGI_OUTPUT_DESC1 d1{};
                    if (SUCCEEDED(o6->GetDesc1(&d1))) {
                        info.hdr = d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                        info.maxNits = d1.MaxLuminance;
                    }
                }
                if (info.hdr) info.sdrWhiteNits = QuerySdrWhite(mon);
                return info;
            }
            output = nullptr;
        }
        adapter = nullptr;
    }
    return info;
}

// ---------------------------------------------------------------- capture

namespace {

std::wstring HrText(const wchar_t* what, HRESULT hr) {
    wchar_t buf[128];
    swprintf_s(buf, L"%s (0x%08X)", what, unsigned(hr));
    return buf;
}

bool CaptureItem(const wgc::GraphicsCaptureItem& item, ImageF& out, std::wstring& err) {
    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<ID3D11DeviceContext> ctx;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                   D3D11_SDK_VERSION, d3d.put(), nullptr, ctx.put());
    if (FAILED(hr)) {
        err = HrText(L"Falha ao criar o dispositivo Direct3D", hr);
        return false;
    }
    winrt::com_ptr<::IInspectable> insp;
    hr = CreateDirect3D11DeviceFromDXGIDevice(d3d.as<IDXGIDevice>().get(), insp.put());
    if (FAILED(hr)) {
        err = HrText(L"Falha ao preparar a captura", hr);
        return false;
    }
    auto device = insp.as<wgd::Direct3D11::IDirect3DDevice>();

    auto pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
        device, wgd::DirectXPixelFormat::R16G16B16A16Float, 1, item.Size());
    auto session = pool.CreateCaptureSession(item);
    try {
        session.IsCursorCaptureEnabled(false);
    } catch (...) {
    }
    try {
        session.IsBorderRequired(false);  // no yellow frame (Windows 11)
    } catch (...) {
    }
    session.StartCapture();

    wgc::Direct3D11CaptureFrame frame{nullptr};
    for (int i = 0; i < 400 && !frame; ++i) {
        frame = pool.TryGetNextFrame();
        if (!frame) Sleep(5);
    }
    if (!frame) {
        session.Close();
        pool.Close();
        err = L"O Windows não entregou nenhum quadro (janela minimizada?)";
        return false;
    }

    auto access =
        frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    winrt::com_ptr<ID3D11Texture2D> tex;
    winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(tex.put())));

    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);
    auto content = frame.ContentSize();
    UINT w = std::min<UINT>(desc.Width, UINT(std::max(content.Width, 1)));
    UINT h = std::min<UINT>(desc.Height, UINT(std::max(content.Height, 1)));

    D3D11_TEXTURE2D_DESC sd = desc;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    winrt::com_ptr<ID3D11Texture2D> staging;
    hr = d3d->CreateTexture2D(&sd, nullptr, staging.put());
    if (FAILED(hr)) {
        err = HrText(L"Falha ao copiar o quadro", hr);
        return false;
    }
    ctx->CopyResource(staging.get(), tex.get());

    D3D11_MAPPED_SUBRESOURCE map{};
    hr = ctx->Map(staging.get(), 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr)) {
        err = HrText(L"Falha ao ler o quadro", hr);
        return false;
    }
    out.w = int(w);
    out.h = int(h);
    out.px.resize(size_t(w) * h * 4);
    for (UINT y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(map.pData) +
                                                      size_t(y) * map.RowPitch);
        float* dst = &out.px[size_t(y) * w * 4];
        for (UINT i = 0; i < w * 4; ++i) dst[i] = HalfToFloat(row[i]);
    }
    ctx->Unmap(staging.get(), 0);

    frame.Close();
    session.Close();
    pool.Close();
    return true;
}

auto ItemInterop() {
    return winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
}

}  // namespace

bool CaptureWindow(HWND hwnd, ImageF& out, std::wstring& err) {
    try {
        wgc::GraphicsCaptureItem item{nullptr};
        HRESULT hr = ItemInterop()->CreateForWindow(
            hwnd, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item));
        if (FAILED(hr)) {
            err = HrText(L"Não foi possível capturar essa janela", hr);
            return false;
        }
        return CaptureItem(item, out, err);
    } catch (const winrt::hresult_error& e) {
        err = std::wstring(L"Erro na captura: ") + e.message().c_str();
        return false;
    }
}

bool CaptureMonitor(HMONITOR mon, ImageF& out, std::wstring& err) {
    try {
        wgc::GraphicsCaptureItem item{nullptr};
        HRESULT hr = ItemInterop()->CreateForMonitor(
            mon, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item));
        if (FAILED(hr)) {
            err = HrText(L"Não foi possível capturar o monitor", hr);
            return false;
        }
        return CaptureItem(item, out, err);
    } catch (const winrt::hresult_error& e) {
        err = std::wstring(L"Erro na captura: ") + e.message().c_str();
        return false;
    }
}

}  // namespace misty
