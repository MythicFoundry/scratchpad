/*
  Unit tests for src/core/command_line.cpp: which files a command line opens, and which missing
  ones are offered for creation. Uses a fake list of existing files and opens no windows: each
  failed check prints its location and the program exits with a non-zero status.
*/

#include "core/command_line.h"
#include <cstdio>
#include <set>
#include <string>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(condition)                                                                   \
    do                                                                                     \
    {                                                                                      \
        ++g_checks;                                                                        \
        if (!(condition))                                                                  \
        {                                                                                  \
            ++g_failures;                                                                  \
            std::printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);    \
        }                                                                                  \
    } while (0)

using Files = std::vector<std::wstring>;

static Files Parse(const std::wstring &line, const std::set<std::wstring> &existing)
{
    return ParseFileArguments(line, [&](const std::wstring &path) { return existing.count(path) != 0; });
}

static void TestNothing()
{
    CHECK(Parse(L"", {}).empty());
    CHECK(Parse(L"   ", {}).empty());
    CHECK(Parse(L" \t ", {}).empty());
    CHECK(Parse(L"\"\"", {}).empty());
    CHECK(Parse(L"\"\" \"\"", {}).empty());
}

static void TestUnquotedSpaces()
{
    const std::set<std::wstring> existing{L"C:\\My Files\\a.txt"};
    CHECK(Parse(L"C:\\My Files\\a.txt", existing) == Files{L"C:\\My Files\\a.txt"});
    // The whole line wins over its parts, even when a part also exists.
    CHECK(Parse(L"a.txt b.txt", {L"a.txt b.txt", L"a.txt", L"b.txt"}) == Files{L"a.txt b.txt"});
}

static void TestQuotedSinglePath()
{
    const std::set<std::wstring> existing{L"C:\\My Files\\a.txt"};
    CHECK(Parse(L"\"C:\\My Files\\a.txt\"", existing) == Files{L"C:\\My Files\\a.txt"});
    CHECK(Parse(L"\"a.txt\"", {L"a.txt"}) == Files{L"a.txt"});
}

static void TestTwoQuotedPaths()
{
    const std::set<std::wstring> existing{L"C:\\My Files\\a.txt", L"b c.txt"};
    CHECK(Parse(L"\"C:\\My Files\\a.txt\" \"b c.txt\"", existing) == (Files{L"C:\\My Files\\a.txt", L"b c.txt"}));
    CHECK(Parse(L"\"a.txt\" \"b.txt\"", {L"a.txt", L"b.txt"}) == (Files{L"a.txt", L"b.txt"}));
}

static void TestTwoUnquotedPaths()
{
    CHECK(Parse(L"a.txt b.txt", {L"a.txt", L"b.txt"}) == (Files{L"a.txt", L"b.txt"}));
    CHECK(Parse(L"a.txt\tb.txt", {L"a.txt", L"b.txt"}) == (Files{L"a.txt", L"b.txt"}));
    CHECK(Parse(L"a.txt   b.txt c.txt", {L"a.txt", L"b.txt", L"c.txt"}) == (Files{L"a.txt", L"b.txt", L"c.txt"}));
}

static void TestSomeMissing()
{
    // One existing file is enough for every argument to open: the others get the "create it?" prompt.
    CHECK(Parse(L"a.txt new.txt", {L"a.txt"}) == (Files{L"a.txt", L"new.txt"}));
    CHECK(Parse(L"new.txt a.txt", {L"a.txt"}) == (Files{L"new.txt", L"a.txt"}));
}

static void TestNoneExist()
{
    // Nothing exists: the whole line, trimmed and unquoted, as the user typed it.
    CHECK(Parse(L"C:\\My Files\\new.txt", {}) == Files{L"C:\\My Files\\new.txt"});
    CHECK(Parse(L"\"new.txt\"", {}) == Files{L"new.txt"});
    CHECK(Parse(L"\"a.txt\" \"b.txt\"", {}) == Files{L"a.txt\" \"b.txt"});
    CHECK(Parse(L"  new file.txt  ", {}) == Files{L"new file.txt"});
}

