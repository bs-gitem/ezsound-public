$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$assets = Join-Path $PSScriptRoot '../assets'
$frames = foreach ($size in 16,20,24,32,40,48,64,128,256) {
    $bitmap = New-Object Drawing.Bitmap 512,512
    $g = [Drawing.Graphics]::FromImage($bitmap)
    $g.SmoothingMode = 'AntiAlias'
    $g.Clear([Drawing.Color]::Transparent)
    $shape = New-Object Drawing.Drawing2D.GraphicsPath
    foreach ($corner in @(@(12,12,180),@(370,12,270),@(370,370,0),@(12,370,90))) {
        $shape.AddArc($corner[0],$corner[1],130,130,$corner[2],90)
    }
    $shape.CloseFigure()
    $fill = New-Object Drawing.SolidBrush ([Drawing.ColorTranslator]::FromHtml('#9be2ca'))
    $g.FillPath($fill,$shape)
    $pen = New-Object Drawing.Pen ([Drawing.ColorTranslator]::FromHtml('#10181c')),44
    $pen.LineJoin = 'Round'; $pen.StartCap = 'Round'; $pen.EndCap = 'Round'
    foreach ($bar in @(@(119,227,285),@(187,156,356),@(256,110,402),@(325,174,338),@(393,222,290))) {
        $g.DrawLine($pen,$bar[0],$bar[1],$bar[0],$bar[2])
    }
    $small = New-Object Drawing.Bitmap $size,$size
    $s = [Drawing.Graphics]::FromImage($small)
    $s.InterpolationMode = 'HighQualityBicubic'
    $s.DrawImage($bitmap,0,0,$size,$size)
    $mem = New-Object IO.MemoryStream
    $small.Save($mem,[Drawing.Imaging.ImageFormat]::Png)
    if ($size -eq 256) {[IO.File]::WriteAllBytes((Join-Path $assets 'ezsound.png'),$mem.ToArray())}
    [pscustomobject]@{Size=$size;Bytes=$mem.ToArray()}
    $mem.Dispose();$s.Dispose();$small.Dispose();$pen.Dispose();$fill.Dispose();$shape.Dispose();$g.Dispose();$bitmap.Dispose()
}
$writer = [IO.BinaryWriter]::new([IO.File]::Create((Join-Path $assets 'favicon.ico')))
try {
    $writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]$frames.Count)
    $offset=6+16*$frames.Count
    foreach ($frame in $frames) {
        $v=[byte]($frame.Size % 256);$writer.Write($v);$writer.Write($v);$writer.Write([uint16]0)
        $writer.Write([uint16]1);$writer.Write([uint16]32);$writer.Write([uint32]$frame.Bytes.Length)
        $writer.Write([uint32]$offset);$offset+=$frame.Bytes.Length
    }
    foreach ($frame in $frames) {$writer.Write([byte[]]$frame.Bytes)}
} finally {$writer.Dispose()}

