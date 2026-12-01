# Frame rate work (fpsfix)

Notes on the frame-rate work in the browser client: what was changed and why, and where to look
when something breaks. Started 2026-12-01. The test copy is `fpsfix\` (see the end of this file);
the live site is untouched.

## Step 1: the performance overlay

The first step is an in-game counter that shows the frame rate and where each frame's time goes,
so the fixes can be measured.

### Using it

- **Ctrl+Shift+F** in game cycles **Off → FPS → Basic → Detailed**. It is also under
  Settings > Performance. The choice is kept in this browser (localStorage `pt-perf`).
- **FPS**: just the frame rate, top-left of the picture.
- **Basic**: the frame rate, a frame-time graph, display refresh rate, CPU and GPU time.
- **Detailed**: everything below, plus a stacked bar of where an average frame's time goes.
- **Settings > Performance > Copy report** copies the last 10 seconds of numbers as text (build,
  browser, screen, settings and every line of the Detailed view). `ptPerf.report()` in the console
  does the same.
- The overlay never takes the mouse (`pointer-events:none`). It sits inside the game's stage, so it
  shows in fullscreen too.

### What the Detailed view shows

Times are milliseconds per frame, averaged over the last second, unless marked.

| Line | Meaning |
|---|---|
| `73 FPS 13.7 ms` | game frames per second and the average frame time. 1% / 0.1% low = the frame rate of the slowest 1% / 0.1% of frames in the last 10 s. Worst = the longest frame. |
| graph | one bar per game frame (green ≤ 16.7 ms, yellow ≤ 33 ms, red above); the blue line is GPU time. The lines are 60 and 30 FPS. |
| stacked bar | where an average frame's time goes, in the colours of the lines below. |
| `Display 60 Hz · shown 60/s` | the monitor's refresh rate (requestAnimationFrame) and how many refreshes showed a new game frame. **Wasted** = frames drawn but replaced before the screen showed them. **Repeats** = refreshes that showed the same frame again. **Stutters** = frames over 2.5× the average (at least 50 ms) in the last 10 s. |
| `CPU game thread` | time the game's thread spent working (the frame less every wait and yield), and that as a share of the frame. **system** = Chrome's Compute Pressure for the whole CPU (nominal / fair / serious / critical), when the browser has it. |
| logic | the game's ticks (`PlayD3D`'s fixed 70-a-second loop), with ticks run per frame. |
| render | drawing the frame: the rest of `PlayD3D`, including the sub-items on the next line. |
| input | SDL input and queued Win32 messages (socket events) at the start of the frame. |
| net | `PlayRecvMessageQue`. |
| render: present / text / shadows / uploads / read-backs | parts of render. Uploads = converting and uploading game surfaces to textures. Read-backs = `glReadPixels`, where the CPU waits for the GPU (should be 0). |
| browser | the browser's turn at the frame mark (`emscripten_sleep(0)` in `PtPlat_PumpEvents`). |
| swap | the browser's turn inside `SDL_GL_SwapWindow`: the SDL port yields there too. |
| frame cap | `PlayD3D` sleeping until the next tick is due. |
| waits | other sleeps: `Sleep()`, waiting for game files to download, and locks / sockets / `WaitMessage`. |
| other | the frame time not covered by any of the above. |
| `GPU` | GPU time for the frame's own GL work (WebGL timer query; Chrome / Edge on desktop, "n/a" elsewhere), with the GPU's name. |
| draws, tris, tex binds, programs, FBO, clears, blits, text | per-frame counts of GL calls and the game's DirectDraw blits / text calls. |
| uploads / vertices | texture data and vertex data sent per frame, and as a rate. |
| `Memory` | game = wasm memory in use / reserved; JS heap (Chrome); textures = estimated texture memory (width × height × 4 per mip level) and count; depth = depth buffers. |
| `Net` | game traffic in / out, open sockets, and the time the game spends handling received data straight from the socket event (outside its own frames). |
| `Screen` | game size → GPU size (widescreen.md) and the canvas's size on the page. |
| `World` | login or in game, shadow map sizes, draw distance setting. |

### How it works

- **`src\ptplatform\ptperf.h`** (new): the list of slots (`PtPerfSlot`), the `g_PtPerf` array,
  `PtPerf_Sleep` (a timed `emscripten_sleep`) and `PTPERF_TIME(slot)`. `PTPERF_TIME(slot)` is a
  scoped timer that adds its time to a slot, minus any waits inside it, and counts nested timers
  on the same slot once. Outside the browser build everything compiles to nothing.
  **The slot order must match `NAMES` in `web\perf.js`**: the page warns in the console if the
  counts differ.
- **`src\ptplatform\ptplatform.cpp`**:
  - `PtPerf_FrameMark()` runs once per frame at the top of `PtPlat_PumpEvents`. It sets the frame
    time and heap sizes, copies the slots to the page (`Module.ptPerfFrame(Float64Array)`) and
    clears the per-frame slots.
  - The yield after it is timed as `browser`, then input as `input`.
  - `PtPerf_GpuMark(0)` right after that yield starts the GPU timer.
- **`src\ptgfx\ptgl.cpp`**: `PtGL_SwapBuffers` ends the GPU timer (`PtPerf_GpuMark(1)`) and times
  `SDL_GL_SwapWindow` as `swap`.
  - The GPU timer only covers work inside one browser task. A query left running across a yield
    also counted the GPU sitting idle while the page yielded: 7.8 ms instead of about 4.5 ms at the
    login screen.
- **`src\Winmain.cpp`**:
  - Times the frame cap's `Sleep` (moved from `sleep` to `frame cap`), the tick loop (`logic`, with
    a tick count), the rest of `PlayD3D` (`render`, a scoped timer, so every early return counts)
    and `PlayRecvMessageQue` (`net`).
  - It also records the game mode and draw distance.
- **`src\web\ptwin\src\*`**: every `emscripten_sleep` on the main thread now goes through
  `PtPerf_Sleep`:
  - `Sleep` → `sleep`
  - file download waits → `files`
  - critical sections, socket calls, `WaitMessage` and `PtWin_Yield` → `other`
- **`src\ptgfx\ptgfx_stats.h`** (new; included at the end of `ptgfx_internal.h`): every GL call
  ptgfx makes to `glDrawArrays`, `glBufferData`, `glTex(Sub)Image2D`, `glReadPixels`,
  `glBindFramebuffer`, `glUseProgram`, `glClear`, `glActiveTexture`, `glBindTexture`,
  `glDeleteTextures` and the renderbuffer calls goes through a counting wrapper.
  - The wrappers are function-like macros. `(glTexImage2D)( ... )`, with the name in brackets,
    calls the real function, and the wrappers themselves use that form.
  - Texture memory is kept per texture and mip level in `ptgfx_surface.cpp`, updated when one is
    created, resized or deleted.
- **`ptgfx_surface.cpp`**:
  - `PtGfx_Present` is timed (`present`). It copies the DirectDraw counters (blits, fills, render
    target switches) and the game / GPU sizes into the slots.
  - `GetGLTexture` is timed as `uploads`, and the text layer upload as `text`.
- **`ptgfx_text.cpp`**: `TextOut` / `DrawText` are timed as `text` and counted.
- **`ptgfx_shadow.cpp`**: `BuildMap` is timed as `shadows` and records the map sizes.
- **`src\web\pre.js`**:
  - `Module.ptNetStats` counts game traffic (bytes and messages each way) and the time spent in
    `_PtNet_Receive`.
  - `sockets()` returns the number of open sockets.
- **`src\web\perf.js`** (new): the overlay. Loaded by `shell.html` after `settings.js` (it adds its
  section to the Settings panel). It also contains:
  - the GPU timer queries (`EXT_disjoint_timer_query_webgl2` on the game's own context)
  - the display refresh measurement (requestAnimationFrame)
  - Compute Pressure, the graph and the report.
  - `make_site.py` copies it with the other page scripts.

Cost when the overlay is off: one JS call per frame (the frame mark, which returns at once) plus
counters in the GL wrappers. No GPU queries run unless the mode is Basic or Detailed.

## First readings (2026-12-01, login screen)

Measured on fpsfix: Chrome, RTX 2080 Ti, game 1072×768 drawn at 1718×1232. The browser pane was
small, so Display Hz is not meaningful here.

| | ms per frame |
|---|---|
| frame | 13.7 (73 FPS) |
| game thread working | **2.2** (16%) |
| browser yield at the frame mark | **5.0** |
| yield inside SDL_GL_SwapWindow | **4.9** |
| frame cap | 0.3 |
| other waits | 1.3 |
| GPU | ~4.5 (73 draws) |

What this points at, for step 2:

1. **Two yields a frame, about 5 ms each.** `emscripten_sleep(0)` is a `setTimeout(0)`, which
   browsers stretch to at least 4 ms once timers are nested. The game yields twice a frame: once in
   `PtPlat_PumpEvents`, and once in the SDL port's `Emscripten_GLES_SwapWindow`, which calls
   `emscripten_sleep(0)` when Asyncify is on (hint `SDL_HINT_EMSCRIPTEN_ASYNCIFY`). Together that
   is about 10 ms of a 13.7 ms frame with the game doing nothing. Frames are also timed by
   `setTimeout`, not the display's refresh (requestAnimationFrame), so they don't line up with
   vsync.
2. **The game's own work is small** at the login screen (about 2 ms). In the world it needs
   measuring: see the Detailed view's logic / render split.
3. **Vertex data is about 40 MB/s** even at login: every draw re-sends its vertices with
   `glBufferData`.
4. **The GPU time is high for so few draws** on a fast card. Worth checking once the yields are
   fixed.

## Step 2: frames follow the display, no wasted yields (2026-12-01)

The first readings showed three hand-offs to the browser, each a `setTimeout(0)` (`emscripten_sleep`)
that browsers stretch to 4+ ms. Now there is one hand-off per frame, and it waits for the display.

| Before | Change | Where |
|---|---|---|
| `emscripten_sleep(0)` at the frame mark: a timer, ~5 ms, not tied to the screen | **`PtWeb_WaitFrame()`**: waits for the next `requestAnimationFrame` (an `EM_ASYNC_JS`). The game then runs its whole frame inside that refresh, so what it draws is shown straight away, one game frame per screen refresh, in step with vsync. | `ptplatform.cpp`, `PtPlat_PumpEvents` |
| The SDL port's `Emscripten_GLES_SwapWindow` called `emscripten_sleep(0)`: a second ~5 ms yield every frame | **`SDL_HINT_EMSCRIPTEN_ASYNCIFY` = "0"**, set right after `SDL_InitSubSystem`. The hint also stops `SDL_Delay` yielding; the game never calls `SDL_Delay`. | `ptplatform.cpp`, web `PtPlat_Attach` |
| `PeekMessageA` yielded every 50 ms because its clock didn't know about the frame's yield: one extra ~5 ms on about every 3rd or 4th frame ("other waits 1.3 ms") | `PtWin_NoteYield()` after the frame wait resets that clock. | `ptwin_user.cpp` |
| `PlayD3D`'s frame cap `Sleep()`-ed until the next game tick (another timer, also not tied to the screen) | **On the web, a pass with no tick due draws nothing and returns.** The next refresh comes round and the tick runs then. The game's speed is unchanged: ticks still run 70 a second and catch up when refreshes are slower (several ticks in one frame). On monitors faster than 70 Hz, refreshes with no tick keep the last picture. | `Winmain.cpp`, `PlayD3D` |

Fallbacks in `PtWeb_WaitFrame`:
- Page hidden (another tab, minimised): there are no refreshes, so it waits on a 4 ms timer. That
  matches the old behaviour, so the game and its connection keep going; browsers slow hidden-page
  timers themselves.
- No refresh within 100 ms (the browser stopped drawing the page): the timer wins, so the game
  never stops for long.

Overlay changes that go with this:
- "browser" is now **display wait**: idle time until the next refresh, plus the browser's own work.
- Frame cap stays 0 on the web.
- A pass that drew nothing adds on to the next frame (`g_PtPerfPresents`, counted in
  `PtGL_SwapBuffers`), so FPS counts frames actually shown. Its GPU query is dropped.

Expected results:
- **60 Hz monitor:** a steady 60 FPS, shown 60/s, wasted 0, repeats 0 (was ~73 FPS, about 13 a
  second never shown, frames out of step with the screen).
- **120/144 Hz monitor:** the game's 70 a second, each shown on a refresh.
- **Frame takes longer than a refresh:** the frame rate drops to the next refresh the frame fits
  in. Frames that miss a refresh show as repeats.

What to watch for if something breaks:
- **The game runs slowly or stalls while visible.** The browser is slowing `requestAnimationFrame`
  (power saving, a hidden or embedded view). The overlay's Display Hz shows it. Claude's preview
  pane gives about 16 Hz, so the game showed 16 FPS there with 4.5 ticks a frame (game speed
  correct).
- **Disconnects when the tab is in the background.** Check the `document.hidden` path.

## Step 3: stop re-sending GL state (2026-12-01)

### What the step 2 build showed

Report from Firefox, RTX 4090, 175 Hz monitor, in town with maximum settings:

- The game thread worked only **7.2 ms** a frame, yet frames took **28.5 ms**.
- The display ran at **35 Hz** (58 Hz at character select).

Firefox, like Chrome, runs WebGL in a separate GPU process. It holds back the page's next display
refresh until that process has worked through the previous frame's GL calls, so the GPU process
was the bottleneck. There were about 5,600 draws a frame, and before each one ptgfx re-sent
almost all of its state:

- a **brand-new vertex buffer** (`glBufferData`): a fresh buffer on the real GPU for every draw
- all **8 texture stages**: active unit, bind, and 4 filter/wrap settings, even unused stages and
  unchanged textures
- about **25 uniforms**, depth, cull, blend, colour mask and scissor
- all **11 vertex attributes** set up again

That came to roughly 80–100 GL calls a draw, about half a million a frame.

### Changes

- **GL state cache (`ptgfx_stats.h`).**
  - Every state-setting GL call in ptgfx drops itself when it would not change anything:
    `glEnable`/`glDisable` (depth test, cull, blend, scissor, polygon offset), `glDepthFunc`,
    `glDepthMask`, `glCullFace`, `glFrontFace`, `glBlendFunc`, `glColorMask`, `glScissor`,
    `glViewport`, `glUseProgram`, `glBindVertexArray`, `glBindBuffer(GL_ARRAY_BUFFER)`,
    `glBindFramebuffer`, `glActiveTexture`, `glBindTexture`.
  - `glTexParameteri` is cached per texture (`ptgfx_surface.cpp`).
  - Deleting a texture, buffer, vertex array, framebuffer or program forgets it, because GL ids
    are reused. A new context resets the cache (`PtGfx_InitGL`).
  - **Rule from now on:** every GL call in ptgfx must go through these wrappers. A direct call
    (or a GL call from outside ptgfx) would put the cache out of step, and state would silently
    be wrong.
- **Uniform cache (`PtDevice`).** Each of the device program's uniforms remembers the value last
  sent and is only sent when it changes (`U1i` / `U2f` / ... / `U1iv8` / `UMat3`, slots `UC_*`).
  Only the device sets these uniforms.
- **Only the stages the shader runs.** `ApplyState` binds textures and sets filters only for
  stages up to the first disabled one. Stages without a texture keep whatever is bound (the
  shader doesn't sample them, `uHasTex` 0).
  - That can leave a render target's own texture bound on a unit. WebGL refuses every draw into a
    target whose texture is bound anywhere (a feedback loop), so `PtGfx_BindRenderTarget` first
    unbinds the target's texture from units 0–9.
- **Vertex ring.** The device has its own vertex array and a 4 MB buffer (it grows if needed).
  - Each draw's vertices go after the last one's with `glBufferSubData`, starting on a whole
    vertex, and the draw starts there (`glDrawArrays(mode, ofs/stride, count)`).
  - A full ring starts over in fresh storage (`glBufferData(NULL)`), so the GPU never reads data
    being overwritten.
  - Attribute pointers are set only when the vertex format (FVF and stride) changes.
- **2D quads** (`PtGfx_Draw2DQuad`) set their vertex layout once instead of 16 disables and 4
  calls per quad.
- **Unchanged D3D state doesn't mark the device dirty.** `SetRenderState`, `SetTextureStageState`
  and `SetTexture` with the value already set return at once. The DirectX 5 states that write
  stage 0 still always apply.
  - Because re-setting a texture no longer marks the state dirty, `DrawPrimitive` checks whether a
    bound texture's pixels changed since its upload (`m_bDirty`), so it is still re-uploaded.
- **Overlay:** "repeats skipped" counts the GL calls dropped each frame (`PTP_GLSKIP`).

Login screen, before → after: texture binds 929 → 106 and program switches 118 → 4 a frame, with
about 2,300 calls a frame skipped. No GL errors or WebGL warnings, the picture is unchanged, and GPU
time is unchanged (4–7 ms). Not yet measured in the world (needs a login): build `1bc587e16848`.

What to watch for if something breaks:
- **A texture, colour or blend from the previous object shows on the next.** A state change
  slipped past the cache, i.e. some GL call that doesn't go through `ptgfx_stats.h`.
- **Something stops drawing when rendering into a texture** (filter effects). A feedback loop:
  see `PtGfx_BindRenderTarget`.
- **A texture that should update (minimap, text in the world) stays old.** See the `m_bDirty`
  check in `DrawPrimitive`.

### Result in Firefox (step 3 build)

| Screen | Display Hz | Game thread | Draws |
|---|---|---|---|
| Splash | 175 | sleeping | 1 |
| Login | **66** | 1.2 ms | 80 |

Round vs real-time shadows made no difference. So the limit is neither the game's work nor GL
calls any more: each frame takes about 15 ms somewhere after the game hands it over, whatever is
drawn.

## Step 4: branch-safe shader sampling, and finding the fixed cost (2026-12-01)

- The device fragment shader now samples only with explicit derivatives:
  - stage textures use `textureGrad` with the derivatives taken at the top of `main`
  - shadow taps use `textureGrad` with zero gradients (level 0, as before; the shadow maps have
    no mip levels)
- Why: `texture()` inside branches and loops needs implicit derivatives, and the Direct3D
  compiler behind ANGLE (Chrome and Firefox on Windows) can't branch around those samples, so it
  may run all of them for every pixel. The picture is identical.
- **`?oldshader`** in the page address compiles the old `texture()` version, for comparing GPU
  times (`PT_SAMPLE` / `PT_SHADOW` defines, set in `PtDevice::Init`).
- A/B at the login screen (Chrome, 2080 Ti, 1718×1232, preview pane): median GPU time 9.6 ms new
  vs 11.0 ms old, about 13% less. Absolute numbers in the preview pane are high and unsteady: at
  16 refreshes a second the GPU stays at idle clocks.
- **Main finding:** GPU time barely depends on the number of draws (19 draws cost about as much as
  75). Most of each frame's GPU time is a fixed cost tied to the picture's size.
- Suspects:
  - **The browser's presentation of a 3440×1440 canvas.** Firefox has a slow path that copies the
    whole picture through system memory every frame; at 3440×1440 that is about 20 MB a frame,
    roughly 15 ms.
  - Plain fill rate (full-screen passes, the shader's per-pixel cost).
- Next test, on the user's PC:
  - Resolution 2560×1080 vs 3440×1440 in Firefox (Display Hz should rise if it's size-bound).
  - The same spot in Chrome or Edge, where the overlay shows real GPU time.

### Results: Firefox vs Chrome (user's PC: RTX 4090, 175 Hz 3440×1440, login screen)

| Browser | Resolution | Display Hz | FPS | Game thread | GPU |
|---|---|---|---|---|---|
| Firefox | 3440×1440 | 67 | 65 | 0.2 ms | (not reported) |
| Firefox | 2560×1080 | 66 | 68 | 1.2 ms | |
| Firefox | 1920×1200 | 65 | 66 | 0.2 ms | |
| Firefox | 1024×768 | 66 | 65 | 0.2 ms | |
| Chrome | 3440×1440 | 120 | 80 | 0.2 ms | 2.9 ms |
| Chrome | 2560×1080 | 120 | 81 | 0.2 ms | 2.5 ms |
| Chrome | 1920×1200 | 120 | 80 | 0.2 ms | 2.5 ms |
| Chrome | 1024×768 | 120 | 78 | 0.2 ms | 0.8 ms |

- The picture's size doesn't matter, and the GPU is barely used (2.9 ms at 3440×1440).
- **Firefox:** about 66 refreshes a second whenever the game draws every frame, at any size, but
  175 Hz on the idle splash screen. Something in Firefox's path from WebGL to the screen limits it.
  This isn't the game's work.
- **Chrome:** 120 Hz (not the monitor's 175, still unexplained). The game shows about 80 FPS
  because it only has a new picture on its 70 ticks a second (0.9 ticks a frame, 41 refreshes a
  second repeat the last picture). That is exactly the cap that interpolation removes.

**`fpsfix\vsync.html`** is a game-free test page. It measures how often the browser lets a page
draw (requestAnimationFrame) when idle, when clearing a WebGL canvas, and when filling it with 20
full-screen quads, at three canvas sizes. It separates browser limits from the game's.

### Results of the game-free test page (`vsync.html`), user's PC

| Browser | Idle | WebGL clear | WebGL + 20 full-screen quads |
|---|---|---|---|
| Firefox 161 | 100 Hz (uneven) | **66 Hz** | **66 Hz** |
| Chrome 158 | **120 Hz** | **120 Hz** | **120 Hz** |

Both limits belong to the browsers, not the game:
- Firefox drops to 66 Hz for any page that draws WebGL, even one clearing an empty canvas. Even
  idle it doesn't follow the 175 Hz monitor.
- Chrome runs at 120 Hz whatever the page does. That's below the monitor's 175, but it meets the
  120 target.

## Step 5: smooth motion, drawing between game ticks (2026-12-01)

The game moves everything once per tick: `PlayMain`, a fixed 70 a second (`FPS_TIME` 14 ms),
which also keeps it in step with the server. Drawing more often than that showed the same picture
again (Chrome: 120 Hz display, about 80 FPS, 41 repeats a second).

Now, in the world (`GameMode` 2) with **Settings > Graphics > Smooth motion** on (default; page
`Module.ptOpts.smooth`):

- **Before each tick**, `PtLerp_Snapshot` records:
  - every character's `pX/pY/pZ`, `Angle.y`, `frame` and `MotionInfo` (`chrOtherPlayer[]` and
    the player)
  - the camera's `any`, `ViewAnx` and `ViewDist`
- **Every display refresh draws a frame**, even with no tick due. `PlayD3D` no longer returns
  early in the world.
- **The blend:** `t` = how far time has got from the last tick towards the next,
  `(now - (FrameSkipTimer - 14 ms)) / 14 ms`, kept within 0..1. `PtLerp_Apply(t)` places each
  character between its snapshot and its real state:
  - position: not blended if it moved 128+ units in one tick (a teleport or warp)
  - facing: the short way round
  - animation frame: frames count in 1/160 of a key frame, so blending them animates smoothly;
    only within the same motion and going forwards (a loop back or a new motion shows as it is)
- **The camera:** angles and distance are blended the same way (`PtLerp_Camera`), and its position
  follows the blended player. The globals stay untouched; the blended values only go into
  `GetMoveLocation` and `smPlayD3D`.
- **Real values come back** as soon as `PlayD3D` returns (`PtLerpGuard`, every return path). Game
  logic, the server, picking and saving never see blended positions. Mouse picking uses the drawn
  (blended) screen rectangles, at most one tick (14 ms) from the real ones.
- **Things the game steps once per drawn frame** still step only after a real tick
  (`g_PtExtraFrame` = a frame with no tick since the last one): texture animation
  (`IncTextureFrame`), camera follow (`TraceCameraMain` in `smPlayD3D`) and camera shake
  (`WaveCamera*`). Without this they would run 1.7× faster at 120 FPS.
- **The login screen is unchanged:** at most one frame per tick. Its intro animation steps once
  per drawn frame.
- **The cost:** everything is shown up to one tick (14 ms) late, the usual price of blending.

Not blended yet (still steps at 70 a second, so it may look less smooth than the characters):
spell effects and particles, items on the ground, HUD animations.

What to watch for if something breaks:
- **Something animates too fast with smooth motion on** (HUD blinking, an effect, water): it
  steps once per drawn frame and needs the same `g_PtExtraFrame` check.
- **Characters jitter or jump back:** the blend has the wrong ends. `t` comes from
  `FrameSkipTimer`, the snapshot is taken in the tick loop.
- **A character drawn in the wrong place for a moment** after a warp or map change: below the
  128-unit jump limit, so it was blended.
- **Compare with Settings > Smooth motion off,** which is exactly the step 4 behaviour.

Build `e262b5594d1e`. User's reports, in the world:

| Browser | FPS | Repeats | 1% / 0.1% low | Worst | Game thread | GPU |
|---|---|---|---|---|---|---|
| Chrome 158 (2560×1080, draw distance 110) | **120** | 0/s | 89 / 79 | 35 ms | 2.8 ms | 0.3 ms |
| Firefox 161 (1920×1200, draw distance 64) | 64 | 0/s | 57 / 38 | 27 ms | 4.4 ms | n/a |

- **Target met in Chrome:** a new picture on every one of its 120 refreshes, with the game thread
  at a third of the frame.
- **Firefox** stays at its own ~64 Hz WebGL limit.
- Chrome's own cap is 120 Hz on this PC (the monitor is 175 Hz).

### Still to do for 120+

- **Batching:** 5,600 draws a frame is still a lot of calls even without the extra state.
  Neighbouring draws with the same state can become one draw.
- **Drawing between game ticks** (interpolation), so frames above the game's 70 ticks a second
  show new pictures.

## The fpsfix test copy

`fpsfix\` is a copy of the live client, set up like the old `widetest\`:

- page files and `data_startup.pack` / `data_manifest.txt` copied from the root
- `data\` is a junction to the root's `data\` (no second copy of the 4 GB of game files)
- `config.js` uses `serverUrl: '/ws.ashx'`, so it plays on the live server through the root bridge

To update it after a build (run from `[project]\src`):

1. Copy `web\out\game.js`, `game.wasm` and `game.html` into `fpsfix\`, with `game.html` also
   copied as `index.html`.
2. Copy `web\perf.js` (and any other changed page script) into `fpsfix\`.
3. Write the build hash to `fpsfix\version.txt`: blake2b, 6 bytes, of `game.wasm`, as
   `make_site.py` does.

Builds so far: `db7dd1543e68` (overlay), `d78c8c3e6a16` (step 2: frames follow the display), `1bc587e16848` (step 3: GL state cache, vertex ring), `43e3b441d24d` (step 4: branch-safe sampling, `?oldshader`), `e262b5594d1e` (step 5: smooth motion), `c5df323f1c50` (black sky fix, below), `5e281243d2b8` (settings without a restart, below).

## Settings without a restart (build `5e281243d2b8`)

Image quality, Shadows (Round / Real-time), Invert camera and Admin mode now change while the game
runs. The restart prompt in Settings is gone, and the Admin mode button no longer reloads the page.
They travel with the other live settings in `Module.ptOpts` (`color16`, `shadows`,
`cameraInvert`, `admin`), and `Winmain.cpp PtWeb_ApplyOptions` applies them.

- **Image quality:** Standard and Max now differ only in colour depth. `hotuk.ini` sets no texture
  quality, so both always used full-size textures.
  - The game always starts at 32-bit: `settings.js` always writes `"ColorBPP" "32"`.
  - Standard's 16-bit colour is made when each texture is uploaded (`ptgfx_surface.cpp
    GetGLTexture`). Each colour is cut to the format the game picked in 16-bit mode: R5G6B5, or
    A4R4G4B4 for textures with alpha.
  - Before, the render target was 32-bit in both modes, so the picture matches the old Standard.
  - A switch bumps `g_PtColorGen`, and every texture is uploaded again on its next use.
    `PtSurface::NeedsUpload` decides when; render targets are left out.
  - Checked on the login screen: after switching to Standard, every uploaded pixel sat on a 16-bit
    level; at Max, 8% did, by chance.
- **Shadows:** `PtGfx_ShadowAllow`. The shadow programs and maps were always made at start-up.
  Turning shadows on again forgets the map meshes, so the loaded maps upload them again.
- **Invert camera:** sets `CameraInvRot`.
- **Admin mode:** sets `smConfig.DebugMode`, and `dwDebugBack` with it.
  - `dwDebugBack` is the game's tamper check: a `DebugMode` it did not set itself reports you as
    a hacker in `DrawGameState`.
  - Turned on in game, it asks the server for admin level 1 at once (`SendAdminMode`), as a login
    would.
  - The server has no "off" (`OnSever.cpp smTRANSCODE_ADMINMODE` ignores the value). After
    turning it off, the game's own admin features stop at once, but server commands keep working
    until the next login.
  - At start-up admin mode still comes from the hidden `hotuk.ini` line (`admin.js`).
- Not checked in the world (needs a login): real-time ↔ round shadows on a map, the camera
  direction, admin hotkeys and server commands after switching.

## Fix: black sky at Standard image quality

- **What you saw:** the sky was black at Standard image quality and fine at Max.
- **Cause:** at 16-bit colour, `HoSky::Create` opens `"Effect\\Sky\\test16.txt "`, with a
  trailing space. The 32-bit path opens `test32.txt`. Windows drops trailing spaces and dots
  from file names, so the original game found the file. The browser's file system did not,
  so no sky was loaded. This was not caused by the frame-rate work.
- **Fix:** `PtFs_Resolve` (`web\ptwin\src\ptwin_fs.cpp`) now drops trailing spaces and dots
  from every part of a path, the way Windows does. This also covers any other game path
  written that way.
