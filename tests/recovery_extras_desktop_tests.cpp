/*
  Desktop tests for the backup taken while crashing, the "Recovered" status text and File > Open
  Recovery Folder (src/modules/recovery.cpp, src/modules/ui.cpp).

  They start, crash and drive real Scratchpad windows, so they only run inside Windows Sandbox (CTest
  label "desktop", run with Invoke-SandboxTests.ps1). Anywhere else they exit 77, which CTest reports
  as skipped.

  Usage: recovery-extras-desktop-tests <path to scratchpad.exe>
*/

#include <windows.h>
#include <commctrl.h>
#include <richedit.h>
#include <shlobj.h>

#include <cstdio>
#include <cwchar>
#include <functional>
#include <string>
#include <vector>

#include "resource.h"

namespace
{
std::wstring g_exe;
std::wstring g_recovery;
int g_checks = 0;
int g_failures = 0;

bool Check(bool condition, const char *what)
{
    ++g_checks;
    g_failures += !condition;
    std::printf("  %s  %s\n", condition ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    return condition;
}

bool WaitFor(const std::function<bool()> &condition, DWORD timeout = 10000)
{
    const ULONGLONG deadline = GetTickCount64() + timeout;
    while (!condition())
    {
        if (GetTickCount64() > deadline)
            return false;
        Sleep(20);
    }
    return true;
}

struct App
{
    HANDLE process = nullptr;
    DWORD id = 0;
    HWND window = nullptr;
    HWND editor = nullptr;
    HWND status = nullptr;
};

BOOL CALLBACK FindAppWindow(HWND hwnd, LPARAM data)
{
    auto &app = *reinterpret_cast<App *>(data);
    DWORD process = 0;
    GetWindowThreadProcessId(hwnd, &process);
    if (process != app.id || !IsWindowVisible(hwnd) || !GetPropW(hwnd, L"Scratchpad.Window"))
        return TRUE;
    app.window = hwnd;
    return FALSE;
}

App Start()
{
    App app;
    std::wstring command = L"\"" + g_exe + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(g_exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        return app;
    CloseHandle(process.hThread);
    app.process = process.hProcess;
    app.id = process.dwProcessId;
    WaitFor([&] { EnumWindows(FindAppWindow, reinterpret_cast<LPARAM>(&app)); return app.window != nullptr; });
    app.editor = GetDlgItem(app.window, IDC_EDITOR);
    app.status = GetDlgItem(app.window, IDC_STATUSBAR);
    return app;
}

void Stop(App &app)
{
    if (!app.process)
        return;
    TerminateProcess(app.process, 9);
    WaitForSingleObject(app.process, 5000);
    CloseHandle(app.process);
    app = {};
}

void Type(const App &app, const wchar_t *text)
{
    // At the end; WM_* messages below WM_USER carry their text to the other process.
    SendMessageW(app.editor, EM_SETSEL, 0x7FFFFFFF, 0x7FFFFFFF);
    SendMessageW(app.editor, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text));
}

std::vector<std::wstring> Drafts()
{
    std::vector<std::wstring> paths;
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((g_recovery + L"\\*.draft").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return paths;
    do
        paths.push_back(g_recovery + L"\\" + data.cFileName);
    while (FindNextFileW(search, &data));
    FindClose(search);
    return paths;
}

void ClearRecovery()
{
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((g_recovery + L"\\{*").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return;
    do
        DeleteFileW((g_recovery + L"\\" + data.cFileName).c_str());
    while (FindNextFileW(search, &data));
    FindClose(search);
}

bool DraftContains(const wchar_t *text)
{
    const size_t bytes = wcslen(text) * sizeof(wchar_t);
    for (const auto &path : Drafts())
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            continue;
        std::string content(65536, '\0');
        DWORD read = 0;
        ReadFile(file, content.data(), static_cast<DWORD>(content.size()), &read, nullptr);
        CloseHandle(file);
        content.resize(read);
        if (content.find(std::string(reinterpret_cast<const char *>(text), bytes)) != std::string::npos)
            return true;
    }
    return false;
}

std::wstring StatusText(const App &app)
{
    // SB_GETTEXTW does not carry its buffer between processes, so read it out of the app's memory.
    void *remote = VirtualAllocEx(app.process, nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    wchar_t text[1024]{};
    if (remote)
    {
        SendMessageW(app.status, SB_GETTEXTW, 0, reinterpret_cast<LPARAM>(remote));
        ReadProcessMemory(app.process, remote, text, sizeof(text) - sizeof(wchar_t), nullptr);
        VirtualFreeEx(app.process, remote, 0, MEM_RELEASE);
    }
    return text;
}

void CrashOtherThread(const App &app)
{
    // A thread that starts at an unmapped address fails with an access violation.
    if (HANDLE thread = CreateRemoteThread(app.process, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(16),
                                           nullptr, 0, nullptr))
        CloseHandle(thread);
}

void CrashWindowThread(const App &app)
{
    // The window's own thread reads this EDITSTREAM at an unmapped address.
    PostMessageW(app.editor, EM_STREAMOUT, SF_TEXT | SF_UNICODE, 16);
}

// Types, waits for the usual snapshot, types more and crashes at once. The regular timer could take
// the second snapshot only if it fell in the moment between, so several rounds must all succeed.
void CrashKeepsLastEdits(const char *name, void (*crash)(const App &))
{
    std::printf("\n== %s\n", name);
    for (int round = 1; round <= 4; ++round)
    {
        ClearRecovery();
        App app = Start();
        if (!Check(app.window && app.editor, "the window opens"))
        {
            Stop(app);
            return;
        }
        Type(app, L"earlier text");
        Check(WaitFor([] { return DraftContains(L"earlier text"); }), "the first snapshot is written");
        Type(app, L" and the last edit");
        crash(app);
        const bool ended = WaitForSingleObject(app.process, 30000) == WAIT_OBJECT_0;
        DWORD code = 0;
        GetExitCodeProcess(app.process, &code);
        std::printf("  round %d: exit code %08lx\n", round, code);
        Check(ended && code == EXCEPTION_ACCESS_VIOLATION, "the crash still ends the process as a crash");
        Check(DraftContains(L"earlier text and the last edit"), "the draft has the edits made just before the crash");
        Stop(app);
    }
}

void CrashBeforeFirstSnapshot()
{
    std::printf("\n== A crash before the first snapshot\n");
    int kept = 0;
    for (int round = 0; round < 4; ++round)
    {
        ClearRecovery();
        App app = Start();
        Type(app, L"never backed up before");
        CrashOtherThread(app);
        WaitForSingleObject(app.process, 30000);
        kept += DraftContains(L"never backed up before");
        Stop(app);
    }
    Check(kept == 4, "a new draft is written every time");
}

void RecoveredStatus()
{
    std::printf("\n== Status bar after recovery\n");
    ClearRecovery();
    App app = Start();
    Check(StatusText(app).find(L"Recovered") == std::wstring::npos, "a new document is not marked as recovered");
    Type(app, L"to recover");
    Check(WaitFor([] { return DraftContains(L"to recover"); }), "the draft is written");
    Stop(app);
    app = Start();
    const std::wstring text = StatusText(app);
    std::printf("  status: %ls\n", text.c_str());
    Check(text.find(L"Ln 1") != std::wstring::npos && text.find(L"Recovered") != std::wstring::npos,
          "the reopened draft is marked as recovered");
    Stop(app);
    ClearRecovery();
}

BOOL CALLBACK FindFolderWindow(HWND hwnd, LPARAM data)
{
    wchar_t name[64]{}, title[256]{};
    GetClassNameW(hwnd, name, ARRAYSIZE(name));
    GetWindowTextW(hwnd, title, ARRAYSIZE(title));
    if (wcscmp(name, L"CabinetWClass") != 0 || !wcsstr(title, L"Recovery"))
        return TRUE;
    *reinterpret_cast<HWND *>(data) = hwnd;
    return FALSE;
}

void RecoveryFolder()
{
    std::printf("\n== File > Open Recovery Folder\n");
    App app = Start();
    wchar_t label[64]{};
    HMENU file = GetSubMenu(GetMenu(app.window), 0);
    GetMenuStringW(file, IDM_FILE_RECOVERY_FOLDER, label, ARRAYSIZE(label), MF_BYCOMMAND);
    Check(wcscmp(label, L"Open Recovery Fol&der") == 0, "the command is in the File menu");
    PostMessageW(app.window, WM_COMMAND, IDM_FILE_RECOVERY_FOLDER, 0);
    HWND folder = nullptr;
    Check(WaitFor([&] { EnumWindows(FindFolderWindow, reinterpret_cast<LPARAM>(&folder)); return folder != nullptr; }, 30000),
          "Explorer opens the Recovery folder");
    if (folder)
        PostMessageW(folder, WM_CLOSE, 0, 0);
    Stop(app);
}
}

int wmain(int argc, wchar_t **argv)
{
    wchar_t sandbox[4]{};
    if (GetEnvironmentVariableW(L"SANDBOX_TESTS", sandbox, ARRAYSIZE(sandbox)) != 1 || sandbox[0] != L'1')
    {
        std::printf("Skipped: these tests open windows, so they only run in Windows Sandbox.\n");
        return 77;
    }
    if (argc != 2)
        return 2;
    g_exe = argv[1];
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
        return 2;
    g_recovery = std::wstring(local) + L"\\Scratchpad\\Recovery";
    CoTaskMemFree(local);
    // No crash dialog: it would keep the crashed process waiting for a click.
    const DWORD on = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\Windows Error Reporting", L"DontShowUI",
                    REG_DWORD, &on, sizeof(on));

    CrashKeepsLastEdits("A crash on another thread", CrashOtherThread);
    CrashKeepsLastEdits("A crash on the window's thread", CrashWindowThread);
    CrashBeforeFirstSnapshot();
    RecoveredStatus();
    RecoveryFolder();

    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
