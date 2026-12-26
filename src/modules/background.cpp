/*
   ▄████████  ▄██████▄     ▄████████  ▄█        ▄██████▄   ▄██████▄     ▄███████▄
  ███    ███ ███    ███   ███    ███ ███       ███    ███ ███    ███   ███    ███
  ███    █▀  ███    ███   ███    ███ ███       ███    ███ ███    ███   ███    ███
 ▄███▄▄▄     ███    ███  ▄███▄▄▄▄██▀ ███       ███    ███ ███    ███   ███    ███
▀▀███▀▀▀     ███    ███ ▀▀███▀▀▀▀▀   ███       ███    ███ ███    ███ ▀█████████▀
  ███        ███    ███ ▀███████████ ███       ███    ███ ███    ███   ███
  ███        ███    ███   ███    ███ ███▌    ▄ ███    ███ ███    ███   ███
  ███         ▀██████▀    ███    ███ █████▄▄██  ▀██████▀   ▀██████▀   ▄████▀
                          ███    ███ ▀

  Background image rendering with GDI+ support and multiple positioning modes.
  Supports tile, stretch, fit, fill, and nine anchor point positions.
*/

#include "background.h"
#include "dialog.h"
#include "core/globals.h"
#include "theme.h"
#include "resource.h"
#include "lang/lang.h"
#include "settings.h"
#include <commdlg.h>
#include <algorithm>

void LoadBackgroundImage(const std::wstring &path)
{
    if (g_bgImage)
    {
        delete g_bgImage;
        g_bgImage = nullptr;
    }
    g_bgImage = Gdiplus::Image::FromFile(path.c_str());
    if (g_bgImage && g_bgImage->GetLastStatus() != Gdiplus::Ok)
    {
        delete g_bgImage;
        g_bgImage = nullptr;
    }
    g_state.background.imagePath = path;
    g_state.background.enabled = (g_bgImage != nullptr);
    SyncEditorBackground();
}

bool BackgroundActive()
{
    return g_state.background.enabled && g_bgImage;
}

void DiscardBackgroundBitmap()
{
    if (g_bgBitmap)
    {
        DeleteObject(g_bgBitmap);
        g_bgBitmap = nullptr;
    }
}

void SyncEditorBackground()
{
    // With WS_EX_TRANSPARENT, Msftedit's host reports a transparent background: it draws only the
    // text and selection, and repaints the whole view on scrolling instead of moving its bits.
    // EditorSubclassProc then paints the image under the text. Without an image the editor stays
    // opaque and paints itself as it always has.
    const LONG_PTR exStyle = GetWindowLongPtrW(g_hwndEditor, GWL_EXSTYLE);
    const LONG_PTR wanted = BackgroundActive() ? (exStyle | WS_EX_TRANSPARENT) : (exStyle & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT));
    if (wanted != exStyle)
        SetWindowLongPtrW(g_hwndEditor, GWL_EXSTYLE, wanted);
    DiscardBackgroundBitmap();
    InvalidateRect(g_hwndEditor, nullptr, TRUE);
}

// The editor's own background colour, which the image is drawn over.
static COLORREF EditorBackColor()
{
    return IsDarkMode() ? RGB(30, 30, 30) : GetSysColor(COLOR_WINDOW);
}

