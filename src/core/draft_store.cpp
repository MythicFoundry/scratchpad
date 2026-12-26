#include "core/draft_store.h"

#include <objbase.h>
#include <algorithm>

namespace
{
constexpr DWORD PlacementVersion = 1;

struct Header
{
    DWORD version;
    DWORD encoding;
    DWORD lineEnding;
    DWORD pathLength;
    DWORD textLength;
};

struct PlacementRecord
{
    DWORD version;
    WINDOWPLACEMENT placement;
};

bool Exists(const std::wstring &path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool DeleteIfPresent(const std::wstring &path)
{
    return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
}

bool ReadBytes(HANDLE file, void *data, DWORD size)
{
    DWORD count = 0;
    return !size || (ReadFile(file, data, size, &count, nullptr) && count == size);
}

bool WriteBytes(HANDLE file, const void *data, DWORD size)
{
    DWORD count = 0;
    return !size || (WriteFile(file, data, size, &count, nullptr) && count == size);
}
}

std::wstring RecoveryPath(const std::wstring &folder, const std::wstring &id, const wchar_t *suffix)
{
    return folder + L"\\" + id + suffix;
}

std::wstring DraftPath(const std::wstring &folder, const std::wstring &id, bool cleared)
{
    return RecoveryPath(folder, id, cleared ? L".cleared" : L".draft");
}

bool ValidDraftId(const std::wstring &id)
{
    GUID guid{};
    wchar_t canonical[39]{};
    return id.size() == 38 && SUCCEEDED(CLSIDFromString(id.c_str(), &guid)) &&
           StringFromGUID2(guid, canonical, ARRAYSIZE(canonical)) &&
           _wcsicmp(id.c_str(), canonical) == 0;
}

bool ReadSnapshot(const std::wstring &path, DraftSnapshot &snapshot, DWORD textLimit)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    Header header{};
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && ReadBytes(file, &header, sizeof(header)) &&
              header.version == 1 && header.encoding <= static_cast<DWORD>(Encoding::ANSI) &&
              header.lineEnding <= static_cast<DWORD>(LineEnding::CR) &&
              header.pathLength <= 32767 && header.textLength <= MAXDWORD / sizeof(wchar_t);
    const auto characters = static_cast<LONGLONG>(header.pathLength) + header.textLength;
    ok = ok && size.QuadPart == static_cast<LONGLONG>(sizeof(header)) +
                               characters * static_cast<LONGLONG>(sizeof(wchar_t));
    if (ok)
    {
        snapshot.encoding = static_cast<Encoding>(header.encoding);
        snapshot.lineEnding = static_cast<LineEnding>(header.lineEnding);
        snapshot.original.resize(header.pathLength);
        ok = ReadBytes(file, snapshot.original.data(), header.pathLength * sizeof(wchar_t)) &&
             snapshot.original.find(L'\0') == std::wstring::npos;
        if (ok)
        {
            const DWORD count = (std::min)(header.textLength, textLimit);
            snapshot.text.resize(count);
            ok = ReadBytes(file, snapshot.text.data(), count * sizeof(wchar_t));
        }
    }
    CloseHandle(file);
    return ok;
}

