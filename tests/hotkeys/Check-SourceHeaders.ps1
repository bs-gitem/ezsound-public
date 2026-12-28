# SPDX-License-Identifier: AGPL-3.0-or-later
# Source headers: every file this lane owns says who wrote it (model, date) and carries no email, machine name or local session id.
# The source is published under the AGPL, so private details stay out. Exit 0 = clean, 1 = a file needs fixing.
param([string[]]$Files)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (!$Files) {
    $src = Join-Path $here '..\..\src'
    $Files = @('EZHotkeys.h', 'EZHotkeySettings.h', 'ListeningMute.h', 'EZLiveMixFakeDevices.h') | ForEach-Object { Join-Path $src $_ }
    $Files += Get-ChildItem -LiteralPath $here -File | ForEach-Object { $_.FullName }
}
# Built from pieces so this file does not match its own patterns.
$private = @('[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}', [regex]::Escape('Users' + [char]92 + 'Owner'), 'local_[0-9a-f]{8}-')
if ($env:COMPUTERNAME) { $private += '\b' + [regex]::Escape($env:COMPUTERNAME) + '\b' }  # Read at run time: no PC name is stored here.
$bad = 0
foreach ($file in $Files) {
    $lines = @(Get-Content -LiteralPath $file -Encoding UTF8)
    $head = ($lines | Select-Object -First 6) -join "`n"
    if ($head -notmatch 'Written by' -or $head -notmatch '2026-\d\d-\d\d') {
        Write-Output "MISSING HEADER (model, date): $file"; $bad = 1
    }
    foreach ($pattern in $private) {
        if ($lines | Select-String -Pattern $pattern -Quiet) { Write-Output "PRIVATE TEXT: $file"; $bad = 1 }
    }
}
if ($bad -eq 0) { Write-Output ('Source headers clean: ' + $Files.Count + ' files') }
exit $bad
