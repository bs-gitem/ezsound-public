param([string]$BuildRoot,[string]$Output,[string]$FxReference,[string]$OfflineDependencies,[string]$TestPython,[string]$TestEvidence,
      [ValidateRange(1,64)][int]$BuildWorkers=2,[string]$InnoCompiler)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (!$BuildRoot) {$BuildRoot=Join-Path $repo '.build'}
if (!$Output) {$Output=Join-Path $repo 'dist/ezSound'}
function Run-Git([string[]]$Arguments) {
    & git @Arguments
    if ($LASTEXITCODE) {throw "Dependency checkout failed"}
}
# Agent instructions stay in the repo, not in the package. Passes when there are none.
function Remove-AgentNotes([string]$Folder) {
    Get-ChildItem -LiteralPath $Folder -Recurse -Force -File -Filter 'AGENTS.md' | Remove-Item -Force
}
New-Item -ItemType Directory -Force -Path $BuildRoot,$Output | Out-Null
# Stale files must not ship. Only the default output folder is cleaned; any other folder must be new or empty.
$outputPath=(Resolve-Path -LiteralPath $Output).ProviderPath.TrimEnd('\')
$outputItems=@(Get-ChildItem -LiteralPath $outputPath -Force)
if ($outputItems) {
    if ($outputPath -ne [IO.Path]::GetFullPath((Join-Path $repo 'dist/ezSound'))) {
        throw "Refusing output folder '$outputPath': it is not empty. Nothing was deleted. Choose a new or empty folder."
    }
    $outputItems | Remove-Item -Recurse -Force
}
$fx=Join-Path $BuildRoot 'fxsound-source'
$juce=Join-Path $BuildRoot 'JUCE-6.1.6'
$fxCommit='4383180e02ff435d191f71220e8da41f9fa06951'
$juceCommit='2f980209cc4091a4490bb1bafc5d530f16834e58'
if (!$OfflineDependencies) {
    # A fresh clone has only the lock file; the complete source archive also has both ZIPs.
    $bundled=Join-Path $repo 'dependencies'
    $missing=@('fxsound-source.zip','JUCE-6.1.6.zip' |
        Where-Object { !(Test-Path -LiteralPath (Join-Path $bundled $_) -PathType Leaf) })
    if ($missing.Count -eq 1) {throw "Incomplete dependencies folder: $($missing[0]) is missing from $bundled"}
    if (!$missing.Count -and (Test-Path -LiteralPath (Join-Path $bundled 'dependency-lock.json'))) {
        $OfflineDependencies=$bundled
    }
}
if ($OfflineDependencies) {
    $offlineRoot=Join-Path $BuildRoot 'offline'
    New-Item -ItemType Directory -Force -Path $offlineRoot | Out-Null
    $fx=Join-Path $offlineRoot 'fxsound-source'
    $juce=Join-Path $offlineRoot 'JUCE-6.1.6'
}
if ($OfflineDependencies) {
    Write-Output 'Dependency mode: offline (verified zips)'
    $lock=Get-Content -LiteralPath (Join-Path $OfflineDependencies 'dependency-lock.json') -Raw | ConvertFrom-Json
    $inputs=@(
        @{ Name='fxsound-source'; Commit=$fxCommit; Destination=$fx },
        @{ Name='JUCE-6.1.6'; Commit=$juceCommit; Destination=$juce }
    )
    foreach ($dep in $inputs) {
        $record=$lock.($dep.Name)
        $archive=Join-Path $OfflineDependencies ($dep.Name+'.zip')
        if (!$record -or $record.commit -ne $dep.Commit -or
            $record.sha256 -notmatch '^[0-9A-Fa-f]{64}$' -or
            !(Test-Path -LiteralPath $archive -PathType Leaf) -or
            (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $record.sha256) {
            throw "Pinned source verification failed for $($dep.Name)"
        }
        $dep.Hash=$record.sha256
        $dep.Stamp=$dep.Destination+'.sha256'
        if ((Test-Path -LiteralPath $dep.Destination) -and
            (!(Test-Path -LiteralPath $dep.Stamp -PathType Leaf) -or
             (Get-Content -LiteralPath $dep.Stamp -Raw).Trim() -ne $dep.Hash)) {
            throw "Offline source cache does not match the verified archive: $($dep.Destination)"
        }
        $dep.Archive=$archive
    }
    foreach ($dep in $inputs) {
        if (!(Test-Path -LiteralPath $dep.Destination)) {
            $staging=$dep.Destination+'.'+[guid]::NewGuid().ToString('N')
            try {
                Expand-Archive -LiteralPath $dep.Archive -DestinationPath $staging
                Set-Content -LiteralPath $dep.Stamp -Value $dep.Hash -Encoding ASCII
                Move-Item -LiteralPath $staging -Destination $dep.Destination
            } finally {
                if (Test-Path -LiteralPath $staging) {Remove-Item -LiteralPath $staging -Recurse -Force}
            }
        }
        Write-Output "Offline source verified: $($dep.Name) $($dep.Commit)"
    }
} else {
    Write-Output 'Dependency mode: online (pinned commits)'
    if (!(Test-Path "$fx/.git")) {
        $argsList=@('clone','--no-checkout','--filter=blob:none')
        if ($FxReference) {$argsList+=@('--reference-if-able',$FxReference)}
        Run-Git ($argsList+@('https://github.com/fxsound2/fxsound-app.git',$fx))
        Run-Git @('-C',$fx,'sparse-checkout','set','audiopassthru','dsp','fxsound')
        Run-Git @('-C',$fx,'checkout','--detach',$fxCommit)
    }
    if (!(Test-Path "$juce/.git")) {
        Run-Git @('clone','--depth','1','--branch','6.1.6','https://github.com/juce-framework/JUCE.git',$juce)
    }
    foreach ($dep in @(@($fx,$fxCommit),@($juce,$juceCommit))) {
        if ((& git -C $dep[0] rev-parse HEAD) -ne $dep[1]) {throw "Unexpected dependency revision in $($dep[0])"}
    }
}
$imagePython=if ($TestPython) {$TestPython} else {'python'}
$imageSources=if ($OfflineDependencies) {$OfflineDependencies} else {Join-Path $BuildRoot 'image-libs'}
$imageArgs=@($juce,$imageSources)
if (!$OfflineDependencies) {$imageArgs+='--download'}
& $imagePython -B (Join-Path $PSScriptRoot 'update_image_libs.py') @imageArgs
if ($LASTEXITCODE) {throw 'Public image library update failed'}
foreach ($d in 'fxsound','dsp','audiopassthru') {Copy-Item "$repo/engine/$d" -Destination $fx -Recurse -Force}
Copy-Item "$repo/src/*.h" "$fx/fxsound/Source" -Force
foreach ($d in 'ezroute','ezmixer') {Copy-Item "$repo/engine/$d" "$fx/fxsound/Source" -Recurse -Force}
foreach ($d in 'mic','mix','shell','mixmodel','mixerpage','ui') {Copy-Item "$repo/src/$d" "$fx/fxsound/Source" -Recurse -Force}
$cleanPython=if ($TestPython) {$TestPython} else {'python'}
& $cleanPython -B (Join-Path $PSScriptRoot 'clean_fxsound.py') (Join-Path $fx 'fxsound') --icon (Join-Path $repo 'assets/favicon.ico')
if ($LASTEXITCODE) {throw 'FxSound source cleanup failed'}
Copy-Item "$repo/assets/favicon.ico" "$fx/fxsound/Project/icon.ico" -Force
# Hash the source overlay and dependency commits. Paths are relative and sorted ordinally.
$entries = [Collections.Generic.List[string]]::new()
$sourceFolders='engine','src','assets','scripts','release-data','tests','dependencies','docs/PUBLIC-IMAGE-LIBS.md','drivers/fxsound','tools/eqdriver-setup','installer'
$screenshots=@('docs/images/mixer.png','docs/images/sound-enhancer.png' | Where-Object {
    Test-Path -LiteralPath (Join-Path $repo $_) -PathType Leaf
})
$sourceDocs=@(Get-ChildItem -LiteralPath $repo -File -Force |
    Where-Object { $_.Extension -in '.md','.txt' -or $_.Name -in 'LICENSE','.gitignore' } |
    ForEach-Object { $_.Name })
$sourceNames=$sourceFolders+$sourceDocs+$screenshots
foreach ($folder in $sourceNames) {
    $item=Join-Path $repo $folder
    $files=if (Test-Path -LiteralPath $item -PathType Leaf) { Get-Item -LiteralPath $item -Force }
        else { Get-ChildItem -LiteralPath $item -Recurse -File -Force }
    $files |
        Where-Object { $_.Extension -ne '.pyc' -and $_.Name -ne 'AGENTS.md' -and
                       $_.Name -notin 'fxsound-source.zip','JUCE-6.1.6.zip','zlib-1.4.tar.xz','libpng-1.6.59.tar.gz' } |
        ForEach-Object {
            $relative = $_.FullName.Substring($repo.Length + 1).Replace('\','/')
            $entries.Add(('{0} {1}' -f (Get-FileHash -LiteralPath $_.FullName).Hash, $relative))
        }
}
$entries.Add("FxSound $fxCommit")
$entries.Add("JUCE $juceCommit")
$entries.Sort([StringComparer]::Ordinal)
$sha = [Security.Cryptography.SHA256]::Create()
try {
    $bytes = [Text.Encoding]::UTF8.GetBytes(($entries -join "`n"))
    $sourceId = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','').ToLowerInvariant()
} finally {
    $sha.Dispose()
}
[IO.File]::WriteAllText((Join-Path $fx 'fxsound/Project/EZBuildIdentity.h'),
    ('#define EZ_SOUND_BUILD_ID "' + $sourceId + '"' + "`n"))
Write-Output "EZ Sound source ID $sourceId"

# Shipped EXE files must not name the build machine's folders. Sets variables for one tool call only.
function Invoke-WithEnvironment([hashtable]$Variables,[scriptblock]$Body) {
    $old=@{}
    foreach ($name in $Variables.Keys) {
        $old[$name]=[Environment]::GetEnvironmentVariable($name)
        Set-Item -LiteralPath "Env:$name" -Value $Variables[$name]
    }
    try {& $Body} finally {
        foreach ($name in $old.Keys) {
            if ($null -eq $old[$name]) {Remove-Item -LiteralPath "Env:$name" -ErrorAction SilentlyContinue}
            else {Set-Item -LiteralPath "Env:$name" -Value $old[$name]}
        }
    }
}
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) {throw 'Visual Studio 2022 C++ build tools are required'}
# The equalizer driver: the unchanged signed FxSound files and the program that installs them.
$driverOut=Join-Path $Output 'driver'
New-Item -ItemType Directory -Force -Path $driverOut | Out-Null
$driverFiles=[ordered]@{
    'fxvad.inf'='ba175cfddd91b87bdda3f1df2a70249e1742e846b843381eb0438b70f91a110a'
    'fxvad.sys'='425629b6309000013e8cd1a9b827bee365d21c9f743873aadd0c3bc96a999d2a'
    'fxvadntamd64.cat'='25c8dae186155d20f74feedefb4f84161e4215925b8fd0c898f68f3e50ebcd7d'
    'LICENSE'='6f1e622c82a380075843bb084a7ec3b1f1d12a4a02526d75e78b0924a860aa75'
    'license.rtf'='77b42c31c00e37c3d090287104dddda02b265fb117ce9426506ff6bfee38730a'
    'README.md'=$null
}
foreach ($name in $driverFiles.Keys) {
    $target=Join-Path $driverOut $name
    Copy-Item -LiteralPath (Join-Path $repo "drivers/fxsound/win10-x64/$name") -Destination $target -Force
    if ($driverFiles[$name] -and (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $driverFiles[$name]) {
        throw "Driver package file differs from the signed original: $name"
    }
}
$driverBuild=Join-Path $BuildRoot 'eqdriver-setup'
New-Item -ItemType Directory -Force -Path $driverBuild | Out-Null
$driverSource=Join-Path $repo 'tools/eqdriver-setup'
$driverSources=('main.cpp','setup.cpp','windows_backend.cpp' | ForEach-Object {'"' + (Join-Path $driverSource $_) + '"'}) -join ' '
# DEPENDENTLOADFLAG: the elevated program takes its DLLs from System32, not from the unzipped folder.
$driverLink='/SUBSYSTEM:CONSOLE /DEPENDENTLOADFLAG:0x800 /MANIFEST:EMBED /MANIFESTUAC:NO "/MANIFESTINPUT:' + (Join-Path $driverSource 'app.manifest') + '"'
$driverVars=Join-Path $vs 'VC/Auxiliary/Build/vcvars64.bat'
Push-Location -LiteralPath $driverBuild
try {
    Set-Content -LiteralPath 'build.cmd' -Encoding Default -Value @(
        '@echo off',
        ('call "' + $driverVars + '" >nul || exit /b 1'),
        ('cl.exe /nologo /std:c++17 /EHsc /utf-8 /MT /O2 /W4 /DUNICODE /D_UNICODE ' + $driverSources + ' /Fe:ezSound-eq-driver.exe /link ' + $driverLink))
    & cmd.exe /d /c .\build.cmd
    if ($LASTEXITCODE) {throw 'Equalizer driver setup build failed'}
} finally {
    Pop-Location
}
Copy-Item -LiteralPath (Join-Path $driverBuild 'ezSound-eq-driver.exe') -Destination $driverOut -Force
# The app starts only the helper with this hash. A generated header, so that MSBuild sees a new value.
$helperHash=(Get-FileHash -LiteralPath (Join-Path $driverOut 'ezSound-eq-driver.exe') -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::AppendAllText((Join-Path $fx 'fxsound/Project/EZBuildIdentity.h'),
    ('#define EZ_EQDRIVER_HELPER_SHA256 "' + $helperHash + '"' + "`n"))
# cl and link read _CL_ and _LINK_ in every project of the solution. d1trimfile cuts the build root
# from __FILE__; PDBALTPATH stores only the PDB file name.
$trim='/d1trimfile:' + (Resolve-Path -LiteralPath $BuildRoot).ProviderPath.TrimEnd('\') + '\'
if ($trim.Contains(' ')) {$trim='"' + $trim + '\"'}
Invoke-WithEnvironment @{ '_CL_'="$env:_CL_ $trim".Trim(); '_LINK_'="$env:_LINK_ /PDBALTPATH:%_PDB%".Trim() } {
    & "$vs/MSBuild/Current/Bin/amd64/MSBuild.exe" "$fx/fxsound/Project/FxSound.sln" "/m:$BuildWorkers" /v:quiet /nologo /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 /p:WindowsTargetPlatformVersion=10.0
    if ($LASTEXITCODE) {throw 'EZ Sound build failed'}
}
Copy-Item "$fx/fxsound/Project/x64/Release/App/ezSound.exe" $Output -Force
Copy-Item "$repo/assets" $Output -Force -Recurse
Remove-AgentNotes (Join-Path $Output 'assets')
Copy-Item "$repo/release-data/Factsoft" $Output -Force -Recurse
foreach ($name in 'KNOWN-PROBLEMS.md','CHANGELOG.md','CONTRIBUTING.md','SECURITY.md') {
    Copy-Item -LiteralPath (Join-Path $repo $name) $Output -Force
}
foreach ($name in $screenshots) {
    $target=Join-Path $Output $name
    New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $repo $name) -Destination $target -Force
}
Copy-Item "$repo/LICENSE","$repo/README.md","$repo/engine/Mix-Create-LICENSE.txt","$repo/THIRD-PARTY-NOTICES.txt","$juce/LICENSE.md" $Output -Force
Copy-Item "$repo/GPL-3.0.txt" $Output -Force
$noticePath=Join-Path $Output 'THIRD-PARTY-NOTICES.txt'
& $imagePython -B (Join-Path $PSScriptRoot 'update_image_libs.py') $juce $imageSources --notice $noticePath
if ($LASTEXITCODE) {throw 'Public image library notice update failed'}
Copy-Item "$repo/assets/Barlow-OFL.txt","$repo/assets/BarlowCondensed-OFL.txt" (Join-Path $Output 'assets') -Force
# AGPL-3.0 (EZS-011): this archive holds the EZ Sound source.
# It never holds the FxSound or JUCE source archives, also after an offline build: the pinned FxSound tree has files that
# EZ Sound may not pass on. Both sources come from their own projects at the pinned commits.
$srcZip=Join-Path $Output 'ezSound-source.zip'
$srcItems=$sourceNames | ForEach-Object {Join-Path $repo $_}
# Entry names are written here with forward slashes. Compress-Archive on Windows PowerShell 5.1 stores backslashes.
Add-Type -AssemblyName System.IO.Compression,System.IO.Compression.FileSystem
$sourceRoot=(Get-Item -LiteralPath $repo).FullName.TrimEnd('\')
$archive = [IO.Compression.ZipFile]::Open($srcZip,[IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($item in $srcItems) {
        # -Recurse on a file path searches its parent for that name, so a file is taken as it is.
        $files = if (Test-Path -LiteralPath $item -PathType Leaf) { Get-Item -LiteralPath $item -Force } else { Get-ChildItem -LiteralPath $item -Recurse -File }
        foreach ($file in $files) {
            $name = $file.FullName.Substring($sourceRoot.Length + 1).Replace('\','/')
            # Local Python caches can hold the build machine's paths; they and agent instructions are not source.
            if ($name -match '(^|/)__pycache__/|\.pyc$|(^|/)AGENTS\.md$|^dependencies/(fxsound-source\.zip|JUCE-6\.1\.6\.zip|zlib-1\.4\.tar\.xz|libpng-1\.6\.59\.tar\.gz)$') { continue }
            $sourcePath=$file.FullName
            if ($name -eq 'THIRD-PARTY-NOTICES.txt') {$sourcePath=$noticePath}
            $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$sourcePath,$name,[IO.Compression.CompressionLevel]::Optimal)
        }
    }
    foreach ($name in 'zlib-1.4.tar.xz','libpng-1.6.59.tar.gz') {
        $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $archive,(Join-Path $imageSources $name),("dependencies/" + $name),[IO.Compression.CompressionLevel]::NoCompression)
    }
} finally {
    $archive.Dispose()
}
foreach ($notice in 'LICENSE','GPL-3.0.txt','LICENSE.md','Mix-Create-LICENSE.txt','THIRD-PARTY-NOTICES.txt','assets/Barlow-OFL.txt','assets/BarlowCondensed-OFL.txt','ezSound-source.zip','driver/LICENSE','driver/license.rtf','driver/README.md','driver/fxvad.inf','driver/fxvad.sys','driver/fxvadntamd64.cat','driver/ezSound-eq-driver.exe') {
    if (!(Test-Path (Join-Path $Output $notice))) {throw "Missing required package notice or source archive: $notice"}
}

if ((Get-FileHash -LiteralPath (Join-Path $Output 'driver/ezSound-eq-driver.exe') -Algorithm SHA256).Hash -ne $helperHash) {
    throw 'The packed driver setup program is not the one that the app was built with'
}

& (Join-Path $PSScriptRoot 'check_runtime.ps1') $Output

# The exact build can be checked using the same isolated runner as a staged package.
if ($TestPython) {
    $vcvars=Join-Path $vs 'VC/Auxiliary/Build/vcvars64.bat'
    $unitRoot=Join-Path $BuildRoot 'public-unit-tests'
    New-Item -ItemType Directory -Force -Path $unitRoot | Out-Null
    Push-Location -LiteralPath $unitRoot
    try {
        foreach ($test in 'test_session_channel_volume','test_channel_state') {
            $source=Join-Path $repo "tests/$test.cpp"
            & cmd.exe /d /s /c ('"call "{0}" && cl.exe /nologo /std:c++17 /EHsc "{1}" /Fe:{2}.exe"' -f $vcvars,$source,$test)
            if ($LASTEXITCODE) {throw "Could not compile $test"}
            & (Join-Path (Get-Location).Path "$test.exe")
            if ($LASTEXITCODE) {throw "$test failed"}
        }
    } finally {
        Pop-Location
    }
    if (!$TestEvidence) { $TestEvidence = Join-Path $BuildRoot 'review-evidence' }
    & $TestPython -B (Join-Path $repo 'tests/run_review.py') $Output $TestEvidence
    if ($LASTEXITCODE) { throw 'EZ Sound review checks failed' }
}

# The installer is made last, from the package that passed every check above.
if ($InnoCompiler) {
    & (Join-Path $PSScriptRoot 'build_installer.ps1') -Package $Output -Output (Split-Path -Parent $outputPath) -Compiler $InnoCompiler
} else {
    Write-Output 'No installer: pass -InnoCompiler <path of ISCC.exe> to make one.'
}
