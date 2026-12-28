# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds and runs the offline hotkey checks with MSVC. Windows PowerShell 5.1 safe:
# native tools run through Start-Process and only the exit code counts, never stderr text.
# Fake registrations and a fake settings file only. Nothing here registers a real global hotkey.
# The extra `EZHotkeysTests.exe --hooks` run installs two real foreground-event hooks and registers no hotkey.
# Use a fresh -OutDir each time. -HeaderDir is where EZHotkeys.h, ListeningMute.h and EZHotkeySettings.h are read.
param(
    [Parameter(Mandatory)][string]$OutDir,
    [string]$HeaderDir,
    [string]$TestDir,
    [string]$VcVars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (!$HeaderDir) { $HeaderDir = Join-Path $here '..\..\src' }
if (!$TestDir) { $TestDir = $here }
if (Test-Path -LiteralPath $OutDir) { throw 'Choose a fresh OutDir.' }
if (!(Test-Path -LiteralPath $VcVars)) { throw 'MSVC vcvars64.bat was not found.' }
New-Item -ItemType Directory -Path $OutDir | Out-Null
$headers = (Resolve-Path -LiteralPath $HeaderDir).Path

function Invoke-Native([string]$File, [string]$ArgLine, [string]$WorkDir, [string]$Tag) {
    $out = Join-Path $WorkDir ($Tag + '.out'); $err = Join-Path $WorkDir ($Tag + '.err')
    $sp = @{ FilePath = $File; WorkingDirectory = $WorkDir; PassThru = $true; NoNewWindow = $true
             RedirectStandardOutput = $out; RedirectStandardError = $err }
    if ($ArgLine) { $sp.ArgumentList = $ArgLine }
    $p = Start-Process @sp
    $null = $p.Handle
    $p.WaitForExit()
    $text = @()
    if (Test-Path -LiteralPath $out) { $text += Get-Content -LiteralPath $out }
    if (Test-Path -LiteralPath $err) { $text += Get-Content -LiteralPath $err }
    return [pscustomobject]@{ Exit = $p.ExitCode; Text = $text }
}

$worst = 0
foreach ($name in 'EZHotkeysTests', 'EZHotkeySettingsTests') {
    $case = Join-Path $OutDir $name
    New-Item -ItemType Directory -Path $case | Out-Null
    Copy-Item -LiteralPath (Join-Path $TestDir ($name + '.cpp')) -Destination $case
    $oldTemp = $env:TEMP; $oldTmp = $env:TMP
    try {
        $env:TEMP = $case; $env:TMP = $case
        $command = 'call "' + $VcVars + '" && cl /nologo /std:c++17 /permissive- /W4 /WX /EHsc /utf-8 /MDd /I"' + $headers +
            '" /Fo' + $name + '.obj /Fe' + $name + '.exe ' + $name + '.cpp user32.lib'
        $build = Invoke-Native 'cmd.exe' ('/d /c "' + $command + '"') $case 'build'
        Write-Output ("$name build exit " + $build.Exit)
        if ($build.Exit -ne 0) { $build.Text | Write-Output; $worst = 1; continue }
        $run = Invoke-Native (Join-Path $case ($name + '.exe')) '' $case 'run'
        $run.Text | Write-Output
        Write-Output ("$name test exit " + $run.Exit)
        if ($run.Exit -ne 0) { $worst = 1 }
        if ($name -eq 'EZHotkeysTests') {
            $hooks = Invoke-Native (Join-Path $case ($name + '.exe')) '--hooks' $case 'hooks'
            $hooks.Text | Write-Output
            Write-Output ("$name --hooks exit " + $hooks.Exit)
            if ($hooks.Exit -ne 0) { $worst = 1 }
        }
    } finally {
        $env:TEMP = $oldTemp; $env:TMP = $oldTmp
    }
}
exit $worst
