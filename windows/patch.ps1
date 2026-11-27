<#
.SYNOPSIS
Patches Alien Nations / Die Voelker (GOG) or Die Voelker Gold Edition (update 3.03,
or the Flexbox release) on Windows.

.DESCRIPTION
Writes a patched copy of the executable and the proxy DLLs into the game's
Bin folder; no original file is changed. Needs no Python. Everything a run
creates can be removed again with -Uninstall.

  powershell -ExecutionPolicy Bypass -File patch.ps1
  powershell -ExecutionPolicy Bypass -File patch.ps1 -GameDir "C:\Games\Alien Nations"
  powershell -ExecutionPolicy Bypass -File patch.ps1 -GameDir "C:\DieVoelkerGold" -Update D:\DvGeUpd303.exe -Cue D:\CD01.cue

.PARAMETER GameDir
Installed game folder (the one with Bin and Data). When omitted, the GOG
version is found through the registry, the Gold Edition through
%WINDIR%\DieVoelkerGold.ini (with o-umlaut).

.PARAMETER Edition
Auto (default): finds out which version is installed (by SHA-256 of the
executable). GOG, Gold (update 3.03) or Flexbox (the Gold Edition's Flexbox
release of JoWooD, dvge.exe of March 2001, needs no CD) accept only that one.

.PARAMETER Update
Gold: the official update DvGeUpd303.exe (or an installed dvge.exe 3.03). The
executable on the Gold CD is copy-protected and cannot be patched.

.PARAMETER Cue
Gold: CUE sheet of the CD image; its audio tracks are copied to Bin\music.

.PARAMETER DllDir
Folder with oggmm.dll, anvid.dll, annet.dll and antrace.dll. Default: the
folder "dll" next to this script, then "patches" of the repository. Without
DLLs, they are built if i686-w64-mingw32-gcc is in the PATH.

.PARAMETER NoMusic
Leave out the OGG/WAV music DLL.

.PARAMETER NoView
Leave out UI scale and zoom.

.PARAMETER NoNet
Leave out TCP multiplayer (and what depends on it).

.PARAMETER Shortcut
Create a desktop shortcut.

.PARAMETER Uninstall
Remove the files of an earlier run (settings and savegames stay).
#>
[CmdletBinding()]
param(
    [string]$GameDir,
    [ValidateSet('Auto', 'GOG', 'Gold', 'Flexbox')][string]$Edition = 'Auto',
    [string]$Update,
    [string]$Cue,
    [string]$DllDir,
    [switch]$NoMusic,
    [switch]$NoView,
    [switch]$NoNet,
    [switch]$Shortcut,
    [switch]$Uninstall
)

Set-StrictMode -Version 2
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$dlls = 'oggmm.dll', 'anvid.dll', 'annet.dll', 'antrace.dll'

function Stop-Patch([string]$message) {
    Write-Host "Error: $message" -ForegroundColor Red
    exit 1
}

function Get-Sha256([byte[]]$bytes) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return ([BitConverter]::ToString($sha.ComputeHash($bytes)) -replace '-', '').ToLowerInvariant() }
    finally { $sha.Dispose() }
}

function Find-First([string[]]$candidates) {
    foreach ($path in $candidates) {
        if ($path -and (Test-Path -LiteralPath $path)) { return (Resolve-Path -LiteralPath $path).ProviderPath }
    }
    return $null
}

function Find-GogGame {
    foreach ($key in 'HKLM:\SOFTWARE\WOW6432Node\GOG.com\Games\1207658717', 'HKLM:\SOFTWARE\GOG.com\Games\1207658717') {
        try {
            $path = (Get-ItemProperty -Path $key -ErrorAction Stop).path
            if ($path -and (Test-Path -LiteralPath $path)) { return $path }
        } catch { }
    }
    return $null
}

