param([string]$Arch)   # x86 or x64
$src = 'C:\SunnyZ\PristonBuild\src'
$out = Join-Path $PSScriptRoot $Arch   # layout reports, read by the .py tools (not in git)
New-Item -ItemType Directory -Force $out | Out-Null
$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat'
$tus = 'SrcServer\OnSever.cpp','netplay.cpp','record.cpp','smLib3d\smStage3d.cpp','smLib3d\smObj3d.cpp','sinbaram\sinItem.cpp','character.cpp','SrcServer\SodScore.cpp','SrcServer\DllServer.cpp','playmain.cpp','field.cpp','SrcServer\svrEventSpawn.cpp'
$defs = '/DPT_GFX_GL /DPT_SERVER_EXE /D_W_SERVER /DWIN32 /D_WINDOWS /D_CRT_SECURE_NO_WARNINGS /D_CRT_NON_CONFORMING_SWPRINTFS /D_WINSOCK_DEPRECATED_NO_WARNINGS /DDIRECTINPUT_VERSION=0x0700 /DDIRECT3D_VERSION=0x0600 /DDIRECTDRAW_VERSION=0x0600 /DNDEBUG /DPT_USE_SDL /D_MBCS'
if ($Arch -eq 'x86') { $defs += ' /D_USE_32BIT_TIME_T' }
$inc = "/I$src /I$src\smLib3d /I$src\sinbaram /I$src\HoBaram /I$src\HoBaram\NewEffect\HoEffect\Script /I$src\thirdparty\SDL2\include"
foreach ($t in $tus) {
    $name = [IO.Path]::GetFileNameWithoutExtension($t)
    $cmd = "`"$vc`" $Arch >nul && cd /d $src && cl /nologo /c /MT /EHsc /w /source-charset:utf-8 /execution-charset:.949 /Zc:strictStrings- /FIcompat.h $defs $inc /d1reportAllClassLayout /Fo`"$out\$name.obj`" $t > `"$out\$name.txt`" 2>&1"
    cmd /c $cmd
    "{0} {1} exit {2} {3:N0} bytes" -f $Arch, $t, $LASTEXITCODE, (Get-Item "$out\$name.txt").Length
}
