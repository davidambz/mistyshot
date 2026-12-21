#include "save.h"

#include <shlwapi.h>
#include <wincodec.h>
#include <winrt/base.h>

namespace misty {

namespace {

winrt::com_ptr<IWICImagingFactory> Wic() {
    winrt::com_ptr<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put()));
    return f;
}

// Encodes one frame into a memory stream and returns its bytes.
bool EncodeToMemory(const GUID& container, const GUID& format, int w, int h, UINT stride,
                    const void* pixels, bool srgbChunk, std::vector<uint8_t>& out) {
    auto wic = Wic();
    if (!wic) return false;
    winrt::com_ptr<IStream> stream;
    stream.attach(SHCreateMemStream(nullptr, 0));
    if (!stream) return false;

    winrt::com_ptr<IWICBitmapEncoder> enc;
    if (FAILED(wic->CreateEncoder(container, nullptr, enc.put()))) return false;
    if (FAILED(enc->Initialize(stream.get(), WICBitmapEncoderNoCache))) return false;
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    winrt::com_ptr<IPropertyBag2> props;
    if (FAILED(enc->CreateNewFrame(frame.put(), props.put()))) return false;
    if (FAILED(frame->Initialize(props.get()))) return false;
    if (FAILED(frame->SetSize(UINT(w), UINT(h)))) return false;
    GUID fmt = format;
    if (FAILED(frame->SetPixelFormat(&fmt)) || fmt != format) return false;

    if (srgbChunk) {  // best effort: tells viewers the pixels are sRGB
        winrt::com_ptr<IWICMetadataQueryWriter> meta;
        if (SUCCEEDED(frame->GetMetadataQueryWriter(meta.put()))) {
            PROPVARIANT v{};
            v.vt = VT_UI1;
            v.bVal = 0;  // perceptual
            meta->SetMetadataByName(L"/sRGB/RenderingIntent", &v);
        }
    }
    if (FAILED(frame->WritePixels(UINT(h), stride, stride * UINT(h),
                                  const_cast<BYTE*>(static_cast<const BYTE*>(pixels)))))
        return false;
    if (FAILED(frame->Commit()) || FAILED(enc->Commit())) return false;

    STATSTG st{};
    if (FAILED(stream->Stat(&st, STATFLAG_NONAME))) return false;
    out.resize(size_t(st.cbSize.QuadPart));
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG read = 0;
    return SUCCEEDED(stream->Read(out.data(), ULONG(out.size()), &read)) && read == out.size();
}

}  // namespace

bool EncodePng8(const std::vector<uint8_t>& bgra, int w, int h, std::vector<uint8_t>& png) {
    UINT stride = UINT(w) * 3;
    std::vector<uint8_t> bgr(size_t(stride) * h);
    for (size_t i = 0, n = size_t(w) * h; i < n; ++i) {
        bgr[i * 3 + 0] = bgra[i * 4 + 0];
        bgr[i * 3 + 1] = bgra[i * 4 + 1];
        bgr[i * 3 + 2] = bgra[i * 4 + 2];
    }
    return EncodeToMemory(GUID_ContainerFormatPng, GUID_WICPixelFormat24bppBGR, w, h, stride,
                          bgr.data(), true, png);
}

bool EncodePng16(const std::vector<uint16_t>& rgb, int w, int h, std::vector<uint8_t>& png) {
    return EncodeToMemory(GUID_ContainerFormatPng, GUID_WICPixelFormat48bppRGB, w, h,
                          UINT(w) * 6, rgb.data(), true, png);
}

bool SaveJxr(const std::wstring& path, const ImageF& img) {
    auto wic = Wic();
    if (!wic) return false;
    std::vector<uint16_t> half(img.px.size());
    for (size_t i = 0; i < half.size(); ++i) half[i] = FloatToHalf(img.px[i]);
    for (size_t i = 3; i < half.size(); i += 4) half[i] = 0x3c00;  // alpha 1.0

    winrt::com_ptr<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.put()))) return false;
    if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;
    winrt::com_ptr<IWICBitmapEncoder> enc;
    if (FAILED(wic->CreateEncoder(GUID_ContainerFormatWmp, nullptr, enc.put()))) return false;
    if (FAILED(enc->Initialize(stream.get(), WICBitmapEncoderNoCache))) return false;
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    winrt::com_ptr<IPropertyBag2> props;
    if (FAILED(enc->CreateNewFrame(frame.put(), props.put()))) return false;
    PROPBAG2 opt{};
    opt.pstrName = const_cast<LPOLESTR>(L"Lossless");
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = VARIANT_TRUE;
    props->Write(1, &opt, &v);
    if (FAILED(frame->Initialize(props.get()))) return false;
    if (FAILED(frame->SetSize(UINT(img.w), UINT(img.h)))) return false;
    GUID fmt = GUID_WICPixelFormat64bppRGBAHalf;
    if (FAILED(frame->SetPixelFormat(&fmt)) || fmt != GUID_WICPixelFormat64bppRGBAHalf)
        return false;
    UINT stride = UINT(img.w) * 8;
    if (FAILED(frame->WritePixels(UINT(img.h), stride, stride * UINT(img.h),
                                  reinterpret_cast<BYTE*>(half.data()))))
        return false;
    return SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

bool WriteFileBytes(const std::wstring& path, const std::vector<uint8_t>& bytes) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(f, bytes.data(), DWORD(bytes.size()), &written, nullptr);
    CloseHandle(f);
    return ok && written == bytes.size();
}

static HGLOBAL GlobalCopy(const void* data, size_t n) {
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!g) return nullptr;
    memcpy(GlobalLock(g), data, n);
    GlobalUnlock(g);
    return g;
}

bool CopyToClipboard(HWND owner, const std::vector<uint8_t>& bgra, int w, int h,
                     const std::vector<uint8_t>& png) {
    // 24-bit bottom-up DIB; rows padded to 4 bytes.
    size_t stride = (size_t(w) * 3 + 3) & ~size_t(3);
    std::vector<uint8_t> dib(sizeof(BITMAPINFOHEADER) + stride * h);
    auto* bih = reinterpret_cast<BITMAPINFOHEADER*>(dib.data());
    bih->biSize = sizeof(BITMAPINFOHEADER);
    bih->biWidth = w;
    bih->biHeight = h;
    bih->biPlanes = 1;
    bih->biBitCount = 24;
    bih->biCompression = BI_RGB;
    bih->biSizeImage = DWORD(stride * h);
    uint8_t* bits = dib.data() + sizeof(BITMAPINFOHEADER);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = &bgra[size_t(h - 1 - y) * w * 4];
        uint8_t* dst = bits + size_t(y) * stride;
        for (int x = 0; x < w; ++x) {
            dst[x * 3 + 0] = src[x * 4 + 0];
            dst[x * 3 + 1] = src[x * 4 + 1];
            dst[x * 3 + 2] = src[x * 4 + 2];
        }
    }

    for (int i = 0; i < 10 && !OpenClipboard(owner); ++i) Sleep(20);
    EmptyClipboard();
    bool ok = false;
    if (HGLOBAL g = GlobalCopy(dib.data(), dib.size()))
        ok = SetClipboardData(CF_DIB, g) != nullptr;
    if (!png.empty())
        if (HGLOBAL g = GlobalCopy(png.data(), png.size()))
            SetClipboardData(RegisterClipboardFormatW(L"PNG"), g);
    CloseClipboard();
    return ok;
}

}  // namespace misty