# Gold Edition (3.03 or Flexbox): its installer writes the game folder into
# %WINDIR%\DieVoelkerGold.ini (o-umlaut) as HDDSearchPath.
function Find-GoldGame {
    $ini = Join-Path $env:WINDIR ('DieV' + [char]0xF6 + 'lkerGold.ini')
    if (-not (Test-Path -LiteralPath $ini)) { return $null }
    foreach ($line in [IO.File]::ReadAllLines($ini, [Text.Encoding]::Default)) {
        if ($line -match '^\s*HDDSearchPath\s*=\s*(.+?)\s*$') {
            $path = $Matches[1].TrimEnd('\')
            if (Test-Path -LiteralPath $path) { return $path }
        }
    }
    return $null
}

# Which -Edition accepts a build of edits.json.
function Test-Edition($build) {
    switch ($Edition) {
        'GOG' { return $build.name -eq 'GOG' }
        'Gold' { return $build.name -eq 'Gold Edition 3.03' }
        'Flexbox' { return $build.name -eq 'Gold Edition Flexbox' }
        default { return $true }
    }
}

# Copy of the executable with the edits of the chosen features.
function New-Patched([byte[]]$original, $build, [string[]]$features) {
    $data = [byte[]]$original.Clone()
    foreach ($feature in $features) {
        foreach ($edit in $build.$feature) {
            $offset = [int]$edit[0]
            $hex = [string]$edit[1]
            for ($i = 0; $i -lt $hex.Length; $i += 2) {
                $data[$offset + $i / 2] = [Convert]::ToByte($hex.Substring($i, 2), 16)
            }
        }
    }
    return , $data
}

function Export-CdMusic([string]$cue, [string]$folder) {
    $sector = 2352
    $image = $null
    $tracks = @()
    $number = 0
    $kind = ''
    foreach ($line in [IO.File]::ReadAllLines($cue)) {
        if ($line -match '^\s*FILE\s+"(.+)"') { $image = Join-Path (Split-Path -Parent $cue) $Matches[1] }
        elseif ($line -match '^\s*TRACK\s+(\d+)\s+(\S+)') { $number = [int]$Matches[1]; $kind = $Matches[2] }
        elseif ($line -match '^\s*INDEX\s+0*1\s+(\d+):(\d+):(\d+)') {
            $start = ([long]$Matches[1] * 60 + [long]$Matches[2]) * 75 + [long]$Matches[3]
            $tracks += , @($number, $kind, $start)
        }
    }
    if (-not $image -or -not (Test-Path -LiteralPath $image)) { Stop-Patch "The image of $cue was not found." }
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $source = [IO.File]::OpenRead($image)
    try {
        $total = [Math]::Floor($source.Length / $sector)
        $buffer = New-Object byte[] 1048576
        for ($i = 0; $i -lt $tracks.Count; $i++) {
            if ($tracks[$i][1] -ne 'AUDIO') { continue }
            $end = $total
            if ($i + 1 -lt $tracks.Count) { $end = [Math]::Min($tracks[$i + 1][2], $total) }
            [long]$left = ($end - $tracks[$i][2]) * $sector
            if ($left -le 0) { continue }
            $path = Join-Path $folder ('Track{0:00}.wav' -f $tracks[$i][0])
            $writer = New-Object IO.BinaryWriter ([IO.File]::Create($path))
            try {
                $ascii = [Text.Encoding]::ASCII
                $writer.Write($ascii.GetBytes('RIFF')); $writer.Write([int](36 + $left))
                $writer.Write($ascii.GetBytes('WAVEfmt ')); $writer.Write([int]16)
                $writer.Write([int16]1); $writer.Write([int16]2)
                $writer.Write([int]44100); $writer.Write([int]176400)
                $writer.Write([int16]4); $writer.Write([int16]16)
                $writer.Write($ascii.GetBytes('data')); $writer.Write([int]$left)
                [void]$source.Seek($tracks[$i][2] * $sector, [IO.SeekOrigin]::Begin)
                while ($left -gt 0) {
                    $got = $source.Read($buffer, 0, [int][Math]::Min($left, $buffer.Length))
                    if ($got -le 0) { break }
                    $writer.Write($buffer, 0, $got)
                    $left -= $got
                }
            } finally { $writer.Dispose() }
            Write-Host "  $path"
        }
    } finally { $source.Dispose() }
}

function Build-Dlls([string]$target) {
    $gcc = Get-Command i686-w64-mingw32-gcc -ErrorAction SilentlyContinue
    $repo = Split-Path -Parent $here
    if (-not $gcc -or -not (Test-Path -LiteralPath (Join-Path $repo 'net/annet.c'))) { return $false }
    Write-Host 'Building the DLLs with mingw-w64...'
    $common = '-shared', '-O2', '-fno-builtin', '-fno-tree-loop-distribute-patterns', '-nostdlib', '-Wl,-e,_DllMain@12', '-Wno-attributes', '-Wl,--enable-stdcall-fixup'
    $jobs = @(
        @('annet.dll', @('net/annet.c', 'net/annet.def'), @('-lkernel32', '-luser32', '-lws2_32', '-lgcc')),
        @('anvid.dll', @('view/anview.c', 'view/anview.def'), @('-lkernel32', '-luser32', '-lgcc')),
        @('oggmm.dll', @('audio/oggmm.c', 'audio/oggmm.def'), @('-lkernel32', '-luser32', '-lwinmm', '-lgcc')),
        @('antrace.dll', @('debug/antrace.c', 'debug/antrace.def'), @('-lkernel32', '-luser32', '-lgcc'))
    )
    New-Item -ItemType Directory -Force -Path $target | Out-Null
    foreach ($job in $jobs) {
        $sources = @($job[1] | ForEach-Object { Join-Path $repo $_ })
        & $gcc.Source @common -o (Join-Path $target $job[0]) @sources @($job[2])
        if ($LASTEXITCODE -ne 0) { Stop-Patch "Could not build $($job[0])." }
    }
    return $true
}

# ---- game folder ----
if (-not $GameDir -and $Edition -ne 'Gold' -and $Edition -ne 'Flexbox') { $GameDir = Find-GogGame }
if (-not $GameDir -and $Edition -ne 'GOG') { $GameDir = Find-GoldGame }
if (-not $GameDir) { Stop-Patch 'Game folder not found; pass it with -GameDir "C:\...".' }
if (-not (Test-Path -LiteralPath $GameDir)) { Stop-Patch "Folder not found: $GameDir" }
$GameDir = (Resolve-Path -LiteralPath $GameDir).ProviderPath
if ((Split-Path -Leaf $GameDir) -ieq 'Bin') { $GameDir = Split-Path -Parent $GameDir }
$bin = Join-Path $GameDir 'Bin'
if (-not (Test-Path -LiteralPath $bin)) { Stop-Patch "No Bin folder in $GameDir." }

if ($Uninstall) {
    $names = $dlls + 'AN-patched.exe', 'AN-patched-debug.exe', 'dvge-patched.exe', 'dvge-patched-debug.exe'
    foreach ($name in $names) {
        $path = Join-Path $bin $name
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path; Write-Host "Removed $path" }
    }
    Write-Host 'Done. Original files, settings and savegames were not touched.'
    exit 0
}

