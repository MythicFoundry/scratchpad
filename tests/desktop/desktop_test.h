/*
  Shared helpers for Scratchpad's desktop tests: console programs that start scratchpad.exe and
  drive it through window messages.

  These tests open windows and take focus, so they run only inside Windows Sandbox
  (Invoke-SandboxTests.ps1 sets SANDBOX_TESTS=1). Anywhere else each test exits 77, which CTest
  reports as skipped. Inside the sandbox each test starts from a clean state: no Scratchpad
  settings, no recovery drafts and no running scratchpad.exe, and it leaves the same behind.

  Usage: desktop-<area>.exe <path of scratchpad.exe> <artifacts folder> <case name>
*/

#pragma once

#include <windows.h>
#include <commctrl.h>
#include <richedit.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <objidl.h>
#include <gdiplus.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "resource.h"

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif

namespace desktop
{

// ---------------------------------------------------------------------------------------------
// Results and logging

struct Failure : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

struct Skip : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

inline int &FailureCount()
{
    static int count = 0;
    return count;
}

inline std::string Narrow(const std::wstring &text)
{
    if (text.empty())
        return std::string();
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &result[0], size, nullptr, nullptr);
    return result;
}

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
inline void Log(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    std::vfprintf(stdout, format, args);
    va_end(args);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

// Visible text for the log: control characters escaped, the rest as UTF-8.
inline std::string Show(const std::wstring &text)
{
    std::wstring shown;
    for (wchar_t c : text)
    {
        if (c == L'\r')
            shown += L"\\r";
        else if (c == L'\n')
            shown += L"\\n";
        else if (c == L'\t')
            shown += L"\\t";
        else if (c < L' ')
            shown += L"\\x" + std::to_wstring(static_cast<unsigned>(c));
        else
            shown += c;
    }
    return "\"" + Narrow(shown) + "\"";
}

inline void Fail(const char *file, int line, const std::string &what)
{
    ++FailureCount();
    Log("%s:%d: FAILED: %s", file, line, what.c_str());
}

#define DT_CHECK(condition)                                          \
    do                                                               \
    {                                                                \
        if (!(condition))                                            \
            desktop::Fail(__FILE__, __LINE__, "check: " #condition); \
    } while (0)

// Compares two std::wstring values and logs both on a mismatch.
#define DT_CHECK_TEXT(actual, expected)                                                                  \
    do                                                                                                   \
    {                                                                                                    \
        const std::wstring dtActual_ = (actual);                                                         \
        const std::wstring dtExpected_ = (expected);                                                     \
        if (dtActual_ != dtExpected_)                                                                    \
            desktop::Fail(__FILE__, __LINE__, std::string(#actual) + " is " + desktop::Show(dtActual_) + \
                                                  ", expected " + desktop::Show(dtExpected_));           \
    } while (0)

#define DT_CHECK_NUM(actual, expected)                                                                    \
    do                                                                                                    \
    {                                                                                                     \
        const long long dtActual_ = static_cast<long long>(actual);                                       \
        const long long dtExpected_ = static_cast<long long>(expected);                                   \
        if (dtActual_ != dtExpected_)                                                                     \
            desktop::Fail(__FILE__, __LINE__, std::string(#actual) + " is " + std::to_string(dtActual_) + \
                                                  ", expected " + std::to_string(dtExpected_));           \
    } while (0)

// Stops the case: what follows depends on it.
#define DT_REQUIRE(condition)                                                               \
    do                                                                                      \
    {                                                                                       \
        if (!(condition))                                                                   \
            throw desktop::Failure(std::string(__FILE__) + ":" + std::to_string(__LINE__) + \
                                   ": required: " #condition);                              \
    } while (0)

// ---------------------------------------------------------------------------------------------
// Context

struct Context
{
    std::wstring exe;       // scratchpad.exe
    std::wstring artifacts; // where captures go; the sandbox runner copies them back to the host
    std::wstring work;      // this case's own empty folder for files
    std::wstring caseName;
};

inline Context &Ctx()
{
    static Context context;
    return context;
}

inline bool WaitUntil(const std::function<bool()> &condition, DWORD timeoutMs, DWORD pollMs = 50)
{
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;)
    {
        if (condition())
            return true;
        if (GetTickCount64() >= deadline)
            return false;
        Sleep(pollMs);
    }
}

inline bool StartsWith(const std::wstring &text, const std::wstring &prefix)
{
    return text.compare(0, prefix.size(), prefix) == 0;
}

inline bool Contains(const std::wstring &text, const std::wstring &part)
{
    return text.find(part) != std::wstring::npos;
}

// RichEdit's WM_GETTEXT may give paragraph ends as CR or CR LF; this keeps CR only.
inline std::wstring CrOnly(const std::wstring &text)
{
    std::wstring result;
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n')
            continue;
        result += text[i] == L'\n' ? L'\r' : text[i];
    }
    return result;
}

// ---------------------------------------------------------------------------------------------
// Files and folders

inline std::wstring EnvironmentValue(const wchar_t *name)
{
    std::vector<wchar_t> buffer(32768, L'\0');
    const DWORD length = GetEnvironmentVariableW(name, buffer.data(), static_cast<DWORD>(buffer.size()));
    return (length && length < buffer.size()) ? std::wstring(buffer.data(), length) : std::wstring();
}

inline void DeleteTree(const std::wstring &folder)
{
    WIN32_FIND_DATAW data = {};
    HANDLE search = FindFirstFileW((folder + L"\\*").c_str(), &data);
    if (search != INVALID_HANDLE_VALUE)
    {
        do
        {
            const std::wstring name = data.cFileName;
            if (name == L"." || name == L"..")
                continue;
            const std::wstring path = folder + L"\\" + name;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                DeleteTree(path);
            else
            {
                SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(path.c_str());
            }
        } while (FindNextFileW(search, &data));
        FindClose(search);
    }
    RemoveDirectoryW(folder.c_str());
}

inline std::wstring WorkPath(const std::wstring &name)
{
    return Ctx().work + L"\\" + name;
}

inline bool FileExists(const std::wstring &path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

inline void WriteBytes(const std::wstring &path, const std::vector<uint8_t> &data)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DT_REQUIRE(file != INVALID_HANDLE_VALUE);
    DWORD written = 0;
    const BOOL ok = data.empty() || WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    CloseHandle(file);
    DT_REQUIRE(ok && written == data.size());
}

inline std::vector<uint8_t> ReadBytes(const std::wstring &path)
{
    std::vector<uint8_t> data;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return data;
    LARGE_INTEGER size = {};
    if (GetFileSizeEx(file, &size) && size.QuadPart < 64 * 1024 * 1024)
    {
        data.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        if (!data.empty() && (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) || read != data.size()))
            data.clear();
    }
    CloseHandle(file);
    return data;
}

inline std::vector<uint8_t> Utf8Bytes(const std::wstring &text)
{
    const std::string utf8 = Narrow(text);
    return std::vector<uint8_t>(utf8.begin(), utf8.end());
}

inline std::vector<uint8_t> Utf16Bytes(const std::wstring &text, bool bigEndian)
{
    std::vector<uint8_t> bytes;
    for (wchar_t c : text)
    {
        const uint8_t low = static_cast<uint8_t>(c & 0xFF);
        const uint8_t high = static_cast<uint8_t>((c >> 8) & 0xFF);
        bytes.push_back(bigEndian ? high : low);
        bytes.push_back(bigEndian ? low : high);
    }
    return bytes;
}

inline std::vector<uint8_t> Concat(std::vector<uint8_t> first, const std::vector<uint8_t> &second)
{
    first.insert(first.end(), second.begin(), second.end());
    return first;
}

inline std::string Hex(const std::vector<uint8_t> &data)
{
    std::string text;
    char piece[4];
    for (size_t i = 0; i < data.size() && i < 256; ++i)
    {
        std::snprintf(piece, sizeof(piece), "%02X ", data[i]);
        text += piece;
    }
    if (data.size() > 256)
        text += "...";
    return text;
}

#define DT_CHECK_BYTES(actual, expected)                                                               \
    do                                                                                                 \
    {                                                                                                  \
        const std::vector<uint8_t> dtActual_ = (actual);                                               \
        const std::vector<uint8_t> dtExpected_ = (expected);                                           \
        if (dtActual_ != dtExpected_)                                                                  \
            desktop::Fail(__FILE__, __LINE__, std::string(#actual) + " is [" + desktop::Hex(dtActual_) + \
                                                  "], expected [" + desktop::Hex(dtExpected_) + "]");  \
    } while (0)

// ---------------------------------------------------------------------------------------------
// Registry and recovery folder

constexpr const wchar_t *SettingsKey = L"Software\\Scratchpad";
constexpr const wchar_t *LegacyKey = L"Software\\LegacyNotepad";

inline bool KeyExists(const wchar_t *key)
{
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_READ, &handle) != ERROR_SUCCESS)
        return false;
    RegCloseKey(handle);
    return true;
}

// The value, or `missing` when there is none.
inline long long Dword(const wchar_t *key, const wchar_t *name, long long missing = -1)
{
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return missing;
    return static_cast<long long>(value);
}

inline std::wstring String(const wchar_t *key, const wchar_t *name)
{
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < sizeof(wchar_t))
        return std::wstring();
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, &value[0], &size) != ERROR_SUCCESS)
        return std::wstring();
    value.resize(wcsnlen(value.c_str(), value.size()));
    return value;
}

