# install_autostart.ps1 - keep server.exe running, with its window on your desktop:
# a watchdog (server_watchdog.ps1) starts it within 10 seconds of it stopping, from the
# moment you sign in, and closes a second copy if one is started by hand.
#
# Run once in an ADMIN PowerShell, signed in as the account that should own the window:
#   powershell -ExecutionPolicy Bypass -File install_autostart.ps1
# It closes the running server once (everyone is saved) and the watchdog starts it again.
#
# A window needs a signed-in user, so:
#   - after a reboot the server waits until you sign in
#   - disconnect from Remote Desktop rather than signing out: signing out closes the server
#
#   Restart the world:  server_restart.bat - it is back within 10 seconds (plus loading)
#   Stop the world:     server_stop.bat     Start it again:  server_start.bat
#   (Closing the server window does not stop it: it only hides it to the tray icon.)
#   Remove autostart:   Unregister-ScheduledTask PristonServer -Confirm:$false

$ErrorActionPreference = 'Stop'
$TaskName = 'PristonServer'
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $dir 'server.exe'
$watchdog = Join-Path $dir 'server_watchdog.ps1'

if ( -not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) ) {
	throw 'Run this from an admin PowerShell (right-click > Run as administrator).'
}
if ( -not [IO.File]::Exists($exe) ) { throw "server.exe not found next to this script ($exe)" }
if ( -not [IO.File]::Exists($watchdog) ) { throw "server_watchdog.ps1 not found next to this script ($watchdog)" }

# the old task's own copy of server.exe must not restart while this runs
if ( Get-ScheduledTask $TaskName -ErrorAction SilentlyContinue ) { Disable-ScheduledTask $TaskName | Out-Null }

# quit every running server.exe from this folder with its menu's Quit, so characters are
# saved (closing its window only hides it); one this session can't reach has to be ended
foreach ( $p in Get-Process server -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } ) {
	Write-Host "Quitting the running server.exe (pid $($p.Id))..."
	& powershell -NoProfile -ExecutionPolicy Bypass -File ( Join-Path $dir 'server_quit.ps1' ) -Id $p.Id -Timeout 120 | Out-Null
	if ( -not $p.HasExited ) {
		Write-Warning "server.exe (pid $($p.Id)) did not close: ending it. Players online lose what they did since their last save."
		taskkill /F /PID $p.Id /T | Out-Null
		$p.WaitForExit(30000) | Out-Null
	}
	if ( -not $p.HasExited ) { throw "server.exe (pid $($p.Id)) did not stop - end it in Task Manager, then run this again." }
}
if ( Test-Path -LiteralPath (Join-Path $dir 'server.stop') ) { Remove-Item -LiteralPath (Join-Path $dir 'server.stop') }

$user = "$env:USERDOMAIN\$env:USERNAME"
$action = New-ScheduledTaskAction -Execute 'powershell.exe' -WorkingDirectory $dir `
	-Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$watchdog`""
# at sign-in, and every minute: the task only starts the watchdog again if it ever stops
# (IgnoreNew while it runs); the watchdog itself looks at the server every 10 seconds
$atLogon = New-ScheduledTaskTrigger -AtLogOn -User $user
$everyMin = New-ScheduledTaskTrigger -Once -At (Get-Date).Date -RepetitionInterval (New-TimeSpan -Minutes 1) -RepetitionDuration (New-TimeSpan -Days 3650)
$settings = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -ExecutionTimeLimit ([TimeSpan]::Zero) `
	-AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable
# Interactive: the server window shows on this user's desktop. Limited (not elevated):
# the same level as a server.exe you open yourself, so they can see and close each other
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited

Register-ScheduledTask -TaskName $TaskName -Action $action -Trigger $atLogon, $everyMin -Settings $settings `
	-Principal $principal -Description 'Priston Tale game server watchdog for online.priston.world (server.exe on port 10007)' -Force | Out-Null
Enable-ScheduledTask -TaskName $TaskName | Out-Null
Start-ScheduledTask -TaskName $TaskName

Write-Host "Task '$TaskName' now runs the watchdog. The server starts in a few seconds; the world takes about a minute to load."
for ( $i = 0; $i -lt 24; $i++ ) {
	Start-Sleep 5
	if ( Get-NetTCPConnection -LocalPort 10007 -State Listen -ErrorAction SilentlyContinue ) { Write-Host 'server.exe is listening on port 10007.' -ForegroundColor Green; return }
}
Write-Warning 'server.exe is not listening on port 10007 yet - see LogFile\watchdog.log.'