# ---- edits and executable ----
$editsFile = Find-First @((Join-Path $here 'edits.json'), (Join-Path (Split-Path -Parent $here) 'common/edits.json'))
if (-not $editsFile) { Stop-Patch 'edits.json not found next to this script.' }
$edits = [IO.File]::ReadAllText($editsFile) | ConvertFrom-Json

$candidates = @()
if ($Update) { $candidates += $Update }
if ($Edition -eq 'Auto' -or $Edition -eq 'GOG') { if (-not $Update) { $candidates += Join-Path $bin 'AN.exe' } }
if ($Edition -ne 'GOG') {
    $candidates += (Join-Path $bin 'dvge.exe'), (Join-Path $GameDir 'DvGeUpd303.exe'), (Join-Path $here 'DvGeUpd303.exe')
}
$original = $null
$build = $null
$seen = @()
foreach ($path in $candidates) {
    if (-not (Test-Path -LiteralPath $path)) { continue }
    $bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $path).ProviderPath)
    $tries = @(, $bytes)
    $start = [int]$edits.updater.offset
    $size = [int]$edits.updater.size
    if ($bytes.Length -ge $start + $size) {
        $inner = New-Object byte[] $size
        [Array]::Copy($bytes, $start, $inner, 0, $size)
        $tries += , $inner
    }
    foreach ($try in $tries) {
        $hash = Get-Sha256 $try
        $match = @($edits.builds | Where-Object { $_.sha256 -eq $hash -and (Test-Edition $_) })
        if ($match.Count) { $original = $try; $build = $match[0]; break }
    }
    if ($build) { Write-Host "Found $($build.name): $path"; break }
    $seen += "$path (SHA-256 $(Get-Sha256 $bytes))"
}
if (-not $build) {
    $text = "No supported executable found."
    if ($seen) { $text += "`n  Not supported: " + ($seen -join "`n  Not supported: ") }
    $text += "`n  Supported: the GOG AN.exe, dvge.exe 3.03 of the Gold Edition (pass DvGeUpd303.exe with -Update)"
    $text += "`n  and the dvge.exe of the Gold Edition's Flexbox release (March 2001)."
    if ($Edition -ne 'Auto') { $text += "`n  -Edition $Edition accepts only that version; leave it out to detect it." }
    Stop-Patch $text
}

