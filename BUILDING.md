# Building: reference

**The step-by-step instructions are in [README.md, "Building from source"](README.md#building-from-source).**
Follow those first. This page has the details they leave out. Paths assume the link from step 3 there:
`C:\PristonBuild` → `C:\inetpub\priston\[project]`.

Everything the builds read is in the repo, except Visual Studio, Python and Emscripten (and SDL2 for the
browser, which Emscripten downloads by itself on the first build).

## All the builds

Run these in `C:\PristonBuild\src`.

| Command | Makes |
|---|---|
| `.\build.bat Release GL x64` | `bin\ReleaseGLx64\server.exe`, the 64-bit server: **the one to run** |
| `.\build.bat Release GL` | `bin\ReleaseGL\game.exe`, the Windows client, and a 32-bit `server.exe` |
| `.\build.bat Release DX6` | The same two with the original DirectX 6 renderer, in `bin\ReleaseDX6` |
| `python web\build_web.py --release` | `web\out\game.js`, `game.wasm`, `version.txt`, `game.html` |
| `python web\build_web.py --asan` | `web\out\game_asan.*`, a slow client that reports memory errors |

- `GL` is the OpenGL renderer that the browser port is built on.
- `build.bat` finds Visual Studio 2022 or its Build Tools by itself, and writes `build.log`.
- The Windows client is 32-bit only: the original code relies on 32-bit layouts. The server got a 64-bit
  build because the world outgrew 4 GB of address space; [x64.md](x64.md) tells what that took. Both use the
  same network packets and save files.
- The x64 server without `build.bat`, from a Developer Command Prompt:
  `msbuild PristonServer.vcxproj /m /p:Configuration=Release /p:Platform=x64 /p:PtGfx=GL /p:SolutionDir=C:\PristonBuild\src\`

## The browser build

- About 215 files compile, then it links. A file is recompiled when it or a header it includes changes.
  Delete `web\obj` to force a full rebuild.
- If the link fails, the missing names are in `web\out\undefined.txt` and the full log in `web\out\link.log`.
- Use exactly Emscripten 6.0.12: that is what the current `game.wasm` was built and tested with.
- Always build through `C:\PristonBuild`. Running Emscripten under another path empties its cache, and the
  next build is slow again.
- The game compiles against Windows headers from **mingw-w64 v12.0.0**, kept in `thirdparty\mingw`. They are
  **changed** for WebAssembly, so a fresh mingw-w64 download won't work in their place. The changes are listed
  in `thirdparty\mingw\PATCHES.md`.

`version.txt` is the build ID: the BLAKE2b hash (6 bytes) of `game.wasm`. The build writes it. If you ever
need to make it by hand, run this in the folder with `game.wasm`, in Command Prompt:

```
python -c "import hashlib;print(hashlib.blake2b(open('game.wasm','rb').read(),digest_size=6).hexdigest(),end='')" > version.txt
```

## Changing the web page

The site's page scripts (`settings.js`, `progress.js`, `sw.js` and so on) are in the repo's top folder, with a
copy of each in `[project]\src\web`. After changing one, copy it to the other place too, so the two stay the same.

These work differently:

- `config.js` differs on purpose. The top folder's connects to your server (`serverUrl: 'ws.ashx'`); the one in
  `src\web` is for solo play. Never copy it over the site's.
- `index.html` and `game.html` are built from `src\web\shell.html`: both are the build's `web\out\game.html`.
- `ws.ashx` in the top folder is the old ASP.NET bridge and is no longer used. `web.config` forwards that
  address to `server.exe`.

## Changing game data

After changing files in `data\`, players only download them once `data_manifest.txt` lists their new hash. In
the repo's top folder:

```
python "[project]\src\web\make_manifest.py" data data_manifest.txt
```

A file that is also in `data_startup.pack` (every `.part` effect script, for example) is never downloaded on
its own, so changing one needs the pack rebuilt too (`web\make_pack.py`).

## A test server beside the live one

The server and client can be built for another port, for example 10008. The server then also listens for
browsers on that port + 10 (10018).

- **Server:** in a Developer **PowerShell**, set the port, then build with separate output folders. MSBuild
  doesn't notice a changed `CL`, so with the normal folders the old port would stay in some files.

  ```powershell
  cd C:\PristonBuild\src
  $env:CL = '/DPT_SERVER_PORT=10008'
  msbuild PristonServer.vcxproj /m /p:Configuration=Release /p:Platform=x64 /p:PtGfx=GL /p:SolutionDir=C:\PristonBuild\src\ /p:IntDir=C:\PristonTest\obj\ /p:OutDir=C:\PristonTest\bin\
  ```

  Close that window afterwards, so the setting doesn't reach a normal build.
- **Client:** set the environment variable `PT_DEFINES` to `PT_SERVER_PORT=10008` and delete `web\obj` before
  the build. Clear both again before the next normal build.
- Run the test server from its own copy of `dist\server`, so it has its own accounts.

## What is in `[project]\src`

```
*.cpp, *.h, sinbaram\, HoBaram\, smLib3d\ ...   the original game source (client and server)
PristonTale.sln, *.vcxproj, build.bat          Visual Studio projects
ptgfx\                                         OpenGL renderer that replaces DirectX 6
ptplatform\, ptsound\                          window, input and sound on SDL2
web\                                           browser port: build_web.py, the Win32 layer (web\ptwin), page scripts
thirdparty\SDL2, lua-5.0.2, stb                libraries used by the builds (SDL2 2.30.9, x86 and x64)
thirdparty\mingw                               patched Windows headers for the browser build
README.md, ROADMAP.md                          how the port was made, and what is left
```

Not in git: build output (`bin\`, `build\`, `web\obj\`, `web\out\`), Emscripten (`[project]\emsdk`), and
`thirdparty\dl`, the original download archives (nothing reads them).

`web\make_site.py` packs a site and server from a full test install in `[project]\game`. That folder isn't in
the repo, so the script doesn't work from a clone. You don't need it: the repo is already laid out as the website.

## More build problems

The common ones are in the [README's table](README.md#if-the-build-fails).

| What you see | Cause | Fix |
|---|---|---|
| Browser build: hundreds of errors in `winnt.h`, `windows.h` or `d3dtypes.h` | `thirdparty\mingw` missing, or replaced with unpatched headers | Get it from the repo again |
| `LNK1104: cannot open file '...\server.exe'` | A server started from the `bin` folder is still running | Quit it with its window's menu |
| `static_assert` errors in `layout32.h` | A packet or save struct changed size on x64 | See [x64.md](x64.md) |
