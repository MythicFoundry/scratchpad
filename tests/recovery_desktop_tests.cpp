/*
  Desktop tests for restart recovery and scratchpad.exe --exit (src/modules/recovery.cpp).

  They start real Scratchpad windows, type into them, kill them, read the restart command each one
  registered with Windows, and start those commands again. They open windows and move them around,
  so they only run inside Windows Sandbox (CTest label "desktop", run with Invoke-SandboxTests.ps1).
  Anywhere else they exit 77, which CTest reports as skipped.

  Usage: recovery-desktop-tests <path to scratchpad.exe>
*/

#include <windows.h>
#include <tlhelp32.h>
#include <shlobj.h>

#include <cstdio>
#include <cstring>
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

void Check(bool condition, const char *what, const std::wstring &detail = L"")
{
    ++g_checks;
    if (condition)
        std::printf("  ok    %s\n", what);
    else
    {
        ++g_failures;
        std::printf("  FAIL  %s%s%ls\n", what, detail.empty() ? "" : ": ", detail.c_str());
    }
    std::fflush(stdout);
}

void Scenario(const char *name)
{
    std::printf("\n== %s\n", name);
    std::fflush(stdout);
}

bool WaitFor(const std::function<bool()> &condition, DWORD timeout = 10000)
{
    const ULONGLONG deadline = GetTickCount64() + timeout;
    for (;;)
    {
        if (condition())
            return true;
        if (GetTickCount64() > deadline)
            return false;
        Sleep(100);
    }
}

// ---- Processes and windows ----

std::vector<DWORD> AppProcesses()
{
    std::vector<DWORD> ids;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return ids;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        if (_wcsicmp(entry.szExeFile, L"scratchpad.exe") == 0)
            ids.push_back(entry.th32ProcessID);
    CloseHandle(snapshot);
    return ids;
}

void KillAll()
{
    for (DWORD id : AppProcesses())
    {
        HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id);
        if (!process)
            continue;
        TerminateProcess(process, 9);
        WaitForSingleObject(process, 5000);
        CloseHandle(process);
    }
    WaitFor([] { return AppProcesses().empty(); }, 5000);
}

struct WindowQuery
{
    DWORD process;
    const wchar_t *className;
    bool needsProperty;
    std::vector<HWND> found;
};

BOOL CALLBACK CollectWindow(HWND hwnd, LPARAM data)
{
    auto &query = *reinterpret_cast<WindowQuery *>(data);
    wchar_t name[64]{};
    DWORD process = 0;
    GetWindowThreadProcessId(hwnd, &process);
    if ((!query.process || process == query.process) && IsWindowVisible(hwnd) &&
        GetClassNameW(hwnd, name, ARRAYSIZE(name)) && wcscmp(name, query.className) == 0 &&
        (!query.needsProperty || GetPropW(hwnd, L"Scratchpad.Window")))
        query.found.push_back(hwnd);
    return TRUE;
}

// Shown Scratchpad windows, of one process or of all.
std::vector<HWND> AppWindows(DWORD process = 0)
{
    WindowQuery query{process, L"NotepadClass", true, {}};
    EnumWindows(CollectWindow, reinterpret_cast<LPARAM>(&query));
    return query.found;
}

// A message box or dialog of the given process.
HWND FindDialog(DWORD process)
{
    WindowQuery query{process, L"#32770", false, {}};
    EnumWindows(CollectWindow, reinterpret_cast<LPARAM>(&query));
    return query.found.empty() ? nullptr : query.found.front();
}

DWORD ProcessOf(HWND hwnd)
{
    DWORD process = 0;
    GetWindowThreadProcessId(hwnd, &process);
    return process;
}

struct App
{
    DWORD id = 0;
    HANDLE process = nullptr;
    HWND window = nullptr;
};

