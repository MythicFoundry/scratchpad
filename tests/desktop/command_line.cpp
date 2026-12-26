/*
  Desktop tests: files named on the command line. A whole line that names an existing file opens
  as one path, even unquoted with spaces; otherwise each file opens in a window of its own. A
  missing file whose folder exists is offered for creation, as Notepad offers it. Also
  checks that --window= and --restore-session still work. (--recover= and --exit are covered by
  the recovery desktop tests.)
*/

#include "desktop_test.h"

using namespace desktop;

namespace
{
std::wstring Make(const std::wstring &name, const std::wstring &text)
{
    const std::wstring path = WorkPath(name);
    WriteBytes(path, Utf8Bytes(text));
    return path;
}

// Waits until this many Scratchpad windows are open, then makes sure no more appear for a moment.
bool WaitWindowCount(size_t count)
{
    const bool reached = WaitUntil([&] { return AppWindows().size() >= count; }, 15000);
    // Absence can only be checked by watching for a while.
    const bool extra = WaitUntil([&] { return AppWindows().size() > count; }, 1500);
    if (!reached || extra)
        Log("note: %llu Scratchpad windows open, expected %llu", static_cast<unsigned long long>(AppWindows().size()),
            static_cast<unsigned long long>(count));
    return reached && !extra;
}

// The open window, other than those listed, whose title is `title`.
HWND WindowTitled(const std::wstring &title, DWORD timeoutMs = 10000)
{
    HWND found = nullptr;
    WaitUntil([&] {
        for (HWND hwnd : AppWindows())
            if (ControlText(hwnd) == title)
                return (found = hwnd) != nullptr;
        return false;
    }, timeoutMs);
    return found;
}

std::vector<std::wstring> Titles()
{
    std::vector<std::wstring> titles;
    for (HWND hwnd : AppWindows())
        titles.push_back(ControlText(hwnd));
    return titles;
}

void LogTitles()
{
    for (const auto &title : Titles())
        Log("  open window: %s", Show(title).c_str());
}

void UnquotedPathWithSpaces()
{
    CreateDirectoryW(WorkPath(L"My Files").c_str(), nullptr);
    const std::wstring path = Make(L"My Files\\a.txt", L"one path");
    App app;
    app.Launch(path); // unquoted
    DT_CHECK(app.WaitTitle(L"a.txt - Scratchpad"));
    DT_CHECK_TEXT(app.Text(), L"one path");
    DT_CHECK(WaitWindowCount(1));
    DT_CHECK(FindDialog(0, [&](HWND hwnd) { return IsMessageBox(hwnd) && SameExe(WindowProcess(hwnd)); }) == nullptr);
    DT_REQUIRE(app.Close(IDNO, false));
}

void TwoFiles(const std::wstring &arguments)
{
    Make(L"a.txt", L"text of a");
    Make(L"b.txt", L"text of b");
    App first;
    first.Launch(arguments);
    DT_CHECK(first.WaitTitle(L"a.txt - Scratchpad"));
    DT_CHECK_TEXT(first.Text(), L"text of a");
    DT_CHECK(WaitWindowCount(2));
    HWND other = WindowTitled(L"b.txt - Scratchpad");
    DT_CHECK(other != nullptr);
    if (!other)
    {
        LogTitles();
        return;
    }
    App second;
    second.Adopt(other);
    DT_CHECK(second.Pid() != first.Pid());
    DT_CHECK_TEXT(second.Text(), L"text of b");
    DT_REQUIRE(second.Close(IDNO, false));
    DT_REQUIRE(first.Close(IDNO, false));
}

void TwoFilesQuoted() { TwoFiles(L"\"a.txt\" \"b.txt\""); }
void TwoFilesUnquoted() { TwoFiles(L"a.txt b.txt"); }

void LeaveDraft(const std::wstring &text);

// A message box of a Scratchpad process other than `except` (any when 0).
HWND WaitAppMessageBox(DWORD except, DWORD timeoutMs = 15000)
{
    return WaitDialog(0, [&](HWND hwnd) {
        const DWORD pid = WindowProcess(hwnd);
        return pid != except && IsMessageBox(hwnd) && SameExe(pid);
    }, timeoutMs);
}

// Checks that `box` is Notepad's prompt to create the missing file at `path`: its wording, and
// Yes, No and Cancel.
bool CheckCreatePrompt(HWND box, const std::wstring &path)
{
    if (!box)
    {
        Fail(__FILE__, __LINE__, "no prompt to create " + Narrow(path));
        LogTitles();
        return false;
    }
    const std::wstring message = MessageText(box);
    Log("prompt: %s", Show(message).c_str());
    DT_CHECK_TEXT(message, L"Cannot find the " + path + L" file.\n\nDo you want to create a new file?");
    const bool buttons = GetDlgItem(box, IDYES) && GetDlgItem(box, IDNO) && GetDlgItem(box, IDCANCEL);
    DT_CHECK(buttons);
    return buttons;
}

// No message box appears for a moment.
bool NoMessageBox()
{
    return WaitAppMessageBox(0, 1500) == nullptr;
}

void MissingSecondFile()
{
    Make(L"a.txt", L"text of a");
    App first;
    first.Launch(L"a.txt new.txt");
    DT_CHECK(first.WaitTitle(L"a.txt - Scratchpad"));
    // The second window offers to create new.txt.
    HWND box = WaitAppMessageBox(first.Pid());
    const std::wstring path = WorkPath(L"new.txt");
    if (!CheckCreatePrompt(box, path))
        return;
    App second;
    second.Adopt(GetWindow(box, GW_OWNER) ? GetWindow(box, GW_OWNER) : box);
    // Yes: the empty file is created, and the window shows it, unmodified.
    DT_CHECK(DismissDialog(box, IDYES));
    DT_CHECK(second.WaitTitle(L"new.txt - Scratchpad"));
    DT_CHECK_TEXT(second.Text(), L"");
    DT_CHECK(FileExists(path));
    DT_CHECK_NUM(ReadBytes(path).size(), 0);
    DT_CHECK(NoMessageBox());
    DT_CHECK(second.Close(IDNO, false));
    DT_REQUIRE(first.Close(IDNO, false));
    DT_CHECK_NUM(ReadBytes(path).size(), 0);
}

void MissingFileNo()
{
    const std::wstring path = WorkPath(L"new.txt");
    App app;
    app.Launch(L"new.txt");
    HWND box = WaitAppMessageBox(0);
    if (!CheckCreatePrompt(box, path))
        return;
    // No: an empty, untitled document, and no file.
    DT_CHECK(DismissDialog(box, IDNO));
    DT_CHECK(app.WaitTitle(L"Untitled - Scratchpad"));
    DT_CHECK_TEXT(app.Text(), L"");
    DT_CHECK(NoMessageBox());
    DT_CHECK(!FileExists(path));
    DT_REQUIRE(app.Close(IDNO, false));
    DT_CHECK(!FileExists(path));
}

void MissingFileCancel()
{
    // A draft no window holds, which a window opening a file reopens in a window of its own.
    LeaveDraft(L"draft of another window");
    DT_REQUIRE(RecoveryFiles(L".draft").size() == 1);
    const std::wstring draft = RecoveryFiles(L".draft").front();

    const std::wstring path = WorkPath(L"new.txt");
    App app;
    app.Launch(L"new.txt");
    HWND box = WaitAppMessageBox(0);
    if (!CheckCreatePrompt(box, path))
        return;
    DT_CHECK(WindowProcess(box) == app.Pid());
    // Cancel: the window closes without opening anything or leaving a draft.
    DT_CHECK(DismissDialog(box, IDCANCEL));
    DT_CHECK(WaitUntil([&] { return !app.Running(); }, 10000));
    DT_CHECK(!FileExists(path));
    DT_CHECK(RecoveryFiles(L".cleared").empty());

    // The other draft is untouched and still open in its own window.
    const auto drafts = RecoveryFiles(L".draft");
    DT_CHECK(drafts.size() == 1 && drafts.front() == draft);
    HWND other = WindowTitled(L"*Untitled - Scratchpad");
    DT_CHECK(other != nullptr);
    if (!other)
    {
        LogTitles();
        return;
    }
    App reopened;
    reopened.Adopt(other);
    DT_CHECK_TEXT(reopened.Text(), L"draft of another window");
    // Ended as a crash ends it, the draft stays to be reopened.
    reopened.Kill();
    DT_CHECK(RecoveryFiles(L".draft").size() == 1);
}

void MissingFolder()
{
    const std::wstring path = WorkPath(L"missing folder\\new.txt");
    App app;
    app.Launch(L"\"missing folder\\new.txt\"");
    // A missing folder is not offered for creation: the usual error, then an untitled window.
    HWND box = WaitAppMessageBox(0);
    DT_REQUIRE(box != nullptr);
    const std::wstring message = MessageText(box);
    Log("error: %s", Show(message).c_str());
    DT_CHECK_TEXT(message, L"Cannot open file.");
    DT_CHECK(GetDlgItem(box, IDYES) == nullptr);
    DT_CHECK(DismissDialog(box, IDOK));
    DT_CHECK(app.WaitTitle(L"Untitled - Scratchpad"));
    DT_CHECK(NoMessageBox());
    DT_CHECK(GetFileAttributesW(WorkPath(L"missing folder").c_str()) == INVALID_FILE_ATTRIBUTES);
    DT_CHECK(!FileExists(path));
    DT_REQUIRE(app.Close(IDNO, false));
}

void ExistingEmptyFile()
{
    const std::wstring path = Make(L"empty.txt", L"");
    App app;
    app.Launch(L"empty.txt");
    DT_CHECK(app.WaitTitle(L"empty.txt - Scratchpad"));
    DT_CHECK(NoMessageBox());
    DT_CHECK_TEXT(app.Text(), L"");
    DT_REQUIRE(app.Close(IDNO, false));
    DT_CHECK_NUM(ReadBytes(path).size(), 0);
}

void UnicodeSecondFile()
{
    const std::wstring name = L"\u00fcn\u00efc\u00f8d\u00e9 \u6587\u5b57 \U0001F600.txt";
    Make(L"a.txt", L"text of a");
    Make(name, L"unicode text \u2713");
    App first;
    first.Launch(L"a.txt \"" + name + L"\"");
    DT_CHECK(first.WaitTitle(L"a.txt - Scratchpad"));
    DT_CHECK(WaitWindowCount(2));
    HWND other = WindowTitled(name + L" - Scratchpad");
    DT_CHECK(other != nullptr);
    if (!other)
    {
        LogTitles();
        return;
    }
    App second;
    second.Adopt(other);
    DT_CHECK_TEXT(second.Text(), L"unicode text \u2713");
    DT_REQUIRE(second.Close(IDNO, false));
    DT_REQUIRE(first.Close(IDNO, false));
}

// Leaves an unsaved draft no window holds, as a crash does.
void LeaveDraft(const std::wstring &text)
{
    App app;
    app.Launch();
    app.Type(text);
    const bool written = WaitUntil([&] {
        for (const auto &path : RecoveryFiles(L".draft"))
        {
            std::wstring saved;
            if (ReadDraftText(path, saved) && CrOnly(saved) == text)
                return true;
        }
        return false;
    }, 15000);
    DT_REQUIRE(written);
    app.Kill();
}

void DraftsWithTwoFiles()
{
    LeaveDraft(L"unclaimed draft text");
    DT_REQUIRE(RecoveryFiles(L".draft").size() == 1);
    Make(L"a.txt", L"text of a");
    Make(L"b.txt", L"text of b");
    App first;
    first.Launch(L"a.txt b.txt");
    DT_CHECK(first.WaitTitle(L"a.txt - Scratchpad"));
    DT_CHECK_TEXT(first.Text(), L"text of a");
    // a.txt here, b.txt in a window of its own, and the draft in a third.
    DT_CHECK(WaitWindowCount(3));
    HWND fileB = WindowTitled(L"b.txt - Scratchpad");
    DT_CHECK(fileB != nullptr);
    HWND draft = WindowTitled(L"*Untitled - Scratchpad");
    DT_CHECK(draft != nullptr);
    if (!fileB || !draft)
        LogTitles();
    if (fileB)
    {
        App second;
        second.Adopt(fileB);
        DT_CHECK_TEXT(second.Text(), L"text of b");
        DT_REQUIRE(second.Close(IDNO, false));
    }
    if (draft)
    {
        App third;
        third.Adopt(draft);
        DT_CHECK_TEXT(third.Text(), L"unclaimed draft text");
        // Closing it on purpose keeps the draft for Recover Draft.
        DT_REQUIRE(third.Close(IDNO, true));
    }
    // Neither file window took the draft.
    DT_CHECK_TEXT(first.Title(), L"a.txt - Scratchpad");
    DT_REQUIRE(first.Close(IDNO, false));
}

void WindowSwitch()
{
    // Left, top, right, bottom, show command, flags: where a restarted window was.
    App app;
    app.Launch(L"--window=120,140,820,640,1,0");
    WINDOWPLACEMENT placement = {};
    placement.length = sizeof(placement);
    DT_REQUIRE(GetWindowPlacement(app.Main(), &placement));
    const RECT &rect = placement.rcNormalPosition;
    Log("placement: %ld,%ld,%ld,%ld", static_cast<long>(rect.left), static_cast<long>(rect.top), static_cast<long>(rect.right),
        static_cast<long>(rect.bottom));
    DT_CHECK_NUM(rect.right - rect.left, 700);
    DT_CHECK_NUM(rect.bottom - rect.top, 500);
    DT_CHECK_TEXT(app.Title(), L"Untitled - Scratchpad");
    DT_REQUIRE(app.Close(IDNO, false));

    // With a file after it.
    Make(L"a.txt", L"text of a");
    App withFile;
    withFile.Launch(L"--window=100,100,700,500,1,0 \"" + WorkPath(L"a.txt") + L"\"");
    DT_CHECK(withFile.WaitTitle(L"a.txt - Scratchpad"));
    DT_CHECK_TEXT(withFile.Text(), L"text of a");
    DT_REQUIRE(withFile.Close(IDNO, false));
}

void RestoreSessionWithoutDrafts()
{
    // With no drafts to reopen it exits quietly, showing nothing.
    DT_CHECK_NUM(RunAndWait(L"--restore-session", 15000), 0);
    DT_CHECK(AppWindows().empty());
}
} // namespace

int main()
{
    return Run({
        {"cmdline-unquoted-spaces", UnquotedPathWithSpaces},
        {"cmdline-two-files-quoted", TwoFilesQuoted},
        {"cmdline-two-files-unquoted", TwoFilesUnquoted},
        {"cmdline-missing-second", MissingSecondFile},
        {"cmdline-missing-no", MissingFileNo},
        {"cmdline-missing-cancel", MissingFileCancel},
        {"cmdline-missing-folder", MissingFolder},
        {"cmdline-existing-empty", ExistingEmptyFile},
        {"cmdline-unicode-second", UnicodeSecondFile},
        {"cmdline-drafts-two-files", DraftsWithTwoFiles},
        {"cmdline-window-switch", WindowSwitch},
        {"cmdline-restore-session", RestoreSessionWithoutDrafts},
    });
}
