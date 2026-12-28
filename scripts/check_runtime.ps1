# A shipped EXE or DLL must not need the Visual C++ runtime, which a clean Windows does not have.
# Reads the normal and delay-load import tables of every EXE and DLL below the folder.
# Usage: check_runtime.ps1 <folder>. Throws (exit code 1) on a forbidden import, an unreadable PE or no PE at all.
param([Parameter(Mandatory=$true)][string]$Folder)
$ErrorActionPreference='Stop'

function Get-ImportedDll([string]$Path) {
    $reader=New-Object IO.BinaryReader(New-Object IO.MemoryStream(,[IO.File]::ReadAllBytes($Path)))
    $stream=$reader.BaseStream
    function Seek([long]$At) {
        if ($At -lt 0 -or $At -ge $stream.Length) {throw 'offset outside the file'}
        $stream.Position=$At
    }
    function U16([long]$At) {Seek $At; $reader.ReadUInt16()}
    function U32([long]$At) {Seek $At; $reader.ReadUInt32()}
    if ((U16 0) -ne 0x5A4D) {throw 'no MZ header'}
    $pe=[long](U32 0x3C)
    if ((U32 $pe) -ne 0x4550) {throw 'no PE header'}
    $sectionCount=U16 ($pe+6)
    $optional=$pe+24
    $magic=U16 $optional
    if ($magic -eq 0x20B) {$imageBase=[long](U32 ($optional+24)) + 4294967296 * (U32 ($optional+28)); $directories=$optional+112}
    elseif ($magic -eq 0x10B) {$imageBase=[long](U32 ($optional+28)); $directories=$optional+96}
    else {throw 'unknown optional header'}
    $directoryCount=U32 ($directories-4)
    $first=$optional + (U16 ($pe+20))
    $sections=@(for ($i=0;$i -lt $sectionCount;$i++) {
        $at=$first + 40*$i
        @{Address=[long](U32 ($at+12)); Size=[long](U32 ($at+16)); Raw=[long](U32 ($at+20))}
    })
    function Offset([long]$Rva) {
        foreach ($s in $sections) {if ($Rva -ge $s.Address -and $Rva -lt $s.Address+$s.Size) {return $s.Raw + $Rva - $s.Address}}
        throw 'address outside every section'
    }
    function Name([long]$Rva) {
        Seek (Offset $Rva)
        $text=''
        while ($byte=$reader.ReadByte()) {$text+=[char]$byte}
        $text
    }
    # Directory 1 is the import table (20-byte entries, name at 12); 13 is delay import (32 bytes, name at 4).
    foreach ($table in @(@{Index=1;Step=20;Field=12}, @{Index=13;Step=32;Field=4})) {
        if ($table.Index -ge $directoryCount) {continue}
        $start=U32 ($directories + 8*$table.Index)
        if (!$start) {continue}
        for ($at=Offset $start; $name=[long](U32 ($at+$table.Field)); $at+=$table.Step) {
            # Old delay-load entries hold virtual addresses (attribute bit 0 clear).
            if ($table.Index -eq 13 -and !((U32 $at) -band 1)) {$name-=$imageBase}
            Name $name
        }
    }
}

$files=@(Get-ChildItem -LiteralPath $Folder -Recurse -Force -File | Where-Object {$_.Extension -in '.exe','.dll'})
if (!$files) {throw "Runtime check: no EXE or DLL in $Folder"}
$problems=@(foreach ($file in $files) {
    try {$imports=@(Get-ImportedDll $file.FullName)} catch {"$($file.Name): unreadable PE ($($_.Exception.Message))"; continue}
    if (!$imports) {"$($file.Name): unreadable PE (no imports found)"; continue}
    foreach ($dll in $imports) {if ($dll -match '^(VCRUNTIME|MSVCP|CONCRT)') {"$($file.Name) imports $dll"}}
})
if ($problems) {throw "Runtime check failed: $($problems -join '; ')"}
"Runtime check passed: $($files.Count) PE file(s) need no Visual C++ runtime"
