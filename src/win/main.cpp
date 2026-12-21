// MistyShot: tray app that takes HDR-correct screenshots on Windows.
//   PrtSc       -> the window in focus (e.g. a borderless game)
//   Ctrl+PrtSc  -> freeze the screen and pick a rectangle or a window
// Both configurable in %APPDATA%\MistyShot\settings.ini.

#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwctype>
#include <string>
#include <vector>

#include "../core/tonemap.h"
#include "capture.h"
#include "overlay.h"
#include "resource.h"
#include "elevation.h"
#include "save.h"

using namespace misty;

#ifndef MISTY_VERSION_STR
#define MISTY_VERSION_STR "dev"
#endif
#define MISTY_WIDEN2(x) L##x
#define MISTY_WIDEN(x) MISTY_WIDEN2(x)
#define MISTY_VERSION_W MISTY_WIDEN(MISTY_VERSION_STR)

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr int kHotWindow = 1, kHotRegion = 2;
enum Cmd : UINT {
    kCmdWindow = 100,
    kCmdRegion,
    kCmdClipboard,
    kCmdPng16,
    kCmdJxr,
    kCmdAutostart,
    kCmdOpenFolder,
    kCmdQuit,
    kCmdExposure0 = 200,  // + index into kExposures
};

struct Exposure {
    float value;
    const wchar_t* label;
};
constexpr Exposure kExposures[] = {
    {0.8f, L"Mais escuro"},
    {1.0f, L"Padrão"},
    {1.25f, L"Mais claro"},
    {1.6f, L"Bem mais claro"},
};

struct Settings {
    std::wstring folder;
    bool clipboard = true;
    bool png16 = false;
    bool jxr = false;
    bool autostart = true;
    float exposure = 1.0f;
    std::wstring hotkeyWindow = L"PrtSc";
    std::wstring hotkeyRegion = L"Ctrl+PrtSc";
};

HINSTANCE g_inst;
HWND g_hwnd;
NOTIFYICONDATAW g_nid{};
Settings g_settings;
std::wstring g_lastFile;
UINT g_taskbarCreated;
bool g_busy = false;

// ---------------------------------------------------------------- settings

std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p))) s = p;
    CoTaskMemFree(p);
    return s;
}

std::wstring IniPath() {
    std::wstring dir = KnownFolder(FOLDERID_RoamingAppData) + L"\\MistyShot";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\settings.ini";
}

void LoadSettings() {
    std::wstring ini = IniPath();
    wchar_t buf[MAX_PATH * 2];
    GetPrivateProfileStringW(L"MistyShot", L"folder", L"", buf, ARRAYSIZE(buf), ini.c_str());
    g_settings.folder = buf[0] ? buf : KnownFolder(FOLDERID_Pictures) + L"\\MistyShot";
    auto b = [&](const wchar_t* k, bool def) {
        return GetPrivateProfileIntW(L"MistyShot", k, def ? 1 : 0, ini.c_str()) != 0;
    };
    g_settings.clipboard = b(L"clipboard", true);
    g_settings.png16 = b(L"png16", false);
    g_settings.jxr = b(L"jxr", false);
    g_settings.autostart = b(L"autostart", true);
    GetPrivateProfileStringW(L"MistyShot", L"exposure", L"1.0", buf, ARRAYSIZE(buf), ini.c_str());
    g_settings.exposure = std::clamp(float(_wtof(buf)), 0.25f, 4.0f);
    GetPrivateProfileStringW(L"MistyShot", L"hotkeyWindow", L"PrtSc", buf, ARRAYSIZE(buf),
                             ini.c_str());
    g_settings.hotkeyWindow = buf;
    GetPrivateProfileStringW(L"MistyShot", L"hotkeyRegion", L"Ctrl+PrtSc", buf, ARRAYSIZE(buf),
                             ini.c_str());
    g_settings.hotkeyRegion = buf;
}

void SaveSettings() {
    std::wstring ini = IniPath();
    auto w = [&](const wchar_t* k, const std::wstring& v) {
        WritePrivateProfileStringW(L"MistyShot", k, v.c_str(), ini.c_str());
    };
    w(L"folder", g_settings.folder);
    w(L"clipboard", g_settings.clipboard ? L"1" : L"0");
    w(L"png16", g_settings.png16 ? L"1" : L"0");
    w(L"jxr", g_settings.jxr ? L"1" : L"0");
    w(L"autostart", g_settings.autostart ? L"1" : L"0");
    wchar_t e[32];
    swprintf_s(e, L"%.2f", g_settings.exposure);
    w(L"exposure", e);
    w(L"hotkeyWindow", g_settings.hotkeyWindow);
    w(L"hotkeyRegion", g_settings.hotkeyRegion);
}