inline void SetDword(const wchar_t *key, const wchar_t *name, DWORD value)
{
    DT_REQUIRE(RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS);
}

inline void SetString(const wchar_t *key, const wchar_t *name, const std::wstring &value)
{
    DT_REQUIRE(RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_SZ, value.c_str(),
                               static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
}

inline std::wstring RecoveryDir()
{
    return EnvironmentValue(L"LOCALAPPDATA") + L"\\Scratchpad\\Recovery";
}

// Recovery files with this suffix (".draft", ".cleared", ".window").
inline std::vector<std::wstring> RecoveryFiles(const std::wstring &suffix)
{
    std::vector<std::wstring> files;
    WIN32_FIND_DATAW data = {};
    HANDLE search = FindFirstFileW((RecoveryDir() + L"\\{*" + suffix).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return files;
    do
    {
        const std::wstring name = data.cFileName;
        if (name.size() == 38 + suffix.size() && name.compare(38, std::wstring::npos, suffix) == 0)
            files.push_back(RecoveryDir() + L"\\" + name);
    } while (FindNextFileW(search, &data));
    FindClose(search);
    return files;
}

// The text of a recovery snapshot (recovery.cpp: a 20-byte header, the original path, the text).
inline bool ReadDraftText(const std::wstring &path, std::wstring &text)
{
    const std::vector<uint8_t> data = ReadBytes(path);
    if (data.size() < 20)
        return false;
    DWORD header[5] = {};
    std::memcpy(header, data.data(), sizeof(header));
    const size_t expected = 20 + (static_cast<size_t>(header[3]) + header[4]) * sizeof(wchar_t);
    if (header[0] != 1 || data.size() != expected)
        return false;
    text.assign(reinterpret_cast<const wchar_t *>(data.data() + 20 + header[3] * sizeof(wchar_t)), header[4]);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Processes and windows

inline bool SameExe(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return false;
    std::vector<wchar_t> path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const bool same = QueryFullProcessImageNameW(process, 0, path.data(), &size) && _wcsicmp(path.data(), Ctx().exe.c_str()) == 0;
    CloseHandle(process);
    return same;
}

// Process ids of every running copy of the scratchpad.exe under test.
inline std::vector<DWORD> AppProcesses()
{
    std::vector<DWORD> ids;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return ids;
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry))
    {
        do
        {
            if (_wcsicmp(entry.szExeFile, L"scratchpad.exe") == 0 && SameExe(entry.th32ProcessID))
                ids.push_back(entry.th32ProcessID);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return ids;
}

inline void KillProcess(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (!process)
        return;
    TerminateProcess(process, 0xDEAD);
    WaitForSingleObject(process, 10000);
    CloseHandle(process);
}

// Ends every copy of scratchpad.exe under test, by process id.
inline void KillStrays()
{
    for (DWORD pid : AppProcesses())
    {
        Log("note: killing leftover scratchpad.exe, process %lu", static_cast<unsigned long>(pid));
        KillProcess(pid);
    }
}

struct WindowQuery
{
    DWORD pid;
    const wchar_t *className;
    std::vector<HWND> found;
};

inline BOOL CALLBACK CollectTopWindow(HWND hwnd, LPARAM data)
{
    WindowQuery &query = *reinterpret_cast<WindowQuery *>(data);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if ((query.pid && pid != query.pid) || !IsWindowVisible(hwnd))
        return TRUE;
    if (query.className)
    {
        wchar_t name[64] = {};
        if (!GetClassNameW(hwnd, name, ARRAYSIZE(name)) || wcscmp(name, query.className) != 0)
            return TRUE;
    }
    query.found.push_back(hwnd);
    return TRUE;
}

// Visible top-level windows of a process (any process when pid is 0), optionally of one class.
inline std::vector<HWND> TopWindows(DWORD pid, const wchar_t *className)
{
    WindowQuery query{pid, className, {}};
    EnumWindows(CollectTopWindow, reinterpret_cast<LPARAM>(&query));
    return query.found;
}

inline DWORD WindowProcess(HWND hwnd)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid;
}

// Every visible Scratchpad main window of the exe under test.
inline std::vector<HWND> AppWindows()
{
    std::vector<HWND> windows;
    for (HWND hwnd : TopWindows(0, L"NotepadClass"))
        if (SameExe(WindowProcess(hwnd)))
            windows.push_back(hwnd);
    return windows;
}

inline std::wstring ControlText(HWND hwnd)
{
    DWORD_PTR length = 0;
    if (!SendMessageTimeoutW(hwnd, WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG, 5000, &length))
        return std::wstring();
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    DWORD_PTR copied = 0;
    if (!SendMessageTimeoutW(hwnd, WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(&text[0]), SMTO_ABORTIFHUNG, 5000, &copied))
        return std::wstring();
    text.resize((std::min)(static_cast<size_t>(copied), text.size() - 1));
    return text;
}

inline bool SetControlText(HWND hwnd, const std::wstring &text)
{
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(hwnd, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()), SMTO_ABORTIFHUNG, 5000, &result) != 0;
}

// A visible dialog (#32770) of the process for which the predicate holds.
inline HWND FindDialog(DWORD pid, const std::function<bool(HWND)> &match)
{
    for (HWND hwnd : TopWindows(pid, L"#32770"))
        if (match(hwnd))
            return hwnd;
    return nullptr;
}

inline HWND WaitDialog(DWORD pid, const std::function<bool(HWND)> &match, DWORD timeoutMs = 10000)
{
    HWND found = nullptr;
    WaitUntil([&] { return (found = FindDialog(pid, match)) != nullptr; }, timeoutMs);
    return found;
}

// A message box's text: its static control has the ID 0xFFFF.
inline std::wstring MessageText(HWND box)
{
    HWND text = GetDlgItem(box, 0xFFFF);
    return text ? ControlText(text) : std::wstring();
}

inline bool IsMessageBox(HWND hwnd)
{
    return GetDlgItem(hwnd, 0xFFFF) != nullptr;
}

// A message box of the process whose text contains `part` (any message box when part is empty).
inline HWND WaitMessageBox(DWORD pid, const std::wstring &part, DWORD timeoutMs = 10000)
{
    return WaitDialog(pid, [&](HWND hwnd) { return IsMessageBox(hwnd) && Contains(MessageText(hwnd), part); }, timeoutMs);
}

// A message box with only an OK button gives that button the ID IDCANCEL, so Esc works.
inline int ButtonId(HWND dialog, int id)
{
    if (id == IDOK && !GetDlgItem(dialog, IDOK) && GetDlgItem(dialog, IDCANCEL))
        return IDCANCEL;
    return id;
}

// Presses a dialog button without waiting for what it does (it may open another modal window).
inline void PressButton(HWND dialog, int id)
{
    id = ButtonId(dialog, id);
    PostMessageW(dialog, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), reinterpret_cast<LPARAM>(GetDlgItem(dialog, id)));
}

