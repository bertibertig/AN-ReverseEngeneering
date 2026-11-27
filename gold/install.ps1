# Installs Die Voelker - Gold Edition from this package (Windows 7 to 11).
#
#   install.cmd                                  install to C:\Spiele\Die Voelker Gold
#   install.cmd -Target "D:\Games\Die Voelker"   somewhere else
#   install.cmd -Uninstall                       remove (savegames are copied first)
#
# No CD is needed: this is the Flexbox release (2001), which has no copy
# protection, with the music of the Gold CD as OGG files. The shortcuts start
# dvge-patched.exe (widescreen, UI scale and zoom, TCP multiplayer, music);
# the unchanged dvge.exe plays the music through winmm.dll.
param(
    [string]$Target = "C:\Spiele\Die Voelker Gold",
    [switch]$Uninstall,
    [switch]$NoPause
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

function Done([int]$code) {
    if (-not $NoPause) { Write-Host ""; Read-Host "Press Enter to close" | Out-Null }
    exit $code
}

# The game reads %WINDIR%\DieVoelkerGold.ini (with o-umlaut), so writing it
# needs administrator rights, like the original installer.
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$($MyInvocation.MyCommand.Path)`" -Target `"$Target`""
    if ($Uninstall) { $arguments += " -Uninstall" }
    if ($NoPause) { $arguments += " -NoPause" }
    try {
        Start-Process powershell -Verb RunAs -ArgumentList $arguments | Out-Null
    } catch {
        Write-Host "Administrator rights are needed (to write $env:WINDIR\DieV$([char]0xF6)lkerGold.ini)."
        Done 1
    }
    exit 0
}

$iniName = "DieV" + [char]0xF6 + "lkerGold.ini"
$ini = Join-Path $env:WINDIR $iniName
# A legacy program without manifest reads a VirtualStore copy first, if one
# was left by an earlier installation; keep it in step.
$virtualIni = Join-Path $env:LOCALAPPDATA ("VirtualStore\Windows\" + $iniName)
$shell = New-Object -ComObject WScript.Shell
$links = @(
    (Join-Path $shell.SpecialFolders.Item("AllUsersDesktop") "Die Voelker Gold.lnk"),
    (Join-Path $shell.SpecialFolders.Item("AllUsersPrograms") "Die Voelker Gold.lnk")
)

function Save-Savegames {
    $saves = Join-Path $Target "savegames"
    if ((Test-Path $saves) -and (Get-ChildItem $saves | Measure-Object).Count -gt 0) {
        $backup = Join-Path ([Environment]::GetFolderPath("MyDocuments")) ("Die Voelker Gold Savegames " + (Get-Date -Format "yyyy-MM-dd HHmmss"))
        Copy-Item $saves $backup -Recurse
        Write-Host "Savegames copied to $backup"
    }
}

if ($Uninstall) {
    Save-Savegames
    if (Test-Path (Join-Path $Target "bin\dvge.exe")) { Remove-Item $Target -Recurse -Force }
    foreach ($file in @($ini, $virtualIni) + $links) {
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -Force }
    }
    Write-Host "Removed Die Voelker Gold."
    Done 0
}

$source = Join-Path $here "game"
if (-not (Test-Path (Join-Path $source "bin\dvge.exe"))) {
    Write-Host "No game\bin\dvge.exe next to this script."
    Done 1
}

# An update keeps savegames and settings.
$keep = $null
$saves = Join-Path $Target "savegames"
if (Test-Path $saves) {
    $keep = Join-Path $env:TEMP ("dvg-savegames-" + [Guid]::NewGuid())
    Copy-Item $saves $keep -Recurse
}
if (Test-Path (Join-Path $Target "bin\dvge.exe")) { Remove-Item $Target -Recurse -Force }
Write-Host "Copying the game to $Target ..."
New-Item -ItemType Directory -Force -Path $Target | Out-Null
Copy-Item (Join-Path $source "*") $Target -Recurse -Force
if ($keep) {
    Copy-Item (Join-Path $keep "*") $saves -Recurse -Force
    Remove-Item $keep -Recurse -Force
}
# Read-only flags from a CD copy would stop the game writing savegames.
Get-ChildItem $Target -Recurse | Where-Object { -not $_.PSIsContainer } | ForEach-Object { $_.IsReadOnly = $false }

# Search paths as the original installer writes them; the game folder is
# both HDD and CD path, so every file (the videos too) comes from the disk.
$path = $Target.TrimEnd("\") + "\"
$text = "[Info]`r`nVersion=v3.0`r`n[SearchPaths]`r`nHDDSearchPath=$path`r`nCDSearchPath=$path`r`n"
$encoding = [Text.Encoding]::Default
[IO.File]::WriteAllText($ini, $text, $encoding)
if (Test-Path -LiteralPath $virtualIni) { [IO.File]::WriteAllText($virtualIni, $text, $encoding) }

$exe = Join-Path $Target "bin\dvge-patched.exe"
if (-not (Test-Path $exe)) { $exe = Join-Path $Target "bin\dvge.exe" }
foreach ($file in $links) {
    $link = $shell.CreateShortcut($file)
    $link.TargetPath = $exe
    $link.IconLocation = Join-Path $Target "bin\dvge.exe"
    $link.WorkingDirectory = Join-Path $Target "bin"
    $link.Description = "Die Voelker - Gold Edition"
    $link.Save()
}
# Savegames are written into the game folder: let normal users write there.
& icacls $Target /grant "*S-1-5-32-545:(OI)(CI)M" /T /Q | Out-Null

Write-Host "Done. Start with the desktop shortcut 'Die Voelker Gold' or $exe"
Write-Host "Windows asks about the firewall on the first multiplayer game; allow it for LAN games."
Done 0