// ---------------------------------------------------------------- tray

void Log(const std::wstring& line) {
    std::wstring path = KnownFolder(FOLDERID_RoamingAppData) + L"\\MistyShot\\log.txt";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 1 << 20)
        DeleteFileW(path.c_str());  // keep it small
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"a, ccs=UTF-8") || !f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fwprintf(f, L"%04d-%02d-%02d %02d:%02d:%02d %s\n", t.wYear, t.wMonth, t.wDay, t.wHour,
             t.wMinute, t.wSecond, line.c_str());
    fclose(f);
}

void Notify(const std::wstring& title, const std::wstring& text, bool error = false) {
    Log((error ? L"ERRO " : L"") + title + L": " + text);
    g_nid.uFlags = NIF_INFO;
    wcsncpy_s(g_nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(g_nid.szInfo, text.c_str(), _TRUNCATE);
    g_nid.dwInfoFlags = (error ? NIIF_ERROR : NIIF_NONE) | NIIF_NOSOUND;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void AddTrayIcon() {
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP));
    wcsncpy_s(g_nid.szTip, (L"MistyShot · " + g_settings.hotkeyWindow + L": janela · " +
                            g_settings.hotkeyRegion + L": região").c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    g_nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
}

void ShowMenu() {
    HMENU m = CreatePopupMenu();
    auto check = [](bool b) { return UINT(b ? MF_CHECKED : MF_UNCHECKED); };
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"MistyShot " MISTY_VERSION_W);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdWindow, (L"Capturar janela\t" + g_settings.hotkeyWindow).c_str());
    AppendMenuW(m, MF_STRING, kCmdRegion, (L"Capturar região\t" + g_settings.hotkeyRegion).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | check(g_settings.clipboard), kCmdClipboard,
                L"Copiar para a área de transferência");
    AppendMenuW(m, MF_STRING | check(g_settings.png16), kCmdPng16, L"PNG 16 bits");
    AppendMenuW(m, MF_STRING | check(g_settings.jxr), kCmdJxr,
                L"Guardar também o original HDR (.jxr)");
    HMENU exp = CreatePopupMenu();
    for (UINT i = 0; i < ARRAYSIZE(kExposures); ++i)
        AppendMenuW(exp,
                    MF_STRING | (std::fabs(kExposures[i].value - g_settings.exposure) < 0.01f
                                     ? MF_CHECKED
                                     : 0),
                    kCmdExposure0 + i, kExposures[i].label);
    AppendMenuW(m, MF_POPUP, UINT_PTR(exp), L"Brilho da conversão HDR");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | check(g_settings.autostart), kCmdAutostart,
                L"Iniciar com o Windows");
    AppendMenuW(m, MF_STRING, kCmdOpenFolder, L"Abrir pasta das capturas");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdQuit, L"Sair");

    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
}

// ---------------------------------------------------------------- capture

std::wstring SafeName(std::wstring s) {
    for (auto& c : s)
        if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L' ';
    while (!s.empty() && (s.back() == L' ' || s.back() == L'.')) s.pop_back();
    while (!s.empty() && s.front() == L' ') s.erase(0, 1);
    if (s.size() > 60) s.resize(60);
    return s.empty() ? L"MistyShot" : s;
}

std::wstring WindowTitle(HWND hwnd) {
    wchar_t t[256] = {};
    if (hwnd) GetWindowTextW(hwnd, t, ARRAYSIZE(t));
    return t;
}

bool IsShellWindow(HWND hwnd) {
    if (!hwnd || hwnd == GetShellWindow()) return true;
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    return !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") ||
           !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
}

std::wstring Timestamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t b[64];
    swprintf_s(b, L"%04d-%02d-%02d %02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour,
               t.wMinute, t.wSecond);
    return b;
}

ToneMapOptions OptionsFor(const DisplayInfo& di) {
    ToneMapOptions o;
    o.sdrWhiteNits = di.hdr ? di.sdrWhiteNits : 80.0f;
    o.exposure = g_settings.exposure;
    return o;
}