// Presses a button and waits for its handler to return. False when it did not return in time,
// for example because it opened a message box.
inline bool PressButtonAndWait(HWND dialog, int id, DWORD timeoutMs = 5000)
{
    id = ButtonId(dialog, id);
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(dialog, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), reinterpret_cast<LPARAM>(GetDlgItem(dialog, id)),
                               SMTO_NORMAL, timeoutMs, &result) != 0;
}

inline bool DismissDialog(HWND dialog, int id)
{
    PressButton(dialog, id);
    return WaitUntil([&] { return !IsWindow(dialog) || !IsWindowVisible(dialog); }, 5000);
}

// Memory in another process, for messages whose pointers Windows does not marshal.
class RemoteBuffer
{
public:
    RemoteBuffer(HANDLE process, size_t size) : process_(process), size_(size)
    {
        address_ = VirtualAllocEx(process, nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        DT_REQUIRE(address_ != nullptr);
    }
    ~RemoteBuffer()
    {
        if (address_)
            VirtualFreeEx(process_, address_, 0, MEM_RELEASE);
    }
    RemoteBuffer(const RemoteBuffer &) = delete;
    RemoteBuffer &operator=(const RemoteBuffer &) = delete;

    LPARAM Param() const { return reinterpret_cast<LPARAM>(address_); }
    void Write(const void *data, size_t size)
    {
        SIZE_T written = 0;
        DT_REQUIRE(size <= size_ && WriteProcessMemory(process_, address_, data, size, &written) && written == size);
    }
    void Read(void *data, size_t size) const
    {
        SIZE_T read = 0;
        DT_REQUIRE(size <= size_ && ReadProcessMemory(process_, address_, data, size, &read) && read == size);
    }

private:
    HANDLE process_;
    void *address_ = nullptr;
    size_t size_;
};

// Starts scratchpad.exe and waits for it to exit. Returns its exit code, or -1 if it did not exit in time.
inline long RunAndWait(const std::wstring &arguments, DWORD timeoutMs)
{
    std::wstring command = L"\"" + Ctx().exe + L"\" " + arguments;
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    DT_REQUIRE(CreateProcessW(Ctx().exe.c_str(), &command[0], nullptr, nullptr, FALSE, 0, nullptr, Ctx().work.c_str(), &startup, &process));
    CloseHandle(process.hThread);
    long code = -1;
    if (WaitForSingleObject(process.hProcess, timeoutMs) == WAIT_OBJECT_0)
    {
        DWORD exitCode = 0;
        GetExitCodeProcess(process.hProcess, &exitCode);
        code = static_cast<long>(exitCode);
    }
    else
        TerminateProcess(process.hProcess, 0xDEAD);
    CloseHandle(process.hProcess);
    return code;
}

// One running scratchpad.exe and its main window.
class App
{
public:
    App() = default;
    App(const App &) = delete;
    App &operator=(const App &) = delete;
    ~App() { Kill(); }

