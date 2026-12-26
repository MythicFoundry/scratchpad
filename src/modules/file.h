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

  File I/O operations with multi-encoding support (UTF-8, UTF-16, ANSI).
  Handles BOM detection, line ending conversion, and recent files tracking.
*/

#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <utility>
#include "core/types.h"
#include "core/encoding.h"

const wchar_t *GetEncodingName(Encoding e);
const wchar_t *GetLineEndingName(LineEnding le);
void LoadFile(const std::wstring &path);
// Opens a file named on the command line. When it does not exist but its folder does, asks, as
// Notepad does, whether to create it: Yes creates and opens the empty file, No leaves the window
// untitled. Returns false when the user cancels, so the window closes without opening anything.
bool LoadCommandLineFile(const std::wstring &path);
bool SaveToPath(const std::wstring &path);
void AddRecentFile(const std::wstring &path);
void UpdateRecentFilesMenu();
