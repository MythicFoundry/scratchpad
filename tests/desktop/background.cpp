/*
  Desktop tests: a background image behind the text.

  background-painting sets one through View > Background > Select Image (driving the Open dialog),
  then types, pastes, deletes, selects, scrolls, zooms, toggles word wrap and resizes. After each
  step the editor as painted is compared with the same editor fully repainted: they differ when an
  edit leaves smeared or stale glyphs behind. Last it clears the image and checks the editor is
  plain and opaque again.

  background-positions compares the empty editor with the image as it should be placed for every
  position setting, at full and half opacity, in light and dark mode, and checks that typed text
  is drawn over the image with the image still showing around it.

  Every capture is saved as an artifact for review.
*/

#include "desktop_test.h"

#include <algorithm>
#include <cmath>

using namespace desktop;

namespace
{
const int kImageSize = 64;
const int kSquare = 16;
const uint32_t kDarkSquare = 0x204080;  // 0x00RRGGBB
const uint32_t kLightSquare = 0xF0A030;

// A 64x64 24-bit BMP: a checkerboard of two strong colours, so leftovers stand out.
std::vector<uint8_t> CheckerBmp()
{
    const int size = kImageSize;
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
            const bool dark = ((x / kSquare) + (y / kSquare)) % 2 == 0;
            uint8_t *pixel = &data[54 + static_cast<size_t>(y * rowBytes + x * 3)];
            const uint32_t colour = dark ? kDarkSquare : kLightSquare;
            pixel[0] = static_cast<uint8_t>(colour & 0xFF);         // blue
            pixel[1] = static_cast<uint8_t>((colour >> 8) & 0xFF);  // green
            pixel[2] = static_cast<uint8_t>((colour >> 16) & 0xFF); // red
        }
    }
    return data;
}

// The checker colour at image pixel (u, v), v counted from the top. The BMP is stored bottom-up.
uint32_t CheckerAt(int u, int v)
{
    const int fileRow = kImageSize - 1 - v;
    return ((u / kSquare) + (fileRow / kSquare)) % 2 == 0 ? kDarkSquare : kLightSquare;
}

int Channel(uint32_t pixel, int shift) { return static_cast<int>((pixel >> shift) & 0xFF); }

double Luma(uint32_t pixel) { return 0.299 * Channel(pixel, 16) + 0.587 * Channel(pixel, 8) + 0.114 * Channel(pixel, 0); }

uint32_t Blend(uint32_t over, uint32_t under, double alpha)
{
    uint32_t result = 0;
    for (int shift = 0; shift <= 16; shift += 8)
    {
        const double value = Channel(over, shift) * alpha + Channel(under, shift) * (1 - alpha);
        result |= static_cast<uint32_t>(std::lround(value)) << shift;
    }
    return result;
}

int MostChannelDelta(uint32_t a, uint32_t b)
{
    int most = 0;
    for (int shift = 0; shift <= 16; shift += 8)
        most = (std::max)(most, std::abs(Channel(a, shift) - Channel(b, shift)));
    return most;
}

// Share of pixels in strong colours (the checker's), not white, black or grey.
double ColouredShare(const Image &image)
{
    if (image.Empty())
        return 0;
    size_t coloured = 0;
    for (uint32_t pixel : image.pixels)
    {
        const int r = Channel(pixel, 16), g = Channel(pixel, 8), b = Channel(pixel, 0);
        if ((std::max)({r, g, b}) - (std::min)({r, g, b}) > 30)
            ++coloured;
    }
    return static_cast<double>(coloured) / static_cast<double>(image.pixels.size());
}