    // Starts scratchpad.exe with these arguments (appended to the command line as they are) in the
    // case's work folder, or `directory`, and waits for its main window.
    void Launch(const std::wstring &arguments = L"", const std::wstring &directory = L"")
    {
        DT_REQUIRE(!process_.hProcess);
        std::wstring command = L"\"" + Ctx().exe + L"\"";
        if (!arguments.empty())
            command += L" " + arguments;
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        DT_REQUIRE(CreateProcessW(Ctx().exe.c_str(), &command[0], nullptr, nullptr, FALSE, 0, nullptr,
                                  directory.empty() ? Ctx().work.c_str() : directory.c_str(), &startup, &process_));
        Log("launched scratchpad.exe %s (process %lu)", Narrow(arguments).c_str(), static_cast<unsigned long>(process_.dwProcessId));
        WaitForInputIdle(process_.hProcess, 10000);
        const bool found = WaitUntil([&] {
            const auto windows = TopWindows(process_.dwProcessId, L"NotepadClass");
            main_ = windows.empty() ? nullptr : windows.front();
            return main_ != nullptr || !Running();
        }, 15000);
        DT_REQUIRE(found && main_ != nullptr);
    }

    // Takes over a scratchpad.exe that something else started, by its main window.
    void Adopt(HWND window)
    {
        DT_REQUIRE(!process_.hProcess);
        process_.dwProcessId = WindowProcess(window);
        process_.hProcess = OpenProcess(PROCESS_ALL_ACCESS, FALSE, process_.dwProcessId);
        DT_REQUIRE(process_.hProcess != nullptr);
        main_ = window;
    }

