# server_watchdog.ps1 - keeps exactly one server.exe running: starts it within 10 seconds
# of it stopping, and if a second one is started by hand, quits the newer one.
# Started by the PristonServer task (install_autostart.ps1).
#
#   Restart the world: server_restart.bat
#   Stop the world:    server_stop.bat   (the watchdog leaves it stopped while server.stop exists)
#   Start it again:    server_start.bat
# Closing the server window does not stop it: it only hides it to the tray icon.
# Log: LogFile\watchdog.log
param( [int]$Interval = 10 )

$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $dir 'server.exe'
$stopFlag = Join-Path $dir 'server.stop'
$log = Join-Path $dir 'LogFile\watchdog.log'

function Log( $text ) {
	try { Add-Content -LiteralPath $log -Value ( '{0:yyyy-MM-dd HH:mm:ss} {1}' -f (Get-Date), $text ) } catch {}
}

# one watchdog at a time (the task and a hand-started one would both start servers)
$mutex = New-Object System.Threading.Mutex( $false, 'Local\PristonServerWatchdog' )
if ( -not $mutex.WaitOne( 0 ) ) { exit }
Log "watchdog started (every $Interval s)"

while ( $true ) {
	$servers = @( Get-Process server -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } | Sort-Object StartTime )

	if ( $servers.Count -gt 1 ) {
		# started by hand while one was already up: keep the first, close the rest
		foreach ( $p in $servers[1..($servers.Count-1)] ) {
			Log "second server.exe (pid $($p.Id)) - quitting it, keeping pid $($servers[0].Id)"
			# the menu's Quit (closing the window only hides it); end it if that doesn't work
			& powershell -NoProfile -ExecutionPolicy Bypass -File ( Join-Path $dir 'server_quit.ps1' ) -Id $p.Id -Timeout 60 | Out-Null
			if ( -not $p.HasExited ) { try { $p.Kill() } catch {} }
		}
	}
	elseif ( $servers.Count -eq 0 -and -not ( Test-Path -LiteralPath $stopFlag ) ) {
		Log 'server.exe not running - starting it'
		# Start-Process can't take the brackets in [project]
		$psi = New-Object Diagnostics.ProcessStartInfo $exe
		$psi.WorkingDirectory = $dir
		try { [Diagnostics.Process]::Start( $psi ) | Out-Null } catch { Log "could not start: $_" }
		Start-Sleep 20				# give it time to show up before looking again
	}
	Start-Sleep $Interval
}