// Peak used by the curve: measured from the image, but never above what the
// monitor can show: anything brighter was clipped on screen anyway, and a
// higher peak would darken the whole picture for no visible gain.
float PeakFor(const ImageF& img, const ToneMapOptions& o, const DisplayInfo& di) {
    float p = EstimatePeakNits(img, o);
    if (di.hdr && di.maxNits > 0) p = std::min(p, std::max(di.maxNits, o.sdrWhiteNits));
    return p;
}

void SaveCapture(const ImageF& img, const DisplayInfo& di, const std::wstring& name) {
    ToneMapOptions opt = OptionsFor(di);
    float peak = PeakFor(img, opt, di);
    bool hdr = Tonemapper(opt, peak).IsHdr();

    std::vector<uint8_t> bgra, png;
    ToSrgb8(img, opt, peak, bgra);
    bool encoded;
    if (g_settings.png16) {
        std::vector<uint16_t> rgb16;
        ToSrgb16(img, opt, peak, rgb16);
        encoded = EncodePng16(rgb16, img.w, img.h, png);
    } else {
        encoded = EncodePng8(bgra, img.w, img.h, png);
    }
    if (!encoded) {
        Notify(L"MistyShot", L"Falha ao gerar o PNG.", true);
        return;
    }

    SHCreateDirectoryExW(nullptr, g_settings.folder.c_str(), nullptr);
    std::wstring base = g_settings.folder + L"\\" + SafeName(name) + L" " + Timestamp();
    std::wstring path = base + L".png";
    for (int i = 2; GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; ++i) {
        base = g_settings.folder + L"\\" + SafeName(name) + L" " + Timestamp() + L" (" +
               std::to_wstring(i) + L")";
        path = base + L".png";
    }
    if (!WriteFileBytes(path, png)) {
        Notify(L"MistyShot", L"Não consegui salvar em " + g_settings.folder, true);
        return;
    }
    if (g_settings.jxr && di.hdr) SaveJxr(base + L".jxr", img);
    if (g_settings.clipboard) CopyToClipboard(g_hwnd, bgra, img.w, img.h, png);
    g_lastFile = path;

    wchar_t detail[160];
    if (hdr)
        swprintf_s(detail, L"%d × %d · HDR → SDR (pico %.0f nits)", img.w, img.h, peak);
    else
        swprintf_s(detail, L"%d × %d · SDR, sem conversão", img.w, img.h);
    std::wstring file = path.substr(path.find_last_of(L'\\') + 1);
    Notify(file, std::wstring(detail) +
                     (g_settings.clipboard ? L"\nCopiado. Clique para abrir." : L"\nClique para abrir."));
}

void CaptureFocusedWindow() {
    HWND fg = GetForegroundWindow();
    std::wstring err;
    ImageF img;
    HMONITOR mon;
    std::wstring name;
    if (IsShellWindow(fg)) {
        POINT p;
        GetCursorPos(&p);
        mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
        name = L"Tela";
        if (!CaptureMonitor(mon, img, err)) return Notify(L"MistyShot", err, true);
    } else {
        mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        name = WindowTitle(fg);
        if (!CaptureWindow(fg, img, err)) {
            // Windows may refuse to capture some windows directly (e.g. ones
            // running as administrator): cut the window out of its monitor.
            Log(L"captura da janela falhou (" + err + L"), recortando do monitor");
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfoW(mon, &mi);
            RECT wr, clip;
            if (FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &wr, sizeof(wr))))
                GetWindowRect(fg, &wr);
            ImageF full;
            if (!CaptureMonitor(mon, full, err)) return Notify(L"MistyShot", err, true);
            if (!IntersectRect(&clip, &wr, &mi.rcMonitor)) clip = mi.rcMonitor;
            OffsetRect(&clip, -mi.rcMonitor.left, -mi.rcMonitor.top);
            img = full.Crop(clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top);
        }
    }
    SaveCapture(img, QueryDisplay(mon), name);
}