bool WriteSnapshot(const std::wstring &path, const DraftSnapshot &snapshot)
{
    if (snapshot.original.size() > 32767 || snapshot.text.size() > MAXDWORD / sizeof(wchar_t))
        return false;

    const auto temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    const Header header{1, static_cast<DWORD>(snapshot.encoding), static_cast<DWORD>(snapshot.lineEnding),
                        static_cast<DWORD>(snapshot.original.size()), static_cast<DWORD>(snapshot.text.size())};
    const bool written = WriteBytes(file, &header, sizeof(header)) &&
                         WriteBytes(file, snapshot.original.data(), header.pathLength * sizeof(wchar_t)) &&
                         WriteBytes(file, snapshot.text.data(), header.textLength * sizeof(wchar_t)) &&
                         FlushFileBuffers(file);
    CloseHandle(file);

    DraftSnapshot verified{};
    if (written && ReadSnapshot(temporary, verified) &&
        verified.encoding == snapshot.encoding && verified.lineEnding == snapshot.lineEnding &&
        verified.original == snapshot.original && verified.text == snapshot.text &&
        MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;

    DeleteFileW(temporary.c_str());
    return false;
}

bool ReadPlacement(const std::wstring &folder, const std::wstring &id, WINDOWPLACEMENT &placement)
{
    HANDLE file = CreateFileW(RecoveryPath(folder, id, L".window").c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    PlacementRecord record{};
    LARGE_INTEGER size{};
    const bool ok = GetFileSizeEx(file, &size) && size.QuadPart == sizeof(record) &&
                    ReadBytes(file, &record, sizeof(record)) && record.version == PlacementVersion &&
                    record.placement.length == sizeof(WINDOWPLACEMENT);
    CloseHandle(file);
    if (ok)
        placement = record.placement;
    return ok;
}

bool WritePlacement(const std::wstring &folder, const std::wstring &id, const WINDOWPLACEMENT &placement)
{
    const auto path = RecoveryPath(folder, id, L".window");
    const auto temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const PlacementRecord record{PlacementVersion, placement};
    const bool written = WriteBytes(file, &record, sizeof(record)) && FlushFileBuffers(file);
    CloseHandle(file);
    if (written && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temporary.c_str());
    return false;
}

bool MoveDraft(const std::wstring &folder, const std::wstring &id, bool cleared)
{
    return MoveFileExW(DraftPath(folder, id, !cleared).c_str(), DraftPath(folder, id, cleared).c_str(),
                       MOVEFILE_WRITE_THROUGH) != FALSE;
}

bool RemoveDraftFiles(const std::wstring &folder, const std::wstring &id)
{
    const bool removed = DeleteIfPresent(DraftPath(folder, id, false));
    DeleteIfPresent(RecoveryPath(folder, id, L".window"));
    return removed;
}

std::vector<DraftEntry> ListDrafts(const std::wstring &folder, const DraftClaims &claims,
                                   const std::wstring &exclude, bool includeCleared, size_t *unreadable)
{
    std::vector<DraftEntry> entries;
    if (folder.empty())
        return entries;
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((folder + L"\\{*").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return entries;
    do
    {
        const std::wstring name = data.cFileName;
        const auto id = name.substr(0, 38);
        if (name.size() <= 38 || id == exclude || !ValidDraftId(id) ||
            (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            continue;
        const auto suffix = name.substr(38);
        const bool cleared = suffix == L".cleared";
        if (suffix != L".draft" && !(includeCleared && cleared))
            continue;
        HANDLE claim = claims.take(id);
        if (!claim)
            continue;
        DraftSnapshot snapshot{};
        if (ReadSnapshot(DraftPath(folder, id, cleared), snapshot, includeCleared ? 48 : 0))
        {
            for (auto &character : snapshot.text)
                if (character < L' ')
                    character = L' ';
            entries.push_back({id, data.ftLastWriteTime, cleared, std::move(snapshot.original),
                               std::move(snapshot.text)});
        }
        else if (unreadable)
            ++*unreadable;
        claims.release(claim);
    } while (FindNextFileW(search, &data));
    FindClose(search);
    std::sort(entries.begin(), entries.end(), [](const DraftEntry &left, const DraftEntry &right)
    {
        return CompareFileTime(&left.written, &right.written) > 0;
    });
    return entries;
}

void TidyDrafts(const std::wstring &folder, const DraftClaims &claims)
{
    if (folder.empty())
        return;
    struct Item
    {
        std::wstring id;
        std::wstring name;
        FILETIME written;
    };
    std::vector<Item> cleared, loose;
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((folder + L"\\{*").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return;
    do
    {
        const std::wstring name = data.cFileName;
        if (name.size() <= 38 || (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            continue;
        const auto id = name.substr(0, 38);
        if (!ValidDraftId(id))
            continue;
        const auto suffix = name.substr(38);
        if (suffix == L".cleared")
            cleared.push_back({id, name, data.ftLastWriteTime});
        else if (suffix == L".window" ||
                 (suffix.size() > 4 && _wcsicmp(suffix.c_str() + suffix.size() - 4, L".tmp") == 0))
            loose.push_back({id, name, data.ftLastWriteTime});
    } while (FindNextFileW(search, &data));
    FindClose(search);

    std::sort(cleared.begin(), cleared.end(), [](const Item &left, const Item &right)
    {
        return CompareFileTime(&left.written, &right.written) > 0;
    });
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER limit{};
    limit.LowPart = now.dwLowDateTime;
    limit.HighPart = now.dwHighDateTime;
    const unsigned long long age = DraftKeepDays * 24ull * 60 * 60 * 10000000;
    limit.QuadPart = limit.QuadPart > age ? limit.QuadPart - age : 0;
    for (size_t index = 0; index < cleared.size(); ++index)
    {
        ULARGE_INTEGER written{};
        written.LowPart = cleared[index].written.dwLowDateTime;
        written.HighPart = cleared[index].written.dwHighDateTime;
        if (index < DraftKeepCleared && written.QuadPart >= limit.QuadPart)
            continue;
        HANDLE claim = claims.take(cleared[index].id);
        if (!claim)
            continue;
        if (DeleteFileW(DraftPath(folder, cleared[index].id, true).c_str()))
            DeleteFileW(RecoveryPath(folder, cleared[index].id, L".window").c_str());
        claims.release(claim);
    }

    for (const auto &item : loose)
    {
        const bool placement = item.name.size() == 38 + 7;
        if (placement && (Exists(DraftPath(folder, item.id, false)) || Exists(DraftPath(folder, item.id, true))))
            continue;
        HANDLE claim = claims.take(item.id);
        if (!claim)
            continue;
        DeleteFileW((folder + L"\\" + item.name).c_str());
        claims.release(claim);
    }
}