App Launch(const std::wstring &arguments, WORD show = SW_SHOWNORMAL, bool waitForWindow = true)
{
    App app;
    std::wstring command = L"\"" + g_exe + L"\"";
    if (!arguments.empty())
        command += L" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = show;
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(g_exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info))
    {
        std::printf("  could not start %ls (error %lu)\n", command.c_str(), GetLastError());
        return app;
    }
    CloseHandle(info.hThread);
    app.id = info.dwProcessId;
    app.process = info.hProcess;
    if (waitForWindow)
    {
        WaitForInputIdle(app.process, 10000);
        WaitFor([&] {
            const auto windows = AppWindows(app.id);
            app.window = windows.empty() ? nullptr : windows.front();
            return app.window != nullptr || WaitForSingleObject(app.process, 0) == WAIT_OBJECT_0;
        });
    }
    return app;
}

bool Exited(const App &app, DWORD timeout = 10000)
{
    return app.process && WaitForSingleObject(app.process, timeout) == WAIT_OBJECT_0;
}

DWORD ExitCode(const App &app)
{
    DWORD code = STILL_ACTIVE;
    GetExitCodeProcess(app.process, &code);
    return code;
}

void Close(App &app)
{
    if (app.process)
        CloseHandle(app.process);
    app = {};
}

// ---- What a window shows ----

HWND Editor(HWND window)
{
    return GetDlgItem(window, IDC_EDITOR);
}

std::wstring EditorText(HWND window)
{
    DWORD_PTR length = 0;
    if (!SendMessageTimeoutW(Editor(window), WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG, 5000, &length))
        return L"<no answer>";
    std::wstring text(length + 1, L'\0');
    DWORD_PTR copied = 0;
    if (!SendMessageTimeoutW(Editor(window), WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()),
                             SMTO_ABORTIFHUNG, 5000, &copied))
        return L"<no answer>";
    text.resize(copied);
    return text;
}

// Types at the end of the document, as keystrokes the editor receives (no focus needed).
void Type(HWND window, const std::wstring &text)
{
    const std::wstring expected = EditorText(window) + text;
    const HWND editor = Editor(window);
    SendMessageTimeoutW(editor, EM_SETSEL, static_cast<WPARAM>(-1), -1, SMTO_ABORTIFHUNG, 5000, nullptr);
    for (wchar_t character : text)
        PostMessageW(editor, WM_CHAR, character, 1);
    WaitFor([&] { return EditorText(window) == expected; }, 5000);
}

WINDOWPLACEMENT Placement(HWND window)
{
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    GetWindowPlacement(window, &placement);
    return placement;
}

std::wstring RectText(const RECT &rect)
{
    wchar_t text[96]{};
    swprintf(text, ARRAYSIZE(text), L"%ld,%ld,%ld,%ld", rect.left, rect.top, rect.right, rect.bottom);
    return text;
}

bool SameRect(const RECT &left, const RECT &right)
{
    return EqualRect(&left, &right) != FALSE;
}

void MoveTo(HWND window, int left, int top, int width, int height)
{
    SetWindowPos(window, nullptr, left, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

// What recovery.cpp registers for a window without a draft.
std::wstring PlacementArgument(const WINDOWPLACEMENT &placement)
{
    wchar_t text[128]{};
    swprintf(text, ARRAYSIZE(text), L"--window=%ld,%ld,%ld,%ld,%u,%u", placement.rcNormalPosition.left,
             placement.rcNormalPosition.top, placement.rcNormalPosition.right, placement.rcNormalPosition.bottom,
             placement.showCmd, placement.flags);
    return text;
}

std::wstring RestartCommand(DWORD process)
{
    HANDLE handle = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process);
    if (!handle)
        return L"<cannot open process>";
    wchar_t command[RESTART_MAX_CMD_LINE]{};
    DWORD size = ARRAYSIZE(command), flags = 0;
    const HRESULT result = GetApplicationRestartSettings(handle, command, &size, &flags);
    CloseHandle(handle);
    return SUCCEEDED(result) ? std::wstring(command) : L"<none>";
}

bool WaitForRestartCommand(DWORD process, const std::function<bool(const std::wstring &)> &matches,
                           std::wstring &command)
{
    return WaitFor([&] {
        command = RestartCommand(process);
        return matches(command);
    });
}

bool StartsWith(const std::wstring &text, const std::wstring &prefix)
{
    return text.compare(0, prefix.size(), prefix) == 0;
}

bool Contains(const std::wstring &text, const std::wstring &part)
{
    return text.find(part) != std::wstring::npos;
}

bool OnSomeMonitor(HWND window)
{
    RECT rect{};
    GetWindowRect(window, &rect);
    HMONITOR monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONULL);
    if (!monitor)
        return false;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    RECT visible{};
    return GetMonitorInfoW(monitor, &info) && IntersectRect(&visible, &rect, &info.rcWork) &&
           visible.right - visible.left >= 100 && visible.bottom - visible.top >= 100;
}