# ---- DLLs ----
if ($DllDir) {
    if (-not (Test-Path -LiteralPath $DllDir)) { Stop-Patch "Folder not found: $DllDir" }
    $source = (Resolve-Path -LiteralPath $DllDir).ProviderPath
} else {
    $source = $null
    foreach ($folder in (Join-Path $here 'dll'), (Join-Path (Split-Path -Parent $here) 'patches')) {
        $complete = @($dlls | Where-Object { Test-Path -LiteralPath (Join-Path $folder $_) }).Count -eq $dlls.Count
        if ($complete) { $source = $folder; break }
    }
    if (-not $source) {
        $folder = Join-Path $here 'dll'
        if (Build-Dlls $folder) { $source = $folder }
    }
}
if (-not $source) { Stop-Patch 'The DLLs are missing: use a release package, or pass -DllDir, or install mingw-w64 (i686).' }
foreach ($name in $dlls) {
    if (-not (Test-Path -LiteralPath (Join-Path $source $name))) { Stop-Patch "$name not found in $source." }
}

# ---- write ----
$features = @('base')
if (-not $NoMusic) { $features += 'audio' }
if (-not $NoView) { $features += 'view' }
if (-not $NoNet) { $features += 'net' }
$stem = [IO.Path]::GetFileNameWithoutExtension($build.executable)
$exe = Join-Path $bin "$stem-patched.exe"
$debugExe = Join-Path $bin "$stem-patched-debug.exe"
try {
    [IO.File]::WriteAllBytes($exe, (New-Patched $original $build $features))
    [IO.File]::WriteAllBytes($debugExe, (New-Patched $original $build ($features + 'debug')))
    foreach ($name in $dlls) { Copy-Item -LiteralPath (Join-Path $source $name) -Destination (Join-Path $bin $name) -Force }
    New-Item -ItemType Directory -Force -Path (Join-Path $GameDir 'savegames') | Out-Null
} catch [UnauthorizedAccessException] {
    Stop-Patch "No write access to $bin. Run PowerShell as administrator, or install the game outside of Program Files."
}
Write-Host "Wrote $exe"
Write-Host "Wrote $debugExe (writes log files for bug reports)"

$music = Join-Path $bin 'music'
if ($Cue) {
    if (-not (Test-Path -LiteralPath $Cue)) { Stop-Patch "Not found: $Cue" }
    Write-Host 'Copying the music from the CD image...'
    Export-CdMusic (Resolve-Path -LiteralPath $Cue).ProviderPath $music
} elseif (-not (Test-Path -LiteralPath $music)) {
    Write-Host 'Note: no Bin\music folder; the game will be without music (Gold: pass -Cue CD01.cue).' -ForegroundColor Yellow
}

if ($Shortcut) {
    $shell = New-Object -ComObject WScript.Shell
    $link = $shell.CreateShortcut((Join-Path ([Environment]::GetFolderPath('Desktop')) 'Alien Nations (patched).lnk'))
    $link.TargetPath = $exe
    $link.WorkingDirectory = $bin
    $link.IconLocation = Join-Path $bin $build.executable
    $link.Save()
    Write-Host 'Created a desktop shortcut.'
}
Write-Host "Done. Start $exe. Windows asks about the firewall on the first multiplayer game; allow it for LAN games."
if ($build.name -eq 'Gold Edition 3.03') {
    Write-Host 'Gold 3.03 checks for its original CD when a game starts (this patch does not change that).' -ForegroundColor Yellow
}
if ($build.name -eq 'Gold Edition Flexbox') {
    Write-Host 'Flexbox release: no CD needed. For the music, pass -Cue with the image of the original Gold CD.'
}
