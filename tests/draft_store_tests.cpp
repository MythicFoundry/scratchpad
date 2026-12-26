/*
  Unit tests for src/core/draft_store.cpp: writing and reading recovery snapshots, cleared drafts,
  window placements, listing drafts and tidying the recovery folder. Each test works in its own new
  folder under %TEMP% and removes it afterwards; the real recovery folder is never touched. Opens no
  windows: each failed check prints its location and the program exits with a non-zero status.
*/

#include "core/draft_store.h"
#include <objbase.h>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <set>
#include <string>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(condition)                                                                   \
    do                                                                                     \
    {                                                                                      \
        ++g_checks;                                                                        \
        if (!(condition))                                                                  \
        {                                                                                  \
            ++g_failures;                                                                  \
            std::printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);    \
        }                                                                                  \
    } while (0)

static std::wstring g_temp;
static int g_folders = 0;

// A new, empty folder for one test.
static std::wstring NewFolder()
{
    const auto folder = g_temp + L"scratchpad-draft-store-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(++g_folders);
    if (!CreateDirectoryW(folder.c_str(), nullptr))
    {
        std::printf("could not create a test folder\n");
        ++g_failures;
    }
    return folder;
}

// Deletes a test folder and everything in it (files and one level of subfolders).
static void RemoveFolder(const std::wstring &folder)
{
    if (folder.compare(0, g_temp.size(), g_temp) != 0)
        return;
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((folder + L"\\*").c_str(), &data);
    if (search != INVALID_HANDLE_VALUE)
    {
        do
        {
            const std::wstring name = data.cFileName;
            if (name == L"." || name == L"..")
                continue;
            const auto path = folder + L"\\" + name;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                RemoveDirectoryW(path.c_str());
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

static std::wstring NewId()
{
    GUID guid{};
    wchar_t id[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, ARRAYSIZE(id)))
        return L"";
    return id;
}

static bool Exists(const std::wstring &path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static bool Put(const std::wstring &path, const void *data, DWORD size)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    const bool ok = !size || (WriteFile(file, data, size, &written, nullptr) && written == size);
    CloseHandle(file);
    return ok;
}

static std::vector<BYTE> Get(const std::wstring &path)
{
    std::vector<BYTE> data;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return data;
    LARGE_INTEGER size{};
    GetFileSizeEx(file, &size);
    data.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!data.empty())
        ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr);
    CloseHandle(file);
    return data;
}

static int CountFiles(const std::wstring &folder, const wchar_t *pattern = L"*")
{
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((folder + L"\\" + pattern).c_str(), &data);
    int count = 0;
    if (search == INVALID_HANDLE_VALUE)
        return 0;
    do
        count += !(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    while (FindNextFileW(search, &data));
    FindClose(search);
    return count;
}

// Sets a file's last-write time to hours before now (negative: after now).
static bool Age(const std::wstring &path, double hours)
{
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER time{};
    time.LowPart = now.dwLowDateTime;
    time.HighPart = now.dwHighDateTime;
    const auto offset = static_cast<long long>(hours * 60 * 60 * 10000000);
    time.QuadPart = static_cast<ULONGLONG>(static_cast<long long>(time.QuadPart) - offset);
    FILETIME written{};
    written.dwLowDateTime = time.LowPart;
    written.dwHighDateTime = time.HighPart;
    HANDLE file = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const bool ok = SetFileTime(file, nullptr, nullptr, &written) != FALSE;
    CloseHandle(file);
    return ok;
}

// Stands in for recovery's mutexes: every draft can be taken except those in held. Counts takes and
// releases so a test can tell every claim was given back.
struct FakeClaims
{
    std::set<std::wstring> held;
    int taken = 0;
    int released = 0;
    DraftClaims Get()
    {
        return {[this](const std::wstring &id) -> HANDLE
                {
                    if (held.count(id))
                        return nullptr;
                    ++taken;
                    return reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1));
                },
                [this](HANDLE) { ++released; }};
    }
};

