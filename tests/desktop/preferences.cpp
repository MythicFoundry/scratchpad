/*
  Desktop tests: preferences survive a restart (word wrap, zoom, status bar, Match case, a
  maximized window), and settings saved under the old LegacyNotepad key are copied once.
*/

#include "desktop_test.h"

using namespace desktop;

namespace
{
HWND OpenFind(const App &app)
{
    DT_REQUIRE(app.Command(IDM_EDIT_FIND));
    HWND dialog = WaitDialog(app.Pid(), [](HWND hwnd) { return GetDlgItem(hwnd, IDC_DLG_FIND_TEXT) != nullptr; });
    DT_REQUIRE(dialog != nullptr);
    return dialog;
}

bool MatchCaseChecked(const App &app)
{
    HWND dialog = OpenFind(app);
    const bool checked = app.Send(GetDlgItem(dialog, IDC_DLG_MATCH_CASE), BM_GETCHECK, 0, 0) == BST_CHECKED;
    DT_CHECK(DismissDialog(dialog, IDCANCEL));
    return checked;
}

void PersistAcrossRestart()
{
    {
        App app;
        app.Launch();
        // The defaults.
        DT_CHECK(!app.MenuChecked(IDM_FORMAT_WORDWRAP));
        DT_CHECK(app.MenuChecked(IDM_VIEW_STATUSBAR));
        DT_CHECK_TEXT(app.StatusPart(3), L" 100% ");
        DT_CHECK(!MatchCaseChecked(app));

        DT_REQUIRE(app.Command(IDM_FORMAT_WORDWRAP));
        DT_CHECK(app.MenuChecked(IDM_FORMAT_WORDWRAP));
        DT_REQUIRE(app.Command(IDM_VIEW_ZOOMIN));
        DT_CHECK_TEXT(app.StatusPart(3), L" 125% ");
        DT_REQUIRE(app.Command(IDM_VIEW_STATUSBAR));
        DT_CHECK(!app.MenuChecked(IDM_VIEW_STATUSBAR));
        DT_CHECK(!IsWindowVisible(app.StatusBar()));

        HWND dialog = OpenFind(app);
        HWND box = GetDlgItem(dialog, IDC_DLG_MATCH_CASE);
        app.Send(box, BM_SETCHECK, BST_CHECKED, 0);
        DT_REQUIRE(PressButtonAndWait(dialog, IDC_DLG_MATCH_CASE));
        DT_CHECK(DismissDialog(dialog, IDCANCEL));

        DT_REQUIRE(app.Close(IDNO, false));
    }

    DT_CHECK_NUM(Dword(SettingsKey, L"WordWrap"), 1);
    DT_CHECK_NUM(Dword(SettingsKey, L"ZoomLevel"), 125);
    DT_CHECK_NUM(Dword(SettingsKey, L"StatusBar"), 0);
    DT_CHECK_NUM(Dword(SettingsKey, L"MatchCase"), 1);

    App app;
    app.Launch();
    DT_CHECK(app.MenuChecked(IDM_FORMAT_WORDWRAP));
    DT_CHECK(!app.MenuChecked(IDM_VIEW_STATUSBAR));
    DT_CHECK(!IsWindowVisible(app.StatusBar()));
    DT_CHECK(MatchCaseChecked(app));
    // The zoom shows in the status bar once it is back on.
    DT_REQUIRE(app.Command(IDM_VIEW_STATUSBAR));
    DT_CHECK(app.MenuChecked(IDM_VIEW_STATUSBAR));
    DT_CHECK(IsWindowVisible(app.StatusBar()));
    DT_CHECK_TEXT(app.StatusPart(3), L" 125% ");
    DT_REQUIRE(app.Close(IDNO, false));
    DT_CHECK_NUM(Dword(SettingsKey, L"StatusBar"), 1);
}

void Maximized()
{
    {
        App app;
        app.Launch();
        DT_CHECK(!IsZoomed(app.Main()));
        ShowWindowAsync(app.Main(), SW_MAXIMIZE);
        DT_REQUIRE(WaitUntil([&] { return IsZoomed(app.Main()) != FALSE; }, 5000));
        DT_REQUIRE(app.Close(IDNO, false));
    }
    DT_CHECK_NUM(Dword(SettingsKey, L"WindowMaximized"), 1);
    {
        App app;
        app.Launch();
        DT_CHECK(WaitUntil([&] { return IsZoomed(app.Main()) != FALSE; }, 5000));
        // Restored and closed: the next window opens restored.
        ShowWindowAsync(app.Main(), SW_RESTORE);
        DT_REQUIRE(WaitUntil([&] { return !IsZoomed(app.Main()); }, 5000));
        DT_REQUIRE(app.Close(IDNO, false));
    }
    DT_CHECK_NUM(Dword(SettingsKey, L"WindowMaximized"), 0);
    App app;
    app.Launch();
    DT_CHECK(!IsZoomed(app.Main()));
    DT_REQUIRE(app.Close(IDNO, false));
}

void LegacyMigration()
{
    DT_REQUIRE(!KeyExists(SettingsKey));
    const std::wstring recent = WorkPath(L"legacy recent.txt");
    WriteBytes(recent, Utf8Bytes(L"recent"));
    SetDword(LegacyKey, L"WordWrap", 1);
    SetDword(LegacyKey, L"ZoomLevel", 150);
    SetDword(LegacyKey, L"StatusBar", 0);
    SetDword(LegacyKey, L"MatchCase", 1);
    SetDword(LegacyKey, L"FontSize", 20);
    SetString(LegacyKey, L"FontName", L"Courier New");
    SetString(LegacyKey, L"RecentFile0", recent);

    App app;
    app.Launch();
    DT_CHECK(KeyExists(SettingsKey));
    DT_CHECK_NUM(Dword(SettingsKey, L"WordWrap"), 1);
    DT_CHECK_NUM(Dword(SettingsKey, L"ZoomLevel"), 150);
    DT_CHECK_NUM(Dword(SettingsKey, L"StatusBar"), 0);
    DT_CHECK_NUM(Dword(SettingsKey, L"MatchCase"), 1);
    DT_CHECK_NUM(Dword(SettingsKey, L"FontSize"), 20);
    DT_CHECK_TEXT(String(SettingsKey, L"FontName"), L"Courier New");
    DT_CHECK_TEXT(String(SettingsKey, L"RecentFile0"), recent);
    // The old key is left for older builds.
    DT_CHECK_NUM(Dword(LegacyKey, L"ZoomLevel"), 150);

    // And the copied settings are in effect.
    DT_CHECK(app.MenuChecked(IDM_FORMAT_WORDWRAP));
    DT_CHECK(!app.MenuChecked(IDM_VIEW_STATUSBAR));
    DT_CHECK(MatchCaseChecked(app));
    DT_REQUIRE(app.Command(IDM_VIEW_STATUSBAR));
    DT_CHECK_TEXT(app.StatusPart(3), L" 150% ");
    DT_REQUIRE(app.Command(IDM_VIEW_STATUSBAR));
    DT_REQUIRE(app.Close(IDNO, false));

    // Copied once: a later change to the old key is not copied again.
    SetDword(LegacyKey, L"ZoomLevel", 200);
    App again;
    again.Launch();
    DT_CHECK_NUM(Dword(SettingsKey, L"ZoomLevel"), 150);
    DT_REQUIRE(again.Close(IDNO, false));
}
} // namespace

int main()
{
    return Run({
        {"prefs-persist", PersistAcrossRestart},
        {"prefs-maximized", Maximized},
        {"prefs-legacy-migration", LegacyMigration},
    });
}
