# Priston Tale in the Browser

Host your own Priston Tale world and play it straight from a web page.
The whole game client runs in the browser (WebAssembly); the world runs in `server.exe` on your Windows PC.

**You only need Windows and its built-in web server (IIS).** No SQL, no database, nothing for players to install.

```
Player's browser  <== https / wss ==>  IIS website (forwards /ws.ashx)  <== 127.0.0.1:10017 ==>  server.exe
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
├─ web.config                                                       IIS settings, forwards /ws.ashx to server.exe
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
- **About 14 GB of disk** for the download and the unpacked files (compiling needs about 3 GB more, plus Visual Studio)
- **A domain name**, only if friends will play from other places (a free dynamic-DNS name works)

---

## Setup

### 1. Download

Install [Git](https://git-scm.com/download/win), then run this in an **admin** prompt (writing to `C:\inetpub` needs one):

```
git clone https://github.com/sungam3d/priston-tale-web.git C:\inetpub\priston
```

The examples below use `C:\inetpub\priston`.

**No Git?** **Code → Download ZIP** (about 3.3 GB) is fine for running the world, but not for
[compiling it](#building-from-source): some unzip tools garble the Korean file names in the source.
With the ZIP, you may get a folder inside a folder. The website folder is the inner one, with `index.html` and `web.config` in it: move that one to `C:\inetpub` and rename it `priston`.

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

The repo already holds a built server and browser client, so **you only need this if you change the source**.

| You build | Command | Output in `[project]\src` | Takes about |
|---|---|---|---|
| Game server (64-bit) | `.\build.bat Release GL x64` | `bin\ReleaseGLx64\server.exe` | 1 minute |
| Browser client | `python web\build_web.py --release` | `web\out\game.js`, `game.wasm`, `version.txt` | 3 minutes, longer the first time |

Do the steps in this order. Every command works in both **Command Prompt** and **PowerShell**. Use an
**admin** window (right-click Start → *Terminal (Admin)*), because the folder is in `C:\inetpub`.

### Step 1. Install the tools

You need all three. Skip any you already have.

**Git**

```
winget install --id Git.Git -e --source winget
```

**Python 3**

```
winget install --id Python.Python.3.14 -e --source winget
```

If you use the installer from [python.org](https://www.python.org) instead, tick *Add python.exe to PATH*.

**Visual Studio 2022**: Community, or the free *Build Tools for Visual Studio 2022*. In the Visual Studio
Installer, tick:

- the workload **Desktop development with C++** (it brings the v143 compiler and a Windows SDK)
- under *Individual components*: **C++ ATL for latest v143 build tools (x86 & x64)**
- under *Individual components*: **C++ MFC for latest v143 build tools (x86 & x64)**

Then **close the window and open a new admin one**, so it finds the new programs. Check them:

```
git --version
python --version
```

If `python` opens the Microsoft Store, turn off its *App execution aliases* entry in Windows Settings.

### Step 2. Get the source

Skip this if you already cloned the repo in [Setup](#setup). Clone it before anything else: Git refuses to
clone into a folder that already has files in it.

```
git clone https://github.com/sungam3d/priston-tale-web.git C:\inetpub\priston
```

### Step 3. Make a link without brackets

Emscripten can't handle the `[` `]` in the folder name `[project]`. Make a link to it, once:

```
cmd /c mklink /J C:\PristonBuild "C:\inetpub\priston\[project]"
```

`C:\PristonBuild` is now the same folder under another name. **Run every build from there.**

### Step 4. Install Emscripten 6.0.12

It compiles the browser client; skip it if you only build the server. It must sit inside `[project]`, in a
folder called `emsdk`, and it must be exactly this version. It takes about 2.3 GB.

```
cd C:\PristonBuild
git clone https://github.com/emscripten-core/emsdk.git emsdk
cd emsdk
.\emsdk.bat install 6.0.12
.\emsdk.bat activate 6.0.12
```

Ignore its advice about `emsdk_env.bat` and PATH: the build script does that itself.

### Step 5. Build the server

```
cd C:\PristonBuild\src
.\build.bat Release GL x64
```

It worked if the last line ends in `bin\ReleaseGLx64\server.exe`. Warnings are normal.

> **Don't leave out `x64`.** `.\build.bat Release GL` makes a 32-bit server and the Windows client. The 32-bit
> server uses nearly all of the 4 GB it can address just by loading the world, and it doesn't match the
> 64-bit `SDL2.dll` in the server folder.

### Step 6. Build the browser client

```
cd C:\PristonBuild\src
python web\build_web.py --release
```

- **The first build needs internet**: Emscripten downloads and builds SDL2. Nothing shows for a minute or more. It hasn't hung.
- It then counts to `215/215`. It worked if it ends with `link: OK` and `build <ID> -> web\out\version.txt`.
- Later builds only compile what changed.

### Step 7. Put the new build in place

**Server**

1. Stop the running server: in File Explorer, double-click
   `C:\inetpub\priston\[project]\dist\server\server_stop.bat`. It saves everyone first. Start it from this real
   folder, not through `C:\PristonBuild`: there it doesn't recognise the running server.
2. Keep a copy of the old `server.exe`, then copy the new one and its SDL2.dll:

   ```
   copy C:\PristonBuild\src\bin\ReleaseGLx64\server.exe C:\PristonBuild\dist\server\
   copy C:\PristonBuild\src\thirdparty\SDL2\lib\x64\SDL2.dll C:\PristonBuild\dist\server\
   ```

   Answer `Yes` if it asks to overwrite.
3. Start it: double-click `server.exe` in that folder. If you set up
   [autostart](#optional-keep-the-server-running), double-click `server_start.bat` instead.

**Browser client**: copy these three files, always together:

```
copy C:\PristonBuild\src\web\out\game.js C:\inetpub\priston\
copy C:\PristonBuild\src\web\out\game.wasm C:\inetpub\priston\
copy C:\PristonBuild\src\web\out\version.txt C:\inetpub\priston\
```

`version.txt` holds the build's ID. Pages that are already open use it to notice the new build. Don't copy
anything else from `web\out`: its `config.js`, for one, is for solo play and would cut your site off from the server.

If you changed something both sides share (network packets, items, fields), build and copy **both**.

### Step 8. Test it

With IIS set up, open **http://localhost/**. Without IIS, start `server.exe`, give it 1–2 minutes, then run:

```
cd C:\inetpub\priston
python "[project]\src\web\serve.py" 8080 .
```

Open **http://localhost:8080/** on the same PC. Press Ctrl+C in the window to stop it. It is for testing only:
other PCs can't reach it.

### If the build fails

| What you see | What to do |
|---|---|
| `Visual Studio 2022 or its Build Tools with C++ not found`, or `MSB8020` | Install Visual Studio 2022 with the C++ workload (step 1). A newer Visual Studio alone isn't enough. |
| `cannot open include file 'atlbase.h'` or `'afxres.h'` | Add the ATL and MFC components (step 1). |
| `LNK1104: cannot open file 'SDL2.lib'` | Your copy is from before the 64-bit SDL2 was added to the repo. Run `git pull`. |
| `LNK4099: PDB 'vc70.pdb' was not found`, `LNK4281`, `D9035` | Harmless warnings. |
| `Emscripten cannot build from a path with [ ] in it` | Build from `C:\PristonBuild\src` (step 3). |
| `Emscripten not found in ...` | Install it in `C:\PristonBuild\emsdk` (step 4). |
| `destination path ... already exists and is not an empty directory` | The folder was there before the clone. Move it away, then do step 2. |
| `playsub.cpp`: cannot open `SrcCopyItems\...코드.h` | The ZIP garbled the Korean file names. Use `git clone` (step 2). |
| `emsdk` or `build.bat` "is not recognized" in PowerShell | Type `.\` in front, as shown above. |

**[BUILDING.md](BUILDING.md)** has the rest: the Windows client, test builds on another port, changing game
data, and what is where in the source. The 64-bit server's internals are in [x64.md](x64.md).

---

Priston Tale and its game data belong to their original publishers. This project is a fan-made web port for hosting your own world.
