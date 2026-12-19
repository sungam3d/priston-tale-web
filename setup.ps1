# setup.ps1 - set up IIS for Priston Tale in the browser (README steps 2 and 3):
#   1. turns on IIS with WebSocket Protocol
#   2. installs Microsoft's URL Rewrite 2.1 and Application Request Routing 3.0 (with winget)
#   3. turns on ARR's proxy
#   4. points Default Web Site at this folder and lets IIS read it
#
# Keep this file in the website folder (next to index.html) and run it in an ADMIN PowerShell:
#   powershell -ExecutionPolicy Bypass -File .\setup.ps1
# It is safe to run again: steps that are already done are skipped.
#
#   -CheckOnly   only show what is installed; changes nothing, needs no admin
#   -Force       repoint Default Web Site even if it already shows another website

param(
	[switch]$CheckOnly,
	[switch]$Force
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$site = 'Default Web Site'
$inetsrv = Join-Path $env:windir 'system32\inetsrv'
$appcmd = Join-Path $inetsrv 'appcmd.exe'
$rewriteDll = Join-Path $inetsrv 'rewrite.dll'
$arrDll = Join-Path $env:ProgramFiles 'IIS\Application Request Routing\requestRouter.dll'
$features = 'IIS-WebServerRole', 'IIS-WebServer', 'IIS-StaticContent', 'IIS-DefaultDocument', 'IIS-WebSockets', 'IIS-ManagementConsole'

function Invoke-AppCmd {
	$out = & $appcmd @args
	if ( $LASTEXITCODE -ne 0 ) { throw "appcmd $args failed: $out" }
	$out
}

function Install-IisModule ( $Name, $Id, $Dll, $Url ) {
	if ( Test-Path -LiteralPath $Dll ) { Write-Host "$Name is already installed."; return }
	if ( -not (Get-Command winget -ErrorAction SilentlyContinue) ) {
		throw "winget is not available here. Install $Name from $Url, then run this again."
	}
	Write-Host "Installing $Name..."
	& winget install --id $Id -e --source winget --accept-source-agreements --accept-package-agreements | Out-Host
	if ( -not (Test-Path -LiteralPath $Dll) ) {
		throw "$Name did not install (winget exit code $LASTEXITCODE). Install it from $Url, then run this again."
	}
}

if ( -not [Environment]::Is64BitProcess ) { throw 'Run this from the normal 64-bit PowerShell, not "Windows PowerShell (x86)".' }
foreach ( $f in 'index.html', 'web.config' ) {
	if ( -not (Test-Path -LiteralPath (Join-Path $root $f)) ) { throw "$f not found next to this script ($root). Keep setup.ps1 in the website folder." }
}

if ( $CheckOnly ) {
	[pscustomobject]@{
		'Website folder' = $root
		'IIS'            = Test-Path -LiteralPath $appcmd
		'WebSocket'      = Test-Path -LiteralPath (Join-Path $inetsrv 'iiswsock.dll')
		'URL Rewrite'    = Test-Path -LiteralPath $rewriteDll
		'ARR'            = Test-Path -LiteralPath $arrDll
	} | Format-List
	return
}

if ( -not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) ) {
	throw 'Run this from an admin PowerShell (right-click > Run as administrator).'
}

# 1. IIS
Write-Host 'Turning on IIS (this can take a few minutes)...'
$result = Enable-WindowsOptionalFeature -Online -All -NoRestart -FeatureName $features
if ( $result | Where-Object { $_.RestartNeeded } ) {
	Write-Warning 'Windows needs a restart to finish turning on IIS. Restart, then run this again.'
	return
}

# 2. URL Rewrite first: ARR needs it
Install-IisModule 'URL Rewrite 2.1' 'Microsoft.IIS.URLRewrite' $rewriteDll 'https://www.iis.net/downloads/microsoft/url-rewrite'
Install-IisModule 'Application Request Routing 3.0' 'Microsoft.IIS.ApplicationRequestRouting' $arrDll 'https://www.iis.net/downloads/microsoft/application-request-routing'

# 3. this config section only exists once ARR is installed
Write-Host "Turning on ARR's proxy..."
Invoke-AppCmd set config '-section:system.webServer/proxy' '/enabled:true' '/commit:apphost' | Out-Host

# 4. the website: never take over a site that already shows something else, unless told to
$current = [string]( Invoke-AppCmd list vdir "$site/" '/text:physicalPath' )
$current = [Environment]::ExpandEnvironmentVariables($current).TrimEnd('\')
$default = Join-Path $env:SystemDrive 'inetpub\wwwroot'
if ( $current -ne $root -and $current -ne $default -and -not $Force ) {
	throw "'$site' already shows $current. Run this again with -Force to point it at $root instead."
}
# IIS_IUSRS (the application pool) and IUSR (anonymous visitors), by SID: the names
# can differ between Windows languages
Write-Host "Letting IIS read $root (about 10.5 GB of files, so give it a moment)..."
& icacls $root /grant '*S-1-5-32-568:(OI)(CI)RX' '*S-1-5-17:(OI)(CI)RX' /Q | Out-Host
if ( $LASTEXITCODE -ne 0 ) { throw "Could not give IIS read access to $root" }
if ( $current -ne $root ) {
	Write-Host "Pointing '$site' at $root (it was $current)..."
	Invoke-AppCmd set vdir "$site/" "/physicalPath:$root" | Out-Host
}

& iisreset | Out-Host
if ( $LASTEXITCODE -ne 0 ) { throw 'iisreset failed: see the message above.' }

Write-Host ''
Write-Host 'IIS is ready.' -ForegroundColor Green
Write-Host "Next: start $root\[project]\dist\server\server.exe, give it 1-2 minutes, then open http://localhost/"