    DWORD Pid() const { return process_.dwProcessId; }
    HWND Main() const { return main_; }
    HWND Editor() const { return GetDlgItem(main_, IDC_EDITOR); }
    HWND StatusBar() const { return GetDlgItem(main_, IDC_STATUSBAR); }

    bool Running() const { return process_.hProcess && WaitForSingleObject(process_.hProcess, 0) == WAIT_TIMEOUT; }

    DWORD ExitCode() const
    {
        DWORD code = STILL_ACTIVE;
        GetExitCodeProcess(process_.hProcess, &code);
        return code;
    }

    // Sends a menu command and waits for it to finish. False if it did not finish in time (it may
    // have opened a modal window).
    bool Command(UINT id, DWORD timeoutMs = 10000) const
    {
        DWORD_PTR result = 0;
        return SendMessageTimeoutW(main_, WM_COMMAND, MAKEWPARAM(id, 0), 0, SMTO_NORMAL, timeoutMs, &result) != 0;
    }

    // Posts a menu command that opens a modal window, so the caller can deal with it.
    void PostCommand(UINT id) const { PostMessageW(main_, WM_COMMAND, MAKEWPARAM(id, 0), 0); }

    LRESULT Send(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, DWORD timeoutMs = 10000) const
    {
        DWORD_PTR result = 0;
        if (!SendMessageTimeoutW(hwnd, message, wParam, lParam, SMTO_NORMAL, timeoutMs, &result))
            Log("note: message 0x%X did not return in time", message);
        return static_cast<LRESULT>(result);
    }

    std::wstring Title() const { return ControlText(main_); }

    std::wstring Text() const { return CrOnly(ControlText(Editor())); }