void CaptureRegion() {
    HWND fg = GetForegroundWindow();
    POINT p;
    GetCursorPos(&p);
    HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    auto windows = WindowsOnMonitor(mi.rcMonitor);  // before our overlay exists

    std::wstring err;
    ImageF img;
    if (!CaptureMonitor(mon, img, err)) return Notify(L"MistyShot", err, true);
    DisplayInfo di = QueryDisplay(mon);

    // Preview is the whole monitor converted; the final file is converted
    // again from the crop, so its curve adapts to just what was selected.
    ToneMapOptions opt = OptionsFor(di);
    std::vector<uint8_t> preview;
    ToSrgb8(img, opt, PeakFor(img, opt, di), preview);

    int mw = mi.rcMonitor.right - mi.rcMonitor.left, mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    if (img.w != mw || img.h != mh) {
        // Shouldn't happen with per-monitor DPI awareness; scale windows if it does.
        for (auto& r : windows) {
            r.left = r.left * img.w / mw;
            r.right = r.right * img.w / mw;
            r.top = r.top * img.h / mh;
            r.bottom = r.bottom * img.h / mh;
        }
    }
    RECT sel;
    if (!SelectRegion(mi.rcMonitor, preview, img.w, img.h, windows, sel)) return;
    ImageF crop = img.Crop(sel.left, sel.top, sel.right - sel.left, sel.bottom - sel.top);
    std::wstring name = IsShellWindow(fg) ? L"Região" : WindowTitle(fg);
    SaveCapture(crop, di, name);
}

void Run(void (*fn)()) {
    if (g_busy) return;
    g_busy = true;
    fn();
    g_busy = false;
}

// ---------------------------------------------------------------- keys

struct Hotkey {
    UINT mods = 0, vk = 0;
};

// "Ctrl+Shift+P", "Alt+F12", "Ctrl+PrtSc"... Returns false if unparseable.
bool ParseHotkey(const std::wstring& text, Hotkey& hk) {
    hk = {};
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(L'+', start);
        if (end == std::wstring::npos) end = text.size();
        std::wstring t = text.substr(start, end - start);
        t.erase(0, t.find_first_not_of(L' '));
        t.erase(t.find_last_not_of(L' ') + 1);
        for (auto& c : t) c = wchar_t(towupper(c));
        if (t == L"CTRL" || t == L"CONTROL") hk.mods |= MOD_CONTROL;
        else if (t == L"SHIFT") hk.mods |= MOD_SHIFT;
        else if (t == L"ALT") hk.mods |= MOD_ALT;
        else if (t == L"WIN") hk.mods |= MOD_WIN;
        else if (t.size() == 1 && iswalnum(t[0])) hk.vk = t[0];
        else if (t.size() >= 2 && t.size() <= 3 && t[0] == L'F' && _wtoi(t.c_str() + 1) >= 1 &&
                 _wtoi(t.c_str() + 1) <= 24)
            hk.vk = VK_F1 + UINT(_wtoi(t.c_str() + 1)) - 1;
        else if (t == L"PRTSC" || t == L"PRINTSCREEN") hk.vk = VK_SNAPSHOT;
        else return false;
        start = end + 1;
    }
    return hk.vk != 0;
}

// PrintScreen bindings go through a low-level keyboard hook instead of
// RegisterHotKey: Windows 11 hands PrtSc to the Snipping Tool before any
// registered hotkey sees it. The hook swallows only the exact combinations
// bound here (Alt/Win+PrtSc etc. still reach Windows) and fires on key-up,
// the event Windows reliably delivers for PrtSc. It runs on its own thread,
// so a capture in progress never delays the keyboard in a game.
constexpr UINT WM_PRTKEY = WM_APP + 3;  // hook -> main: wParam up, lParam binding
std::atomic<UINT> g_prtMods[2] = {~0u, ~0u};  // [window, region]; ~0 = unbound

UINT HeldMods() {
    auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    UINT m = 0;
    if (held(VK_CONTROL)) m |= MOD_CONTROL;
    if (held(VK_SHIFT)) m |= MOD_SHIFT;
    if (held(VK_MENU)) m |= MOD_ALT;
    if (held(VK_LWIN) || held(VK_RWIN)) m |= MOD_WIN;
    return m;
}

