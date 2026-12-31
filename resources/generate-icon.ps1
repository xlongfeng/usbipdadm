param(
    [string]$OutputPath = "$PSScriptRoot\usbipdadm.ico",
    [string]$PreviewPath = ""
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

$source = New-Object Drawing.Bitmap 256, 256
$graphics = [Drawing.Graphics]::FromImage($source)
$background = New-Object Drawing.Drawing2D.GraphicsPath
$brush = New-Object Drawing.Drawing2D.LinearGradientBrush `
    ([Drawing.Point]::new(0, 0)), ([Drawing.Point]::new(256, 256)), `
    ([Drawing.Color]::FromArgb(15, 83, 150)), ([Drawing.Color]::FromArgb(23, 128, 211))
$pen = New-Object Drawing.Pen ([Drawing.Color]::White), 14
$pen.StartCap = [Drawing.Drawing2D.LineCap]::Round
$pen.EndCap = [Drawing.Drawing2D.LineCap]::Round
$pen.LineJoin = [Drawing.Drawing2D.LineJoin]::Round

try {
    $graphics.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $graphics.Clear([Drawing.Color]::Transparent)
    $background.AddArc(8, 8, 104, 104, 180, 90)
    $background.AddArc(144, 8, 104, 104, 270, 90)
    $background.AddArc(144, 144, 104, 104, 0, 90)
    $background.AddArc(8, 144, 104, 104, 90, 90)
    $background.CloseFigure()
    $graphics.FillPath($brush, $background)

    $white = [Drawing.Brushes]::White
    $graphics.DrawLine($pen, 128, 174, 128, 61)
    $graphics.DrawLines($pen, [Drawing.Point[]]@(
        [Drawing.Point]::new(128, 143), [Drawing.Point]::new(83, 116),
        [Drawing.Point]::new(83, 96)
    ))
    $graphics.DrawLines($pen, [Drawing.Point[]]@(
        [Drawing.Point]::new(128, 119), [Drawing.Point]::new(172, 96),
        [Drawing.Point]::new(172, 75)
    ))
    $graphics.FillPolygon($white, [Drawing.Point[]]@(
        [Drawing.Point]::new(128, 35), [Drawing.Point]::new(110, 62),
        [Drawing.Point]::new(146, 62)
    ))
    $graphics.FillEllipse($white, 71, 72, 24, 24)
    $graphics.FillRectangle($white, 160, 51, 24, 24)
    $graphics.FillEllipse($white, 112, 174, 32, 32)
    if ($PreviewPath) { $source.Save($PreviewPath, [Drawing.Imaging.ImageFormat]::Png) }

    $sizes = @(16, 20, 24, 32, 48, 64, 128, 256)
    $images = [Collections.Generic.List[byte[]]]::new()
    foreach ($size in $sizes) {
        $bitmap = New-Object Drawing.Bitmap $size, $size
        $canvas = [Drawing.Graphics]::FromImage($bitmap)
        $stream = [IO.MemoryStream]::new()
        try {
            $canvas.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $canvas.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $canvas.DrawImage($source, 0, 0, $size, $size)
            $bitmap.Save($stream, [Drawing.Imaging.ImageFormat]::Png)
            $images.Add($stream.ToArray())
        } finally {
            $stream.Dispose()
            $canvas.Dispose()
            $bitmap.Dispose()
        }
    }
    $file = [IO.File]::Create($OutputPath)
    $writer = [IO.BinaryWriter]::new($file)
    try {
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]$sizes.Count)
        $offset = 6 + 16 * $sizes.Count
        for ($i = 0; $i -lt $sizes.Count; $i++) {
            $dimension = if ($sizes[$i] -eq 256) { 0 } else { $sizes[$i] }
            $writer.Write([byte]$dimension)
            $writer.Write([byte]$dimension)
            $writer.Write([byte]0)
            $writer.Write([byte]0)
            $writer.Write([uint16]1)
            $writer.Write([uint16]32)
            $writer.Write([uint32]$images[$i].Length)
            $writer.Write([uint32]$offset)
            $offset += $images[$i].Length
        }
        foreach ($image in $images) { $writer.Write($image) }
    } finally {
        $writer.Dispose()
        $file.Dispose()
    }
} finally {
    $pen.Dispose()
    $brush.Dispose()
    $background.Dispose()
    $graphics.Dispose()
    $source.Dispose()
}
