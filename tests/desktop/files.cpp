/*
  Desktop tests: opening files in each encoding from the command line, the status bar's encoding
  and line ending, saving the edited text in the same encoding, and the warning when an ANSI file
  gets a character its code page cannot hold.
*/

#include "desktop_test.h"

using namespace desktop;

namespace
{
const std::vector<uint8_t> Utf8Bom = {0xEF, 0xBB, 0xBF};
const std::vector<uint8_t> Utf16LeBom = {0xFF, 0xFE};
const std::vector<uint8_t> Utf16BeBom = {0xFE, 0xFF};

// Opens the file from the command line and checks the title and status bar.
void OpenAndCheck(App &app, const std::wstring &name, const std::wstring &encoding, const std::wstring &lineEnding)
{
    app.Launch(L"\"" + WorkPath(name) + L"\"");
    DT_CHECK(app.WaitTitle(name + L" - Scratchpad"));
    DT_CHECK_TEXT(app.StatusPart(1), encoding);
    DT_CHECK_TEXT(app.StatusPart(2), lineEnding);
}

// Appends text at the end, saves with Ctrl+S (no dialog: the file has a path) and waits for it.
void AppendAndSave(App &app, const std::wstring &name, const std::wstring &text)
{
    app.MoveToEnd();
    app.Type(text);
    DT_CHECK(app.WaitTitle(L"*" + name + L" - Scratchpad"));
    DT_REQUIRE(app.Command(IDM_FILE_SAVE));
    DT_CHECK(FindDialog(app.Pid(), IsMessageBox) == nullptr);
    DT_CHECK(app.WaitTitle(name + L" - Scratchpad"));
}

void Utf8WithBom()
{
    const std::wstring name = L"utf8-bom.txt";
    WriteBytes(WorkPath(name), Concat(Utf8Bom, Utf8Bytes(L"h\u00e9llo\r\nworld\r\n")));
    App app;
    OpenAndCheck(app, name, L"UTF-8 with BOM", L"Windows (CRLF)");
    DT_CHECK_TEXT(app.Text(), L"h\u00e9llo\rworld\r");
    AppendAndSave(app, name, L"added \u2713");
    DT_CHECK_BYTES(ReadBytes(WorkPath(name)), Concat(Utf8Bom, Utf8Bytes(L"h\u00e9llo\r\nworld\r\nadded \u2713")));
    DT_CHECK_TEXT(app.StatusPart(1), L"UTF-8 with BOM");
    DT_REQUIRE(app.Close(IDNO, false));
}

void Utf8NoBom()
{
    const std::wstring name = L"utf8.txt";
    WriteBytes(WorkPath(name), Utf8Bytes(L"caf\u00e9\nline two\n"));
    App app;
    OpenAndCheck(app, name, L"UTF-8", L"Unix (LF)");
    AppendAndSave(app, name, L"\u00df");
    DT_CHECK_BYTES(ReadBytes(WorkPath(name)), Utf8Bytes(L"caf\u00e9\nline two\n\u00df"));
    DT_REQUIRE(app.Close(IDNO, false));
}

void Utf16(bool bigEndian)
{
    const std::wstring name = bigEndian ? L"utf16be.txt" : L"utf16le.txt";
    const std::vector<uint8_t> bom = bigEndian ? Utf16BeBom : Utf16LeBom;
    WriteBytes(WorkPath(name), Concat(bom, Utf16Bytes(L"line1\nline2 \u4e2d\u6587", bigEndian)));
    App app;
    OpenAndCheck(app, name, bigEndian ? L"UTF-16 BE" : L"UTF-16 LE", L"Unix (LF)");
    DT_CHECK_TEXT(app.Text(), L"line1\rline2 \u4e2d\u6587");
    AppendAndSave(app, name, L"\r\u00e9nd");
    DT_CHECK_BYTES(ReadBytes(WorkPath(name)), Concat(bom, Utf16Bytes(L"line1\nline2 \u4e2d\u6587\n\u00e9nd", bigEndian)));
    DT_REQUIRE(app.Close(IDNO, false));
}

void Utf16Le() { Utf16(false); }
void Utf16Be() { Utf16(true); }

std::vector<uint8_t> AnsiBytes(const std::wstring &text)
{
    BOOL lossy = FALSE;
    const int size = WideCharToMultiByte(CP_ACP, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, &lossy);
    std::string bytes(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_ACP, 0, text.c_str(), static_cast<int>(text.size()), &bytes[0], size, nullptr, &lossy);
    return std::vector<uint8_t>(bytes.begin(), bytes.end());
}

bool FitsAnsi(const std::wstring &text)
{
    BOOL lossy = FALSE;
    WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, &lossy);
    return !lossy;
}