// Share of pixels in the checker's colours at any opacity over white. ClearType's coloured glyph
// edges don't count: they don't lie on those blends.
double CheckerShare(const Image &image)
{
    if (image.Empty())
        return 0;
    size_t found = 0;
    for (uint32_t pixel : image.pixels)
    {
        for (uint32_t square : {kDarkSquare, kLightSquare})
        {
            bool close = false;
            for (int alpha = 10; alpha <= 100 && !close; alpha += 5)
                close = MostChannelDelta(pixel, Blend(square, 0xFFFFFF, alpha / 100.0)) <= 8;
            if (close)
            {
                ++found;
                break;
            }
        }
    }
    return static_cast<double>(found) / static_cast<double>(image.pixels.size());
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

// Starts the app with the checker image behind the text and the main window at a known size.
void LaunchWithImage(App &app, const std::wstring &image)
{
    app.Launch();
    DT_CHECK((GetWindowLongPtrW(app.Editor(), GWL_EXSTYLE) & WS_EX_TRANSPARENT) == 0);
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
    SetWindowPos(app.Main(), nullptr, 40, 40, 900, 640, SWP_NOZORDER);
    DT_REQUIRE(WaitUntil([&] {
        RECT rect = {};
        GetWindowRect(app.Main(), &rect);
        return rect.right - rect.left == 900;
    }, 5000));
}

// Waits until the editor is idle: RichEdit scrolls the wheel smoothly and updates its scroll bars
// on timers, so a capture taken during those can catch a frame on its way. Idle means no repaint
// pending and the same scroll positions and size three polls in a row.
void WaitEditorIdle(const App &app)
{
    struct State
    {
        int v, h;
        RECT client;
        bool pending;
        bool operator==(const State &o) const
        {
            return v == o.v && h == o.h && EqualRect(&client, &o.client) && pending == o.pending;
        }
    };
    auto read = [&] {
        State state = {GetScrollPos(app.Editor(), SB_VERT), GetScrollPos(app.Editor(), SB_HORZ), {}, false};
        GetClientRect(app.Editor(), &state.client);
        RECT update = {};
        state.pending = GetUpdateRect(app.Editor(), &update, FALSE) || GetUpdateRect(app.Main(), &update, FALSE);
        return state;
    };
    State last = read();
    int same = 0;
    const bool idle = WaitUntil([&] {
        const State now = read();
        same = (now == last && !now.pending) ? same + 1 : 0;
        last = now;
        return same >= 3;
    }, 5000, 100);
    if (!idle)
        Log("note: the editor was still scrolling or repainting after 5 seconds");
}

// The editor's client area (scroll bars left out: they animate) from a window capture.
Image EditorCapture(const App &app)
{
    WaitEditorIdle(app);
    const Image window = SettledCapture(app.Main());
    RECT client = {};
    GetClientRect(app.Editor(), &client);
    MapWindowPoints(app.Editor(), nullptr, reinterpret_cast<POINT *>(&client), 2);
    return Crop(window, RectIn(app.Main(), client));
}

// The editor's client area as the screen shows it (not through PrintWindow).
Image ScreenCapture(const App &app)
{
    RECT client = {};
    GetClientRect(app.Editor(), &client);
    MapWindowPoints(app.Editor(), nullptr, reinterpret_cast<POINT *>(&client), 2);
    Image image;
    image.width = client.right - client.left;
    image.height = client.bottom - client.top;
    if (image.width <= 0 || image.height <= 0)
        return Image();
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = image.width;
    info.bmiHeader.biHeight = -image.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap && bits)
    {
        HGDIOBJ old = SelectObject(memory, bitmap);
        BitBlt(memory, 0, 0, image.width, image.height, screen, client.left, client.top, SRCCOPY | CAPTUREBLT);
        GdiFlush();
        const uint32_t *source = static_cast<const uint32_t *>(bits);
        image.pixels.assign(source, source + static_cast<size_t>(image.width) * static_cast<size_t>(image.height));
        for (auto &pixel : image.pixels)
            pixel &= 0x00FFFFFF;
        SelectObject(memory, old);
    }
    if (bitmap)
        DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return image.pixels.empty() ? Image() : image;
}

struct Checker
{
    const App &app;
    int step = 0;
    size_t failures = 0;