LRESULT CALLBACK KeyHook(int code, WPARAM wp, LPARAM lp) {
    static int pressed = -1;  // binding matched on key-down, until key-up
    if (code == HC_ACTION &&
        reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp)->vkCode == VK_SNAPSHOT) {
        bool up = wp == WM_KEYUP || wp == WM_SYSKEYUP;
        int which = pressed;
        if (which < 0) {
            UINT mods = HeldMods();
            for (int i = 0; i < 2; ++i)
                if (g_prtMods[i] == mods) which = i;
        }
        if (which >= 0) {
            PostMessageW(g_hwnd, WM_PRTKEY, up, which);
            pressed = up ? -1 : which;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

DWORD WINAPI HookThread(void*) {
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, GetModuleHandleW(nullptr), 0);
    if (!hook) {
        PostMessageW(g_hwnd, WM_PRTKEY, 2, LPARAM(GetLastError()));  // 2 = hook failed
        return 1;
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    }
    UnhookWindowsHookEx(hook);
    return 0;
}

DWORD g_hookThreadId = 0;
HANDLE g_hookThread = nullptr;

void RegisterHotkeys() {
    UnregisterHotKey(g_hwnd, kHotWindow);
    UnregisterHotKey(g_hwnd, kHotRegion);
    std::wstring failed;
    bool needHook = false;
    int index = 0;
    for (auto [id, text] : {std::pair{kHotWindow, g_settings.hotkeyWindow},
                            std::pair{kHotRegion, g_settings.hotkeyRegion}}) {
        int i = index++;
        g_prtMods[i] = ~0u;
        Hotkey hk;
        if (!ParseHotkey(text, hk)) {
            failed += L" " + text + L" (inválido)";
            continue;
        }
        if (hk.vk == VK_SNAPSHOT) {
            g_prtMods[i] = hk.mods;
            needHook = true;
        } else if (!RegisterHotKey(g_hwnd, id, hk.mods | MOD_NOREPEAT, hk.vk)) {
            failed += L" " + text + L" (ocupado: " + std::to_wstring(GetLastError()) + L")";
        }
    }
    if (needHook && !g_hookThread)
        g_hookThread = CreateThread(nullptr, 0, HookThread, nullptr, 0, &g_hookThreadId);
    if (!failed.empty())
        Notify(L"MistyShot: atalho não registrado",
               L"Falhou:" + failed + L". Troque em settings.ini ou use o menu do ícone.", true);
    else
        Notify(L"MistyShot rodando",
               g_settings.hotkeyWindow + L": janela em foco · " + g_settings.hotkeyRegion + L": região");
}

// ---------------------------------------------------------------- window

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreated && g_taskbarCreated) {
        AddTrayIcon();
        return 0;
    }
    switch (msg) {
        case WM_PRTKEY:
            if (wp == 2) {
                Notify(L"MistyShot", L"Não consegui instalar o atalho do PrintScreen (" +
                                         std::to_wstring(lp) + L"). Use o menu do ícone.",
                       true);
                return 0;
            }
            Log(std::wstring(L"PrtSc ") + (wp ? L"solta" : L"apertada") + L", atalho " +
                std::to_wstring(lp + 1));
            if (wp) PostMessageW(hwnd, WM_HOTKEY, lp == 0 ? kHotWindow : kHotRegion, 0);
            return 0;
        case WM_HOTKEY:
            Log(L"atalho " + std::to_wstring(wp));
            if (wp == kHotWindow) Run(CaptureFocusedWindow);
            if (wp == kHotRegion) Run(CaptureRegion);
            return 0;
        case WM_TRAY:
            switch (LOWORD(lp)) {
                case WM_CONTEXTMENU:
                case WM_RBUTTONUP:
                    ShowMenu();
                    break;
                case WM_LBUTTONDBLCLK:
                    Run(CaptureRegion);
                    break;
                case NIN_BALLOONUSERCLICK:
                    if (!g_lastFile.empty()) ShellOpen(g_lastFile);
                    break;
            }
            return 0;
        case WM_COMMAND: {
            UINT id = LOWORD(wp);
            if (id >= kCmdExposure0 && id < kCmdExposure0 + ARRAYSIZE(kExposures)) {
                g_settings.exposure = kExposures[id - kCmdExposure0].value;
                SaveSettings();
                return 0;
            }
            switch (id) {
                case kCmdWindow:
                    Run(CaptureFocusedWindow);
                    break;
                case kCmdRegion:
                    Run(CaptureRegion);
                    break;
                case kCmdClipboard:
                    g_settings.clipboard = !g_settings.clipboard;
                    SaveSettings();
                    break;
                case kCmdPng16:
                    g_settings.png16 = !g_settings.png16;
                    SaveSettings();
                    break;
                case kCmdJxr:
                    g_settings.jxr = !g_settings.jxr;
                    SaveSettings();
                    break;
                case kCmdAutostart:
                    if (InstallTask(!g_settings.autostart)) {
                        g_settings.autostart = !g_settings.autostart;
                        SaveSettings();
                    } else {
                        Notify(L"MistyShot",
                               L"Não consegui mudar a inicialização com o Windows "
                               L"(reinstale o MistyShot).",
                               true);
                    }
                    break;
                case kCmdOpenFolder:
                    SHCreateDirectoryExW(nullptr, g_settings.folder.c_str(), nullptr);
                    ShellOpen(g_settings.folder);
                    break;
                case kCmdQuit:
                    DestroyWindow(hwnd);
                    break;
            }
            return 0;
        }
        case WM_ENDSESSION:  // logoff, or an installer closing us
            if (wp) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

// `mistyshot --shot <file.png>`: capture the primary monitor without UI
// and write a report next to it (file.png.txt). For testing.
int ShotCommand(const std::wstring& path) {
    HMONITOR mon = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    std::wstring err;
    ImageF img;
    FILE* log = nullptr;
    _wfopen_s(&log, (path + L".txt").c_str(), L"w, ccs=UTF-8");
    if (!log) return 3;
    if (!CaptureMonitor(mon, img, err)) {
        fwprintf(log, L"capture failed: %s\n", err.c_str());
        fclose(log);
        return 1;
    }
    DisplayInfo di = QueryDisplay(mon);
    ToneMapOptions opt = OptionsFor(di);
    float measured = EstimatePeakNits(img, opt);
    float peak = PeakFor(img, opt, di);
    std::vector<uint8_t> bgra, png;
    ToSrgb8(img, opt, peak, bgra);
    bool ok = EncodePng8(bgra, img.w, img.h, png) && WriteFileBytes(path, png);
    if (di.hdr) SaveJxr(path + L".jxr", img);
    fwprintf(log, L"size %dx%d hdr %d sdrWhite %.1f maxNits %.1f measuredPeak %.1f usedPeak %.1f tonemapped %d saved %d\n",
             img.w, img.h, di.hdr, di.sdrWhiteNits, di.maxNits, measured, peak,
             Tonemapper(opt, peak).IsHdr(), ok);
    fclose(log);
    return ok ? 0 : 2;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc == 3 && !wcscmp(argv[1], L"--shot")) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        g_settings.exposure = 1.0f;
        return ShotCommand(argv[2]);
    }
    // From the installer (elevated): `--install-task 1|0`, `--remove-task`.
    if (argc == 3 && !wcscmp(argv[1], L"--install-task")) {
        LoadSettings();
        g_settings.autostart = argv[2][0] == L'1';
        SaveSettings();
        return InstallTask(g_settings.autostart) ? 0 : 1;
    }
    if (argc == 2 && !wcscmp(argv[1], L"--remove-task")) return RemoveTask() ? 0 : 1;

    // Started unelevated (Start menu, double click): hand over to the
    // elevated instance. `--elevated` marks a start that already went
    // through that, so an account without admin rights runs as is, no loop.
    bool handedOver = argc >= 2 && !wcscmp(argv[1], L"--elevated");
    if (!IsElevated() && !handedOver && RelaunchElevated()) return 0;

    HANDLE single = CreateMutexW(nullptr, TRUE, L"MistyShot.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"O MistyShot já está rodando (ícone na bandeja).", L"MistyShot",
                    MB_ICONINFORMATION);
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    g_inst = inst;
    LoadSettings();

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"MistyShotTray";
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"MistyShot", 0, 0, 0, 0, 0, nullptr, nullptr,
                             inst, nullptr);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    // Elevated: let Explorer (not elevated) reach us for tray clicks.
    ChangeWindowMessageFilterEx(g_hwnd, WM_TRAY, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_hwnd, g_taskbarCreated, MSGFLT_ALLOW, nullptr);
    AddTrayIcon();
    Log(IsElevated() ? L"rodando como administrador"
                     : L"rodando sem administrador: o PrtSc não funciona em jogos elevados");

    RegisterHotkeys();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_hookThread) {
        PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0);
        WaitForSingleObject(g_hookThread, 1000);
        CloseHandle(g_hookThread);
    }
    CloseHandle(single);
    return 0;
}