// Saves and expects the ANSI data-loss warning; answers it with `answer`.
void SaveExpectingWarning(const App &app, int answer)
{
    app.PostCommand(IDM_FILE_SAVE);
    HWND box = WaitMessageBox(app.Pid(), L"cannot be saved in ANSI", 5000);
    DT_REQUIRE(box != nullptr);
    DT_CHECK(GetDlgItem(box, IDYES) && GetDlgItem(box, IDNO) && GetDlgItem(box, IDCANCEL));
    DT_CHECK(DismissDialog(box, answer));
}

void AnsiWarning()
{
    // é is in every Western code page; a character outside the sandbox's code page is needed too.
    const std::wstring inside = L"caf\u00e9";
    const std::wstring outside = L"\u4e2d";
    if (!FitsAnsi(inside) || FitsAnsi(outside))
        throw Skip("the ANSI code page " + std::to_string(GetACP()) + " does not suit this test");
    const std::wstring name = L"ansi.txt";
    const std::wstring path = WorkPath(name);
    const std::vector<uint8_t> original = AnsiBytes(inside + L"\r\n");
    WriteBytes(path, original);

    App app;
    OpenAndCheck(app, name, L"ANSI", L"Windows (CRLF)");
    DT_CHECK_TEXT(app.Text(), inside + L"\r");
    app.MoveToEnd();
    app.Type(outside);
    DT_CHECK(app.WaitTitle(L"*" + name + L" - Scratchpad"));

    // Cancel: nothing is written and the document stays modified.
    SaveExpectingWarning(app, IDCANCEL);
    DT_CHECK_BYTES(ReadBytes(path), original);
    DT_CHECK_TEXT(app.Title(), L"*" + name + L" - Scratchpad");
    DT_CHECK_TEXT(app.StatusPart(1), L"ANSI");

    // No: saved as ANSI, the character replaced with "?".
    SaveExpectingWarning(app, IDNO);
    DT_CHECK(app.WaitTitle(name + L" - Scratchpad"));
    DT_CHECK_BYTES(ReadBytes(path), AnsiBytes(inside + L"\r\n?"));
    DT_CHECK_TEXT(app.StatusPart(1), L"ANSI");

    // Yes: saved as UTF-8 instead, and the status bar says so.
    app.MoveToEnd();
    app.Type(L"!");
    SaveExpectingWarning(app, IDYES);
    DT_CHECK(app.WaitTitle(name + L" - Scratchpad"));
    DT_CHECK_BYTES(ReadBytes(path), Utf8Bytes(inside + L"\r\n" + outside + L"!"));
    DT_CHECK_TEXT(app.StatusPart(1), L"UTF-8");

    // Now UTF-8, so the next save does not warn.
    app.Type(outside);
    DT_REQUIRE(app.Command(IDM_FILE_SAVE));
    DT_CHECK(FindDialog(app.Pid(), IsMessageBox) == nullptr);
    DT_REQUIRE(app.Close(IDNO, false));
}
} // namespace

int main()
{
    return Run({
        {"file-utf8-bom", Utf8WithBom},
        {"file-utf8", Utf8NoBom},
        {"file-utf16le", Utf16Le},
        {"file-utf16be", Utf16Be},
        {"file-ansi-warning", AnsiWarning},
    });
}
