# Makes EZSound-Setup-<version>.exe and its .sha256 file from a finished Public package. Changes no package file.
param([Parameter(Mandatory)][string]$Package,[Parameter(Mandatory)][string]$Output,[Parameter(Mandatory)][string]$Compiler)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$packagePath=(Resolve-Path -LiteralPath $Package).ProviderPath.TrimEnd('\')
foreach ($name in 'ezSound.exe','driver/ezSound-eq-driver.exe','LICENSE','THIRD-PARTY-NOTICES.txt') {
    if (!(Test-Path -LiteralPath (Join-Path $packagePath $name) -PathType Leaf)) {throw "Not a finished Public package: $name is missing"}
}
if (!(Test-Path -LiteralPath $Compiler -PathType Leaf)) {throw "Inno Setup compiler not found: $Compiler"}
New-Item -ItemType Directory -Force -Path $Output | Out-Null
$outputPath=(Resolve-Path -LiteralPath $Output).ProviderPath.TrimEnd('\')
if (($outputPath+'\').StartsWith($packagePath+'\',[StringComparison]::OrdinalIgnoreCase)) {throw 'The installer must go outside the package folder'}
$version=(Get-Item -LiteralPath (Join-Path $packagePath 'ezSound.exe')).VersionInfo.FileVersion -replace '^(\d+\.\d+\.\d+)\.0$','$1'
if ($version -notmatch '^\d+(\.\d+){2,3}$') {throw "ezSound.exe has no usable version: '$version'"}
$setup=Join-Path $outputPath "EZSound-Setup-$version.exe"
foreach ($old in $setup,"$setup.sha256") {if (Test-Path -LiteralPath $old) {Remove-Item -LiteralPath $old -Force}}
& $Compiler /Qp "/DPackage=$packagePath" "/DAppVersion=$version" "/O$outputPath" (Join-Path $repo 'installer/ezsound.iss')
if ($LASTEXITCODE -or !(Test-Path -LiteralPath $setup -PathType Leaf)) {throw 'Installer build failed'}
$hash=(Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$setup.sha256",('{0} *{1}' -f $hash,(Split-Path -Leaf $setup))+"`n")
Write-Output "Installer: $setup"
Write-Output "SHA-256: $hash"