void PaintEditorOverBackground(HWND hwnd, WNDPROC editorProc)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    UpdateBackgroundBitmap(hwnd);
    const RECT paint = ps.rcPaint;
    RECT rc;
    GetClientRect(hwnd, &rc);
    if (!IsRectEmpty(&paint) && rc.right > 0 && rc.bottom > 0)
    {
        // Composed off screen, so the image and the text reach the window together. If the buffer
        // can't be made, it is drawn straight to the window instead.
        HDC hdcBuffer = CreateCompatibleDC(hdc);
        HBITMAP hBuffer = hdcBuffer ? CreateCompatibleBitmap(hdc, rc.right, rc.bottom) : nullptr;
        HDC target = hBuffer ? hdcBuffer : hdc;
        HBITMAP hOldBuffer = hBuffer ? reinterpret_cast<HBITMAP>(SelectObject(hdcBuffer, hBuffer)) : nullptr;
        const int w = paint.right - paint.left;
        const int h = paint.bottom - paint.top;
        HDC hdcImage = g_bgBitmap ? CreateCompatibleDC(hdc) : nullptr;
        if (hdcImage)
        {
            HBITMAP hOldImage = reinterpret_cast<HBITMAP>(SelectObject(hdcImage, g_bgBitmap));
            BitBlt(target, paint.left, paint.top, w, h, hdcImage, paint.left, paint.top, SRCCOPY);
            SelectObject(hdcImage, hOldImage);
            DeleteDC(hdcImage);
        }
        else
        {
            HBRUSH hBrush = CreateSolidBrush(EditorBackColor());
            FillRect(target, &paint, hBrush);
            DeleteObject(hBrush);
        }
        IntersectClipRect(target, paint.left, paint.top, paint.right, paint.bottom);
        // The transparent editor draws only its text and selection, over what is already there.
        CallWindowProcW(editorProc, hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(target), PRF_CLIENT);
        if (hBuffer)
        {
            BitBlt(hdc, paint.left, paint.top, w, h, hdcBuffer, paint.left, paint.top, SRCCOPY);
            SelectObject(hdcBuffer, hOldBuffer);
            DeleteObject(hBuffer);
        }
        if (hdcBuffer)
            DeleteDC(hdcBuffer);
    }
    EndPaint(hwnd, &ps);
}

void PaintBackground(HDC hdc, const RECT &rc)
{
    if (!g_state.background.enabled || !g_bgImage)
        return;
    Gdiplus::Graphics graphics(hdc);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    int imgW = g_bgImage->GetWidth();
    int imgH = g_bgImage->GetHeight();
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    Gdiplus::ImageAttributes imgAttr;
    float opacity = g_state.background.opacity / 255.0f;
    Gdiplus::ColorMatrix colorMatrix = {{
        {1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, opacity, 0.0f},
        {0.0f, 0.0f, 0.0f, 0.0f, 1.0f},
    }};
    imgAttr.SetColorMatrix(&colorMatrix, Gdiplus::ColorMatrixFlagsDefault, Gdiplus::ColorAdjustTypeBitmap);
    auto drawImage = [&](int x, int y, int w, int h)
    {
        graphics.DrawImage(g_bgImage, Gdiplus::Rect(x, y, w, h), 0, 0, imgW, imgH, Gdiplus::UnitPixel, &imgAttr);
    };
    switch (g_state.background.position)
    {
    case BgPosition::TopLeft:
        drawImage(0, 0, imgW, imgH);
        break;
    case BgPosition::TopCenter:
        drawImage((winW - imgW) / 2, 0, imgW, imgH);
        break;
    case BgPosition::TopRight:
        drawImage(winW - imgW, 0, imgW, imgH);
        break;
    case BgPosition::CenterLeft:
        drawImage(0, (winH - imgH) / 2, imgW, imgH);
        break;
    case BgPosition::Center:
        drawImage((winW - imgW) / 2, (winH - imgH) / 2, imgW, imgH);
        break;
    case BgPosition::CenterRight:
        drawImage(winW - imgW, (winH - imgH) / 2, imgW, imgH);
        break;
    case BgPosition::BottomLeft:
        drawImage(0, winH - imgH, imgW, imgH);
        break;
    case BgPosition::BottomCenter:
        drawImage((winW - imgW) / 2, winH - imgH, imgW, imgH);
        break;
    case BgPosition::BottomRight:
        drawImage(winW - imgW, winH - imgH, imgW, imgH);
        break;
    case BgPosition::Tile:
        for (int y = 0; y < winH; y += imgH)
            for (int x = 0; x < winW; x += imgW)
                drawImage(x, y, imgW, imgH);
        break;
    case BgPosition::Stretch:
        drawImage(0, 0, winW, winH);
        break;
    case BgPosition::Fit:
    {
        float scale = (std::min)(static_cast<float>(winW) / imgW, static_cast<float>(winH) / imgH);
        int newW = static_cast<int>(imgW * scale);
        int newH = static_cast<int>(imgH * scale);
        drawImage((winW - newW) / 2, (winH - newH) / 2, newW, newH);
        break;
    }
    case BgPosition::Fill:
    {
        float scale = (std::max)(static_cast<float>(winW) / imgW, static_cast<float>(winH) / imgH);
        int newW = static_cast<int>(imgW * scale);
        int newH = static_cast<int>(imgH * scale);
        drawImage((winW - newW) / 2, (winH - newH) / 2, newW, newH);
        break;
    }
    }
}

