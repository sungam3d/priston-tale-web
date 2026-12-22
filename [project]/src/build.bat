@echo off
rem Builds PristonTale with Visual Studio 2022.
rem Usage: build.bat [Debug|Release] [DX6|GL] [x64]   (defaults: Debug DX6)
rem   DX6 = original DirectDraw/Direct3D 6 renderer
rem   GL  = ptgfx OpenGL renderer (work in progress, see ROADMAP.md)
rem   x64 = only the 64-bit server.exe, the one to run: build.bat Release GL x64 (Release only)
rem Output: bin\<Config><Renderer>\game.exe and server.exe (32-bit), or
rem         bin\Release<Renderer>x64\server.exe with x64
setlocal
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Debug
set GFX=%2
if "%GFX%"=="" set GFX=DX6
rem -products * also finds the free Build Tools; [17,18) is Visual Studio 2022 (toolset v143)
set MSBUILD=
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -version [17.0^,18.0^) -latest -find MSBuild\**\Bin\MSBuild.exe`) do set MSBUILD=%%i
if not defined MSBUILD (
	echo Visual Studio 2022 or its Build Tools with C++ not found. See README.md, "Building from source".
	exit /b 1
)
if /i "%3"=="x64" goto x64
if not "%3"=="" (
	echo Unknown option %3. Usage: build.bat [Debug^|Release] [DX6^|GL] [x64]
	exit /b 1
)
"%MSBUILD%" "%~dp0PristonTale.sln" /p:Configuration=%CONFIG% /p:Platform=x86 /p:PtGfx=%GFX% /m /nologo /v:m "/flp:logfile=%~dp0build.log;verbosity=minimal"
exit /b %ERRORLEVEL%

:x64
if /i not "%CONFIG%"=="Release" (
	echo The 64-bit server only has a Release build: build.bat Release GL x64
	exit /b 1
)
rem SolutionDir ends in \\ because a single \ before the closing quote would escape it
"%MSBUILD%" "%~dp0PristonServer.vcxproj" /p:Configuration=Release /p:Platform=x64 /p:PtGfx=%GFX% "/p:SolutionDir=%~dp0\" /m /nologo /v:m "/flp:logfile=%~dp0build.log;verbosity=minimal"
exit /b %ERRORLEVEL%
