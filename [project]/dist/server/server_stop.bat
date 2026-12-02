@echo off
rem Stops the world and keeps it stopped: quits server.exe with its menu's Quit (everyone on is
rem saved first) and tells the watchdog not to start it again. server_start.bat undoes it.
rem (Closing the server window does not stop it: it only hides it to the tray icon.)
cd /d "%~dp0"
echo stopped by server_stop.bat > server.stop
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0server_quit.ps1"
if errorlevel 1 (
	echo server.exe did not stop. Double-click its tray icon and use the menu's Quit.
) else (
	echo The world is stopped. Run server_start.bat to start it again.
)
pause