static DraftSnapshot Snap(const std::wstring &text, const std::wstring &original = L"",
                          Encoding encoding = Encoding::UTF8, LineEnding lineEnding = LineEnding::CRLF)
{
    return {encoding, lineEnding, original, text};
}

static bool Same(const DraftSnapshot &left, const DraftSnapshot &right)
{
    return left.encoding == right.encoding && left.lineEnding == right.lineEnding &&
           left.original == right.original && left.text == right.text;
}

static bool RoundTrips(const std::wstring &folder, const DraftSnapshot &snapshot)
{
    const auto path = DraftPath(folder, NewId(), false);
    DraftSnapshot read{};
    const bool ok = WriteSnapshot(path, snapshot) && ReadSnapshot(path, read) && Same(read, snapshot) &&
                    !Exists(path + L".tmp") &&
                    Get(path).size() == 20 + 2 * (snapshot.original.size() + snapshot.text.size());
    DeleteFileW(path.c_str());
    return ok;
}

static void TestNaming()
{
    const auto id = NewId();
    CHECK(ValidDraftId(id));
    CHECK(DraftPath(L"C:\\R", id, false) == L"C:\\R\\" + id + L".draft");
    CHECK(DraftPath(L"C:\\R", id, true) == L"C:\\R\\" + id + L".cleared");
    CHECK(RecoveryPath(L"C:\\R", id, L".window") == L"C:\\R\\" + id + L".window");
    std::wstring lower = id;
    for (auto &character : lower)
        character = static_cast<wchar_t>(towlower(character));
    CHECK(ValidDraftId(lower));
    CHECK(!ValidDraftId(id.substr(1, 36)));                   // No braces.
    CHECK(!ValidDraftId(L"{00000000-0000-0000-0000-00000000000G}"));
    CHECK(!ValidDraftId(L""));
    CHECK(!ValidDraftId(L"{not-a-guid-at-all-just-38-characters}"));
}

static void TestSnapshotRoundTrip()
{
    const auto folder = NewFolder();
    CHECK(RoundTrips(folder, Snap(L"")));
    CHECK(RoundTrips(folder, Snap(L"hello\r\nworld", L"C:\\Users\\someone\\notes.txt")));
    // Non-ASCII text and path, including a character outside the BMP (a surrogate pair).
    CHECK(RoundTrips(folder, Snap(L"Gr\u00FC\u00DFe \u65E5\u672C\u8A9E \U0001F600 \u0645\u0631\u062D\u0628\u0627",
                                  L"C:\\D\u00E9j\u00E0\\\u30E1\u30E2.txt", Encoding::UTF16BE, LineEnding::LF)));
    // Every encoding and line ending survives.
    CHECK(RoundTrips(folder, Snap(L"a", L"", Encoding::ANSI, LineEnding::CR)));
    CHECK(RoundTrips(folder, Snap(L"a", L"", Encoding::UTF8BOM, LineEnding::CRLF)));
    CHECK(RoundTrips(folder, Snap(L"a", L"", Encoding::UTF16LE, LineEnding::LF)));
    // Embedded NULs in the text are kept (only the path may not hold one).
    CHECK(RoundTrips(folder, Snap(std::wstring(L"a\0b", 3))));

    // Several MB: 3.5 million characters, 7 MB on disk, with varied content.
    std::wstring large(3500000, L' ');
    for (size_t index = 0; index < large.size(); ++index)
        large[index] = static_cast<wchar_t>(L'!' + (index * 7919) % 0xD000);
    CHECK(RoundTrips(folder, Snap(large, L"C:\\big.log")));

    // Replacing an existing draft; a shorter text leaves nothing of the longer one.
    const auto path = DraftPath(folder, NewId(), false);
    CHECK(WriteSnapshot(path, Snap(L"a much longer first version")));
    CHECK(WriteSnapshot(path, Snap(L"short", L"C:\\x.txt", Encoding::ANSI)));
    DraftSnapshot read{};
    CHECK(ReadSnapshot(path, read) && Same(read, Snap(L"short", L"C:\\x.txt", Encoding::ANSI)));
    // A text limit reads only the start of the text.
    CHECK(ReadSnapshot(path, read, 3) && read.text == L"sho" && read.original == L"C:\\x.txt");
    CHECK(ReadSnapshot(path, read, 0) && read.text.empty());
    CHECK(CountFiles(folder) == 1);
    RemoveFolder(folder);
}

