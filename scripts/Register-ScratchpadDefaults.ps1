#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess)]
param(
    [string] $ScratchpadPath,

    [ValidatePattern('^\.[a-zA-Z0-9][a-zA-Z0-9._+-]*$')]
    [string[]] $AdditionalExtension,

    [switch] $NoSettings
)

$ErrorActionPreference = 'Stop'
if (-not $PSBoundParameters.ContainsKey('ScratchpadPath')) {
    $programFiles = @($env:ProgramW6432, $env:ProgramFiles, ${env:ProgramFiles(x86)}) |
        Where-Object { $_ } | Select-Object -Unique
    $installedPaths = @(foreach ($folder in $programFiles) {
        $candidate = Join-Path $folder 'Scratchpad\scratchpad.exe'
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { $candidate }
    })
    if ($installedPaths.Count -ne 1) {
        throw 'Expected one standard Scratchpad installation. Install Scratchpad or pass -ScratchpadPath to select an installed or extracted scratchpad.exe.'
    }
    $ScratchpadPath = $installedPaths[0]
}
$exe = Get-Item -LiteralPath $ScratchpadPath
if ($exe -isnot [IO.FileInfo] -or $exe.Name -ine 'scratchpad.exe') {
    throw 'Supply the full path to the installed or extracted scratchpad.exe.'
}

if (-not ('Scratchpad.FileAssociation' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
using System.Text;

namespace Scratchpad
{
    public static class FileAssociation
    {
        [DllImport("Shlwapi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern int AssocQueryStringW(
            uint flags, uint kind, string association, string extra,
            StringBuilder output, ref uint size);

        public static string GetExecutable(string extension)
        {
            const uint noTruncate = 0x20;
            const uint executable = 2;
            uint size = 0;
            AssocQueryStringW(noTruncate, executable, extension, null, null, ref size);
            if (size == 0)
                return null;

            var path = new StringBuilder((int)size);
            return AssocQueryStringW(noTruncate, executable, extension, null, path, ref size) == 0
                ? path.ToString()
                : null;
        }
    }
}
"@
}

$legacyPaths = @(
    (Join-Path $env:SystemRoot 'notepad.exe')
    (Join-Path $env:SystemRoot 'System32\notepad.exe')
    (Join-Path $env:SystemRoot 'SysWOW64\notepad.exe')
)
$classes = [Microsoft.Win32.Registry]::ClassesRoot
$fileExts = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey(
    'Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts')
try {
    $candidates = @($classes.GetSubKeyNames())
    if ($fileExts) { $candidates += $fileExts.GetSubKeyNames() }
}
finally {
    if ($fileExts) { $fileExts.Dispose() }
}
$notepadExtensions = foreach ($extension in ($candidates | Sort-Object -Unique)) {
    if ($extension -notmatch '^\.[a-zA-Z0-9][a-zA-Z0-9._+-]*$') { continue }
    $handler = [Scratchpad.FileAssociation]::GetExecutable($extension)
    if ($handler -in $legacyPaths -or
        $handler -match '\\WindowsApps\\(?:Microsoft\.WindowsNotepad_[^\\]+\\(?:[^\\]+\\)*)?notepad\.exe$') {
        $extension
    }
}

$extensions = @($notepadExtensions) + @($AdditionalExtension) |
    Where-Object { $_ } | Sort-Object -Unique
if (-not $extensions) {
    Write-Output 'No current Notepad file defaults were detected. Use -AdditionalExtension to register a specific type, such as .txt.'
}
else {
    Write-Output "Scratchpad file types: $($extensions -join ', ')"
}
if ($PSCmdlet.ShouldProcess($exe.FullName, 'Register Scratchpad for Win+R and file defaults for this user')) {
    $registry = [Microsoft.Win32.Registry]::CurrentUser
    $progId = 'Scratchpad.Document'
    $capabilities = 'Software\Scratchpad\Capabilities'
    $values = @(
        @{ Key = 'Software\Microsoft\Windows\CurrentVersion\App Paths\scratchpad.exe'; Name = ''; Value = $exe.FullName }
        @{ Key = "Software\Classes\$progId"; Name = ''; Value = 'Scratchpad document' }
        @{ Key = "Software\Classes\$progId\DefaultIcon"; Name = ''; Value = ('"{0}",0' -f $exe.FullName) }
        @{ Key = "Software\Classes\$progId\shell\open\command"; Name = ''; Value = ('"{0}" "%1"' -f $exe.FullName) }
        @{ Key = $capabilities; Name = 'ApplicationName'; Value = 'Scratchpad' }
        @{ Key = $capabilities; Name = 'ApplicationDescription'; Value = 'Open text files in Scratchpad.' }
    )
    foreach ($extension in $extensions) {
        $values += @{ Key = "$capabilities\FileAssociations"; Name = $extension; Value = $progId }
    }
    $values += @{ Key = 'Software\RegisteredApplications'; Name = 'Scratchpad'; Value = $capabilities }
    foreach ($entry in $values) {
        $key = $registry.CreateSubKey($entry.Key)
        try { $key.SetValue($entry.Name, $entry.Value, [Microsoft.Win32.RegistryValueKind]::String) }
        finally { $key.Dispose() }
    }

    if ($extensions -and -not $NoSettings) {
        $uri = 'ms-settings:defaultapps'
        if ([Environment]::OSVersion.Version.Build -ge 22000) {
            $uri += '?registeredAppUser=Scratchpad'
        }
        Start-Process -FilePath $uri
    }
    Write-Output 'Enter scratchpad in Win+R to launch Scratchpad.'
    if ($extensions) {
        Write-Output 'In Default Apps, select Scratchpad for the listed file types.'
    }
}
