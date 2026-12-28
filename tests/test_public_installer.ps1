# Installs, starts, updates, refuses a downgrade and removes EZ Sound Public on a test PC, then compares the PC state.
# Run it elevated, on a test PC without EZ Sound. It never installs or removes a driver.
# usage: test_public_installer.ps1 -Package <finished Public package> -Compiler <ISCC.exe> -Work <new folder>
param([Parameter(Mandatory)][string]$Package,[Parameter(Mandatory)][string]$Compiler,[Parameter(Mandatory)][string]$Work)
$ErrorActionPreference='Stop'
$app=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'EZ Sound'
$uninstallKey='HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{6C1F6D0B-6B7E-4F0C-9C55-0E5A2B7D41A9}_is1'
$runKey='HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$data=Join-Path $env:APPDATA 'EZSound'
$iss=Join-Path $PSScriptRoot '..\installer\ezsound.iss'
$script:failures=0
function Check([bool]$Good,[string]$Name) {
    if ($Good) {Write-Output "PASS $Name"} else {Write-Output "FAIL $Name"; $script:failures++}
}
function Get-RunValue {(Get-ItemProperty -Path $runKey -Name 'EZ Sound' -ErrorAction SilentlyContinue).'EZ Sound'}
function Get-PcState {
    $audio=Join-Path $PSScriptRoot 'audio_state_readonly.ps1'
    [ordered]@{
        defaults=if (Test-Path -LiteralPath $audio) {(& $audio -Seconds 0.1 | ConvertFrom-Json).defaults | ForEach-Object {"$($_.role) $($_.id)"}} else {'not read'}
        media=Get-PnpDevice -Class MEDIA -PresentOnly | ForEach-Object {$_.InstanceId} | Sort-Object
        driverRecord=(Get-ItemProperty 'HKLM:\SOFTWARE\EZSound\EqualizerDriver' -ErrorAction SilentlyContinue).InstanceId
        run=Get-RunValue
        fxSound=Test-Path -LiteralPath (Join-Path $env:ProgramFiles 'FxSound LLC\FxSound\FxSound.exe')
    } | ConvertTo-Json -Depth 3
}
function Run-Setup([string]$Setup,[string[]]$Extra) {
    $log=Join-Path $Work ('setup-'+[guid]::NewGuid().ToString('N')+'.log')
    $all=@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',"/LOG=`"$log`"")+$Extra
    (Start-Process -FilePath $Setup -ArgumentList $all -Wait -PassThru).ExitCode
}
function Get-InstalledVersion {(Get-ItemProperty $uninstallKey -ErrorAction SilentlyContinue).DisplayVersion}
Add-Type -TypeDefinition @'
using System;using System.Runtime.InteropServices;
public static class EzToken {
 [DllImport("advapi32.dll")] static extern bool OpenProcessToken(IntPtr p,uint access,out IntPtr token);
 [DllImport("advapi32.dll")] static extern bool GetTokenInformation(IntPtr token,int kind,out int value,int size,out int used);
 [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
 public static int Elevated(IntPtr process){IntPtr t;int v,u;if(!OpenProcessToken(process,8,out t))return -1;
  bool ok=GetTokenInformation(t,20,out v,4,out u);CloseHandle(t);return ok?(v!=0?1:0):-1;}
}
'@
function Start-App {
    Start-Process -FilePath (Join-Path $env:windir 'explorer.exe') -ArgumentList ('"'+(Join-Path $app 'ezSound.exe')+'"')
    for ($i=0;$i -lt 60;$i++) {
        $process=Get-Process ezSound -ErrorAction SilentlyContinue | Where-Object {$_.MainWindowHandle -ne 0} | Select-Object -First 1
        if ($process) {return $process}
        Start-Sleep -Milliseconds 500
    }
}

$admin=([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole('Administrators')
if (!$admin) {throw 'Run this test elevated'}
if ((Test-Path -LiteralPath $app) -or (Get-InstalledVersion) -or (Get-Process ezSound -ErrorAction SilentlyContinue)) {
    throw 'EZ Sound is installed or running. This test needs a PC without it. Nothing changed.'
}
if (Test-Path -LiteralPath $Work) {throw '-Work must be a new folder'}
New-Item -ItemType Directory -Path $Work | Out-Null
$version=(Get-Item -LiteralPath (Join-Path $Package 'ezSound.exe')).VersionInfo.FileVersion -replace '^(\d+\.\d+\.\d+)\.0$','$1'
$setups=@{}
foreach ($v in '0.0.1',$version) {
    & $Compiler /Qp "/DPackage=$((Resolve-Path -LiteralPath $Package).ProviderPath)" "/DAppVersion=$v" "/O$Work" $iss
    if ($LASTEXITCODE) {throw "Could not build the installer $v"}
    $setups[$v]=Join-Path $Work "EZSound-Setup-$v.exe"
}
$before=Get-PcState
$marker=Join-Path $data 'installer-test-marker.txt'
$setRun=$false
try {
    Check ((Run-Setup $setups['0.0.1'] @()) -eq 0 -and (Get-InstalledVersion) -eq '0.0.1') 'unattended install of the older version'
    Check ((Run-Setup $setups[$version] @("/DIR=`"$Work\elsewhere`"")) -ne 0 -and !(Test-Path "$Work\elsewhere\ezSound.exe")) 'another folder is refused'
    foreach ($name in 'ezSound.exe','driver\ezSound-eq-driver.exe','driver\fxvad.sys','LICENSE','THIRD-PARTY-NOTICES.txt') {
        Check (Test-Path -LiteralPath (Join-Path $app $name)) "installed: $name"
    }
    Check (Test-Path -LiteralPath (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'EZ Sound.lnk')) 'Start menu entry'
    Check ((Get-ItemProperty $uninstallKey).Publisher -eq 'the EZ Sound project') 'Apps list entry with publisher'

    # S-1-5-32-545 Users, S-1-1-0 Everyone, S-1-5-11 Authenticated Users, S-1-5-4 Interactive.
    $normal='S-1-5-32-545','S-1-1-0','S-1-5-11','S-1-5-4'
    $write=[int][Security.AccessControl.FileSystemRights]'CreateFiles,AppendData,WriteExtendedAttributes,WriteAttributes,Delete,DeleteSubdirectoriesAndFiles,ChangePermissions,TakeOwnership'
    $write=$write -bor 0x50000000   # generic write and generic all
    $open=@(@(Get-Item -LiteralPath $app)+@(Get-ChildItem -LiteralPath $app -Recurse -Force) | Where-Object {
        (Get-Acl -LiteralPath $_.FullName).GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier]) |
            Where-Object {$_.AccessControlType -eq 'Allow' -and $normal -contains $_.IdentityReference.Value -and ([int]$_.FileSystemRights -band $write)}
    })
    Check ($open.Count -eq 0) "a normal user cannot write ($($open.Count) items are open)"

    $running=Start-App
    Check ([bool]$running) 'the app starts from Program Files'
    if ($running) {Check ([EzToken]::Elevated($running.Handle) -eq 0) 'the app is not elevated'}
    New-Item -ItemType Directory -Force -Path $data | Out-Null
    Set-Content -LiteralPath $marker -Value 'installer test'
    Check ((Run-Setup $setups[$version] @()) -eq 0 -and (Get-InstalledVersion) -eq $version) 'update over the older version'
    Check (!(Get-Process ezSound -ErrorAction SilentlyContinue)) 'the update closed the app'
    Check (Test-Path -LiteralPath $marker) 'the update keeps user data'
    Check ((Run-Setup $setups['0.0.1'] @()) -ne 0 -and (Get-InstalledVersion) -eq $version) 'a downgrade is refused'

    if (!(Get-RunValue)) {
        New-Item -Path $runKey -Force -ErrorAction SilentlyContinue | Out-Null
        Set-ItemProperty -Path $runKey -Name 'EZ Sound' -Value ('"'+(Join-Path $app 'ezSound.exe')+'" --minimized')
        $setRun=$true
    }
    $null=Start-App
} finally {
    $remove=Join-Path $app 'unins000.exe'
    if (Test-Path -LiteralPath $remove) {
        Start-Process -FilePath $remove -ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',"/LOG=`"$Work\uninstall.log`"" -Wait
        # The uninstaller goes on in a copy of itself.
        for ($i=0;$i -lt 120 -and (Test-Path -LiteralPath $uninstallKey);$i++) {Start-Sleep -Milliseconds 500}
        Start-Sleep -Seconds 3
    }
}
Check (!(Get-Process ezSound -ErrorAction SilentlyContinue)) 'the uninstall closed the app'
Check (!(Test-Path -LiteralPath $app)) 'the program folder is gone'
Check (!(Test-Path -LiteralPath $uninstallKey)) 'the Apps list entry is gone'
if ($setRun) {Check (!(Get-RunValue)) 'the start-with-Windows entry is gone'}
Check (Test-Path -LiteralPath $marker) 'the unattended uninstall keeps user data'
Remove-Item -LiteralPath $marker -ErrorAction SilentlyContinue
$after=Get-PcState
Set-Content -LiteralPath "$Work\state-before.json" -Value $before
Set-Content -LiteralPath "$Work\state-after.json" -Value $after
Check ($before -eq $after) 'sound defaults, sound devices, driver record, start entry and FxSound are as before'
Write-Output "$($script:failures) failures"
exit [int]($script:failures -gt 0)
