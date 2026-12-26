/*
  Desktop tests: Find and Replace. Find Next, Find Previous and wrapping around the end, Match
  case, Replace, Replace All as one undo step, and the "Cannot find" message.
*/

#include "desktop_test.h"

using namespace desktop;

namespace
{
// alpha 0-5, Beta 6-10, alpha 11-16, beta 17-21, ALPHA 22-27
const wchar_t *const Sample = L"alpha Beta alpha beta ALPHA";

bool HasControl(HWND dialog, int id)
{
    return GetDlgItem(dialog, id) != nullptr;
}

// Opens Find (or Replace) and returns the dialog.
HWND OpenDialog(const App &app, bool replace)
{
    DT_REQUIRE(app.Command(replace ? IDM_EDIT_REPLACE : IDM_EDIT_FIND));
    HWND dialog = WaitDialog(app.Pid(), [&](HWND hwnd) {
        return HasControl(hwnd, IDC_DLG_FIND_TEXT) && HasControl(hwnd, IDC_DLG_REPLACE_TEXT) == replace;
    });
    DT_REQUIRE(dialog != nullptr);
    return dialog;
}

void CloseDialog(HWND dialog)
{
    DT_CHECK(DismissDialog(dialog, IDCANCEL));
}

void SetMatchCase(const App &app, HWND dialog, bool on)
{
    HWND box = GetDlgItem(dialog, IDC_DLG_MATCH_CASE);
    app.Send(box, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_MATCH_CASE));
    DT_CHECK_NUM(app.Send(box, BM_GETCHECK, 0, 0), on ? BST_CHECKED : BST_UNCHECKED);
    DT_CHECK_NUM(Dword(SettingsKey, L"MatchCase"), on ? 1 : 0);
}

#define DT_CHECK_SEL(app, start, end)                                                                            \
    do                                                                                                           \
    {                                                                                                            \
        const CHARRANGE dtSel_ = (app).Sel();                                                                    \
        if (dtSel_.cpMin != (start) || dtSel_.cpMax != (end))                                                    \
            Fail(__FILE__, __LINE__, "selection is " + std::to_string(dtSel_.cpMin) + "-" +                      \
                                         std::to_string(dtSel_.cpMax) + ", expected " + std::to_string(start) + \
                                         "-" + std::to_string(end));                                             \
    } while (0)

// Presses Find Next and requires it to finish without a message box.
void FindNext(HWND dialog)
{
    DT_REQUIRE(PressButtonAndWait(dialog, IDOK));
}

// Expects the "Cannot find" message for `what`, then dismisses it.
void ExpectCannotFind(const App &app, const std::wstring &what)
{
    HWND box = WaitMessageBox(app.Pid(), L"Cannot find \"" + what + L"\"", 5000);
    DT_CHECK(box != nullptr);
    if (box)
    {
        DT_CHECK_TEXT(ControlText(box), L"Scratchpad");
        DT_CHECK(DismissDialog(box, IDOK));
    }
}

void FindNextPrevWrap()
{
    App app;
    app.Launch();
    app.SetText(Sample);
    app.SetSel(0, 0);
    HWND dialog = OpenDialog(app, false);
    DT_CHECK_NUM(app.Send(GetDlgItem(dialog, IDC_DLG_MATCH_CASE), BM_GETCHECK, 0, 0), BST_UNCHECKED);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"alpha"));

    FindNext(dialog);
    DT_CHECK_SEL(app, 0, 5);
    FindNext(dialog);
    DT_CHECK_SEL(app, 11, 16);
    FindNext(dialog);
    DT_CHECK_SEL(app, 22, 27); // Match case is off, so ALPHA matches
    FindNext(dialog);
    DT_CHECK_SEL(app, 0, 5); // wrapped to the top

    // Find Next from the menu (F3) uses the same text.
    DT_REQUIRE(app.Command(IDM_EDIT_FINDNEXT, 5000));
    DT_CHECK_SEL(app, 11, 16);

    // Find Previous, wrapping past the top to the last match.
    app.SetSel(0, 5);
    DT_REQUIRE(app.Command(IDM_EDIT_FINDPREV, 5000));
    DT_CHECK_SEL(app, 22, 27);
    DT_REQUIRE(app.Command(IDM_EDIT_FINDPREV, 5000));
    DT_CHECK_SEL(app, 11, 16);
    DT_REQUIRE(app.Command(IDM_EDIT_FINDPREV, 5000));
    DT_CHECK_SEL(app, 0, 5);

    DT_CHECK(FindDialog(app.Pid(), IsMessageBox) == nullptr);
    CloseDialog(dialog);
    DT_CHECK(app.Close());
}

