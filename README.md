# Priston Tale in the Browser

Host your own Priston Tale world and play it straight from a web page.
The whole game client runs in the browser (WebAssembly); the world runs in `server.exe` on your Windows PC.

**You only need Windows and its built-in web server (IIS).** No SQL, no database, nothing for players to install.

```
Player's browser  <== https / wss ==>  IIS website (ws.ashx bridge)  <== 127.0.0.1:10007 ==>  server.exe
```

- Everyone on one shared world, from any modern browser (Chrome, Edge, Firefox)
- The first login to an ID creates the account, so there's no registration page to set up
- Players' browsers keep the game files: after the first visit (~90 MB) they only download files that changed
- The 6.3 GB of game data loads on demand while playing, never all at once

---

## What's in this repo

This repo **is** the website folder, with the game server and source kept inside it.

```
priston-tale-web\
├─ index.html, game.js, game.wasm, sw.js, progress.js, config.js   the web page and game
├─ ws.ashx, web.config                                              bridge to server.exe, IIS settings
├─ data_startup.pack, data_manifest.txt                             start-up files, list of game files
├─ data\                                                            game data (6.3 GB)
└─ [project]\
   ├─ dist\server\    the game server: server.exe, server.ini, world data
   └─ src\            client and server source, browser port (src\web), build scripts
```

`web.config` stops IIS from serving `[project]` and `.git`, so the server files and source stay private even though they sit in the website folder.

