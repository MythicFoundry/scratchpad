/*
  Desktop test: Scratchpad starts with an untitled document and closes cleanly.
  (--exit is covered by the recovery desktop tests.)
*/

#include "desktop_test.h"

using namespace desktop;

static void StartAndClose()
{
    App app;
    app.Launch();
    DT_CHECK(app.WaitTitle(L"Untitled - Scratchpad"));
    DT_CHECK_TEXT(app.Title(), L"Untitled - Scratchpad");
    DT_CHECK_TEXT(app.Text(), L"");
    DT_CHECK(IsWindowVisible(app.Editor()));
    DT_CHECK(IsWindowVisible(app.StatusBar()));
    // An untouched document closes without asking to save.
    DT_REQUIRE(app.Close(IDNO, false));
    DT_CHECK_NUM(app.ExitCode(), 0);
    DT_CHECK(AppWindows().empty());
}

int main()
{
    return Run({{"start-close", StartAndClose}});
}
