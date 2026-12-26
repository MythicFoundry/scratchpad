/*
  Desktop test: View > Dark Mode. Captures the window, its menu bar and status bar, and the Find
  dialog with its Match case check box, in light and in dark mode, and saves them as artifacts
  for a person to review. Checks only what a capture can tell for sure: each dark part is darker
  than its light counterpart, and the setting is saved.
*/

#include "desktop_test.h"

using namespace desktop;

namespace
{
struct Parts
{
    Image window, menuBar, statusBar, editor, find, matchCase;
};

HWND OpenFind(const App &app)
{
    DT_REQUIRE(app.Command(IDM_EDIT_FIND));
    HWND dialog = WaitDialog(app.Pid(), [](HWND hwnd) { return GetDlgItem(hwnd, IDC_DLG_FIND_TEXT) != nullptr; });
    DT_REQUIRE(dialog != nullptr);
    return dialog;
}

Parts CaptureParts(const App &app, const std::wstring &mode)
{
    Parts parts;
    // Repaint everything first, frame included, so the capture shows the current theme.
    RedrawWindow(app.Main(), nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
    parts.window = SettledCapture(app.Main());
    MENUBARINFO menu = {};
    menu.cbSize = sizeof(menu);
    if (GetMenuBarInfo(app.Main(), OBJID_MENU, 0, &menu))
        parts.menuBar = Crop(parts.window, RectIn(app.Main(), menu.rcBar));
    parts.statusBar = Crop(parts.window, RectIn(app.Main(), app.StatusBar()));
    parts.editor = Crop(parts.window, RectIn(app.Main(), app.Editor()));

    HWND dialog = OpenFind(app);
    RedrawWindow(dialog, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
    parts.find = SettledCapture(dialog);
    parts.matchCase = Crop(parts.find, RectIn(dialog, GetDlgItem(dialog, IDC_DLG_MATCH_CASE)));
    DT_CHECK(DismissDialog(dialog, IDCANCEL));

    SavePng(parts.window, mode + L"-window");
    SavePng(parts.menuBar, mode + L"-menubar");
    SavePng(parts.statusBar, mode + L"-statusbar");
    SavePng(parts.find, mode + L"-find-dialog");
    SavePng(parts.matchCase, mode + L"-match-case");
    Log("%s: brightness window %.0f, menu bar %.0f, status bar %.0f, editor %.0f, Find %.0f, Match case %.0f", Narrow(mode).c_str(),
        MeanLuma(parts.window), MeanLuma(parts.menuBar), MeanLuma(parts.statusBar), MeanLuma(parts.editor), MeanLuma(parts.find),
        MeanLuma(parts.matchCase));
    return parts;
}

void CheckDarker(const char *part, const Image &dark, const Image &light)
{
    const double darkLuma = MeanLuma(dark), lightLuma = MeanLuma(light);
    if (dark.Empty() || light.Empty())
    {
        Fail(__FILE__, __LINE__, std::string("no capture of the ") + part);
        return;
    }
    if (!(darkLuma + 30 < lightLuma))
        Fail(__FILE__, __LINE__, std::string("the ") + part + " is not darker in dark mode (brightness " + std::to_string(darkLuma) +
                                     " dark, " + std::to_string(lightLuma) + " light)");
}

void DarkMode()
{
    // Start light, whatever the sandbox's own theme is.
    SetDword(SettingsKey, L"Theme", 1);
    App app;
    app.Launch();
    app.SetText(L"Dark mode sample text.\rSecond line.");
    DT_CHECK(!app.MenuChecked(IDM_VIEW_DARKMODE));
    const Parts light = CaptureParts(app, L"light");
    // A light capture should be light; a black one means capture does not work here.
    DT_CHECK(MeanLuma(light.editor) > 150);

    DT_REQUIRE(app.Command(IDM_VIEW_DARKMODE));
    DT_CHECK(app.MenuChecked(IDM_VIEW_DARKMODE));
    DT_CHECK_NUM(Dword(SettingsKey, L"Theme"), 2);
    const Parts dark = CaptureParts(app, L"dark");
    CheckDarker("editor", dark.editor, light.editor);
    CheckDarker("menu bar", dark.menuBar, light.menuBar);
    CheckDarker("status bar", dark.statusBar, light.statusBar);
    CheckDarker("Find dialog", dark.find, light.find);

    // Back to light.
    DT_REQUIRE(app.Command(IDM_VIEW_DARKMODE));
    DT_CHECK(!app.MenuChecked(IDM_VIEW_DARKMODE));
    DT_CHECK_NUM(Dword(SettingsKey, L"Theme"), 1);
    DT_CHECK(app.Close(IDNO, true));

    // Dark mode comes back on the next start.
    SetDword(SettingsKey, L"Theme", 2);
    App again;
    again.Launch();
    DT_CHECK(again.MenuChecked(IDM_VIEW_DARKMODE));
    const Image restarted = SettledCapture(again.Main());
    SavePng(restarted, L"dark-restarted-window");
    CheckDarker("restarted editor", Crop(restarted, RectIn(again.Main(), again.Editor())), light.editor);
    DT_CHECK(again.Close(IDNO, false));
}
} // namespace

int main()
{
    return Run({{"dark-mode", DarkMode}});
}
