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

#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <string>
#include "core/types.h"

extern Gdiplus::Image *g_bgImage;
extern HBITMAP g_bgBitmap;
extern int g_bgBitmapW;
extern int g_bgBitmapH;

void LoadBackgroundImage(const std::wstring &path);
// True while an image is loaded and shown behind the text.
bool BackgroundActive();
// Drops the cached image bitmap; the next paint rebuilds it at the editor's size and colours.
void DiscardBackgroundBitmap();
// Makes the editor transparent while an image is shown, opaque otherwise, and repaints it.
void SyncEditorBackground();
// WM_PAINT for the editor while BackgroundActive(): the image with the editor's text drawn over it.
void PaintEditorOverBackground(HWND hwnd, WNDPROC editorProc);
void PaintBackground(HDC hdc, const RECT &rc);
void UpdateBackgroundBitmap(HWND hwnd);
void SetBackgroundPosition(BgPosition pos);
void ViewSelectBackground();
void ViewClearBackground();
void ViewBackgroundOpacity();