void UpdateBackgroundBitmap(HWND hwnd)
{
    if (!BackgroundActive())
    {
        DiscardBackgroundBitmap();
        return;
    }
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;
    if (g_bgBitmap && g_bgBitmapW == w && g_bgBitmapH == h)
        return;
    DiscardBackgroundBitmap();
    HDC hdcScreen = GetDC(hwnd);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    g_bgBitmap = CreateCompatibleBitmap(hdcScreen, w, h);
    g_bgBitmapW = w;
    g_bgBitmapH = h;
    HBITMAP hOldBmp = reinterpret_cast<HBITMAP>(SelectObject(hdcMem, g_bgBitmap));
    HBRUSH hBrush = CreateSolidBrush(EditorBackColor());
    FillRect(hdcMem, &rc, hBrush);
    DeleteObject(hBrush);
    PaintBackground(hdcMem, rc);
    SelectObject(hdcMem, hOldBmp);
    DeleteDC(hdcMem);
    ReleaseDC(hwnd, hdcScreen);
}

void SetBackgroundPosition(BgPosition pos)
{
    g_state.background.position = pos;
    // By command ID, so the check marks don't depend on where the submenu sits.
    // The IDM_VIEW_BG_POS_* IDs run in BgPosition order.
    HMENU hMenu = GetMenu(g_hwndMain);
    const UINT checked = IDM_VIEW_BG_POS_TOPLEFT + static_cast<UINT>(pos);
    for (UINT id = IDM_VIEW_BG_POS_TOPLEFT; id <= IDM_VIEW_BG_POS_FILL; ++id)
        CheckMenuItem(hMenu, id, MF_BYCOMMAND | (id == checked ? MF_CHECKED : MF_UNCHECKED));
    SaveSettings(SettingBackgroundPosition);
    DiscardBackgroundBitmap();
    InvalidateRect(g_hwndEditor, nullptr, TRUE);
}

void ViewSelectBackground()
{
    wchar_t path[MAX_PATH] = {0};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwndMain;
    ofn.lpstrFilter = GetLangStrings().filterImages.c_str();
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn))
    {
        LoadBackgroundImage(path);
        SaveSettings(SettingBackgroundImage);
    }
}

void ViewClearBackground()
{
    if (g_bgImage)
    {
        delete g_bgImage;
        g_bgImage = nullptr;
    }
    g_state.background.enabled = false;
    g_state.background.imagePath.clear();
    SyncEditorBackground();
    SaveSettings(SettingBackgroundImage);
}

static INT_PTR CALLBACK OpacityDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        const auto &lang = GetLangStrings();
        SetWindowTextW(hDlg, lang.dialogBgOpacity.c_str());
        SetDlgItemTextW(hDlg, IDC_DLG_VALUE_LABEL, lang.dialogBgOpacityLabel.c_str());
        SetDlgItemTextW(hDlg, IDOK, lang.dialogOK.c_str());
        SetDlgItemTextW(hDlg, IDCANCEL, lang.dialogCancel.c_str());
        SetDlgItemInt(hDlg, IDC_DLG_VALUE, g_state.background.opacity * 100 / 255, FALSE);
        ApplyDialogDarkMode(hDlg);
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG:
        return HandleDialogDarkColors(msg, wParam);
    case WM_DRAWITEM:
        if (DrawDarkDialogButton(reinterpret_cast<const DRAWITEMSTRUCT *>(lParam)))
            return TRUE;
        break;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK)
        {
            int val = static_cast<int>(GetDlgItemInt(hDlg, IDC_DLG_VALUE, nullptr, FALSE));
            val = (val < 0) ? 0 : (val > 100) ? 100
                                              : val;
            g_state.background.opacity = static_cast<BYTE>(val * 255 / 100);
            SaveSettings(SettingBackgroundOpacity);
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL)
        {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void ViewBackgroundOpacity()
{
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_BG_OPACITY), g_hwndMain,
                        OpacityDlgProc, 0) != IDOK)
    {
        SetFocus(g_hwndEditor);
        return;
    }
    DiscardBackgroundBitmap();
    InvalidateRect(g_hwndEditor, nullptr, TRUE);
    SetFocus(g_hwndEditor);
}
