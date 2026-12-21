#include "overlay.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>

namespace misty {

namespace {

constexpr wchar_t kClass[] = L"MistyShotOverlay";

struct State {
    int w = 0, h = 0;
    HDC brightDc = nullptr, dimDc = nullptr, backDc = nullptr;
    HBITMAP brightBmp = nullptr, dimBmp = nullptr, backBmp = nullptr;
    HGDIOBJ oldBright = nullptr, oldDim = nullptr, oldBack = nullptr;
    HFONT font = nullptr;
    const std::vector<RECT>* windows = nullptr;

    bool down = false, dragging = false;
    POINT start{}, cur{};
    int hover = -1;  // index into windows, -1 = none
    bool done = false, ok = false;
    RECT result{};
};

HBITMAP MakeDib(HDC ref, int w, int h, void** bits) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(ref, &bi, DIB_RGB_COLORS, bits, nullptr, 0);
}

RECT DragRect(const State& s) {
    RECT r{std::min(s.start.x, s.cur.x), std::min(s.start.y, s.cur.y),
           std::max(s.start.x, s.cur.x) + 1, std::max(s.start.y, s.cur.y) + 1};
    r.left = std::clamp<LONG>(r.left, 0, s.w);
    r.right = std::clamp<LONG>(r.right, 0, s.w);
    r.top = std::clamp<LONG>(r.top, 0, s.h);
    r.bottom = std::clamp<LONG>(r.bottom, 0, s.h);
    return r;
}

bool CurrentRect(const State& s, RECT& r) {
    if (s.dragging) {
        r = DragRect(s);
        return true;
    }
    if (s.hover >= 0) {
        r = (*s.windows)[size_t(s.hover)];
        return true;
    }
    return false;
}

int HitWindow(const State& s, POINT p) {
    for (size_t i = 0; i < s.windows->size(); ++i)
        if (PtInRect(&(*s.windows)[i], p)) return int(i);
    return -1;
}

void Paint(HWND hwnd, State& s) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    BitBlt(s.backDc, 0, 0, s.w, s.h, s.dimDc, 0, 0, SRCCOPY);

    RECT r;
    if (CurrentRect(s, r)) {
        BitBlt(s.backDc, r.left, r.top, r.right - r.left, r.bottom - r.top, s.brightDc, r.left,
               r.top, SRCCOPY);
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(170, 200, 255));
        HGDIOBJ op = SelectObject(s.backDc, pen);
        HGDIOBJ ob = SelectObject(s.backDc, GetStockObject(NULL_BRUSH));
        Rectangle(s.backDc, r.left, r.top, r.right, r.bottom);
        SelectObject(s.backDc, ob);
        SelectObject(s.backDc, op);
        DeleteObject(pen);

        wchar_t label[64];
        swprintf_s(label, L" %ld × %ld ", r.right - r.left, r.bottom - r.top);
        HGDIOBJ of = SelectObject(s.backDc, s.font);
        SetBkColor(s.backDc, RGB(20, 22, 30));
        SetTextColor(s.backDc, RGB(230, 235, 255));
        SetBkMode(s.backDc, OPAQUE);
        SIZE ts;
        GetTextExtentPoint32W(s.backDc, label, int(wcslen(label)), &ts);
        int ty = r.top - ts.cy - 6;
        if (ty < 0) ty = r.top + 6;
        TextOutW(s.backDc, r.left, ty, label, int(wcslen(label)));
        SelectObject(s.backDc, of);
    }
    BitBlt(dc, 0, 0, s.w, s.h, s.backDc, 0, 0, SRCCOPY);
    EndPaint(hwnd, &ps);
}

