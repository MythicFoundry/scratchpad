/*
  Desktop test: a background image behind the text. Sets one through View > Background > Select
  Image (driving the Open dialog), then types, deletes, scrolls and resizes. After each step the
  editor as painted is compared with the same editor fully repainted: they differ when an edit
  leaves smeared or stale glyphs behind. Every capture is saved as an artifact for review.
*/

#include "desktop_test.h"

#include <algorithm>

using namespace desktop;

namespace
{
// A 64x64 24-bit BMP: a checkerboard of two strong colours, so leftovers stand out.
std::vector<uint8_t> CheckerBmp()
{
    const int size = 64;
    const int rowBytes = size * 3;
    const uint32_t imageBytes = static_cast<uint32_t>(rowBytes * size);
    std::vector<uint8_t> data(54 + imageBytes, 0);
    auto put32 = [&](size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i)
            data[at + static_cast<size_t>(i)] = static_cast<uint8_t>((value >> (8 * i)) & 0xFF);
    };
    data[0] = 'B';
    data[1] = 'M';
    put32(2, static_cast<uint32_t>(data.size()));
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<uint32_t>(size));
    put32(22, static_cast<uint32_t>(size));
    data[26] = 1;
    data[28] = 24;
    put32(34, imageBytes);
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const bool dark = ((x / 16) + (y / 16)) % 2 == 0;
            uint8_t *pixel = &data[54 + static_cast<size_t>(y * rowBytes + x * 3)];
            pixel[0] = dark ? 0x80 : 0x30; // blue
            pixel[1] = dark ? 0x40 : 0xA0; // green
            pixel[2] = dark ? 0x20 : 0xF0; // red
        }
    }
    return data;
}

// Selects the image through the Open dialog. False if the dialog could not be driven.
bool SelectThroughDialog(const App &app, const std::wstring &path)
{
    app.PostCommand(IDM_VIEW_BG_SELECT);
    // The File name box is control 1148 in both the old and the Vista-style Open dialog.
    HWND dialog = WaitDialog(app.Pid(), [](HWND hwnd) { return GetDlgItem(hwnd, 1148) != nullptr; }, 15000);
    if (!dialog)
    {
        Log("note: the Open dialog did not appear");
        return false;
    }
    HWND nameBox = GetDlgItem(dialog, 1148);
    SetControlText(nameBox, path);
    PressButton(dialog, IDOK);
    const bool closed = WaitUntil([&] { return !IsWindow(dialog) || !IsWindowVisible(dialog); }, 10000);
    if (!closed)
    {
        Log("note: the Open dialog did not accept the path");
        DismissDialog(dialog, IDCANCEL);
        return false;
    }
    return WaitUntil([&] { return String(SettingsKey, L"BackgroundImage") == path; }, 5000);
}

struct Checker
{
    const App &app;
    int step = 0;
    size_t failures = 0;

    // The editor's client area (scroll bars left out: they animate) from a window capture.
    Image EditorCapture() const
    {
        const Image window = SettledCapture(app.Main());
        RECT client = {};
        GetClientRect(app.Editor(), &client);
        MapWindowPoints(app.Editor(), nullptr, reinterpret_cast<POINT *>(&client), 2);
        return Crop(window, RectIn(app.Main(), client));
    }