static void TestBackslashes()
{
    // Backslashes not before a quote are literal.
    CHECK(Parse(L"C:\\a\\b.txt D:\\c.txt", {L"C:\\a\\b.txt", L"D:\\c.txt"}) == (Files{L"C:\\a\\b.txt", L"D:\\c.txt"}));
    // Two backslashes before a quote: one backslash, and the quote closes the argument.
    CHECK(Parse(L"\"C:\\dir\\\\\" a.txt", {L"a.txt"}) == (Files{L"C:\\dir\\", L"a.txt"}));
    // One backslash before a quote: a literal quote, so the rest stays one argument. Nothing matches,
    // so the whole line comes back as typed.
    CHECK(Parse(L"\"C:\\dir\\\" a.txt", {L"a.txt"}) == Files{L"\"C:\\dir\\\" a.txt"});
    CHECK(Parse(L"a\\\"b.txt c.txt", {L"a\"b.txt"}) == (Files{L"a\"b.txt", L"c.txt"}));
}

static void TestEmptyArgumentsDropped()
{
    CHECK(Parse(L"\"\" a.txt \"\"", {L"a.txt"}) == Files{L"a.txt"});
    CHECK(Parse(L"a.txt \"\" b.txt", {L"a.txt", L"b.txt"}) == (Files{L"a.txt", L"b.txt"}));
}

static void TestUnicode()
{
    const std::wstring japanese = L"\u65E5\u672C\u8A9E.txt", accented = L"\u00F1 \u00E9.txt",
                       emoji = L"\U0001F600.txt";
    CHECK(Parse(japanese, {japanese}) == Files{japanese});
    CHECK(Parse(L"C:\\" + accented, {L"C:\\" + accented}) == Files{L"C:\\" + accented});
    CHECK(Parse(L"\"" + japanese + L"\" \"" + accented + L"\" " + emoji, {japanese, accented, emoji}) ==
          (Files{japanese, accented, emoji}));
}

static void TestWhitespaceAround()
{
    CHECK(Parse(L"   C:\\My Files\\a.txt   ", {L"C:\\My Files\\a.txt"}) == Files{L"C:\\My Files\\a.txt"});
    CHECK(Parse(L"\t \"C:\\My Files\\a.txt\" \t", {L"C:\\My Files\\a.txt"}) == Files{L"C:\\My Files\\a.txt"});
    CHECK(Parse(L"  a.txt b.txt  ", {L"a.txt", L"b.txt"}) == (Files{L"a.txt", L"b.txt"}));
    CHECK(Parse(L" \"a.txt\"  \"b.txt\" ", {L"a.txt", L"b.txt"}) == (Files{L"a.txt", L"b.txt"}));
}

static void TestRelativeKept()
{
    CHECK(Parse(L"..\\a.txt .\\b.txt", {L"..\\a.txt"}) == (Files{L"..\\a.txt", L".\\b.txt"}));
    CHECK(Parse(L"sub/a.txt", {L"sub/a.txt"}) == Files{L"sub/a.txt"});
}

static void TestOffersToCreateFile()
{
    CHECK(OffersToCreateFile(2));    // ERROR_FILE_NOT_FOUND: the folder exists, the file does not
    CHECK(!OffersToCreateFile(0));   // ERROR_SUCCESS
    CHECK(!OffersToCreateFile(3));   // ERROR_PATH_NOT_FOUND: the folder is missing too
    CHECK(!OffersToCreateFile(5));   // ERROR_ACCESS_DENIED, also what a folder gives
    CHECK(!OffersToCreateFile(32));  // ERROR_SHARING_VIOLATION
    CHECK(!OffersToCreateFile(123)); // ERROR_INVALID_NAME
    CHECK(!OffersToCreateFile(161)); // ERROR_BAD_PATHNAME
}

int main()
{
    TestNothing();
    TestUnquotedSpaces();
    TestQuotedSinglePath();
    TestTwoQuotedPaths();
    TestTwoUnquotedPaths();
    TestSomeMissing();
    TestNoneExist();
    TestBackslashes();
    TestEmptyArgumentsDropped();
    TestUnicode();
    TestWhitespaceAround();
    TestRelativeKept();
    TestOffersToCreateFile();

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
