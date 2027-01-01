# Run on a fresh Windows CI runner. This test does not open the driver setup.
param(
    [Parameter(Mandatory)][string]$Artifact,
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$Work
)
$ErrorActionPreference = 'Stop'
$app = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'EZ Sound'
$exe = Join-Path $app 'ezSound.exe'
$driverKey = 'HKLM:\SOFTWARE\EZSound\EqualizerDriver'
$uninstallKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{6C1F6D0B-6B7E-4F0C-9C55-0E5A2B7D41A9}_is1'

function Check-Step([string]$Name, [scriptblock]$Action) {
    try {
        & $Action
        Write-Host "PASS $Name"
    } catch {
        throw "FAIL ${Name}: $($_.Exception.Message)"
    }
}

function Assert-Hash([string]$Path, [string]$Expected) {
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Expected) {
        throw "SHA-256 mismatch for $(Split-Path -Leaf $Path)"
    }
}

function Invoke-SilentSetup([string]$Path, [string]$LogName) {
    $log = Join-Path $Work "$LogName.log"
    $arguments = '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',"/LOG=`"$log`""
    $process = Start-Process -FilePath $Path -ArgumentList $arguments -PassThru
    if (!$process.WaitForExit(120000)) { throw "Timed out after 120 seconds. Log: $log" }
    if ($process.ExitCode -ne 0) { throw "Exit code $($process.ExitCode). Log: $log" }
}

function Assert-FileVersion([string]$Expected) {
    $actual = (Get-Item -LiteralPath $exe).VersionInfo.FileVersion
    if ($actual -notin @($Expected, "$Expected.0")) { throw "Expected $Expected, found $actual" }
}

Check-Step 'fresh runner' {
    if ((Test-Path -LiteralPath $app) -or (Test-Path -LiteralPath $driverKey) -or
        (Test-Path -LiteralPath $uninstallKey) -or (Get-Process ezSound -ErrorAction SilentlyContinue)) {
        throw 'EZ Sound or its driver is already present'
    }
    New-Item -ItemType Directory -Path $Work | Out-Null
}

$old = Join-Path $Work 'EZSound-Setup-0.4.0.exe'
$new = Join-Path (Resolve-Path -LiteralPath $Artifact).Path "EZSound-Setup-$Version.exe"
Check-Step 'download and verify the Public 0.4.0 installer' {
    Invoke-WebRequest -Uri 'https://github.com/bs-gitem/ezsound-public/releases/download/v0.4.0/EZSound-Setup-0.4.0.exe' -OutFile $old -TimeoutSec 90
    Assert-Hash $old '629cbb24ffd735d21bb94df2402a21d413e8189e3d00d53f55bf7e3fe42fc8d4'
}
Check-Step 'verify the new installer' {
    $checksum = (Get-Content -LiteralPath "$new.sha256" -Raw).Trim()
    $name = [regex]::Escape((Split-Path -Leaf $new))
    if ($checksum -notmatch "^([0-9a-f]{64}) \*$name$") { throw 'Invalid installer checksum file' }
    Assert-Hash $new $Matches[1]
}
Check-Step 'silent install of Public 0.4.0' {
    Invoke-SilentSetup $old 'install-0.4.0'
    Assert-FileVersion '0.4.0'
}
Check-Step "silent update to Public $Version" {
    Invoke-SilentSetup $new 'update'
}
Check-Step "installed file version is $Version" {
    Assert-FileVersion $Version
}
$running = Check-Step 'start EZ Sound and keep its window open for 15 seconds' {
    $process = Start-Process -FilePath $exe -WorkingDirectory $app -PassThru
    $timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        $process.Refresh()
        if ($process.HasExited) { throw "App exited with code $($process.ExitCode)" }
        if ($process.MainWindowHandle -ne 0) { break }
        Start-Sleep -Milliseconds 250
    } while ($timer.Elapsed.TotalSeconds -lt 30)
    if ($process.MainWindowHandle -eq 0) { throw 'No main window after 30 seconds' }
    if ($process.WaitForExit(15000)) { throw "App exited with code $($process.ExitCode) before 15 seconds" }
    $process
}
Check-Step 'close the app with a normal window close request' {
    if (!$running.CloseMainWindow()) { throw 'Could not request a window close' }
    if (!$running.WaitForExit(30000)) { throw 'App did not close within 30 seconds' }
    if ($running.ExitCode -ne 0) { throw "App closed with exit code $($running.ExitCode)" }
}
Check-Step 'the audio driver was not installed' {
    if (Test-Path -LiteralPath $driverKey) { throw 'EZ Sound created a driver record' }
}
Check-Step 'silent uninstall' {
    Invoke-SilentSetup (Join-Path $app 'unins000.exe') 'uninstall'
    # Inno may finish removing its own files from a temporary copy.
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ((Test-Path -LiteralPath $uninstallKey) -and $timer.Elapsed.TotalSeconds -lt 30) {
        Start-Sleep -Milliseconds 250
    }
    if (Test-Path -LiteralPath $uninstallKey) { throw 'Uninstall entry is still present' }
}
Check-Step 'the program folder is gone' {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ((Test-Path -LiteralPath $app) -and $timer.Elapsed.TotalSeconds -lt 30) {
        Start-Sleep -Milliseconds 250
    }
    if (Test-Path -LiteralPath $app) { throw 'Program folder is still present' }
}
