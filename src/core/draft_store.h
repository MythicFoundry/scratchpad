/*
  The files recovery keeps in its folder for documents with unsaved changes: naming them, writing
  and checking snapshots, reading them back, listing them and tidying old ones away. Every function
  takes the folder. No dependency on windows, globals or language strings; holding a draft (so two
  windows never use one at once) is left to the caller through DraftClaims.

  Folder layout, one set of files per draft, named by its GUID:
    {id}.draft    the latest verified snapshot of a document with unsaved changes; reopens on startup
    {id}.cleared  a draft whose window was closed or discarded on purpose; only listed in Recover Draft
    {id}.window   where the draft's window was, so a reopened draft returns to the same place
    *.tmp         a write in progress; left behind only by a crash
*/

#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

#include "core/types.h"

// Cleared drafts older than this, or beyond the newest DraftKeepCleared, are deleted by TidyDrafts.
// Drafts that reopen on startup are never deleted, however old.
constexpr unsigned long long DraftKeepDays = 3;
constexpr size_t DraftKeepCleared = 20;

struct DraftSnapshot
{
    Encoding encoding;
    LineEnding lineEnding;
    std::wstring original;
    std::wstring text;
};

struct DraftEntry
{
    std::wstring id;
    FILETIME written;
    bool cleared;
    std::wstring original;
    std::wstring preview;
};

// Takes a draft for the time it is read or deleted, and gives it back. take returns nullptr when
// another window holds the draft; the draft is then skipped.
struct DraftClaims
{
    std::function<HANDLE(const std::wstring &id)> take;
    std::function<void(HANDLE claim)> release;
};

std::wstring RecoveryPath(const std::wstring &folder, const std::wstring &id, const wchar_t *suffix);
std::wstring DraftPath(const std::wstring &folder, const std::wstring &id, bool cleared);
// Whether id is a GUID in its canonical "{xxxxxxxx-...}" form, as drafts are named.
bool ValidDraftId(const std::wstring &id);

// Reads a snapshot, with at most textLimit characters of its text. Fails on a missing, short,
// oversized or otherwise malformed file.
bool ReadSnapshot(const std::wstring &path, DraftSnapshot &snapshot, DWORD textLimit = MAXDWORD);
// Writes the snapshot to path + ".tmp", reads it back to check it, then renames it over path. On any
// failure the temporary file is deleted and path is left as it was.
bool WriteSnapshot(const std::wstring &path, const DraftSnapshot &snapshot);

bool ReadPlacement(const std::wstring &folder, const std::wstring &id, WINDOWPLACEMENT &placement);
bool WritePlacement(const std::wstring &folder, const std::wstring &id, const WINDOWPLACEMENT &placement);

// Renames {id}.draft to {id}.cleared (cleared) or back. Leaves GetLastError as MoveFileExW set it.
bool MoveDraft(const std::wstring &folder, const std::wstring &id, bool cleared);
// Deletes {id}.draft and {id}.window. Returns whether the draft is gone (or was never there).
bool RemoveDraftFiles(const std::wstring &folder, const std::wstring &id);

// Drafts no one else holds, newest first, skipping exclude (this window's own draft). With
// includeCleared, also cleared drafts, with a short preview of their text; otherwise only drafts that
// reopen, without text. Drafts that cannot be read are counted in unreadable and left on disk.
std::vector<DraftEntry> ListDrafts(const std::wstring &folder, const DraftClaims &claims,
                                   const std::wstring &exclude, bool includeCleared,
                                   size_t *unreadable = nullptr);

// Deletes cleared drafts past retention, writes a crash left unfinished, and placements whose draft
// is gone. Anything another window holds is skipped.
void TidyDrafts(const std::wstring &folder, const DraftClaims &claims);
