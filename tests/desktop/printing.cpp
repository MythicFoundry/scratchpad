/*
  Desktop test: File > Print to "Microsoft Print to PDF". The printer's port is pointed at a file
  first, so it writes there without asking for a name. Skipped when the printer is not installed.
  Changes the sandbox's printer setup, so it never runs outside the sandbox.
*/

#include "desktop_test.h"

#include <winspool.h>

using namespace desktop;

namespace
{
const wchar_t *const PdfPrinter = L"Microsoft Print to PDF";

bool PrinterInstalled(const wchar_t *name)
{
    DWORD needed = 0, count = 0;
    EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, nullptr, 0, &needed, &count);
    if (!needed)
        return false;
    std::vector<BYTE> buffer(needed);
    if (!EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, buffer.data(), needed, &needed, &count))
        return false;
    const auto *printers = reinterpret_cast<const PRINTER_INFO_4W *>(buffer.data());
    for (DWORD i = 0; i < count; ++i)
        if (printers[i].pPrinterName && _wcsicmp(printers[i].pPrinterName, name) == 0)
            return true;
    return false;
}

std::wstring PrinterPort(const wchar_t *name)
{
    HANDLE printer = nullptr;
    if (!OpenPrinterW(const_cast<wchar_t *>(name), &printer, nullptr))
        return std::wstring();
    DWORD needed = 0;
    GetPrinterW(printer, 2, nullptr, 0, &needed);
    std::wstring port;
    if (needed)
    {
        std::vector<BYTE> buffer(needed);
        if (GetPrinterW(printer, 2, buffer.data(), needed, &needed))
        {
            const auto *info = reinterpret_cast<const PRINTER_INFO_2W *>(buffer.data());
            if (info->pPortName)
                port = info->pPortName;
        }
    }
    ClosePrinter(printer);
    return port;
}

// Runs a Windows PowerShell command and returns its exit code.
long PowerShell(const std::wstring &script)
{
    std::wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"" + script + L"\"";
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
        return -1;
    CloseHandle(process.hThread);
    long code = -1;
    if (WaitForSingleObject(process.hProcess, 120000) == WAIT_OBJECT_0)
    {
        DWORD exitCode = 0;
        GetExitCodeProcess(process.hProcess, &exitCode);
        code = static_cast<long>(exitCode);
    }
    else
        TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hProcess);
    return code;
}

void PrintToPdf()
{
    if (!PrinterInstalled(PdfPrinter))
        throw Skip("\"Microsoft Print to PDF\" is not installed in this sandbox");

    const std::wstring output = WorkPath(L"printed.pdf");
    // A local port named after a file makes the printer write to it.
    const long configured = PowerShell(L"$ErrorActionPreference='Stop'; Add-PrinterPort -Name '" + output +
                                       L"'; Set-Printer -Name '" + PdfPrinter + L"' -PortName '" + output + L"'");
    const std::wstring port = PrinterPort(PdfPrinter);
    Log("PowerShell exit %ld; printer port is now %s", configured, Narrow(port).c_str());
    if (_wcsicmp(port.c_str(), output.c_str()) != 0)
        throw Skip("could not point \"Microsoft Print to PDF\" at a file (PowerShell exit " + std::to_string(configured) + ")");
    DT_REQUIRE(SetDefaultPrinterW(PdfPrinter));

    App app;
    app.Launch();
    app.SetText(L"Printed by the Scratchpad desktop test.\rSecond line.\r\tTabbed third line.");
    app.PostCommand(IDM_FILE_PRINT);
    // The Print dialog: a #32770 dialog with the printer chosen.
    HWND dialog = WaitDialog(app.Pid(), [](HWND hwnd) { return !IsMessageBox(hwnd) && GetDlgItem(hwnd, IDOK) != nullptr; }, 20000);
    DT_REQUIRE(dialog != nullptr);
    Log("print dialog: %s", Show(ControlText(dialog)).c_str());
    SavePng(CaptureWindow(dialog), L"print-dialog");
    PressButton(dialog, IDOK);

    const bool printed = WaitUntil([&] {
        const auto data = ReadBytes(output);
        return data.size() > 200 && std::memcmp(data.data(), "%PDF", 4) == 0 && std::string(data.end() - 32, data.end()).find("%%EOF") != std::string::npos;
    }, 60000, 250);
    HWND error = FindDialog(app.Pid(), [](HWND hwnd) { return IsMessageBox(hwnd); });
    if (error)
    {
        Fail(__FILE__, __LINE__, "printing showed: " + Show(MessageText(error)));
        DismissDialog(error, IDOK);
    }
    DT_CHECK(printed);
    const auto data = ReadBytes(output);
    Log("PDF: %llu bytes", static_cast<unsigned long long>(data.size()));
    if (!data.empty())
    {
        const std::wstring copy = Ctx().artifacts + L"\\" + Ctx().caseName + L"-printed.pdf";
        CopyFileW(output.c_str(), copy.c_str(), FALSE);
        Log("artifact: %s", Narrow(copy).c_str());
    }
    DT_CHECK(app.Close(IDNO, true));
}
} // namespace

int main()
{
    return Run({{"print-to-pdf", PrintToPdf}});
}