// The checked write either replaces the draft whole or leaves the previous one as it was, with no
// temporary file left behind. Comparing the read-back with what was meant to be written cannot be
// made to fail from outside (the temporary file is opened with no sharing, and nothing can change it
// between closing and reading it back), so these force the other failure points instead.
static void TestFailedWriteLeavesNoHalfDraft()
{
    const auto folder = NewFolder();
    const auto path = DraftPath(folder, NewId(), false);
    const DraftSnapshot previous = Snap(L"previous text", L"C:\\a.txt");
    CHECK(WriteSnapshot(path, previous));
    const auto bytes = Get(path);

    // The draft is open without delete sharing, so the rename over it fails.
    HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    CHECK(!WriteSnapshot(path, Snap(L"new text that must not land")));
    CloseHandle(lock);
    CHECK(Get(path) == bytes);
    CHECK(!Exists(path + L".tmp"));

    // The temporary file cannot be created.
    HANDLE temporary = CreateFileW((path + L".tmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(temporary != INVALID_HANDLE_VALUE);
    CHECK(!WriteSnapshot(path, Snap(L"blocked")));
    CloseHandle(temporary);
    DeleteFileW((path + L".tmp").c_str());
    CHECK(Get(path) == bytes);

    // The destination is a folder.
    const auto folderPath = DraftPath(folder, NewId(), false);
    CHECK(CreateDirectoryW(folderPath.c_str(), nullptr));
    CHECK(!WriteSnapshot(folderPath, Snap(L"x")));
    CHECK(!Exists(folderPath + L".tmp"));

    // The folder does not exist.
    CHECK(!WriteSnapshot(DraftPath(folder + L"\\missing", NewId(), false), Snap(L"x")));

    // A path longer than a snapshot can hold is refused before anything is written.
    CHECK(!WriteSnapshot(DraftPath(folder, NewId(), false), Snap(L"x", std::wstring(32768, L'a'))));

    DraftSnapshot read{};
    CHECK(ReadSnapshot(path, read) && Same(read, previous));
    CHECK(CountFiles(folder) == 1);
    RemoveFolder(folder);
}

static void TestCorruptSnapshots()
{
    const auto folder = NewFolder();
    const auto good = DraftPath(folder, NewId(), false);
    CHECK(WriteSnapshot(good, Snap(L"text", L"C:\\p")));
    const auto bytes = Get(good);
    DraftSnapshot read{};

    auto check = [&](std::vector<BYTE> data)
    {
        const auto path = DraftPath(folder, NewId(), false);
        Put(path, data.data(), static_cast<DWORD>(data.size()));
        const bool rejected = !ReadSnapshot(path, read);
        DeleteFileW(path.c_str());
        return rejected;
    };
    CHECK(check({}));                                                 // Empty.
    CHECK(check(std::vector<BYTE>(bytes.begin(), bytes.begin() + 10))); // Shorter than the header.
    CHECK(check(std::vector<BYTE>(bytes.begin(), bytes.end() - 2)));   // Text cut short.
    auto longer = bytes;
    longer.push_back(0);
    longer.push_back(0);
    CHECK(check(longer));                                              // Extra bytes.
    auto version = bytes;
    version[0] = 2;
    CHECK(check(version));
    auto encoding = bytes;
    encoding[4] = 5;
    CHECK(check(encoding));
    auto lineEnding = bytes;
    lineEnding[8] = 3;
    CHECK(check(lineEnding));
    auto nul = bytes;
    nul[20] = 0;
    nul[21] = 0;
    CHECK(check(nul));                                                 // A NUL in the path.
    CHECK(!ReadSnapshot(DraftPath(folder, NewId(), false), read));    // Missing.
    CHECK(ReadSnapshot(good, read));
    RemoveFolder(folder);
}

static void TestClearedAndDraft()
{
    const auto folder = NewFolder();
    FakeClaims claims;
    const auto open = NewId(), closed = NewId(), mine = NewId(), other = NewId();
    CHECK(WriteSnapshot(DraftPath(folder, open, false), Snap(L"open text", L"C:\\open.txt")));
    CHECK(WriteSnapshot(DraftPath(folder, closed, true),
                        Snap(L"line one\r\nline\ttwo and then a good deal more text than any preview shows",
                             L"C:\\closed.txt")));
    CHECK(WriteSnapshot(DraftPath(folder, mine, false), Snap(L"this window's own")));
    CHECK(WriteSnapshot(DraftPath(folder, other, false), Snap(L"another window's")));
    claims.held.insert(other);
    // Files that are not drafts are ignored.
    CHECK(Put(folder + L"\\{not-a-guid}.draft", "x", 1));
    CHECK(Put(RecoveryPath(folder, NewId(), L".window"), "x", 1));
    CHECK(Put(DraftPath(folder, NewId(), false) + L".tmp", "x", 1));
    CHECK(CreateDirectoryW(DraftPath(folder, NewId(), false).c_str(), nullptr));
    CHECK(Age(DraftPath(folder, open, false), 2));
    CHECK(Age(DraftPath(folder, closed, true), 1));

    size_t unreadable = 0;
    auto drafts = ListDrafts(folder, claims.Get(), mine, false, &unreadable);
    CHECK(unreadable == 0);
    CHECK(drafts.size() == 1);
    if (drafts.size() == 1)
    {
        CHECK(drafts[0].id == open && !drafts[0].cleared);
        CHECK(drafts[0].original == L"C:\\open.txt");
        CHECK(drafts[0].preview.empty()); // Drafts that reopen are listed without their text.
    }

    auto all = ListDrafts(folder, claims.Get(), mine, true, &unreadable);
    CHECK(unreadable == 0);
    CHECK(all.size() == 2);
    if (all.size() == 2)
    {
        // Newest first: the cleared draft was written an hour ago, the open one two.
        CHECK(all[0].id == closed && all[0].cleared && all[0].original == L"C:\\closed.txt");
        CHECK(all[0].preview == L"line one  line two and then a good deal more tex"); // 48, controls as spaces.
        CHECK(all[1].id == open && !all[1].cleared && all[1].preview == L"open text");
    }
    CHECK(claims.taken == claims.released);

    // Setting a draft aside and taking it back.
    CHECK(MoveDraft(folder, open, true));
    CHECK(!Exists(DraftPath(folder, open, false)) && Exists(DraftPath(folder, open, true)));
    CHECK(ListDrafts(folder, claims.Get(), mine, false).empty());
    CHECK(ListDrafts(folder, claims.Get(), mine, true).size() == 2);
    CHECK(MoveDraft(folder, open, false));
    CHECK(Exists(DraftPath(folder, open, false)) && !Exists(DraftPath(folder, open, true)));
    // Nothing to move: fails with the error SetAside looks for.
    const auto missing = NewId();
    CHECK(!MoveDraft(folder, missing, true) && GetLastError() == ERROR_FILE_NOT_FOUND);
    // Without an exclusion this window's draft is listed too; when released, the other's is.
    claims.held.clear();
    CHECK(ListDrafts(folder, claims.Get(), L"", false).size() == 3);
    CHECK(ListDrafts(L"", claims.Get(), L"", true).empty());
    CHECK(ListDrafts(folder + L"\\missing", claims.Get(), L"", true).empty());
    CHECK(claims.taken == claims.released);
    RemoveFolder(folder);
}

static void TestWindowPlacement()
{
    const auto folder = NewFolder();
    FakeClaims claims;
    const auto id = NewId();
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    placement.showCmd = SW_SHOWMAXIMIZED;
    placement.flags = WPF_RESTORETOMAXIMIZED;
    placement.rcNormalPosition = {-1200, 40, -300, 700};
    CHECK(WriteSnapshot(DraftPath(folder, id, false), Snap(L"text")));
    CHECK(WritePlacement(folder, id, placement));
    CHECK(!Exists(RecoveryPath(folder, id, L".window.tmp")));
    WINDOWPLACEMENT read{};
    CHECK(ReadPlacement(folder, id, read));
    CHECK(std::memcmp(&read, &placement, sizeof(read)) == 0);
    placement.showCmd = SW_SHOWNORMAL;
    CHECK(WritePlacement(folder, id, placement));
    CHECK(ReadPlacement(folder, id, read) && read.showCmd == SW_SHOWNORMAL);

    // A placement file of the wrong size, or with a bad length, is not used.
    const auto window = RecoveryPath(folder, id, L".window");
    auto bytes = Get(window);
    WINDOWPLACEMENT untouched{};
    CHECK(Put(window, bytes.data(), static_cast<DWORD>(bytes.size() - 1)));
    CHECK(!ReadPlacement(folder, id, untouched) && untouched.length == 0);
    bytes[4] = 0; // placement.length
    CHECK(Put(window, bytes.data(), static_cast<DWORD>(bytes.size())));
    CHECK(!ReadPlacement(folder, id, untouched));
    CHECK(WritePlacement(folder, id, placement));
    bytes = Get(window);
    bytes[0] = 9; // version
    CHECK(Put(window, bytes.data(), static_cast<DWORD>(bytes.size())));
    CHECK(!ReadPlacement(folder, id, untouched));
    CHECK(!ReadPlacement(folder, NewId(), untouched));

    // Tidy keeps a placement while its draft, open or cleared, exists.
    CHECK(WritePlacement(folder, id, placement));
    const auto cleared = NewId();
    CHECK(WriteSnapshot(DraftPath(folder, cleared, true), Snap(L"cleared")));
    CHECK(WritePlacement(folder, cleared, placement));
    TidyDrafts(folder, claims.Get());
    CHECK(Exists(window) && Exists(RecoveryPath(folder, cleared, L".window")));

    // Removing a draft removes its placement too; removing one already gone succeeds.
    CHECK(RemoveDraftFiles(folder, id));
    CHECK(!Exists(DraftPath(folder, id, false)) && !Exists(window));
    CHECK(RemoveDraftFiles(folder, id));
    CHECK(RemoveDraftFiles(folder, NewId()));
    // A draft that cannot be deleted is reported.
    const auto locked = NewId();
    CHECK(WriteSnapshot(DraftPath(folder, locked, false), Snap(L"locked")));
    HANDLE lock = CreateFileW(DraftPath(folder, locked, false).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    CHECK(!RemoveDraftFiles(folder, locked));
    CloseHandle(lock);
    CHECK(Exists(DraftPath(folder, locked, false)));
    RemoveFolder(folder);
}

static void TestTidyAge()
{
    const auto folder = NewFolder();
    FakeClaims claims;
    const auto fresh = NewId(), stale = NewId(), staleHeld = NewId(), oldDraft = NewId();
    CHECK(WriteSnapshot(DraftPath(folder, fresh, true), Snap(L"fresh")));
    CHECK(WriteSnapshot(DraftPath(folder, stale, true), Snap(L"stale")));
    CHECK(WriteSnapshot(DraftPath(folder, staleHeld, true), Snap(L"held")));
    CHECK(WriteSnapshot(DraftPath(folder, oldDraft, false), Snap(L"active, but old")));
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    CHECK(WritePlacement(folder, stale, placement));
    CHECK(WritePlacement(folder, oldDraft, placement));
    CHECK(Age(DraftPath(folder, fresh, true), static_cast<double>(DraftKeepDays * 24 - 1)));
    CHECK(Age(DraftPath(folder, stale, true), static_cast<double>(DraftKeepDays * 24 + 1)));
    CHECK(Age(DraftPath(folder, staleHeld, true), static_cast<double>(DraftKeepDays * 24 + 1)));
    CHECK(Age(DraftPath(folder, oldDraft, false), 24 * 365));
    CHECK(Age(RecoveryPath(folder, oldDraft, L".window"), 24 * 365));
    claims.held.insert(staleHeld);

    TidyDrafts(folder, claims.Get());
    CHECK(Exists(DraftPath(folder, fresh, true)));
    CHECK(!Exists(DraftPath(folder, stale, true)));
    CHECK(!Exists(RecoveryPath(folder, stale, L".window")));
    CHECK(Exists(DraftPath(folder, staleHeld, true)));        // Another window holds it.
    CHECK(Exists(DraftPath(folder, oldDraft, false)));        // Drafts that reopen are never deleted.
    CHECK(Exists(RecoveryPath(folder, oldDraft, L".window")));
    CHECK(claims.taken == claims.released);

    // Once released, the held one goes too.
    claims.held.clear();
    TidyDrafts(folder, claims.Get());
    CHECK(!Exists(DraftPath(folder, staleHeld, true)));
    CHECK(CountFiles(folder) == 3);
    RemoveFolder(folder);
}

static void TestTidyKeepsNewestCleared()
{
    const auto folder = NewFolder();
    FakeClaims claims;
    std::vector<std::wstring> cleared, drafts;
    for (size_t index = 0; index < DraftKeepCleared + 5; ++index)
    {
        cleared.push_back(NewId());
        CHECK(WriteSnapshot(DraftPath(folder, cleared.back(), true), Snap(L"cleared")));
        CHECK(Age(DraftPath(folder, cleared.back(), true), static_cast<double>(index) + 1)); // index 0 newest.
        drafts.push_back(NewId());
        CHECK(WriteSnapshot(DraftPath(folder, drafts.back(), false), Snap(L"draft")));
        CHECK(Age(DraftPath(folder, drafts.back(), false), static_cast<double>(index) * 24 * 10));
    }
    TidyDrafts(folder, claims.Get());
    for (size_t index = 0; index < cleared.size(); ++index)
        CHECK(Exists(DraftPath(folder, cleared[index], true)) == (index < DraftKeepCleared));
    for (const auto &id : drafts)
        CHECK(Exists(DraftPath(folder, id, false)));
    CHECK(CountFiles(folder, L"*.cleared") == static_cast<int>(DraftKeepCleared));
    CHECK(claims.taken == claims.released);
    RemoveFolder(folder);
}

static void TestTidyLooseFiles()
{
    const auto folder = NewFolder();
    FakeClaims claims;
    const auto draft = NewId(), orphan = NewId(), crashed = NewId(), busy = NewId();
    CHECK(WriteSnapshot(DraftPath(folder, draft, false), Snap(L"kept")));
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    CHECK(WritePlacement(folder, draft, placement));
    CHECK(WritePlacement(folder, orphan, placement));                 // Its draft is gone.
    CHECK(Put(DraftPath(folder, crashed, false) + L".tmp", "half", 4)); // A crash mid-write.
    CHECK(Put(RecoveryPath(folder, crashed, L".window.tmp"), "half", 4));
    CHECK(Put(RecoveryPath(folder, crashed, L".draft.TMP"), "half", 4));
    CHECK(Put(DraftPath(folder, busy, false) + L".tmp", "writing", 7)); // Another window is writing it.
    CHECK(WritePlacement(folder, busy, placement));
    claims.held.insert(busy);
    // Not ours: left alone.
    CHECK(Put(folder + L"\\{not-a-guid}.tmp", "x", 1));
    CHECK(Put(folder + L"\\notes.tmp", "x", 1));
    CHECK(Put(RecoveryPath(folder, draft, L".other"), "x", 1));

    TidyDrafts(folder, claims.Get());
    CHECK(Exists(DraftPath(folder, draft, false)));
    CHECK(Exists(RecoveryPath(folder, draft, L".window")));
    CHECK(!Exists(RecoveryPath(folder, orphan, L".window")));
    CHECK(!Exists(DraftPath(folder, crashed, false) + L".tmp"));
    CHECK(!Exists(RecoveryPath(folder, crashed, L".window.tmp")));
    CHECK(!Exists(RecoveryPath(folder, crashed, L".draft.TMP")));
    CHECK(Exists(DraftPath(folder, busy, false) + L".tmp"));
    CHECK(Exists(RecoveryPath(folder, busy, L".window")));
    CHECK(Exists(folder + L"\\{not-a-guid}.tmp"));
    CHECK(Exists(folder + L"\\notes.tmp"));
    CHECK(Exists(RecoveryPath(folder, draft, L".other")));
    CHECK(claims.taken == claims.released);
    TidyDrafts(L"", claims.Get());
    TidyDrafts(folder + L"\\missing", claims.Get());
    RemoveFolder(folder);
}

// A draft that cannot be read is counted, so recovery can warn about it, and stays on disk.
static void TestUnreadableDraftKept()
{
    const auto folder = NewFolder();
    FakeClaims claims;
    const auto good = NewId(), corrupt = NewId(), corruptCleared = NewId(), locked = NewId();
    CHECK(WriteSnapshot(DraftPath(folder, good, false), Snap(L"good")));
    CHECK(Put(DraftPath(folder, corrupt, false), "not a snapshot", 14));
    CHECK(Put(DraftPath(folder, corruptCleared, true), "not a snapshot", 14));
    CHECK(WriteSnapshot(DraftPath(folder, locked, false), Snap(L"locked")));
    CHECK(Age(DraftPath(folder, corrupt, false), 24 * 30));
    HANDLE lock = CreateFileW(DraftPath(folder, locked, false).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0,
                              nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);

    size_t unreadable = 0;
    auto drafts = ListDrafts(folder, claims.Get(), L"", false, &unreadable);
    CHECK(drafts.size() == 1 && drafts[0].id == good);
    CHECK(unreadable == 2); // The corrupt draft and the one no one can open.
    unreadable = 0;
    drafts = ListDrafts(folder, claims.Get(), L"", true, &unreadable);
    CHECK(drafts.size() == 1);
    CHECK(unreadable == 3);
    CHECK(ListDrafts(folder, claims.Get(), L"", true).size() == 1); // No counter: still fine.
    CloseHandle(lock);

    TidyDrafts(folder, claims.Get());
    CHECK(Exists(DraftPath(folder, corrupt, false)));
    CHECK(Get(DraftPath(folder, corrupt, false)).size() == 14);
    CHECK(Exists(DraftPath(folder, corruptCleared, true))); // Recent: within retention.
    CHECK(Exists(DraftPath(folder, locked, false)));
    CHECK(claims.taken == claims.released);
    RemoveFolder(folder);
}

int main()
{
    wchar_t temp[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, temp) || !temp[0])
    {
        std::printf("no temporary folder\n");
        return 1;
    }
    g_temp = temp;

    TestNaming();
    TestSnapshotRoundTrip();
    TestFailedWriteLeavesNoHalfDraft();
    TestCorruptSnapshots();
    TestClearedAndDraft();
    TestWindowPlacement();
    TestTidyAge();
    TestTidyKeepsNewestCleared();
    TestTidyLooseFiles();
    TestUnreadableDraftKept();

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
