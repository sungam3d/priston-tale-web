@echo off
rem Lets the watchdog run the world again: it starts server.exe within 10 seconds.
cd /d "%~dp0"
if exist server.stop del server.stop
echo The watchdog will start server.exe within 10 seconds.
pause
