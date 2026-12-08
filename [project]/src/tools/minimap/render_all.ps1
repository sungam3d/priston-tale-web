# Renders every field's minimap (field.cpp SetName lines) with MinimapRender.exe:
#   data\Field\map\<name>_hd.tga (32-bit with alpha), picked up by the client
#   (playsub.cpp LoadFieldMap) in place of the old 256px <name>.tga.
# Usage: render_all.ps1 [-Data <data root>] [-Out <folder>] [-Only <name,...>] [-MaxSize 1024]
param(
	[string]$Data = 'C:\SunnyZ\Websites\online.priston.world\data',
	[string]$Out = '',
	[string[]]$Only = @(),
	[int]$MaxSize = 1024
)
$ErrorActionPreference = 'Continue'		# missing textures are reported on stderr
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $here 'bin\MinimapRender.exe'
$fieldCpp = Join-Path $here '..\..\field.cpp'
if ( -not $Out ) { $Out = Join-Path $Data 'Field\map' }

# Maps with ceilings over the walkable floor: draw only what is under the lowest ceiling
$roof = @( 'LL_LLDungeon1', 'LL_LLDungeon2', 'LL_LLCave1', 'LL_LLCave2' )
# Textures left out everywhere: cloud seas under Ricarten and Pilai, Heart of Fire's lava plane
$skip = 'riy-f030.bmp,cloud01.bmp,cloud01-1.bmp,a_lava.bmp'

$fields = @()
foreach ( $line in Get-Content $fieldCpp ) {
	if ( $line -match '^\s*sField\[cnt\]\.SetName\(\s*"([^"]+)"\s*,\s*"([^"]+)"' ) {
		$fields += [pscustomobject]@{ Stage = $matches[1]; Name = $matches[2] }
	}
}
$fields = $fields | Sort-Object Name -Unique

foreach ( $f in $fields ) {
	if ( $Only.Count -and $Only -notcontains $f.Name ) { continue }
	$smd = Join-Path ( Join-Path $Data 'Field' ) ( [IO.Path]::ChangeExtension( $f.Stage, '.smd' ) )
	if ( -not ( Test-Path $smd ) ) { Write-Warning "$($f.Name): no stage $smd"; continue }
	# size from the map's extent (StageMapRect, fixed point at 0x40290): about 16 world units a
	# texel, the minimap window's scale in dungeons; a power of two, 512..$MaxSize (uncompressed
	# 32-bit TGA: 1024 is 4 MB, 2048 would be 16 MB)
	$fs = [IO.File]::OpenRead( $smd ); $br = New-Object IO.BinaryReader $fs
	$fs.Position = 0x40290
	$l = $br.ReadInt32(); $t = $br.ReadInt32(); $r = $br.ReadInt32(); $b = $br.ReadInt32()
	$fs.Close()
	$ext = [Math]::Max( ( $r - $l ) -shr 8, ( $b - $t ) -shr 8 )
	$size = 512
	while ( $size -lt $MaxSize -and $size*16 -lt $ext ) { $size *= 2 }
	$useRoof = if ( $roof -contains $f.Name ) { 1 } else { 0 }
	& $exe $Data $smd ( Join-Path $Out "$($f.Name)_hd.tga" ) $size $useRoof 88 $skip 2>$null
	if ( $LASTEXITCODE ) { Write-Warning "$($f.Name): MinimapRender failed ($LASTEXITCODE)" }
}