    // Compares the editor as painted after `what` with the editor fully repainted.
    void Check(const std::wstring &what)
    {
        ++step;
        const std::wstring prefix = (step < 10 ? L"0" : L"") + std::to_wstring(step) + L"-" + what;
        const Image painted = EditorCapture();
        RedrawWindow(app.Editor(), nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
        const Image repainted = EditorCapture();
        SavePng(painted, prefix + L"-painted");
        SavePng(repainted, prefix + L"-repainted");
        const Difference diff = Compare(painted, repainted);
        Log("%s: painted vs repainted: %s", Narrow(what).c_str(), Describe(diff).c_str());
        if (painted.Empty() || repainted.Empty())
            Fail(__FILE__, __LINE__, "empty capture after " + Narrow(what));
        else if (!CaretOnly(diff))
        {
            ++failures;
            Fail(__FILE__, __LINE__, "after " + Narrow(what) + " the editor differs from a full repaint (" + Describe(diff) +
                                         "): smeared or stale pixels; see the -painted/-repainted artifacts");
        }
    }
};

void BackgroundPainting()
{
    const std::wstring image = WorkPath(L"checker.bmp");
    WriteBytes(image, CheckerBmp());

    App app;
    app.Launch();
    if (!SelectThroughDialog(app, image))
    {
        // Fall back to the saved setting, which the next start loads.
        Log("note: setting the background through the registry instead of the Open dialog");
        DT_REQUIRE(app.Close(IDNO, false));
        SetString(SettingsKey, L"BackgroundImage", image);
        SetDword(SettingsKey, L"BackgroundEnabled", 1);
        app.Launch();
    }
    DT_CHECK_NUM(Dword(SettingsKey, L"BackgroundEnabled"), 1);
    DT_REQUIRE(app.Command(IDM_VIEW_BG_POS_TILE));
    DT_CHECK(app.MenuChecked(IDM_VIEW_BG_POS_TILE));
    SetWindowPos(app.Main(), nullptr, 40, 40, 900, 640, SWP_NOZORDER);
    DT_REQUIRE(WaitUntil([&] {
        RECT rect = {};
        GetWindowRect(app.Main(), &rect);
        return rect.right - rect.left == 900;
    }, 5000));

    Checker checker{app};
    checker.Check(L"empty");
    // The image shows behind the empty editor: its colours, not plain white, fill most of it.
    {
        const Image empty = checker.EditorCapture();
        size_t coloured = 0;
        for (uint32_t pixel : empty.pixels)
        {
            const int r = static_cast<int>((pixel >> 16) & 0xFF), g = static_cast<int>((pixel >> 8) & 0xFF), b = static_cast<int>(pixel & 0xFF);
            if ((std::max)({r, g, b}) - (std::min)({r, g, b}) > 30)
                ++coloured;
        }
        const double share = empty.Empty() ? 0 : static_cast<double>(coloured) / static_cast<double>(empty.pixels.size());
        Log("background colours cover %.0f%% of the empty editor", share * 100);
        if (share < 0.5)
            Fail(__FILE__, __LINE__, "the background image does not show in the editor (its colours cover " +
                                         std::to_string(static_cast<int>(share * 100)) + "% of it); see the 01-empty artifacts");
    }

    // Typing, keystroke by keystroke; Enter as a key press.
    for (const wchar_t *line : {L"The quick brown fox jumps over the lazy dog.", L"Second line of typed text."})
    {
        app.TypeKeys(line);
        app.Send(app.Editor(), WM_KEYDOWN, VK_RETURN, 0x001C0001);
        app.Send(app.Editor(), WM_KEYUP, VK_RETURN, static_cast<LPARAM>(0xC01C0001u));
    }
    Log("typed text: %s", Show(app.Text()).c_str());
    checker.Check(L"typed");

    // Many lines at once, enough to scroll.
    std::wstring lines;
    for (int i = 1; i <= 80; ++i)
        lines += L"Line " + std::to_wstring(i) + L": pack my box with five dozen liquor jugs\r";
    app.Type(lines);
    checker.Check(L"pasted");

    // Deleting: a selection, then character by character with Backspace.
    app.SetSel(0, 30);
    app.Type(L"");
    checker.Check(L"deleted-selection");
    app.SetSel(200, 200);
    const LONG before = app.Length();
    for (int i = 0; i < 15; ++i)
    {
        app.Send(app.Editor(), WM_KEYDOWN, VK_BACK, 0x000E0001);
        app.Send(app.Editor(), WM_CHAR, VK_BACK, 0x000E0001);
        app.Send(app.Editor(), WM_KEYUP, VK_BACK, static_cast<LPARAM>(0xC00E0001u));
    }
    Log("Backspace removed %ld characters", static_cast<long>(before - app.Length()));
    checker.Check(L"backspaced");

    // Scrolling up and down.
    for (int i = 0; i < 10; ++i)
        app.Send(app.Editor(), WM_VSCROLL, SB_LINEDOWN, 0);
    checker.Check(L"scrolled-down");
    app.Send(app.Editor(), WM_VSCROLL, SB_PAGEDOWN, 0);
    app.Send(app.Editor(), WM_VSCROLL, SB_PAGEDOWN, 0);
    checker.Check(L"paged-down");
    app.Send(app.Editor(), WM_VSCROLL, SB_TOP, 0);
    checker.Check(L"scrolled-top");

    // Resizing, smaller then larger.
    SetWindowPos(app.Main(), nullptr, 0, 0, 640, 420, SWP_NOMOVE | SWP_NOZORDER);
    checker.Check(L"resized-smaller");
    SetWindowPos(app.Main(), nullptr, 0, 0, 1000, 700, SWP_NOMOVE | SWP_NOZORDER);
    checker.Check(L"resized-larger");

    // Everything deleted: the editor should look as it did empty.
    app.SetSel(0, -1);
    app.Type(L"");
    checker.Check(L"cleared");

    SavePng(CaptureWindow(app.Main()), L"window");
    Log("%llu of %d steps left smeared or stale pixels", static_cast<unsigned long long>(checker.failures), checker.step);
    DT_REQUIRE(app.Close(IDNO, true));
}
} // namespace

int main()
{
    return Run({{"background-painting", BackgroundPainting}});
}
