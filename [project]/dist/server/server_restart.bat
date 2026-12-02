@echo off
rem Restarts the world: quits server.exe with its menu's Quit (everyone on is saved first);
rem the watchdog starts it again within 10 seconds, plus a minute or two to load.
rem Use it after changing server.ini or copying in a new server.exe... but copy the exe while
rem it is stopped: run server_stop.bat, copy, then server_start.bat.
cd /d "%~dp0"
if exist server.stop del server.stop
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0server_quit.ps1"
if errorlevel 1 (
	echo server.exe did not stop. Double-click its tray icon and use the menu's Quit.
) else (
	echo server.exe has stopped. The watchdog starts it again within 10 seconds.
)
pause