bool IsAppWindow(HWND window)
{
    for (HWND app : AppWindows())
        if (app == window)
            return true;
    return false;
}

// ---- The recovery folder ----

std::vector<std::wstring> Ids(const wchar_t *suffix)
{
    std::vector<std::wstring> ids;
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((g_recovery + L"\\{*}" + suffix).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return ids;
    do
    {
        const std::wstring name = data.cFileName;
        if (name.size() == 38 + wcslen(suffix))
            ids.push_back(name.substr(0, 38));
    } while (FindNextFileW(search, &data));
    FindClose(search);
    return ids;
}

bool Exists(const std::wstring &path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring RecoveryFile(const std::wstring &id, const wchar_t *suffix)
{
    return g_recovery + L"\\" + id + suffix;
}

// The showCmd saved in {id}.window, or -1.
int SavedShow(const std::wstring &id)
{
    struct Record
    {
        DWORD version;
        WINDOWPLACEMENT placement;
    } record{};
    HANDLE file = CreateFileW(RecoveryFile(id, L".window").c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return -1;
    DWORD read = 0;
    const bool ok = ReadFile(file, &record, sizeof(record), &read, nullptr) && read == sizeof(record);
    CloseHandle(file);
    return ok ? static_cast<int>(record.placement.showCmd) : -1;
}

// A clean start for each scenario: no Scratchpad running, no drafts, no saved settings.
void Reset()
{
    KillAll();
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((g_recovery + L"\\*").c_str(), &data);
    if (search != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                DeleteFileW((g_recovery + L"\\" + data.cFileName).c_str());
        } while (FindNextFileW(search, &data));
        FindClose(search);
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Scratchpad");
}

// Starts a window and types into it until its draft is on disk and it registered --recover.
App StartDraft(const std::wstring &text, std::wstring &id)
{
    App app = Launch(L"");
    if (!app.window)
        return app;
    Type(app.window, text);
    std::wstring command;
    WaitForRestartCommand(app.id, [](const std::wstring &c) { return StartsWith(c, L"--recover="); }, command);
    id = StartsWith(command, L"--recover=") ? command.substr(10) : L"";
    return app;
}

std::wstring WriteTextFile(const wchar_t *name, const char *content)
{
    wchar_t folder[MAX_PATH]{};
    GetTempPathW(ARRAYSIZE(folder), folder);
    const std::wstring path = std::wstring(folder) + name;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    WriteFile(file, content, static_cast<DWORD>(std::strlen(content)), &written, nullptr);
    CloseHandle(file);
    return path;
}

bool RunCommand(const std::wstring &commandLine)
{
    std::wstring command = commandLine;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &info))
        return false;
    WaitForSingleObject(info.hProcess, 30000);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return code == 0;
}

std::wstring CurrentUser()
{
    wchar_t name[256]{};
    DWORD size = ARRAYSIZE(name);
    GetUserNameW(name, &size);
    return name;
}

// ---- Scenarios ----

const char SavedContent[] = "saved file content";

bool TestRestartCommands(int attempt)
{
    Scenario("1. Restart commands of three windows: unsaved edits, a saved file, empty");
    Reset();
    const std::wstring file = WriteTextFile(L"scratchpad-saved.txt", SavedContent);

    App a = Launch(L"");
    MoveTo(a.window, 120, 100, 620, 420);
    Type(a.window, L"unsaved in A");
    std::wstring commandA;
    WaitForRestartCommand(a.id, [](const std::wstring &c) { return StartsWith(c, L"--recover="); }, commandA);
    const std::wstring id = StartsWith(commandA, L"--recover=") ? commandA.substr(10) : L"";
    Check(!id.empty() && Exists(RecoveryFile(id, L".draft")), "edited window registers --recover={id} of its .draft",
          commandA);
    Check(WaitFor([&] { return Exists(RecoveryFile(id, L".window")); }), "edited window saves {id}.window");

    App b = Launch(L"\"" + file + L"\"");
    MoveTo(b.window, 300, 180, 640, 440);
    WaitFor([&] { return EditorText(b.window) == L"saved file content"; });
    std::wstring commandB, expectedB;
    WaitForRestartCommand(b.id, [&](const std::wstring &c) {
        expectedB = PlacementArgument(Placement(b.window)) + L" \"" + file + L"\"";
        return c == expectedB;
    }, commandB);
    Check(commandB == expectedB, "file window registers --window=l,t,r,b,show,flags \"path\"",
          commandB + L" (expected " + expectedB + L")");

    App c = Launch(L"");
    MoveTo(c.window, 480, 260, 600, 400);
    std::wstring commandC, expectedC;
    WaitForRestartCommand(c.id, [&](const std::wstring &command) {
        expectedC = PlacementArgument(Placement(c.window));
        return command == expectedC;
    }, commandC);
    Check(commandC == expectedC, "empty window registers --window=... with no path",
          commandC + L" (expected " + expectedC + L")");
    Check(AppWindows().size() == 3, "three windows before the crash");

    const RECT placeA = Placement(a.window).rcNormalPosition, placeB = Placement(b.window).rcNormalPosition,
               placeC = Placement(c.window).rcNormalPosition;
    KillAll(); // As a crash or a forced restart would.
    Close(a);
    Close(b);
    Close(c);

    // Launch each command, then watch the foreground for 2 s: none of them may take it. In the sandbox,
    // a console window of its own sometimes takes the foreground for a moment and closes; Windows then
    // activates the topmost window, which is the one just opened. That is not Scratchpad's doing, so
    // such a round is not judged but run again.
    bool interfered = false;
    std::vector<std::string> tookFocus;
    auto launchQuietly = [&](const std::wstring &command, const char *name) {
        App app = Launch(command);
        bool foreign = false, took = false;
        const ULONGLONG until = GetTickCount64() + 2000;
        while (GetTickCount64() < until)
        {
            const HWND now = GetForegroundWindow();
            wchar_t cls[64]{};
            if (now && !IsAppWindow(now) && GetClassNameW(now, cls, ARRAYSIZE(cls)) &&
                wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0)
            {
                if (!foreign)
                    std::printf("  note  %ls (process %lu) took the foreground during the %s launch\n", cls,
                                ProcessOf(now), name);
                foreign = true;
            }
            took = took || (now && ProcessOf(now) == app.id);
            Sleep(5);
        }
        interfered = interfered || foreign;
        if (took)
            tookFocus.push_back(name);
        return app;
    };
    App a2 = launchQuietly(commandA, "--recover");
    App b2 = launchQuietly(commandB, "--window \"path\"");
    App c2 = launchQuietly(commandC, "--window");
    if (interfered && attempt < 3)
    {
        std::printf("  retry another window interfered with the focus checks\n");
        KillAll();
        Close(a2);
        Close(b2);
        Close(c2);
        DeleteFileW(file.c_str());
        return false;
    }
    std::wstring which;
    for (const auto &name : tookFocus)
        which += std::wstring(name.begin(), name.end()) + L" ";
    Check(tookFocus.empty(), "reopened windows do not take the focus", which);
    Sleep(1500); // Long enough for any extra window to appear.
    Check(AppWindows().size() == 3 && AppProcesses().size() == 3, "restart brings back exactly three windows",
          std::to_wstring(AppWindows().size()) + L" windows, " + std::to_wstring(AppProcesses().size()) + L" processes");
    Check(a2.window && EditorText(a2.window) == L"unsaved in A", "--recover reopens the draft's text",
          a2.window ? EditorText(a2.window) : L"no window");
    Check(a2.window && SameRect(Placement(a2.window).rcNormalPosition, placeA), "--recover reopens at its placement",
          a2.window ? RectText(Placement(a2.window).rcNormalPosition) + L" vs " + RectText(placeA) : L"");
    Check(b2.window && EditorText(b2.window) == L"saved file content", "--window \"path\" reopens the file",
          b2.window ? EditorText(b2.window) : L"no window");
    Check(b2.window && SameRect(Placement(b2.window).rcNormalPosition, placeB), "--window \"path\" reopens at its placement",
          b2.window ? RectText(Placement(b2.window).rcNormalPosition) + L" vs " + RectText(placeB) : L"");
    Check(c2.window && EditorText(c2.window).empty(), "--window alone reopens an empty window");
    Check(c2.window && SameRect(Placement(c2.window).rcNormalPosition, placeC), "--window alone reopens at its placement",
          c2.window ? RectText(Placement(c2.window).rcNormalPosition) + L" vs " + RectText(placeC) : L"");
    std::wstring again;
    WaitForRestartCommand(a2.id, [&](const std::wstring &command) { return command == commandA; }, again);
    Check(again == commandA, "reopened draft registers the same --recover={id}", again);
    KillAll();
    Close(a2);
    Close(b2);
    Close(c2);
    DeleteFileW(file.c_str());
    return true;
}

void TestPlacementStates()
{
    Scenario("2. Placement: maximized, minimized, off every monitor");
    Reset();
    App maximized = Launch(L"--window=100,100,700,500,3,0");
    Check(maximized.window && WaitFor([&] { return IsZoomed(maximized.window) != FALSE; }, 3000),
          "--window with show=maximized comes back maximized");
    App minimized = Launch(L"--window=100,100,700,500,2,0");
    Check(minimized.window && WaitFor([&] { return IsIconic(minimized.window) != FALSE; }, 3000),
          "--window with show=minimized comes back minimized");
    App away = Launch(L"--window=20000,20000,20640,20440,1,0");
    Check(away.window && OnSomeMonitor(away.window), "--window off every monitor moves onto one",
          away.window ? [&] { RECT r{}; GetWindowRect(away.window, &r); return RectText(r); }() : L"no window");
    KillAll();
    Close(maximized);
    Close(minimized);
    Close(away);

    std::wstring id;
    App draft = StartDraft(L"maximized draft", id);
    ShowWindow(draft.window, SW_MAXIMIZE);
    Check(WaitFor([&] { return SavedShow(id) == SW_SHOWMAXIMIZED; }), "maximizing a draft's window saves it in .window");
    KillAll();
    Close(draft);
    App back = Launch(L"--recover=" + id);
    Check(back.window && WaitFor([&] { return IsZoomed(back.window) != FALSE; }, 3000),
          "--recover of a maximized draft comes back maximized");
    KillAll();
    Close(back);

    std::wstring id2;
    App draft2 = StartDraft(L"minimized draft", id2);
    ShowWindow(draft2.window, SW_SHOWMINNOACTIVE);
    Check(WaitFor([&] { return SavedShow(id2) == SW_SHOWMINIMIZED; }), "minimizing a draft's window saves it in .window",
          std::to_wstring(SavedShow(id2)));
    KillAll();
    Close(draft2);
    App back2 = Launch(L"--recover=" + id2);
    Check(back2.window && WaitFor([&] { return IsIconic(back2.window) != FALSE; }, 3000),
          "--recover of a minimized draft comes back minimized");
    KillAll();
    Close(back2);
}

void TestCloseOnPurpose()
{
    Scenario("3. Closing an unsaved window on purpose (answering No)");
    Reset();
    std::wstring id;
    App app = StartDraft(L"closed on purpose", id);
    Check(!id.empty() && Exists(RecoveryFile(id, L".draft")), "draft written before closing");
    PostMessageW(app.window, WM_CLOSE, 0, 0);
    HWND prompt = nullptr;
    Check(WaitFor([&] { return (prompt = FindDialog(app.id)) != nullptr; }, 5000), "closing asks to save");
    if (prompt)
        PostMessageW(prompt, WM_COMMAND, MAKEWPARAM(IDNO, BN_CLICKED), reinterpret_cast<LPARAM>(GetDlgItem(prompt, IDNO)));
    Check(Exited(app), "answering No closes the window");
    Close(app);
    Check(!Exists(RecoveryFile(id, L".draft")) && Exists(RecoveryFile(id, L".cleared")),
          "{id}.draft became {id}.cleared");

    App next = Launch(L"");
    Sleep(2500);
    Check(AppWindows().size() == 1, "next plain launch opens one window",
          std::to_wstring(AppWindows().size()) + L" windows");
    Check(next.window && EditorText(next.window).empty(), "the closed draft does not reopen");
    // The window's own thread must have given the editor the focus (WM_SETFOCUS), whether or not
    // Windows let it come to the front.
    GUITHREADINFO gui{};
    gui.cbSize = sizeof(gui);
    const bool focused = next.window && GetGUIThreadInfo(GetWindowThreadProcessId(next.window, nullptr), &gui) &&
                         gui.hwndActive == next.window && gui.hwndFocus == Editor(next.window);
    Check(focused, "a plain launch is active with the editor focused");
    // Coming to the front: Windows refuses that while another program holds the foreground (an earlier
    // test may leave an Explorer window), so only judge it from the desktop or a Scratchpad window.
    const HWND front = GetForegroundWindow();
    wchar_t frontClass[64]{};
    if (front)
        GetClassNameW(front, frontClass, ARRAYSIZE(frontClass));
    if (front && front != next.window && !IsAppWindow(front) && wcscmp(frontClass, L"Progman") != 0 &&
        wcscmp(frontClass, L"WorkerW") != 0)
        std::printf("  note  not judging \"comes to the front\": %ls (process %lu) holds the foreground\n", frontClass,
                    ProcessOf(front));
    else
        Check(front == next.window, "a plain launch comes to the front", frontClass);
    PostMessageW(next.window, WM_COMMAND, IDM_FILE_RECOVER, 0);
    HWND dialog = nullptr;
    Check(WaitFor([&] { return (dialog = FindDialog(next.id)) != nullptr; }, 5000), "File > Recover Draft opens its list");
    bool listed = false;
    std::wstring rows;
    if (dialog)
    {
        const HWND list = GetDlgItem(dialog, IDC_RECOVERY_LIST);
        const auto count = SendMessageW(list, LB_GETCOUNT, 0, 0);
        for (LRESULT row = 0; row < count; ++row)
        {
            const auto length = SendMessageW(list, LB_GETTEXTLEN, row, 0);
            std::wstring text(static_cast<size_t>(length > 0 ? length : 0) + 1, L'\0');
            SendMessageW(list, LB_GETTEXT, row, reinterpret_cast<LPARAM>(text.data()));
            text.resize(wcslen(text.c_str()));
            rows += L"[" + text + L"] ";
            listed = listed || (Contains(text, L"(closed)") && Contains(text, L"closed on purpose"));
        }
        PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
    }
    Check(listed, "Recover Draft lists it as \"(closed)\"", rows);
    WaitFor([&] { return FindDialog(next.id) == nullptr; }, 3000);
    PostMessageW(next.window, WM_CLOSE, 0, 0);
    Check(Exited(next), "an empty window closes without a prompt");
    Close(next);
}

void TestStartup()
{
    Scenario("4. Startup with leftover drafts");
    Reset();
    std::wstring older, newer;
    App first = StartDraft(L"older draft", older);
    Sleep(1500);
    App second = StartDraft(L"newer draft", newer);
    Check(!older.empty() && !newer.empty() && older != newer && Ids(L".draft").size() == 2, "two drafts written");
    KillAll();
    Close(first);
    Close(second);

    App plain = Launch(L"");
    WaitFor([] { return AppWindows().size() >= 2; });
    Sleep(2500);
    Check(AppWindows().size() == 2, "plain launch shows one window per draft",
          std::to_wstring(AppWindows().size()) + L" windows");
    Check(plain.window && EditorText(plain.window) == L"newer draft", "the launched window adopts the newest draft",
          plain.window ? EditorText(plain.window) : L"no window");
    bool otherOpened = false;
    for (HWND window : AppWindows())
        if (window != plain.window && EditorText(window) == L"older draft")
            otherOpened = true;
    Check(otherOpened, "the other draft opens in its own --recover window");
    std::wstring otherCommand;
    for (HWND window : AppWindows())
        if (window != plain.window)
            otherCommand = RestartCommand(ProcessOf(window));
    Check(otherCommand == L"--recover=" + older, "that window holds the older draft", otherCommand);
    const HWND focused = GetForegroundWindow();
    Check(!IsAppWindow(focused) || focused == plain.window, "the extra draft window does not take the focus");
    KillAll();
    Close(plain);

    const std::wstring file = WriteTextFile(L"scratchpad-startup.txt", SavedContent);
    App withFile = Launch(L"\"" + file + L"\"");
    WaitFor([] { return AppWindows().size() >= 3; });
    Sleep(2500);
    Check(AppWindows().size() == 3, "launch with a path shows the file and both drafts",
          std::to_wstring(AppWindows().size()) + L" windows");
    Check(withFile.window && EditorText(withFile.window) == L"saved file content", "the launched window opens the file",
          withFile.window ? EditorText(withFile.window) : L"no window");
    int drafts = 0;
    for (HWND window : AppWindows())
    {
        const auto text = EditorText(window);
        drafts += text == L"older draft" || text == L"newer draft";
    }
    Check(drafts == 2, "both drafts reopen in their own windows", std::to_wstring(drafts));
    KillAll();
    Close(withFile);
    DeleteFileW(file.c_str());
}

void TestExit()
{
    Scenario("5. scratchpad.exe --exit");
    Reset();
    const std::wstring file = WriteTextFile(L"scratchpad-exit.txt", SavedContent);
    std::wstring id;
    App edited = StartDraft(L"kept by exit", id);
    App saved = Launch(L"\"" + file + L"\"");
    App empty = Launch(L"");
    Check(AppWindows().size() == 3, "three windows open");

    App exit = Launch(L"--exit", SW_SHOWNORMAL, false);
    bool prompted = false;
    const bool finished = WaitFor([&] {
        prompted = prompted || FindDialog(edited.id) || FindDialog(saved.id) || FindDialog(empty.id);
        return WaitForSingleObject(exit.process, 0) == WAIT_OBJECT_0;
    }, 45000);
    Check(finished && ExitCode(exit) == 0, "--exit exits 0", std::to_wstring(ExitCode(exit)));
    Check(!prompted, "no window prompts");
    Check(Exited(edited, 2000) && Exited(saved, 2000) && Exited(empty, 2000) && AppProcesses().empty(),
          "every window closed");
    Check(!id.empty() && Exists(RecoveryFile(id, L".draft")) && !Exists(RecoveryFile(id, L".cleared")),
          "the unsaved window's draft is kept, not cleared");
    Close(exit);
    Close(edited);
    Close(saved);
    Close(empty);

    App next = Launch(L"");
    Sleep(2000);
    Check(next.window && EditorText(next.window) == L"kept by exit" && AppWindows().size() == 1,
          "the draft reopens on the next launch", next.window ? EditorText(next.window) : L"no window");
    KillAll();
    Close(next);

    Reset();
    std::wstring id2;
    App leaving = StartDraft(L"exit with a dialog open", id2);
    App busy = Launch(L"");
    PostMessageW(busy.window, WM_COMMAND, IDM_HELP_ABOUT, 0);
    HWND about = nullptr;
    WaitFor([&] { return (about = FindDialog(busy.id)) != nullptr; }, 5000);
    Check(about != nullptr, "a dialog is open in one window");
    App exit2 = Launch(L"--exit", SW_SHOWNORMAL, false);
    Check(Exited(exit2, 45000) && ExitCode(exit2) == 1, "--exit exits 1 when a window declines",
          std::to_wstring(ExitCode(exit2)));
    Check(Exited(leaving, 2000), "the other window still closed");
    Check(!Exited(busy, 0) && IsWindow(busy.window), "the window with the dialog stays open");
    Close(exit2);
    if (about)
        PostMessageW(about, WM_COMMAND, IDOK, 0);
    KillAll();
    Close(leaving);
    Close(busy);
    App reopened = Launch(L"");
    Sleep(2000);
    Check(reopened.window && EditorText(reopened.window) == L"exit with a dialog open",
          "the draft of the window that exited reopens", reopened.window ? EditorText(reopened.window) : L"no window");
    KillAll();
    Close(reopened);
    DeleteFileW(file.c_str());
}

void TestQueryEndSession()
{
    Scenario("6. WM_QUERYENDSESSION");
    Reset();
    std::wstring id;
    App app = StartDraft(L"signing out", id);
    DWORD_PTR answer = 0;
    SendMessageTimeoutW(app.window, WM_QUERYENDSESSION, 0, ENDSESSION_LOGOFF, SMTO_ABORTIFHUNG, 10000, &answer);
    Check(answer == TRUE, "a window whose draft is safe allows the shutdown");
    Check(!id.empty() && Exists(RecoveryFile(id, L".draft")), "the draft is kept");
    SendMessageTimeoutW(app.window, WM_ENDSESSION, FALSE, ENDSESSION_LOGOFF, SMTO_ABORTIFHUNG, 10000, nullptr);
    Check(!Exited(app, 500), "a cancelled shutdown leaves the window open");

    // Deny creating files in the recovery folder, then change the text so the backup must be rewritten.
    const std::wstring user = CurrentUser();
    const bool denied = RunCommand(L"icacls.exe \"" + g_recovery + L"\" /deny \"" + user + L":(WD,AD)\"");
    Check(denied, "recovery folder made unwritable");
    Type(app.window, L" more");
    Sleep(1500);
    answer = 99;
    SendMessageTimeoutW(app.window, WM_QUERYENDSESSION, 0, ENDSESSION_LOGOFF, SMTO_ABORTIFHUNG, 10000, &answer);
    Check(answer == FALSE, "an unbackable window blocks the shutdown", std::to_wstring(answer));
    wchar_t reason[MAX_STR_BLOCKREASON]{};
    DWORD length = ARRAYSIZE(reason);
    const bool hasReason = ShutdownBlockReasonQuery(app.window, reason, &length) && reason[0];
    Check(hasReason, "and gives a reason", reason);
    SendMessageTimeoutW(app.window, WM_ENDSESSION, FALSE, ENDSESSION_LOGOFF, SMTO_ABORTIFHUNG, 10000, nullptr);
    reason[0] = L'\0';
    length = ARRAYSIZE(reason);
    Check(!ShutdownBlockReasonQuery(app.window, reason, &length) || !reason[0],
          "the reason goes away when the shutdown is cancelled", reason);
    RunCommand(L"icacls.exe \"" + g_recovery + L"\" /remove:d \"" + user + L"\"");
    Check(Exists(RecoveryFile(id, L".draft")), "the earlier draft is still there");
    KillAll();
    Close(app);
}
}

