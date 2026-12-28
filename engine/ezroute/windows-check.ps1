# SPDX-License-Identifier: AGPL-3.0-or-later
param(
    [Parameter(Mandatory=$true)][string]$Work,
    [string]$Python='python',
    [string]$PersonalOfflineDependencies,
    [string]$PublicOfflineDependencies
)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$Work=[IO.Path]::GetFullPath($Work)
if (Test-Path -LiteralPath $Work) { throw 'Choose a new work folder outside the checkout.' }
$null=New-Item -ItemType Directory -Path $Work
$editions=@()

$editions+=@{ Name='public'; Root=$repo; Offline=$PublicOfflineDependencies }

foreach ($edition in $editions) {
    $edition.Output=Join-Path $Work ($edition.Name+'-package')
    $build=@{ BuildRoot=(Join-Path $Work ($edition.Name+'-build')); Output=$edition.Output }
    if ($edition.Offline) { $build.OfflineDependencies=$edition.Offline }
    & (Join-Path $edition.Root 'scripts/build.ps1') @build
    if ($LASTEXITCODE) { throw "$($edition.Name) build failed" }
}

$envNames='EZSOUND_OFFLINE_SUITE','EZSOUND_DATA_DIR','APPDATA','LOCALAPPDATA','TEMP','TMP'
$saved=@{}
foreach ($name in $envNames) { $saved[$name]=[Environment]::GetEnvironmentVariable($name) }
try {
    $env:EZSOUND_OFFLINE_SUITE='1'
    foreach ($edition in $editions) {
        $profile=Join-Path $Work ($edition.Name+'-fixture')
        foreach ($name in 'EZSOUND_DATA_DIR','APPDATA','LOCALAPPDATA','TEMP','TMP') {
            $folder=Join-Path $profile $name
            $null=New-Item -ItemType Directory -Force -Path $folder
            [Environment]::SetEnvironmentVariable($name,$folder)
        }
        & $Python -B (Join-Path $edition.Root 'tests/portable.py') $edition.Output
        if ($LASTEXITCODE) { throw "$($edition.Name) packaged portable suite failed" }

        $checks=Join-Path $Work ($edition.Name+'-checks')
        & cmake -S (Join-Path $edition.Root 'engine/ezroute') -B $checks -G 'Visual Studio 17 2022' -A x64 -T v143 "-DPython3_EXECUTABLE=$((Get-Command $Python).Source)"
        if ($LASTEXITCODE) { throw "$($edition.Name) portable configuration failed" }
        & cmake --build $checks --config Release
        if ($LASTEXITCODE) { throw "$($edition.Name) portable compile failed" }
        & ctest --test-dir $checks -C Release --output-on-failure
        if ($LASTEXITCODE) { throw "$($edition.Name) portable tests failed" }
        & (Join-Path $checks 'Release/own-route-fake.exe') order
        if ($LASTEXITCODE) { throw "$($edition.Name) fake start and stop failed" }
    }
} finally {
    foreach ($name in $envNames) { [Environment]::SetEnvironmentVariable($name,$saved[$name]) }
}