    // Replaces the selection as a paste does: one undoable edit that marks the document modified.
    void Type(const std::wstring &text) const
    {
        Send(Editor(), EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
    }

    // Types characters one by one, as keystrokes do.
    void TypeKeys(const std::wstring &text) const
    {
        for (wchar_t c : text)
            Send(Editor(), WM_CHAR, static_cast<WPARAM>(c == L'\n' ? L'\r' : c), 1);
    }

    void SetText(const std::wstring &text) const
    {
        SetSel(0, -1);
        Type(text);
        Send(Editor(), EM_STOPGROUPTYPING, 0, 0);
    }

    void SetSel(LONG start, LONG end) const
    {
        Send(Editor(), EM_SETSEL, static_cast<WPARAM>(start), static_cast<LPARAM>(end));
    }

    CHARRANGE Sel() const
    {
        RemoteBuffer remote(process_.hProcess, sizeof(CHARRANGE));
        CHARRANGE range = {-1, -1};
        remote.Write(&range, sizeof(range));
        Send(Editor(), EM_EXGETSEL, 0, remote.Param());
        remote.Read(&range, sizeof(range));
        return range;
    }

    // Characters in the editor as RichEdit counts positions (each paragraph end is one).
    LONG Length() const
    {
        RemoteBuffer remote(process_.hProcess, sizeof(GETTEXTLENGTHEX));
        GETTEXTLENGTHEX query = {GTL_NUMCHARS | GTL_PRECISE, 1200};
        remote.Write(&query, sizeof(query));
        return static_cast<LONG>(Send(Editor(), EM_GETTEXTLENGTHEX, static_cast<WPARAM>(remote.Param()), 0));
    }

    void MoveToEnd() const
    {
        const LONG length = Length();
        SetSel(length, length);
    }

    std::wstring StatusPart(int part) const
    {
        HWND status = StatusBar();
        const LRESULT info = Send(status, SB_GETTEXTLENGTHW, static_cast<WPARAM>(part), 0);
        const size_t length = LOWORD(info);
        RemoteBuffer remote(process_.hProcess, (length + 1) * sizeof(wchar_t));
        Send(status, SB_GETTEXTW, static_cast<WPARAM>(part), remote.Param());
        std::wstring text(length + 1, L'\0');
        remote.Read(&text[0], text.size() * sizeof(wchar_t));
        text.resize(wcsnlen(text.c_str(), text.size()));
        return text;
    }

    bool MenuChecked(UINT id) const
    {
        const UINT state = GetMenuState(GetMenu(main_), id, MF_BYCOMMAND);
        return state != static_cast<UINT>(-1) && (state & MF_CHECKED) != 0;
    }

    // Closes the window as its close button does. A "save changes?" prompt gets `answer`; when
    // `expectPrompt` is false a prompt counts as a failure. True once the process has exited.
    bool Close(int answer = IDNO, bool expectPrompt = true, DWORD timeoutMs = 20000)
    {
        if (!Running())
            return true;
        PostMessageW(main_, WM_CLOSE, 0, 0);
        bool prompted = false;
        const bool exited = WaitUntil([&] {
            if (!Running())
                return true;
            HWND box = FindDialog(process_.dwProcessId, [](HWND hwnd) {
                return IsMessageBox(hwnd) && Contains(MessageText(hwnd), L"save changes");
            });
            if (box && !prompted)
            {
                prompted = true;
                if (!expectPrompt)
                    Fail(__FILE__, __LINE__, "closing asked: " + Narrow(MessageText(box)));
                PressButton(box, answer);
            }
            return false;
        }, timeoutMs);
        if (!exited)
            Log("note: process %lu did not exit after WM_CLOSE", static_cast<unsigned long>(process_.dwProcessId));
        return exited;
    }

    // Ends the process at once, as a crash would.
    void Kill()
    {
        if (process_.hProcess)
        {
            if (Running())
            {
                TerminateProcess(process_.hProcess, 0xDEAD);
                WaitForSingleObject(process_.hProcess, 10000);
            }
            CloseHandle(process_.hProcess);
        }
        if (process_.hThread)
            CloseHandle(process_.hThread);
        process_ = {};
        main_ = nullptr;
    }

    bool WaitTitle(const std::wstring &title, DWORD timeoutMs = 10000) const
    {
        return WaitUntil([&] { return Title() == title; }, timeoutMs);
    }

private:
    PROCESS_INFORMATION process_ = {};
    HWND main_ = nullptr;
};

// ---------------------------------------------------------------------------------------------
// Captures

struct Image
{
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels; // 0x00RRGGBB, top row first

    uint32_t At(int x, int y) const { return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)]; }
    bool Empty() const { return pixels.empty(); }
};

