// Windowed (no console) launcher for Explorer / Start Menu:
//   xell-terminal-gui.exe -> xell-terminal.exe
//   xell-ide.exe          -> xell-terminal.exe --ide
// CREATE_NO_WINDOW gives xell-terminal a hidden console, which the tools it
// runs (git, ...) inherit, so no console windows flash up.
#include <windows.h>
#include <string>

#ifndef XELL_LAUNCH_ARGS
#define XELL_LAUNCH_ARGS L""
#endif

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR userArgs, int)
{
    wchar_t self[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (n == 0 || n == MAX_PATH)
        return 1;
    std::wstring dir(self, n);
    dir.erase(dir.find_last_of(L"\\/") + 1);

    const std::wstring exe = dir + L"xell-terminal.exe";
    std::wstring cmd = L"\"" + exe + L"\" " XELL_LAUNCH_ARGS L" " + userArgs;

    // Started from a shortcut: the current folder is the install folder.
    // Open in the user's profile folder instead.
    std::wstring cwd;
    wchar_t home[MAX_PATH], here[MAX_PATH];
    const DWORD h = GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    const DWORD c = GetCurrentDirectoryW(MAX_PATH, here);
    if (h > 0 && h < MAX_PATH && c > 0 && c < MAX_PATH && std::wstring(here) + L"\\" == dir)
        cwd = home;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, cwd.empty() ? nullptr : cwd.c_str(), &si, &pi))
    {
        MessageBoxW(nullptr, L"Could not start xell-terminal.exe.", L"Xell", MB_ICONERROR);
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
