/*
  Reading the files to open from the command line Scratchpad was started with.
  No dependency on windows, globals or language strings.
*/

#pragma once
#include <functional>
#include <string>
#include <vector>

// Returns the files named by line (the command line after the program name), in order.
// - Empty or only whitespace: none.
// - When the whole line, trimmed and with one pair of outer quotes removed, names an existing file
//   (exists), that one path, so an unquoted path with spaces opens as Notepad opens it.
// - Otherwise the line is split as CommandLineToArgvW splits it (quotes, backslashes before a quote),
//   and empty "" arguments are dropped. When at least one argument names an existing file, every
//   argument is returned; when none does, the whole trimmed, unquoted line is returned as one path,
//   so the "file not found" prompt names what the user typed.
// Paths are returned as given: relative paths stay relative to the working folder.
std::vector<std::wstring> ParseFileArguments(const std::wstring &line,
                                             const std::function<bool(const std::wstring &)> &exists);