int wmain(int argc, wchar_t **argv)
{
    // These tests open, move and kill windows: never on the user's desktop.
    wchar_t flag[8]{};
    if (GetEnvironmentVariableW(L"SANDBOX_TESTS", flag, ARRAYSIZE(flag)) == 0 || wcscmp(flag, L"1") != 0 ||
        _wcsicmp(CurrentUser().c_str(), L"WDAGUtilityAccount") != 0)
    {
        std::printf("Skipped: these tests open windows, so they only run inside Windows Sandbox "
                    "(Invoke-SandboxTests.ps1 -Label desktop).\n");
        return 77;
    }
    if (argc < 2)
    {
        std::printf("Usage: recovery-desktop-tests <path to scratchpad.exe>\n");
        return 2;
    }
    g_exe = argv[1];

    using SetContext = BOOL(WINAPI *)(DPI_AWARENESS_CONTEXT);
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
    const auto setContext = reinterpret_cast<SetContext>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
    if (setContext)
        setContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &local)))
        return 2;
    g_recovery = std::wstring(local) + L"\\Scratchpad\\Recovery";
    CoTaskMemFree(local);
    SHCreateDirectoryExW(nullptr, g_recovery.c_str(), nullptr);

    // Up to 3 attempts, when another window interferes with the focus checks (see TestRestartCommands).
    for (int attempt = 1; !TestRestartCommands(attempt); ++attempt)
        continue;
    TestPlacementStates();
    TestCloseOnPurpose();
    TestStartup();
    TestExit();
    TestQueryEndSession();
    Reset();

    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