Not included: player accounts (server.exe creates `DataServer\` on first login), logs, and build output.

## What you need

- **Windows 10, 11 or Server**: the PC that stays on while people play
- **About 14 GB of disk** for the download and the unpacked files
- **A domain name**, only if friends will play from other places (a free dynamic-DNS name works)

---

## Setup

### 1. Download

Click **Code → Download ZIP** on GitHub and unzip it, or clone it:

```
git clone https://github.com/sungam3d/priston-tale-web.git C:\inetpub\priston
```

The ZIP is about 3.3 GB. The examples below use `C:\inetpub\priston`.

If you used the ZIP, you may get a folder inside a folder. The website folder is the inner one, with `index.html` and `web.config` in it: move that one to `C:\inetpub` and rename it `priston`.

### 2. Set up IIS

Right-click Start and open **Windows PowerShell (Admin)** or **Terminal (Admin)**.

#### Automatic

```
cd C:\inetpub\priston
powershell -ExecutionPolicy Bypass -File .\setup.ps1
```

This turns on IIS, installs URL Rewrite and Application Request Routing (ARR), turns on ARR's proxy, and points *Default Web Site* at the folder. If it asks for a restart, restart and run it again. When it says **IIS is ready**, skip to step 4.

If *Default Web Site* already shows another website, the script stops before repointing it. Add `-Force` to replace it. To see what's installed without changing anything, add `-CheckOnly`.

#### By hand

Run these in order. Each one needs the one before it.

1. Turn on IIS:

   ```
   Enable-WindowsOptionalFeature -Online -All -FeatureName IIS-WebServerRole,IIS-WebServer,IIS-StaticContent,IIS-DefaultDocument,IIS-WebSockets,IIS-ManagementConsole
   ```

   Prefer clicking? *Turn Windows features on or off* → *Internet Information Services* → *World Wide Web Services* → *Application Development Features*: tick **WebSocket Protocol**. Also tick *Web Management Tools* → **IIS Management Console**.

2. Install Microsoft's free **URL Rewrite 2.1**:

   ```
   winget install --id Microsoft.IIS.URLRewrite -e --source winget
   ```

3. Install Microsoft's free **Application Request Routing 3.0**:

   ```
   winget install --id Microsoft.IIS.ApplicationRequestRouting -e --source winget
   ```

4. Turn on ARR's proxy:

   ```
   & "$env:windir\system32\inetsrv\appcmd.exe" set config -section:system.webServer/proxy /enabled:true /commit:apphost
   ```

5. Restart IIS:

   ```
   iisreset
   ```

No `winget` (on some Windows Server versions)? Download [URL Rewrite](https://www.iis.net/downloads/microsoft/url-rewrite) first, then [ARR](https://www.iis.net/downloads/microsoft/application-request-routing).

ASP.NET is not needed. The game's connection (`/ws.ashx`) is forwarded by IIS to server.exe itself, which
listens for it on `127.0.0.1` at its game port + 10 (10017). The rule is in the site's `web.config`.

> **Don't skip WebSocket Protocol, URL Rewrite or ARR.** Without them the game can't reach the server, so nobody can log in.

### 3. Point IIS at the folder

*Used `setup.ps1`? This is already done: go to step 4.*

Open **IIS Manager** (search the Start menu for "IIS") → *Sites* → *Default Web Site* → *Basic Settings…*, and set **Physical path** to `C:\inetpub\priston`.

The application pool's defaults are fine.
If you put the folder outside `C:\inetpub`, give **IIS_IUSRS** and **IUSR** Read access to it (right-click → Properties → Security).

### 4. Start the game server

Double-click `C:\inetpub\priston\[project]\dist\server\server.exe` and leave its window open.
Give it **1–2 minutes** to load the world. To shut the world down, use the window's menu **Quit**, or run
`server_stop.bat` in the same folder: both save everyone first. Closing the window (the X) does *not* stop
the server: it only hides it to its tray icon (double-click the icon to show it again).

Port 10007 is only used inside your PC. **Don't** open it in your firewall or router.

### 5. Play

On the same PC, open **http://localhost/**. The intro plays, then the login screen appears.
Type any ID and password: the first login creates the account, and later logins need the same password.

### 6. Let friends play (HTTPS)

Browsers only run the game on secure pages, so other PCs need an `https://` address:

1. Point a domain name (or a free dynamic-DNS name) at your internet connection.
2. Forward ports **80** and **443** on your router to this PC.
3. IIS Manager → *Default Web Site* → *Bindings…* → edit the **http** binding and set **Host name**, for example `play.example.com`.
4. Download [win-acme](https://www.win-acme.com), run `wacs.exe` as Administrator, choose **N: Create certificate (default settings)** and pick your site. It adds HTTPS and renews the certificate by itself.

Friends can now play at `https://play.example.com/`.

### Optional: keep the server running

To start server.exe when you sign in and restart it within 10 seconds if it ever stops, run this once in an admin PowerShell in the server folder:

```
powershell -ExecutionPolicy Bypass -File .\install_autostart.ps1
```

A watchdog (`server_watchdog.ps1`) then keeps exactly one server running, and a second copy started by hand is closed. To restart the world (after changing `server.ini`, say), run `server_restart.bat`. To stop it for good, run `server_stop.bat`, and `server_start.bat` to start it again. All of them quit the server with its menu's Quit, which saves everyone (`server_quit.ps1`).

---

## Running your world

- **Back up** `[project]\dist\server\DataServer`. It holds every account and character.
- **Forgotten password:** delete `DataServer\password\<ID>.pw`. The next login sets a new one.
- **Rates and settings:** edit `[project]\dist\server\server.ini`, then restart server.exe.
- **Clans** are made and run in game, with no clan website or database. Cost, level and how many owners,
  vice leaders and members a clan may have are the `*CLAN_...` lines in `server.ini`. Clans are saved in
  `DataServer\Clan\`. Details: [clan.md](clan.md).
- **Changed game files?** Players' browsers keep their copies until the file list changes, so rebuild it:
  `python [project]\src\web\make_manifest.py data data_manifest.txt`

## If something goes wrong

Add `?debugnet` to the address (`http://localhost/?debugnet`). The log under the game then shows every connection attempt.

| What you see | What to do |
|---|---|
| `Unknown config section "system.webServer/proxy"` | ARR isn't installed. Install URL Rewrite, then ARR (step 2), and run the command again. |
| Login can't connect to the server | Is server.exe running, and has it had 2 minutes? Is **WebSocket Protocol** on (step 2)? Run `iisreset` after turning it on. |
| Black page or "SharedArrayBuffer" error | You're on `http://` from another PC. Use the `https://` address (step 6), or `http://localhost/` on the server PC. |
| `/ws.ashx` shows 404 or 502 instead of "Bad Request" | 404: URL Rewrite is missing (step 2). 502: server.exe isn't running yet, or ARR's proxy is off. "Bad Request" is the normal answer to a plain visit. |
| Game files fail to load (404s in F12 → Console) | The `data` folder or its `web.config` is missing. |
| "Please re-enter your password" | That ID already exists with another password. |

---

## Building from source

See **[BUILDING.md](BUILDING.md)**: tools to install, where Emscripten must go, the `[project]` folder-name
workaround, and which files to copy into place. In short:

- **Server:** Visual Studio 2022 C++ with ATL/MFC, then `build.bat Release GL` in `[project]\src` → `bin\ReleaseGL\server.exe`.
- **Browser client:** Emscripten 6.0.12 in `[project]\emsdk`, then `python web\build_web.py --release` from a bracket-free link to `[project]\src` → `web\out\game.js` + `game.wasm`.
- **Test without IIS:** `python [project]\src\web\serve.py 8080 .` serves this folder on http://localhost:8080/ with the same WebSocket bridge.

Priston Tale and its game data belong to their original publishers. This project is a fan-made web port for hosting your own world.