    // Compares the editor as painted after `what` with the editor fully repainted.
    Image Check(const std::wstring &what)
    {
        ++step;
        const std::wstring prefix = (step < 10 ? L"0" : L"") + std::to_wstring(step) + L"-" + what;
        const Image painted = EditorCapture(app);
        const Image onScreen = ScreenCapture(app);
        RedrawWindow(app.Editor(), nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
        const Image repainted = EditorCapture(app);
        SavePng(painted, prefix + L"-painted");
        SavePng(repainted, prefix + L"-repainted");
        const Difference diff = Compare(painted, repainted);
        Log("%s: painted vs repainted: %s", Narrow(what).c_str(), Describe(diff).c_str());
        if (painted.Empty() || repainted.Empty())
            Fail(__FILE__, __LINE__, "empty capture after " + Narrow(what));
        else if (!CaretOnly(diff))
        {
            ++failures;
            // Whether the screen showed the same as PrintWindow, to tell painting from capture faults.
            SavePng(onScreen, prefix + L"-screen");
            Log("%s: screen vs painted capture: %s", Narrow(what).c_str(), Describe(Compare(onScreen, painted)).c_str());
            Fail(__FILE__, __LINE__, "after " + Narrow(what) + " the editor differs from a full repaint (" + Describe(diff) +
                                         "): smeared or stale pixels; see the -painted/-repainted artifacts");
        }
        return painted;
    }
};

void PressKey(const App &app, UINT key, UINT scan, bool character)
{
    const LPARAM down = static_cast<LPARAM>(1 | (scan << 16));
    app.Send(app.Editor(), WM_KEYDOWN, key, down);
    if (character)
        app.Send(app.Editor(), WM_CHAR, key, down);
    app.Send(app.Editor(), WM_KEYUP, key, static_cast<LPARAM>(0xC0000001u | (scan << 16)));
}

bool PutClipboardText(const std::wstring &text)
{
    if (!OpenClipboard(nullptr))
        return false;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (memory)
    {
        void *data = GlobalLock(memory);
        std::memcpy(data, text.c_str(), bytes);
        GlobalUnlock(memory);
        ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
        if (!ok)
            GlobalFree(memory);
    }
    CloseClipboard();
    return ok;
}

void BackgroundPainting()
{
    const std::wstring image = WorkPath(L"checker.bmp");
    WriteBytes(image, CheckerBmp());

    App app;
    LaunchWithImage(app, image);
    DT_REQUIRE(app.Command(IDM_VIEW_BG_POS_TILE));
    DT_CHECK(app.MenuChecked(IDM_VIEW_BG_POS_TILE));
    DT_CHECK((GetWindowLongPtrW(app.Editor(), GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0);

    Checker checker{app};
    // The image shows behind the empty editor: its colours, not plain white, fill most of it.
    {
        const Image empty = checker.Check(L"empty");
        const double share = ColouredShare(empty);
        Log("background colours cover %.0f%% of the empty editor", share * 100);
        if (share < 0.5)
            Fail(__FILE__, __LINE__, "the background image does not show in the editor (its colours cover " +
                                         std::to_string(static_cast<int>(share * 100)) + "% of it); see the 01-empty artifacts");
    }

    // Typing, keystroke by keystroke; Enter as a key press.
    for (const wchar_t *line : {L"The quick brown fox jumps over the lazy dog.", L"Second line of typed text."})
    {
        app.TypeKeys(line);
        PressKey(app, VK_RETURN, 0x1C, false);
    }
    Log("typed text: %s", Show(app.Text()).c_str());
    checker.Check(L"typed");

    // Many lines at once, enough to scroll.
    std::wstring lines;
    for (int i = 1; i <= 80; ++i)
        lines += L"Line " + std::to_wstring(i) + L": pack my box with five dozen liquor jugs\r";
    app.Type(lines);
    checker.Check(L"inserted");

    // A real paste from the clipboard, in the middle of the text.
    if (PutClipboardText(L"PASTED one\r\nPASTED two\r\nPASTED three\r\n"))
    {
        app.SetSel(120, 120);
        app.Send(app.Editor(), WM_PASTE, 0, 0);
        DT_CHECK(Contains(app.Text(), L"PASTED two"));
        checker.Check(L"pasted");
    }
    else
        Fail(__FILE__, __LINE__, "could not put text on the clipboard");

    // Deleting: a selection, then character by character with Backspace and Delete.
    app.SetSel(0, 30);
    app.Type(L"");
    checker.Check(L"deleted-selection");
    app.SetSel(200, 200);
    LONG before = app.Length();
    for (int i = 0; i < 15; ++i)
        PressKey(app, VK_BACK, 0x0E, true);
    Log("Backspace removed %ld characters", static_cast<long>(before - app.Length()));
    DT_CHECK(app.Length() < before);
    checker.Check(L"backspaced");
    before = app.Length();
    for (int i = 0; i < 15; ++i)
        PressKey(app, VK_DELETE, 0x53, false);
    Log("Delete removed %ld characters", static_cast<long>(before - app.Length()));
    DT_CHECK(app.Length() < before);
    checker.Check(L"deleted-forward");

    // A selection across lines, then a different one.
    app.SetSel(50, 400);
    checker.Check(L"selected");
    app.SetSel(300, 320);
    checker.Check(L"reselected");
    app.SetSel(0, 0);

    // Scrolling: scroll bar arrows, pages, the thumb, and the mouse wheel.
    for (int i = 0; i < 10; ++i)
        app.Send(app.Editor(), WM_VSCROLL, SB_LINEDOWN, 0);
    checker.Check(L"scrolled-down");
    app.Send(app.Editor(), WM_VSCROLL, SB_PAGEDOWN, 0);
    app.Send(app.Editor(), WM_VSCROLL, SB_PAGEDOWN, 0);
    checker.Check(L"paged-down");
    for (int pos : {120, 260, 400})
        app.Send(app.Editor(), WM_VSCROLL, MAKEWPARAM(SB_THUMBTRACK, pos), 0);
    app.Send(app.Editor(), WM_VSCROLL, MAKEWPARAM(SB_THUMBPOSITION, 400), 0);
    app.Send(app.Editor(), WM_VSCROLL, SB_ENDSCROLL, 0);
    checker.Check(L"thumb-dragged");
    {
        RECT rect = {};
        GetWindowRect(app.Editor(), &rect);
        const LPARAM at = MAKELPARAM((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
        for (int i = 0; i < 3; ++i)
            app.Send(app.Editor(), WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), at);
        checker.Check(L"wheel-up");
        for (int i = 0; i < 2; ++i)
            app.Send(app.Editor(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), at);
        checker.Check(L"wheel-down");
    }
    app.Send(app.Editor(), WM_VSCROLL, SB_TOP, 0);
    checker.Check(L"scrolled-top");

    // Zooming in and back out.
    DT_REQUIRE(app.Command(IDM_VIEW_ZOOMIN));
    DT_REQUIRE(app.Command(IDM_VIEW_ZOOMIN));
    checker.Check(L"zoomed-in");
    DT_REQUIRE(app.Command(IDM_VIEW_ZOOMDEFAULT));
    checker.Check(L"zoom-reset");

    // Word wrap both ways, with a long line to wrap and to scroll sideways.
    app.SetSel(0, 0);
    std::wstring longLine;
    for (int i = 0; i < 12; ++i)
        longLine += L"a long line that runs past the right edge ";
    app.Type(longLine + L"\r");
    DT_REQUIRE(app.Command(IDM_FORMAT_WORDWRAP));
    checker.Check(L"wrap-toggled");
    DT_REQUIRE(app.Command(IDM_FORMAT_WORDWRAP));
    checker.Check(L"wrap-toggled-back");
    const bool wrapped = app.MenuChecked(IDM_FORMAT_WORDWRAP);
    if (!wrapped)
    {
        for (int i = 0; i < 20; ++i)
            app.Send(app.Editor(), WM_HSCROLL, SB_LINERIGHT, 0);
        checker.Check(L"scrolled-right");
        app.Send(app.Editor(), WM_HSCROLL, SB_LEFT, 0);
    }

    // Resizing, smaller then larger.
    SetWindowPos(app.Main(), nullptr, 0, 0, 640, 420, SWP_NOMOVE | SWP_NOZORDER);
    checker.Check(L"resized-smaller");
    SetWindowPos(app.Main(), nullptr, 0, 0, 1000, 700, SWP_NOMOVE | SWP_NOZORDER);
    checker.Check(L"resized-larger");

    // Everything deleted: the editor should look as it did empty.
    app.SetSel(0, -1);
    app.Type(L"");
    checker.Check(L"cleared");

    // The image cleared: the editor is plain and opaque again, and still paints cleanly.
    app.SetText(L"Text after the image was cleared.\rSecond line.");
    DT_REQUIRE(app.Command(IDM_VIEW_BG_CLEAR));
    DT_CHECK_NUM(Dword(SettingsKey, L"BackgroundEnabled"), 0);
    DT_CHECK((GetWindowLongPtrW(app.Editor(), GWL_EXSTYLE) & WS_EX_TRANSPARENT) == 0);
    {
        const Image plain = checker.Check(L"image-cleared");
        const double share = CheckerShare(plain);
        Log("after clearing, the image's colours cover %.2f%% of the editor", share * 100);
        if (share > 0.002)
            Fail(__FILE__, __LINE__, "the image still shows after View > Background > Clear");
    }
    app.MoveToEnd();
    app.TypeKeys(L" More typing.");
    PressKey(app, VK_BACK, 0x0E, true);
    checker.Check(L"typed-after-clear");
    // The same word-wrap and wheel steps without an image, for comparison.
    app.SetText(lines);
    DT_REQUIRE(app.Command(IDM_FORMAT_WORDWRAP));
    checker.Check(L"plain-wrap-toggled");
    DT_REQUIRE(app.Command(IDM_FORMAT_WORDWRAP));
    checker.Check(L"plain-wrap-toggled-back");
    {
        RECT rect = {};
        GetWindowRect(app.Editor(), &rect);
        const LPARAM at = MAKELPARAM((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
        for (int i = 0; i < 2; ++i)
            app.Send(app.Editor(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), at);
        checker.Check(L"plain-wheel-down");
    }

    SavePng(CaptureWindow(app.Main()), L"window");
    Log("%llu of %d steps left smeared or stale pixels", static_cast<unsigned long long>(checker.failures), checker.step);
    DT_REQUIRE(app.Close(IDNO, true));
}

// Where PaintBackground draws the image for `id` in a w x h editor, in the same integer steps.
RECT Placement(UINT id, int w, int h)
{
    const int s = kImageSize;
    auto at = [](int x, int y, int iw, int ih) { return RECT{x, y, x + iw, y + ih}; };
    switch (id)
    {
    case IDM_VIEW_BG_POS_TOPLEFT: return at(0, 0, s, s);
    case IDM_VIEW_BG_POS_TOPCENTER: return at((w - s) / 2, 0, s, s);
    case IDM_VIEW_BG_POS_TOPRIGHT: return at(w - s, 0, s, s);
    case IDM_VIEW_BG_POS_CENTERLEFT: return at(0, (h - s) / 2, s, s);
    case IDM_VIEW_BG_POS_CENTER: return at((w - s) / 2, (h - s) / 2, s, s);
    case IDM_VIEW_BG_POS_CENTERRIGHT: return at(w - s, (h - s) / 2, s, s);
    case IDM_VIEW_BG_POS_BOTTOMLEFT: return at(0, h - s, s, s);
    case IDM_VIEW_BG_POS_BOTTOMCENTER: return at((w - s) / 2, h - s, s, s);
    case IDM_VIEW_BG_POS_BOTTOMRIGHT: return at(w - s, h - s, s, s);
    case IDM_VIEW_BG_POS_STRETCH: return at(0, 0, w, h);
    case IDM_VIEW_BG_POS_FIT:
    case IDM_VIEW_BG_POS_FILL:
    {
        const float sx = static_cast<float>(w) / s, sy = static_cast<float>(h) / s;
        const float scale = id == IDM_VIEW_BG_POS_FIT ? (std::min)(sx, sy) : (std::max)(sx, sy);
        const int nw = static_cast<int>(s * scale), nh = static_cast<int>(s * scale);
        return at((w - nw) / 2, (h - nh) / 2, nw, nh);
    }
    default: return at(0, 0, s, s); // tile: the first tile
    }
}

// Compares the empty editor with the image placed for `id` over `back` at `alpha` opacity.
// Pixels next to an edge of the image or of a checker square are left out: scaling blurs them.
void CheckPlacement(const Image &shot, UINT id, const char *name, uint32_t back, double alpha)
{
    if (shot.Empty())
    {
        Fail(__FILE__, __LINE__, std::string("empty capture for ") + name);
        return;
    }
    const RECT place = Placement(id, shot.width, shot.height);
    const bool tile = id == IDM_VIEW_BG_POS_TILE;
    const double scaleX = static_cast<double>(place.right - place.left) / kImageSize;
    const double scaleY = static_cast<double>(place.bottom - place.top) / kImageSize;
    const bool scaled = !tile && (std::abs(scaleX - 1) > 0.001 || std::abs(scaleY - 1) > 0.001);
    const double margin = scaled ? 1.5 : 0.0; // in image pixels
    size_t checked = 0, wrong = 0, imagePixels = 0;
    for (int y = 0; y < shot.height; ++y)
    {
        for (int x = 0; x < shot.width; ++x)
        {
            uint32_t expected = back;
            bool skip = false;
            if (tile)
            {
                expected = Blend(CheckerAt(x % kImageSize, y % kImageSize), back, alpha);
                ++imagePixels;
            }
            else
            {
                const bool inside = x >= place.left && x < place.right && y >= place.top && y < place.bottom;
                const bool nearEdge = x >= place.left - 2 && x < place.right + 2 && y >= place.top - 2 && y < place.bottom + 2 &&
                                      !(x >= place.left + 2 && x < place.right - 2 && y >= place.top + 2 && y < place.bottom - 2);
                if (nearEdge && scaled)
                    skip = true;
                else if (inside)
                {
                    const double u = (x + 0.5 - place.left) / scaleX, v = (y + 0.5 - place.top) / scaleY;
                    const double du = std::fmod(u, kSquare), dv = std::fmod(v, kSquare);
                    if ((std::min)(du, kSquare - du) < margin || (std::min)(dv, kSquare - dv) < margin)
                        skip = true;
                    const int iu = (std::min)(kImageSize - 1, static_cast<int>(u));
                    const int iv = (std::min)(kImageSize - 1, static_cast<int>(v));
                    expected = Blend(CheckerAt(iu, iv), back, alpha);
                    ++imagePixels;
                }
            }
            if (skip)
                continue;
            ++checked;
            if (MostChannelDelta(shot.At(x, y), expected) > 24)
                ++wrong;
        }
    }
    const double share = checked ? static_cast<double>(wrong) / static_cast<double>(checked) : 1;
    Log("%s: %llu of %llu pixels differ from the expected placement (%.2f%%), image covers %llu", name,
        static_cast<unsigned long long>(wrong), static_cast<unsigned long long>(checked), share * 100,
        static_cast<unsigned long long>(imagePixels));
    // A blinking caret is the only thing allowed to differ.
    if (share > 0.002 || imagePixels == 0)
        Fail(__FILE__, __LINE__, std::string("the image is not where ") + name + " puts it, or not in the expected colours; see the " +
                                     name + " artifact");
}

struct Position
{
    UINT id;
    const char *name;
};

const Position kPositions[] = {
    {IDM_VIEW_BG_POS_TOPLEFT, "top-left"},         {IDM_VIEW_BG_POS_TOPCENTER, "top-center"},
    {IDM_VIEW_BG_POS_TOPRIGHT, "top-right"},       {IDM_VIEW_BG_POS_CENTERLEFT, "center-left"},
    {IDM_VIEW_BG_POS_CENTER, "center"},            {IDM_VIEW_BG_POS_CENTERRIGHT, "center-right"},
    {IDM_VIEW_BG_POS_BOTTOMLEFT, "bottom-left"},   {IDM_VIEW_BG_POS_BOTTOMCENTER, "bottom-center"},
    {IDM_VIEW_BG_POS_BOTTOMRIGHT, "bottom-right"}, {IDM_VIEW_BG_POS_TILE, "tile"},
    {IDM_VIEW_BG_POS_STRETCH, "stretch"},          {IDM_VIEW_BG_POS_FIT, "fit"},
    {IDM_VIEW_BG_POS_FILL, "fill"},
};

void CheckAllPositions(const App &app, const std::string &mode, uint32_t back, double alpha)
{
    for (const Position &position : kPositions)
    {
        DT_REQUIRE(app.Command(position.id));
        DT_CHECK(app.MenuChecked(position.id));
        const Image shot = EditorCapture(app);
        const std::string name = mode + "-" + position.name;
        SavePng(shot, std::wstring(name.begin(), name.end()));
        CheckPlacement(shot, position.id, name.c_str(), back, alpha);
    }
}

// Types a line over the tiled image: the glyphs must contrast with the image the way the theme's
// text colour does, and the image must still show between and around them.
void CheckTextOverImage(const App &app, const std::string &mode, bool darkText)
{
    DT_REQUIRE(app.Command(IDM_VIEW_BG_POS_TILE));
    app.SetText(L"");
    const Image empty = EditorCapture(app);
    app.TypeKeys(L"Readable text over the image: WMWMWM 0123456789");
    const Image typed = EditorCapture(app);
    const std::string name = mode + "-text";
    SavePng(typed, std::wstring(name.begin(), name.end()));
    if (empty.Empty() || typed.Empty() || empty.width != typed.width || empty.height != typed.height)
    {
        Fail(__FILE__, __LINE__, "captures for " + name + " are empty or differ in size");
        return;
    }
    size_t glyph = 0, contrasting = 0;
    RECT bounds = {typed.width, typed.height, -1, -1};
    for (int y = 0; y < typed.height; ++y)
    {
        for (int x = 0; x < typed.width; ++x)
        {
            const uint32_t before = empty.At(x, y), after = typed.At(x, y);
            if (MostChannelDelta(before, after) <= 40)
                continue;
            ++glyph;
            if (darkText ? Luma(after) < Luma(before) : Luma(after) > Luma(before))
                ++contrasting;
            bounds.left = (std::min)(bounds.left, static_cast<LONG>(x));
            bounds.top = (std::min)(bounds.top, static_cast<LONG>(y));
            bounds.right = (std::max)(bounds.right, static_cast<LONG>(x + 1));
            bounds.bottom = (std::max)(bounds.bottom, static_cast<LONG>(y + 1));
        }
    }
    const long area = glyph ? (bounds.right - bounds.left) * (bounds.bottom - bounds.top) : 0;
    const double coverage = area ? static_cast<double>(glyph) / static_cast<double>(area) : 0;
    const double contrast = glyph ? static_cast<double>(contrasting) / static_cast<double>(glyph) : 0;
    Log("%s: %llu glyph pixels within (%ld,%ld)-(%ld,%ld), covering %.0f%% of that box, %.0f%% of them %s than the image", name.c_str(),
        static_cast<unsigned long long>(glyph), static_cast<long>(bounds.left), static_cast<long>(bounds.top),
        static_cast<long>(bounds.right), static_cast<long>(bounds.bottom), coverage * 100, contrast * 100,
        darkText ? "darker" : "lighter");
    if (glyph < 300)
        Fail(__FILE__, __LINE__, name + ": the typed text does not show over the image");
    // One line of text: an opaque line background would change the whole box, and the rest of
    // the editor must not change at all.
    if (glyph && (bounds.bottom - bounds.top > typed.height / 4 || coverage > 0.6))
        Fail(__FILE__, __LINE__, name + ": typing changed more than the glyphs (the image is covered around the text)");
    if (contrast < 0.9)
        Fail(__FILE__, __LINE__, name + ": the text is not drawn in the theme's text colour over the image");
    app.SetText(L"");
}

bool SetOpacityThroughDialog(const App &app, int percent)
{
    app.PostCommand(IDM_VIEW_BG_OPACITY);
    HWND dialog = WaitDialog(app.Pid(), [](HWND hwnd) { return GetDlgItem(hwnd, IDC_DLG_VALUE) != nullptr; }, 10000);
    if (!dialog)
        return false;
    SetControlText(GetDlgItem(dialog, IDC_DLG_VALUE), std::to_wstring(percent));
    PressButton(dialog, IDOK);
    return WaitUntil([&] { return Dword(SettingsKey, L"BackgroundOpacity") == percent * 255 / 100; }, 5000);
}

void BackgroundPositions()
{
    const std::wstring image = WorkPath(L"checker.bmp");
    WriteBytes(image, CheckerBmp());

    App app;
    LaunchWithImage(app, image);
    const uint32_t white = GetSysColor(COLOR_WINDOW);
    const uint32_t lightBack = (static_cast<uint32_t>(GetRValue(white)) << 16) | (static_cast<uint32_t>(GetGValue(white)) << 8) | GetBValue(white);
    const uint32_t darkBack = 0x1E1E1E;

    // The default opacity first (128 of 255), then full and half through the Opacity dialog.
    CheckAllPositions(app, "light-default", lightBack, 128 / 255.0);
    DT_REQUIRE(SetOpacityThroughDialog(app, 100));
    CheckAllPositions(app, "light", lightBack, 1.0);
    CheckTextOverImage(app, "light", true);

    DT_REQUIRE(app.Command(IDM_VIEW_DARKMODE));
    DT_CHECK(app.MenuChecked(IDM_VIEW_DARKMODE));
    CheckAllPositions(app, "dark", darkBack, 1.0);
    CheckTextOverImage(app, "dark", false);

    DT_REQUIRE(SetOpacityThroughDialog(app, 50));
    CheckAllPositions(app, "dark-half", darkBack, (50 * 255 / 100) / 255.0);

    SavePng(CaptureWindow(app.Main()), L"window");
    DT_REQUIRE(app.Close(IDNO, true));
}
} // namespace

int main()
{
    return Run({{"background-painting", BackgroundPainting}, {"background-positions", BackgroundPositions}});
}