// The window as the screen shows it, frame included: PrintWindow with PW_RENDERFULLCONTENT.
inline Image CaptureWindow(HWND hwnd)
{
    Image image;
    RECT rect = {};
    if (!GetWindowRect(hwnd, &rect))
        return image;
    image.width = rect.right - rect.left;
    image.height = rect.bottom - rect.top;
    if (image.width <= 0 || image.height <= 0)
        return Image();
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = image.width;
    info.bmiHeader.biHeight = -image.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap && bits)
    {
        HGDIOBJ old = SelectObject(memory, bitmap);
        const BOOL printed = PrintWindow(hwnd, memory, PW_RENDERFULLCONTENT);
        GdiFlush();
        if (printed)
        {
            const uint32_t *source = static_cast<const uint32_t *>(bits);
            image.pixels.assign(source, source + static_cast<size_t>(image.width) * static_cast<size_t>(image.height));
            for (auto &pixel : image.pixels)
                pixel &= 0x00FFFFFF;
        }
        SelectObject(memory, old);
    }
    if (bitmap)
        DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    if (image.pixels.empty())
        return Image();
    return image;
}

// Where a screen rectangle lies inside `outer`'s window rectangle.
inline RECT RectIn(HWND outer, const RECT &screenRect)
{
    RECT window = {};
    GetWindowRect(outer, &window);
    RECT result = screenRect;
    OffsetRect(&result, -window.left, -window.top);
    return result;
}

inline RECT RectIn(HWND outer, HWND inner)
{
    RECT rect = {};
    GetWindowRect(inner, &rect);
    return RectIn(outer, rect);
}

inline Image Crop(const Image &image, RECT rect)
{
    rect.left = (std::max)(0L, rect.left);
    rect.top = (std::max)(0L, rect.top);
    rect.right = (std::min)(static_cast<LONG>(image.width), rect.right);
    rect.bottom = (std::min)(static_cast<LONG>(image.height), rect.bottom);
    Image result;
    if (image.Empty() || rect.right <= rect.left || rect.bottom <= rect.top)
        return result;
    result.width = rect.right - rect.left;
    result.height = rect.bottom - rect.top;
    result.pixels.reserve(static_cast<size_t>(result.width) * static_cast<size_t>(result.height));
    for (int y = rect.top; y < rect.bottom; ++y)
        for (int x = rect.left; x < rect.right; ++x)
            result.pixels.push_back(image.At(x, y));
    return result;
}

// Mean brightness, 0 (black) to 255 (white); -1 for an empty image.
inline double MeanLuma(const Image &image)
{
    if (image.Empty())
        return -1;
    double total = 0;
    for (uint32_t pixel : image.pixels)
        total += 0.299 * ((pixel >> 16) & 0xFF) + 0.587 * ((pixel >> 8) & 0xFF) + 0.114 * (pixel & 0xFF);
    return total / static_cast<double>(image.pixels.size());
}

struct Difference
{
    size_t count = 0; // pixels whose colour differs by more than the threshold in any channel
    RECT bounds = {0, 0, 0, 0};
    bool sizeMismatch = false;
};

inline Difference Compare(const Image &a, const Image &b, int threshold = 24)
{
    Difference diff;
    if (a.width != b.width || a.height != b.height || a.Empty())
    {
        diff.sizeMismatch = true;
        return diff;
    }
    diff.bounds = {a.width, a.height, -1, -1};
    for (int y = 0; y < a.height; ++y)
    {
        for (int x = 0; x < a.width; ++x)
        {
            const uint32_t p = a.At(x, y), q = b.At(x, y);
            int most = 0;
            for (int shift = 0; shift <= 16; shift += 8)
            {
                const int delta = static_cast<int>((p >> shift) & 0xFF) - static_cast<int>((q >> shift) & 0xFF);
                most = (std::max)(most, delta < 0 ? -delta : delta);
            }
            if (most > threshold)
            {
                ++diff.count;
                diff.bounds.left = (std::min)(diff.bounds.left, static_cast<LONG>(x));
                diff.bounds.top = (std::min)(diff.bounds.top, static_cast<LONG>(y));
                diff.bounds.right = (std::max)(diff.bounds.right, static_cast<LONG>(x + 1));
                diff.bounds.bottom = (std::max)(diff.bounds.bottom, static_cast<LONG>(y + 1));
            }
        }
    }
    if (!diff.count)
        diff.bounds = {0, 0, 0, 0};
    return diff;
}

// A difference no wider than a caret: a blinking caret, not a painting fault.
inline bool CaretOnly(const Difference &diff)
{
    return !diff.sizeMismatch && (diff.count == 0 || diff.bounds.right - diff.bounds.left <= 4);
}

