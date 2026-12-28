# SPDX-License-Identifier: AGPL-3.0-or-later
# Static wiring gate (not a behaviour test): the Personal mute must be passed along at every hop.
#   EZPatchBay.h   -> bj::runLiveMix(..., tap, &personalMute)
#   EZLiveMix.cpp  -> o->fill(..., micTap, personalMute) -> finishBlock(..., personalMute, ...)
# A hop that passes nullptr instead would still compile and pass the buffer-rule check. The behaviour proof for the
# runLiveMix hops is checkPersonalMuteWiring (run with `ezSound.exe --mixer personal-mute-check`).
# Exit 0 = every hop passes the mute, 1 = a hop is broken.
param([string]$PatchBay, [string]$LiveMix)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (!$PatchBay) { $PatchBay = Join-Path $here '..\..\src\EZPatchBay.h' }
if (!$LiveMix) { $LiveMix = Join-Path $here '..\..\engine\fxsound\Source\EZLiveMix.cpp' }
$bay = Get-Content -LiteralPath $PatchBay -Raw -Encoding UTF8
$mix = Get-Content -LiteralPath $LiveMix -Raw -Encoding UTF8
$bad = 0

# Cut out each runLiveMix call by matching its parentheses (the call holds lambdas with their own ; and parentheses).
$calls = @()
$from = 0
while (($start = $bay.IndexOf('bj::runLiveMix(', $from)) -ge 0) {
    $depth = 0
    for ($i = $start + 'bj::runLiveMix'.Length; $i -lt $bay.Length; $i++) {
        if ($bay[$i] -eq '(') { $depth++ }
        elseif ($bay[$i] -eq ')') { $depth--; if ($depth -eq 0) { break } }
    }
    $calls += $bay.Substring($start, $i - $start + 1)
    $from = $i
}
if ($calls.Count -eq 0) { Write-Output 'NO runLiveMix CALL in EZPatchBay.h'; $bad = 1 }
foreach ($call in $calls) {
    if ($call -notmatch ',\s*&personalMute\s*\)$') {
        Write-Output 'runLiveMix call in EZPatchBay.h does not end with &personalMute'; $bad = 1
    }
}
if ($mix -notmatch 'o->fill\(inputs,[^;]*micTap,\s*personalMute\)') {
    Write-Output 'EZLiveMix.cpp: fill() is not given personalMute'; $bad = 1
}
if ($mix -notmatch 'finishBlock\(bus, dest, n, personalMute,') {
    Write-Output 'EZLiveMix.cpp: Output::fill does not pass personalMute to finishBlock'; $bad = 1
}
if ($bad -eq 0) { Write-Output 'Mute wiring gate: every hop passes the mute' }
exit $bad
