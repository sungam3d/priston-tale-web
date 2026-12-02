# server_quit.ps1 - closes server.exe the right way: the server window's menu Quit.
#
# Closing the server window (the X, or a plain "close window") does NOT stop the server: it only
# hides the window to its tray icon (double-click the icon to show it again), and the world keeps
# running. Quit writes every player who is on to their save file, then exits.
#
#   powershell -ExecutionPolicy Bypass -File server_quit.ps1            quit every server.exe in this folder
#   powershell -ExecutionPolicy Bypass -File server_quit.ps1 -Id 1234   quit that one only
#   powershell -ExecutionPolicy Bypass -File server_quit.ps1 -Check     only show which window it would use
#
# Used by server_stop.bat, server_restart.bat, server_watchdog.ps1 and install_autostart.ps1.
# Exit code 0 when every one quit, 1 when one is still running after -Timeout seconds.
param( [int[]]$Id = @(), [int]$Timeout = 120, [switch]$Check )

$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $dir 'server.exe'

if ( -not ( 'PtServerQuit' -as [type] ) ) {
	Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
using System.Collections.Generic;
public static class PtServerQuit {
	delegate bool EnumProc( IntPtr hWnd, IntPtr lParam );
	[DllImport("user32.dll")] static extern bool EnumWindows( EnumProc lpEnumFunc, IntPtr lParam );
	[DllImport("user32.dll")] static extern uint GetWindowThreadProcessId( IntPtr hWnd, out uint pid );
	[DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText( IntPtr hWnd, StringBuilder s, int n );
	[DllImport("user32.dll")] static extern IntPtr GetMenu( IntPtr hWnd );
	[DllImport("user32.dll")] static extern bool PostMessage( IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam );
	const uint WM_COMMAND = 0x0111;
	const int ID_QUIT = 40004;			// the server menu's Quit (src\resource.h)
	// The server's main window: a top-level window of that process with the server menu.
	// Its title is "Hotuk GameServer [ ... ]"; it is often hidden (tray icon).
	public static int Quit( int pid ) { return Find( pid, true ); }
	public static int Find( int pid, bool post ) {
		var found = new List<IntPtr>();
		EnumWindows( delegate( IntPtr h, IntPtr l ) {
			uint p; GetWindowThreadProcessId( h, out p );
			if ( p == (uint)pid && GetMenu( h ) != IntPtr.Zero ) {
				var t = new StringBuilder( 256 ); GetWindowText( h, t, 256 );
				if ( t.ToString().IndexOf( "GameServer", StringComparison.OrdinalIgnoreCase ) >= 0 ) found.Add( h );
			}
			return true;
		}, IntPtr.Zero );
		if ( post ) foreach ( var h in found ) PostMessage( h, WM_COMMAND, (IntPtr)ID_QUIT, IntPtr.Zero );
		return found.Count;
	}
}
"@
}

$servers = @( Get-Process server -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } )
if ( $Id.Count ) { $servers = @( $servers | Where-Object { $Id -contains $_.Id } ) }
if ( -not $servers.Count ) { Write-Host 'server.exe is not running.'; exit 0 }

if ( $Check ) {
	foreach ( $p in $servers ) { Write-Host "server.exe pid $($p.Id): $([PtServerQuit]::Find( $p.Id, $false )) server window(s) found - Quit would be sent there." }
	exit 0
}

$left = 0
foreach ( $p in $servers ) {
	Write-Host "Quitting server.exe (pid $($p.Id)): everyone on is saved first..."
	if ( [PtServerQuit]::Quit( $p.Id ) -eq 0 ) {
		Write-Warning "Could not find the window of server.exe (pid $($p.Id)) - it may run as another user. Use its tray icon: double-click, then the menu's Quit."
		$left++
		continue
	}
	if ( $p.WaitForExit( $Timeout * 1000 ) ) { Write-Host "server.exe (pid $($p.Id)) has stopped." }
	else { Write-Warning "server.exe (pid $($p.Id)) is still running after $Timeout s."; $left++ }
}
if ( $left ) { exit 1 }
exit 0