void FindMatchCase()
{
    App app;
    app.Launch();
    app.SetText(Sample);
    app.SetSel(0, 0);
    HWND dialog = OpenDialog(app, false);
    SetMatchCase(app, dialog, true);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"alpha"));
    FindNext(dialog);
    DT_CHECK_SEL(app, 0, 5);
    FindNext(dialog);
    DT_CHECK_SEL(app, 11, 16);
    FindNext(dialog);
    DT_CHECK_SEL(app, 0, 5); // ALPHA is skipped; wrapped

    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"ALPHA"));
    FindNext(dialog);
    DT_CHECK_SEL(app, 22, 27);

    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"Beta"));
    app.SetSel(0, 0);
    FindNext(dialog);
    DT_CHECK_SEL(app, 6, 10);
    FindNext(dialog);
    DT_CHECK_SEL(app, 6, 10); // beta does not match; wraps to the only match

    // Off again: beta matches.
    SetMatchCase(app, dialog, false);
    FindNext(dialog);
    DT_CHECK_SEL(app, 17, 21);
    CloseDialog(dialog);
    DT_CHECK(app.Close());
}

void FindCannotFind()
{
    App app;
    app.Launch();
    app.SetText(Sample);
    app.SetSel(0, 0);
    HWND dialog = OpenDialog(app, false);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"zebra"));
    PressButton(dialog, IDOK);
    ExpectCannotFind(app, L"zebra");
    DT_CHECK_SEL(app, 0, 0);

    // With Match case on, a word that differs only in case is not found either.
    SetMatchCase(app, dialog, true);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"BETA"));
    PressButton(dialog, IDOK);
    ExpectCannotFind(app, L"BETA");

    // Find Previous reports it too.
    CloseDialog(dialog);
    app.PostCommand(IDM_EDIT_FINDPREV);
    ExpectCannotFind(app, L"BETA");
    DT_CHECK(app.Close());
}

void Replace()
{
    App app;
    app.Launch();
    app.SetText(L"one two one two");
    app.SetSel(0, 0);
    HWND dialog = OpenDialog(app, true);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"one"));
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_REPLACE_TEXT), L"1"));

    // The selection is not a match yet: Replace only finds the first one.
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_REPLACE));
    DT_CHECK_TEXT(app.Text(), L"one two one two");
    DT_CHECK_SEL(app, 0, 3);
    // Now it replaces the selected match and moves to the next.
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_REPLACE));
    DT_CHECK_TEXT(app.Text(), L"1 two one two");
    DT_CHECK_SEL(app, 6, 9);
    // The last one: replaced, then nothing more to find.
    PressButton(dialog, IDC_DLG_REPLACE);
    ExpectCannotFind(app, L"one");
    DT_CHECK_TEXT(app.Text(), L"1 two 1 two");

    // Match case: "Two" is left alone when searching for "two".
    app.SetText(L"two Two two");
    app.SetSel(0, 0);
    SetMatchCase(app, dialog, true);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"two"));
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_REPLACE_TEXT), L"2"));
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_REPLACE));
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_REPLACE));
    DT_CHECK_TEXT(app.Text(), L"2 Two two");
    DT_CHECK_SEL(app, 6, 9);
    CloseDialog(dialog);
    DT_CHECK(app.Close());
}

void ReplaceAllUndo()
{
    App app;
    app.Launch();
    app.SetText(L"a-b-a-b-a");
    app.SetSel(2, 2);
    HWND dialog = OpenDialog(app, true);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"a"));
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_REPLACE_TEXT), L"xy"));
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_REPLACE_ALL));
    DT_CHECK_TEXT(app.Text(), L"xy-b-xy-b-xy");
    DT_CHECK(FindDialog(app.Pid(), IsMessageBox) == nullptr);

    // One Undo puts back the whole document; Redo replaces it all again.
    DT_REQUIRE(app.Command(IDM_EDIT_UNDO));
    DT_CHECK_TEXT(app.Text(), L"a-b-a-b-a");
    DT_REQUIRE(app.Command(IDM_EDIT_REDO));
    DT_CHECK_TEXT(app.Text(), L"xy-b-xy-b-xy");

    // With Match case, only exact matches change, still as one step.
    app.SetText(L"Cat cat CAT cat");
    SetMatchCase(app, dialog, true);
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"cat"));
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_REPLACE_TEXT), L"dog"));
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_REPLACE_ALL));
    DT_CHECK_TEXT(app.Text(), L"Cat dog CAT dog");
    DT_REQUIRE(app.Command(IDM_EDIT_UNDO));
    DT_CHECK_TEXT(app.Text(), L"Cat cat CAT cat");

    // Nothing to replace: the text and undo history stay as they are.
    DT_REQUIRE(SetControlText(GetDlgItem(dialog, IDC_DLG_FIND_TEXT), L"zebra"));
    DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_REPLACE_ALL));
    DT_CHECK_TEXT(app.Text(), L"Cat cat CAT cat");
    CloseDialog(dialog);
    DT_CHECK(app.Close());
}
} // namespace

int main()
{
    return Run({
        {"find-next-prev-wrap", FindNextPrevWrap},
        {"find-match-case", FindMatchCase},
        {"find-cannot-find", FindCannotFind},
        {"replace", Replace},
        {"replace-all-undo", ReplaceAllUndo},
    });
}
