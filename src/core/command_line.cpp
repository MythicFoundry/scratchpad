#include "core/command_line.h"
#include <windows.h>
#include <shellapi.h>

namespace
{
const wchar_t *const Whitespace = L" \t\r\n";

std::wstring TrimAndUnquote(const std::wstring &line)
{
    const auto first = line.find_first_not_of(Whitespace);
    if (first == std::wstring::npos)
        return L"";
    std::wstring text = line.substr(first, line.find_last_not_of(Whitespace) - first + 1);
    if (text.size() >= 2 && text.front() == L'"' && text.back() == L'"')
        text = text.substr(1, text.size() - 2);
    return text;
}

// Splits arguments by CommandLineToArgvW's rules. It treats the first token as the program name,
// which follows other rules, so a placeholder takes that place.
std::vector<std::wstring> Split(const std::wstring &line)
{
    std::vector<std::wstring> arguments;
    const std::wstring command = L"\"x\" " + line;
    int count = 0;
    LPWSTR *argv = CommandLineToArgvW(command.c_str(), &count);
    if (!argv)
        return arguments;
    for (int i = 1; i < count; ++i)
        if (argv[i][0] != L'\0')
            arguments.emplace_back(argv[i]);
    LocalFree(argv);
    return arguments;
}
} // namespace

std::vector<std::wstring> ParseFileArguments(const std::wstring &line,
                                             const std::function<bool(const std::wstring &)> &exists)
{
    const std::wstring whole = TrimAndUnquote(line);
    if (whole.empty())
        return {};
    if (exists(whole))
        return {whole};
    const auto arguments = Split(line);
    for (const auto &argument : arguments)
        if (exists(argument))
            return arguments;
    if (arguments.empty())
        return {};
    return {whole};
}

bool OffersToCreateFile(unsigned long error)
{
    return error == ERROR_FILE_NOT_FOUND;
}