inline std::string Describe(const Difference &diff)
{
    if (diff.sizeMismatch)
        return "sizes differ";
    char text[128];
    std::snprintf(text, sizeof(text), "%llu pixels differ, within (%ld,%ld)-(%ld,%ld)", static_cast<unsigned long long>(diff.count),
                  static_cast<long>(diff.bounds.left), static_cast<long>(diff.bounds.top), static_cast<long>(diff.bounds.right),
                  static_cast<long>(diff.bounds.bottom));
    return text;
}

// Saves a PNG as <artifacts>\<case>-<name>.png and returns its path.
inline std::wstring SavePng(const Image &image, const std::wstring &name)
{
    if (image.Empty())
    {
        Log("note: capture %s is empty, not saved", Narrow(name).c_str());
        return std::wstring();
    }
    static const CLSID pngEncoder = {0x557CF406, 0x1A04, 0x11D3, {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}};
    const std::wstring path = Ctx().artifacts + L"\\" + Ctx().caseName + L"-" + name + L".png";
    std::vector<uint32_t> pixels = image.pixels;
    Gdiplus::Bitmap bitmap(image.width, image.height, image.width * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE *>(pixels.data()));
    if (bitmap.Save(path.c_str(), &pngEncoder, nullptr) != Gdiplus::Ok)
    {
        Log("note: could not save %s", Narrow(path).c_str());
        return std::wstring();
    }
    Log("artifact: %s", Narrow(path).c_str());
    return path;
}

// Captures until two captures in a row match (a blinking caret aside), so painting has finished.
inline Image SettledCapture(HWND hwnd, DWORD timeoutMs = 3000)
{
    Image last = CaptureWindow(hwnd);
    Image current;
    WaitUntil([&] {
        current = CaptureWindow(hwnd);
        const bool settled = CaretOnly(Compare(last, current));
        last = current;
        return settled;
    }, timeoutMs, 150);
    return current.Empty() ? last : current;
}

// ---------------------------------------------------------------------------------------------
// Entry point

using Cases = std::map<std::string, std::function<void()>>;

inline void ResetAppState()
{
    RegDeleteTreeW(HKEY_CURRENT_USER, SettingsKey);
    RegDeleteKeyW(HKEY_CURRENT_USER, SettingsKey);
    RegDeleteTreeW(HKEY_CURRENT_USER, LegacyKey);
    RegDeleteKeyW(HKEY_CURRENT_USER, LegacyKey);
    DeleteTree(RecoveryDir());
}

inline void SetDpiAware()
{
    using Fn = BOOL(WINAPI *)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
    const auto set = user32 ? reinterpret_cast<Fn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")) : nullptr;
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
    if (set)
        set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

inline std::wstring Backslashes(std::wstring path)
{
    for (auto &c : path)
        if (c == L'/')
            c = L'\\';
    return path;
}

inline int Run(const Cases &cases)
{
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 4)
    {
        Log("usage: <test> <scratchpad.exe> <artifacts folder> <case>");
        return 2;
    }
    Context &context = Ctx();
    context.exe = Backslashes(argv[1]);
    context.artifacts = Backslashes(argv[2]);
    context.caseName = argv[3];
    LocalFree(argv);

    const auto test = cases.find(Narrow(context.caseName));
    if (test == cases.end())
    {
        Log("unknown case %s", Narrow(context.caseName).c_str());
        return 2;
    }
    if (EnvironmentValue(L"SANDBOX_TESTS") != L"1")
    {
        Log("SKIPPED: desktop tests open windows, so they run only in Windows Sandbox (SANDBOX_TESTS=1, set by Invoke-SandboxTests.ps1).");
        return 77;
    }

    SetDpiAware();
    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr);

    SHCreateDirectoryExW(nullptr, context.artifacts.c_str(), nullptr);
    context.work = EnvironmentValue(L"TEMP") + L"\\scratchpad-desktop\\" + context.caseName;
    DeleteTree(context.work);
    SHCreateDirectoryExW(nullptr, context.work.c_str(), nullptr);

    KillStrays();
    ResetAppState();
    bool skipped = false;
    try
    {
        Log("case %s", Narrow(context.caseName).c_str());
        test->second();
    }
    catch (const Skip &skip)
    {
        Log("SKIPPED: %s", skip.what());
        skipped = true;
    }
    catch (const std::exception &error)
    {
        Fail(__FILE__, __LINE__, error.what());
    }
    KillStrays();
    ResetAppState();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    if (FailureCount())
    {
        Log("%d check(s) failed", FailureCount());
        return 1;
    }
    if (skipped)
        return 77;
    Log("passed");
    return 0;
}

} // namespace desktop
