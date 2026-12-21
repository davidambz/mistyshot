#include "elevation.h"

// WIN32_LEAN_AND_MEAN leaves out the OLE headers exdisp.h builds on.
#include <ole2.h>
#include <docobj.h>
#include <exdisp.h>
#include <shellapi.h>
#include <shldisp.h>
#include <shlobj.h>
#include <shlwapi.h>
#define SECURITY_WIN32
#include <security.h>
#include <winrt/base.h>

namespace misty {

namespace {

constexpr wchar_t kTask[] = L"MistyShot";

std::wstring ExePath() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return exe;
}

// Runs a command line hidden and returns its exit code (-1 if it didn't run).
int RunHidden(std::wstring cmd) {
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &si, &pi))
        return -1;
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = DWORD(-1);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return int(code);
}

std::wstring Schtasks() {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    return L"\"" + std::wstring(sys) + L"\\schtasks.exe\"";
}

std::wstring XmlEscape(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        switch (c) {
            case L'&': o += L"&amp;"; break;
            case L'<': o += L"&lt;"; break;
            case L'>': o += L"&gt;"; break;
            case L'"': o += L"&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

std::wstring CurrentUser() {
    wchar_t name[512];
    ULONG n = ARRAYSIZE(name);
    if (GetUserNameExW(NameSamCompatible, name, &n)) return name;
    DWORD m = ARRAYSIZE(name);
    GetUserNameW(name, &m);
    return name;
}

// Raymond Chen's "ShellExecute as the desktop's user": ask the Explorer that
// owns the desktop to run it, so it doesn't inherit our elevation.
bool ShellOpenViaDesktop(const std::wstring& path) {
    try {
        auto windows =
            winrt::create_instance<IShellWindows>(CLSID_ShellWindows, CLSCTX_LOCAL_SERVER);
        VARIANT loc{};
        loc.vt = VT_I4;
        loc.lVal = CSIDL_DESKTOP;
        VARIANT empty{};
        long hwnd = 0;
        winrt::com_ptr<IDispatch> disp;
        if (windows->FindWindowSW(&loc, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH,
                                  disp.put()) != S_OK)
            return false;
        winrt::com_ptr<IShellBrowser> browser;
        winrt::check_hresult(disp.as<IServiceProvider>()->QueryService(
            SID_STopLevelBrowser, IID_PPV_ARGS(browser.put())));
        winrt::com_ptr<IShellView> view;
        winrt::check_hresult(browser->QueryActiveShellView(view.put()));
        winrt::com_ptr<IDispatch> bg;
        winrt::check_hresult(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(bg.put())));
        winrt::com_ptr<IDispatch> app;
        winrt::check_hresult(bg.as<IShellFolderViewDual>()->get_Application(app.put()));
        BSTR file = SysAllocString(path.c_str());
        VARIANT none{};
        HRESULT hr = app.as<IShellDispatch2>()->ShellExecute(file, none, none, none, none);
        SysFreeString(file);
        return SUCCEEDED(hr);
    } catch (...) {
        return false;
    }
}

}  // namespace

bool IsElevated() {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

bool RelaunchElevated() {
    if (RunHidden(Schtasks() + L" /Query /TN " + kTask) == 0 &&
        RunHidden(Schtasks() + L" /Run /TN " + kTask) == 0)
        return true;
    // No task (e.g. a copy run from a build folder): ask with UAC.
    std::wstring exe = ExePath();
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = L"--elevated";
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

bool InstallTask(bool autostart) {
    std::wstring user = XmlEscape(CurrentUser());
    std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <RegistrationInfo><Description>MistyShot: screenshots HDR para SDR. Roda como "
        L"administrador para o PrtSc funcionar em jogos elevados.</Description></RegistrationInfo>\r\n"
        L"  <Triggers><LogonTrigger><Enabled>" +
        std::wstring(autostart ? L"true" : L"false") + L"</Enabled><UserId>" + user +
        L"</UserId><Delay>PT3S</Delay></LogonTrigger></Triggers>\r\n"
        L"  <Principals><Principal id=\"Author\"><UserId>" + user +
        L"</UserId><LogonType>InteractiveToken</LogonType>"
        L"<RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowHardTerminate>true</AllowHardTerminate>\r\n"
        L"    <StartWhenAvailable>false</StartWhenAvailable>\r\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        L"    <IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd>"
        L"<RestartOnIdle>false</RestartOnIdle></IdleSettings>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <Hidden>false</Hidden>\r\n"
        L"    <RunOnlyIfIdle>false</RunOnlyIfIdle>\r\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        L"    <Priority>4</Priority>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\"><Exec><Command>\"" + XmlEscape(ExePath()) +
        L"\"</Command><Arguments>--elevated</Arguments></Exec></Actions>\r\n"
        L"</Task>\r\n";

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"mistyshot-task.xml";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w;
    const wchar_t bom = 0xFEFF;
    WriteFile(f, &bom, sizeof(bom), &w, nullptr);
    WriteFile(f, xml.data(), DWORD(xml.size() * sizeof(wchar_t)), &w, nullptr);
    CloseHandle(f);
    int r = RunHidden(Schtasks() + L" /Create /F /TN " + kTask + L" /XML \"" + path + L"\"");
    DeleteFileW(path.c_str());

    // 1.0.0 started from the Run key; the task replaces it.
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                      KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, L"MistyShot");
        RegCloseKey(key);
    }
    return r == 0;
}

bool RemoveTask() { return RunHidden(Schtasks() + L" /Delete /F /TN " + kTask) == 0; }

void ShellOpen(const std::wstring& path) {
    if (IsElevated() && ShellOpenViaDesktop(path)) return;
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

}  // namespace misty
