# Writes the 128x16 map-name banners (Field\Title\LL_<name>t.tga) for the Laxe Lore maps,
# from the report of port_laxe_maps.py. Plain 32-bit TGA, top-left origin.
# Usage: powershell -File make_ll_titles.ps1 <report.json> <data dir>
param([string]$Report, [string]$DataDir)
Add-Type -AssemblyName System.Drawing
$maps = Get-Content -LiteralPath $Report -Raw | ConvertFrom-Json
$dir = Join-Path $DataDir 'Field\Title'
New-Item -ItemType Directory -Force $dir | Out-Null
foreach ($m in $maps) {
	$bmp = New-Object System.Drawing.Bitmap 128, 16, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
	$g = [System.Drawing.Graphics]::FromImage($bmp)
	$g.Clear([System.Drawing.Color]::FromArgb(0, 0, 0, 0))
	$g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
	$size = 9.0
	do {
		$font = New-Object System.Drawing.Font 'Arial', $size, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
		$w = $g.MeasureString($m.shown, $font).Width
		if ($w -gt 126) { $font.Dispose(); $size -= 0.5 }
	} while ($w -gt 126 -and $size -gt 6)
	$x = [Math]::Max(0, (128 - $w) / 2)
	$shadow = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 20, 12, 0))
	$text = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 255, 228, 160))
	foreach ($d in @(@(-1,0),@(1,0),@(0,-1),@(0,1),@(1,1))) { $g.DrawString($m.shown, $font, $shadow, $x + $d[0], 1 + $d[1]) }
	$g.DrawString($m.shown, $font, $text, $x, 1)
	$g.Dispose()
	$bytes = New-Object byte[] (18 + 128 * 16 * 4)
	$bytes[2] = 2; $bytes[12] = 128; $bytes[14] = 16; $bytes[16] = 32; $bytes[17] = 0x28
	$o = 18
	for ($y = 0; $y -lt 16; $y++) { for ($x2 = 0; $x2 -lt 128; $x2++) {
		$c = $bmp.GetPixel($x2, $y)
		$bytes[$o] = $c.B; $bytes[$o+1] = $c.G; $bytes[$o+2] = $c.R; $bytes[$o+3] = $c.A; $o += 4 } }
	$bmp.Dispose()
	[IO.File]::WriteAllBytes((Join-Path $dir ("LL_" + $m.name + "t.tga")), $bytes)
	"title: LL_$($m.name)t.tga  ($($m.shown))"
}