void Finish(HWND hwnd, State& s, bool ok, RECT r = {}) {
    s.ok = ok && r.right - r.left > 0 && r.bottom - r.top > 0;
    s.result = r;
    s.done = true;
    DestroyWindow(hwnd);
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* s = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(cs->lpCreateParams));
            break;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            Paint(hwnd, *s);
            return 0;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return TRUE;
        case WM_MOUSEMOVE: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            s->cur = p;
            if (s->down && !s->dragging &&
                (std::abs(p.x - s->start.x) > 3 || std::abs(p.y - s->start.y) > 3))
                s->dragging = true;
            if (!s->down) {
                int hit = HitWindow(*s, p);
                if (hit == s->hover) return 0;
                s->hover = hit;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDOWN:
            s->down = true;
            s->dragging = false;
            s->start = s->cur = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            SetCapture(hwnd);
            return 0;
        case WM_LBUTTONUP: {
            ReleaseCapture();
            if (!s->down) return 0;
            s->down = false;
            if (s->dragging) {
                Finish(hwnd, *s, true, DragRect(*s));
            } else {
                int hit = HitWindow(*s, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
                RECT r = hit >= 0 ? (*s->windows)[size_t(hit)] : RECT{0, 0, s->w, s->h};
                Finish(hwnd, *s, true, r);
            }
            return 0;
        }
        case WM_RBUTTONUP:
            Finish(hwnd, *s, false);
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) Finish(hwnd, *s, false);
            if (wp == VK_RETURN || wp == VK_SPACE) Finish(hwnd, *s, true, {0, 0, s->w, s->h});
            return 0;
        case WM_ACTIVATE:  // lost focus (alt-tab etc.): cancel
            if (LOWORD(wp) == WA_INACTIVE && !s->done) Finish(hwnd, *s, false);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

std::vector<RECT> WindowsOnMonitor(const RECT& monitor) {
    struct Ctx {
        RECT mon;
        std::vector<RECT> out;
    } ctx{monitor, {}};
    EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
            DWORD cloaked = 0;
            DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked) return TRUE;
            if (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
            if (GetWindowTextLengthW(hwnd) == 0) return TRUE;
            RECT r;
            if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
                GetWindowRect(hwnd, &r);
            RECT clip;
            if (!IntersectRect(&clip, &r, &c->mon)) return TRUE;
            OffsetRect(&clip, -c->mon.left, -c->mon.top);
            c->out.push_back(clip);
            return TRUE;
        },
        LPARAM(&ctx));
    return ctx.out;
}

bool SelectRegion(const RECT& monitor, const std::vector<uint8_t>& bgra, int w, int h,
                  const std::vector<RECT>& windows, RECT& sel) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.lpszClassName = kClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
        RegisterClassW(&wc);
        registered = true;
    }

    State s;
    s.w = w;
    s.h = h;
    s.windows = &windows;

    HDC screen = GetDC(nullptr);
    void* bits = nullptr;
    s.brightBmp = MakeDib(screen, w, h, &bits);
    if (!s.brightBmp) {
        ReleaseDC(nullptr, screen);
        return false;
    }
    memcpy(bits, bgra.data(), size_t(w) * h * 4);
    s.dimBmp = MakeDib(screen, w, h, &bits);
    auto* dim = static_cast<uint8_t*>(bits);
    for (size_t i = 0, n = size_t(w) * h * 4; i < n; ++i) dim[i] = uint8_t(bgra[i] * 2 / 5);
    s.backBmp = MakeDib(screen, w, h, &bits);
    s.brightDc = CreateCompatibleDC(screen);
    s.dimDc = CreateCompatibleDC(screen);
    s.backDc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    s.oldBright = SelectObject(s.brightDc, s.brightBmp);
    s.oldDim = SelectObject(s.dimDc, s.dimBmp);
    s.oldBack = SelectObject(s.backDc, s.backBmp);
    s.font = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                         CLEARTYPE_QUALITY, 0, L"Segoe UI");

    POINT cursor;
    GetCursorPos(&cursor);
    s.cur = {cursor.x - monitor.left, cursor.y - monitor.top};
    s.hover = HitWindow(s, s.cur);

    // The window covers the monitor exactly; the image is the monitor's
    // capture, so pixels map 1:1 (process is per-monitor DPI aware).
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"MistyShot", WS_POPUP,
                                monitor.left, monitor.top, monitor.right - monitor.left,
                                monitor.bottom - monitor.top, nullptr, nullptr, inst, &s);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    MSG msg;
    while (!s.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    SelectObject(s.brightDc, s.oldBright);
    SelectObject(s.dimDc, s.oldDim);
    SelectObject(s.backDc, s.oldBack);
    DeleteDC(s.brightDc);
    DeleteDC(s.dimDc);
    DeleteDC(s.backDc);
    DeleteObject(s.brightBmp);
    DeleteObject(s.dimBmp);
    DeleteObject(s.backBmp);
    DeleteObject(s.font);

    sel = s.result;
    return s.ok;
}

}  // namespace misty
