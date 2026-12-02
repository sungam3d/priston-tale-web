# Widescreen and a scalable UI

Notes on how widescreen works in the browser client, what was changed and why, and where to
look when something breaks. Latest work: 2026-12-01 (second attempt, plus round 2: 3D
fills the width, centred HUD, live resolution/UI size; see the end of this file).

## The problem

The game draws its HUD as fixed-size pixel images laid out for an 800x600 design. When the
game ran at a high resolution (say 1920x1080), every image stayed the same number of pixels,
so on a big monitor the HUD became a small strip in a large picture.

## Why the first attempt broke the chat box (2026-11-14)

The first attempt (commits `94060272`, `7ef7cea0`, `cbe68012`, plus uncommitted work) tried to
fix this inside the game code, one HUD piece at a time:

- It moved the left-docked HUD (skill bar, status, inventory, the chat bar) toward the
  centre with a new `dsARRAY_CENTER` flag and `dsCenterOffset_X` (sinMain.cpp, Drawsub.cpp).
- It then scaled HUD sprites up with `dsUiScale` in `DrawSprite` / `dsDrawTexImage`, and
  added a "HUD size" slider.

Both changed where things are **drawn** but not where the game **checks the mouse**. The game
tests clicks against the original 800x600 design positions. `dsMenuCursorPos` (Drawsub.cpp) is
its only cursor correction, and it only knows the original right/bottom offsets. So when the
art moved or grew, the clickable areas stayed behind: the chat box and HUD buttons no longer
lined up with what was on screen. Fixing that properly would mean finding and changing every
hit-test in sinbaram/, TJBOY/, HoBaram/ and others: hundreds of places.

The uncommitted part of that attempt is kept as a patch in
`[project]\widescreen_attempt1_uncommitted.patch` (not applied).

## The approach now: scale the whole picture on the GPU

The game is left alone. It runs at a modest **game size**, and the renderer draws that whole
picture at a bigger **GPU size**:

```
                game size (hotuk.ini *SCREENSIZE)      GPU size (Module.ptRenderSize)
                e.g. 1366 x 768                         e.g. 1920 x 1080 (your monitor)
game code  ->   layout, HUD, menus, mouse, 3D math  ->  ptgfx draws every triangle, sprite
                all in game-size pixels                 and blit x1.40 onto a 1920x1080 target
```

- Game logic, HUD layout and mouse coordinates are all in game-size pixels, exactly as the game
  was written. So **nothing can come out of line with its click area**, because nothing in the
  game moves.
- The game size has the monitor's shape (16:9, 21:9, ...), so it is widescreen. The game's own
  original HUD anchoring handles wide sizes: right-docked windows stay at the right edge,
  bottom-docked pieces stay at the bottom, the chat stays bottom-left.
- The GPU size is the monitor's real pixel count, so 3D, text and edges are drawn sharp.
  They are not blown up from a small image.
- The HUD covers the same share of the screen at any resolution. "UI size" picks how big that
  share is.

### How the sizes are picked (Settings > Display)

| Setting | Meaning | Where it goes |
|---|---|---|
| Resolution | GPU size. **Auto** = this monitor (screen size x devicePixelRatio, capped at 4K pixels) | `Module.ptRenderSize = {w,h}` |
| UI size | Game height: Largest 600, Large 720, **Normal 768**, Small 900, Smaller 1080, Native = no scaling | `hotuk.ini *SCREENSIZE` |
| Scaling | How the canvas fits the browser window (Fit / Fill / Stretch / Integer) | display.js, CSS only |

Game width = GPU width x (game height / GPU height), rounded to even, never below 800x600 and
never above the GPU size. Example: Auto on a 2560x1440 monitor with Normal gives a game size
of 1366x768, drawn at 2560x1440 (x1.875). Resolution and UI size need a restart.
The log under the game prints `[web] game size WxH, drawn at WxH` at start-up, and
`Module.ptRenderActual` in the console shows what the engine actually used.

## Changes, file by file

### Game code: back to the original HUD behaviour

| File | Change | Why |
|---|---|---|
| `Drawsub.cpp`, `drawsub.h` | Restored to `7bc9618e` (removed `dsARRAY_CENTER`, `dsCenterOffset_X`, `dsUiScale`, the 1280 "safe area") | Drawing offsets must equal what `dsMenuCursorPos` subtracts from the mouse. The original `WinSizeX-800` / `WinSizeY-600` is the only pair that matches it |
| `sinbaram/sinMain.cpp` | Restored (`dsARRAY_BOTTOM` again, no `dsARRAY_CENTER`) | Same: the left HUD has no X cursor correction, so it must not move in X |
| `sinbaram/sinSubMain.cpp` | Restored (`DrawSprite` 1:1 BltFast again) | Scaled sprites had unscaled click areas |
| `playsub.cpp` | Minimap restored to `656+(WinSizeX-800)`, `426+(WinSizeY-600)` | Draw and click code use the same formula again |
| `Winmain.cpp` | Restored to `8066f07f`: keeps `viewdistZ = WinSizeY*800/600`, drops the HUD offsets and `PtUiScaleUser` | `viewdistZ` keeps floating name/HP labels on their targets at a non-4:3 shape. It is projection math, not HUD, and it is equal to the old value at 4:3 |
| `sinbaram/sinInterFace.cpp` | The bottom bar's extension tiles (`lpGrowInterMiddle`) now fill any width | The original only filled 1024/1280/1600 wide (`sinWinSizeX` table), leaving a gap at e.g. 1366. The new formula gives the same pixels at those three widths |

### Renderer (`[project]\src\ptgfx\`): the render scale

| File | Change |
|---|---|
| `ptgfx_internal.h` | `PtSurface::m_PhysW/m_PhysH` (GPU size) with `PhysW()/PhysH()/ScaleX()/ScaleY()/IsScaled()`; `g_PtGL.pBound` (FBO bound now); hi-res text layer fields (`pHiText`, `HiW/HiH`, `HiSX/HiSY`, `HiTex`, `HiDirty`); `PtGfx_Scissor`, `PtGfx_GetRenderSize`; `PTGL_SHARP_GLSL` |
| `ptgfx_surface.cpp` | The **first back buffer at the display size** gets a GPU size from `PtGfx_GetRenderSize` (web: `Module.ptRenderSize`, clamped to 0.5x..4x and the GPU limits) and resizes the page canvas to it. FBO colour and depth storage use the GPU size. `BindRenderTarget` sets the GPU-size viewport. `Draw2DQuad` takes `dst` in game pixels (uScreen = the bound target's game size). Colour-fill scissors are scaled. `ReadBackFromGPU` (Lock/GetDC) samples the GPU copy down to game size. `Present` scales the source rectangle and window size. Keyed textures get their transparent pixels' colour bled from neighbours (only when scaled) so filtering doesn't add dark fringes. The text overlay is split: GDI drawing still goes to the game-size overlay, and text goes to a GPU-size layer drawn on top (`DrawOverlayLayer`) |
| `ptgfx_device.cpp` | Vertex shader: the D3D to GL half-pixel offset is half a **GPU** pixel (`uHalfPix = 0.5/scale`; 0.5 when not scaled, so identical to before). Viewport and Clear scissors go through `PtGfx_Scissor`. Texture sampling: when scaled, stages the game set to point filtering use **sharp-bilinear** (crisp texels, one-pixel smooth edges, no uneven pixel widths at x1.4). Linear-filtered flat 2D (z 0, rhw 1) drawn at about 1:1 game pixels uses it too. 3D world textures with linear filtering are untouched |
| `ptgfx_text.cpp` | Text drawn on the back buffer's DC is rasterized with the same font scaled by the GPU scale, into the GPU-size layer. Layout (advances, line height, wrapping, measuring) still uses the game-size font, so text fits exactly where it did; only the glyph shapes are sharper |
| `ptgfx_weather.cpp` | Its two scissors use `PtGfx_Scissor` |

The mouse needs no change. SDL (Emscripten port, `SDL_emscriptenevents.c`) maps mouse
positions from the canvas's CSS size to the **SDL window size**. The window is created at the
game size (`ptplatform.cpp`, `PtPlat_Attach`) and only the canvas's backing store is enlarged,
so the game keeps getting game-size mouse coordinates. The window isn't resizable or
HIGHDPI, so SDL's resize handler never resets the canvas.

When `Module.ptRenderSize` is missing (or UI size is Native), every surface has
`PhysW()==Width()` and every code path above is exactly the old one.

### Page scripts (`[project]\src\web\`, copied into the site folder)

| File | Change |
|---|---|
| `settings.js` | Resolution now means GPU size. Auto = monitor pixels instead of a fixed 1024x768. New **UI size** control (`uiLines`, default 768). `gameSize()` works out the game size. The hotuk.ini patch writes the game size and sets `Module.ptRenderSize`. The "experimental" warnings were removed |
| `display.js` | Default scaling is **Fit** (was Fill). Fill crops the top/bottom of a differently shaped window, which hid the bottom HUD and chat. A mode saved under the old default is reset once (`pt-display` `v: 2`) |

## Known limits / things to watch

- **Lines and points** (`D3DPT_LINELIST`, `POINTLIST`) are 1 GPU pixel wide, so they are thinner
  when scaled. None are known in the HUD.
- **GDI drawing other than text** on the back buffer (boxes, `BitBlt` of bitmaps onto the DC,
  e.g. playsub.cpp's bitmap buttons) is still drawn at game size and scaled up (sharp-bilinear).
- Inside one GetDC/ReleaseDC, text is now always on top of GDI shapes drawn in the same
  session (the hi-res layer is drawn after the game-size overlay). If something drawn with GDI
  is meant to cover text drawn earlier in the same DC session, it won't.
- `Lock` / `GetDC` on the back buffer read back the GPU copy (bigger) and down-sample. This is
  slower at 4K, but the game rarely does it.
- The bottom HUD is centred (round 2). Right-docked windows and the minimap stay at the
  right edge. Any other HUD move must be a **draw offset plus the same cursor offset in
  `dsMenuCursorPos`**, never draw-only (see "first attempt" above).
- The intro/login screens are laid out by the game around `WinSizeX/2`, `WinSizeY/2`, so
  they centre on any shape. At 1366x768 the intro's 3D shows in a centred box with black
  around it. That is the game's own intro framing: it looks the same with UI size Native
  (no scaling), so the render scale doesn't cause it.
- `smLib3d\FilterEffect.cpp` (a full-screen effect that renders the scene into a 1024x1024
  texture) turns itself off when the game size is wider or taller than 1024. That is
  original behaviour, the same as the original game at 1280x1024. When it is on (game size
  1024x768 or smaller) the scene goes through that 1024 texture, so it isn't drawn at the
  full GPU resolution.

## Where to look when something breaks

| Symptom | Look at |
|---|---|
| Click lands beside a button | A draw offset without a matching cursor offset (`dsGetDrawOffset` / `dsMenuCursorPos`, `pCursorPos`). The renderer never moves anything in game coordinates |
| Whole picture offset or partly black | `PtGfx_Present` scaling, `PtGfx_BindRenderTarget` viewport, canvas size (`Module.ptRenderActual`) |
| Something clipped or cut in a band | A `glScissor` that doesn't go through `PtGfx_Scissor` |
| Sprites blurry or blocky | `uSharp` / `PTGL_SHARP_GLSL` (device and 2D shaders), the stage's filter in `ApplyState` |
| Dark outline on cut-out sprites | Keyed-pixel colour bleed in `PtSurface::GetGLTexture` |
| Text misplaced or doubled | `ptgfx_text.cpp` `DrawRun` hi-res branch, `HiDirty` handling in `PtSurface::ReleaseDC` |
| Back to the old behaviour for a test | Settings > UI size > Native (no scaling), or in the console before start: `Module.ptRenderSize = null` |
| 3D cut off at the sides | `SM_CLIPW` / `g_smClipWidthMul` in `smLib3d\smRend3d.cpp` (set by `SetDxProjection`) |
| Lines between tiled 2D images | The `v2D` half-texel clamp in the device fragment shader (`ptgfx_device.cpp`) |
| Shadows end early or look wrong far away | Far map: `FarHalfSize`, `BuildMap`'s far pass (`ptgfx_shadow.cpp`), `uSFarK/uSFarO` in `ApplyShadow` and `sunLight()` (`ptgfx_device.cpp`) |
| A centred-HUD piece is off from its click area | `dsHudShiftFor` (draw) vs the `Mode==1 \|\| Mode==2` line in `dsMenuCursorPos` (mouse), both in `Drawsub.cpp` |
| Something wrong only after changing size live | `PtWeb_PollDisplay` (Winmain.cpp): a size the game worked out at start-up that it doesn't redo yet |

## What was tested (2026-12-01)

On a local copy of the site (scratch folder, `web\serve.py`, offline config, so nothing
reached the live server), in the desktop app's browser:

- Resolution 1920x1080, UI size Normal: the engine reported `back 1366x768 (GPU 1920x1080)`,
  canvas 1920x1080, GL error 0x0. The intro and login screen fill the canvas correctly.
- Also checked: the default Auto on that screen (1718x1232, game size 1072x768) and Native
  1366x768 (unscaled, for comparison).
- Mouse: a click at a known screen point arrived at the exact game coordinate (675,513, on
  the password box). The game's cursor follows the mouse. Clicking the ID/password boxes
  moves the focus, and typed text shows in the boxes.
- **Not tested yet: in-game (HUD, chat box, inventory, minimap).** Logging in needs the live
  world server: the in-browser offline server didn't start (that mode looks stale), and a side
  server needs a server.exe built with another port. The game code used in-game is the
  original HUD code, and the render scale doesn't change any game coordinates.

Testing tip: the browser automation's clicks are down/up within a millisecond. The game
reads `MouseButton[0]` once per frame, so such clicks are often missed. That is not a bug:
a real click is held ~100 ms. A script that holds the button ~150 ms works.

## Build / deploy used

- Browser client: `python web\build_web.py --release` from a bracket-free junction to
  `[project]\src` (`C:\PristonBuild` was broken on 2026-12-01, so a scratch junction was used).
  The build doesn't track headers, so objects depending on `ptgfx_internal.h`, `drawsub.h` and
  `sinMain.h` were deleted first.
- Deployed only to `widetest\` (`game.js`, `game.wasm`, `settings.js`, `display.js`,
  `version.txt` = `896e14da8027`). The live root site is untouched. The files widetest had
  before (the first attempt's build) are in `[project]\widescreen_attempt1_widetest_backup\`.
- Nothing is committed to git yet.

## Round 2 (2026-12-01): 3D fills the width, centred HUD, live resolution / UI size

The user tested round 1 on widetest and reported that it works normally. They then asked for
three changes: the 3D showed at 4:3 with black bars at the sides on a wide (21:9) screen, the
HUD should be centred, and resolution / UI size should change without a restart.

### 1. 3D fills the whole width

**Cause.** `DxProjectionWork` (smRend3d.cpp) projects with an aspect-correct
`s_DxProjection_w = h / (SizeX/SizeY)`, so a wider screen shows more to the sides. But every
triangle is first clipped against fixed side planes, `abs(x) << SMSHIFT_PERSPECTIVE_WIDTH`
(|x/z| <= 0.5), which is exactly the screen edge at 4:3. At 16:9 only ~75% of the width
survived and at 21:9 only ~56%, leaving a centred box with black bars. Round 1's render scale
had nothing to do with it: Native showed the same.

**Fix.** `SM_CLIPW(v)` replaces the shift in the three per-vertex clip tests and in
`AddRendVertex_ClipLeft/ClipRight`. It multiplies by `g_smClipWidthMul` = (4/3)/aspect x 0.98
(fixed point, `fONE` = 1.0), which `SetDxProjection` sets. At 4:3 or narrower the value is
exactly `fONE`, so nothing changes there. The 2% spare and rounding down make the planes land
just outside the screen edge, never inside. The vertical clip (`SMMULT_PERSPECTIVE_HEIGHT`)
is unchanged. The intro still has its cinematic top/bottom bands
(`RENDCLIP_WIDE_MULT_PERSPECTIVE_HEIGHT`); in game the default value already matches the
projection.

Verified locally at 2560x1080 (game 1820x768): the intro's 3D reaches both side edges.

### 2. Centred bottom HUD

The bottom HUD is one 800-wide design: chat window (x 0-305, drawn by `cCharStatus`),
HP/stamina/mana bars and the two skill orbs (around x 300-480, so the orbs sit at the
design's middle, x 400), skill bar, and the inventory/status/skill panels (full 800 wide,
sliding up). On a game wider than 800, the whole design is now moved right by
`dsHudCenterX()` = (WinSizeX-800)/2, so the orbs and bars are always in the middle of the
screen with the chat box attached to their left.

The rule that keeps clicks right: the shift is added in exactly the places the original
**Y** offset already works for both drawing and mouse.

- Mouse: `dsMenuCursorPos` already subtracts `WinSizeY-600` from the cursor in its "bottom
  area" branch (cursor below screen y 400, outside the right-docked windows). That branch now
  also subtracts `dsHudCenterX()`, for Mode 1 (`sinMain`, the HUD logic) and Mode 2
  (`StopCharMotion`, "is the mouse over the HUD?"). Modes 3/4 are the right-docked party
  menu and are unchanged.
- Drawing: `dsGetDrawOffset` and `dsTextLineOut` add `dsHudShift_X` to pieces drawn with
  `dsARRAY_BOTTOM` (not `dsARRAY_RIGHT`) whose final screen y is below 400, the same
  region. `dsHudShift_X` is set only around `sinDraw()` in Winmain.cpp. It is 0 everywhere
  else, so other drawing is untouched.
- Every chat piece goes through those two functions: the window art, text
  (`DisplayChatMessage2`), input line and scroll bar (`ChatBarSet` takes positions from
  `dsGetDrawOffset`, and `ChatBar_LButtonDown` tests in screen coordinates). So the chat
  moves as one block.
- The bar's extension pieces (`lpGrowInter*`, drawn with the 777 "no offset" flag) start at
  `800 + dsHudShift_X` and still fill to the right edge. Left of the centred HUD, the 3D
  shows through.
- Buff icons at the top (`SkillBarDraw`, y 10) are above y 400 and stay where they were.

**Not yet tested in game:** HUD clicks after centring, especially the inventory/status/skill
panels and dragging items, because testing here can't log in. If a click is off, compare
`dsHudShiftFor` with the cursor branch, as above.

### 3. Resolution and UI size change live

Settings now push `Module.ptDisplayReq = { v, gw, gh, pw, ph }` when Resolution or UI size
changes. `PtWeb_PollDisplay` (Winmain.cpp, run each frame from `PlayD3D`, between frames)
applies it.

- GPU size only: `PtGfx_ResizeBackBuffer` remakes the back buffer's GL storage and the
  canvas at the new size. The game doesn't notice.
- Game size too, which redoes everything the game worked out from its size at start-up:
  - `WinSizeX/Y`, `smConfig.ScreenSize`, `smScreenWidth/Height` and `D3DRect`.
  - The window: ptwin `SetWindowPos` plus `SDL_SetWindowSize` (`PtPlat_SetGameWindowSize`).
    The SDL window size is what the mouse is mapped to.
  - The back buffer, which keeps the same `PtSurface` object (the game holds `lpDDSBack`)
    with a new description, CPU copy and GL storage.
  - The D3D viewport (`SetViewport2`), `SetDxProjection` (which also resets the side clip
    above), `MidX/MidY` and `viewdistZ`.
  - The login screen's layout (`HoOpening::Relayout`), the character select's
    `m_ScreenHalf` (`HoLogin::Relayout`), and the screen-centred restart / skill-master
    boxes (`sinRelayoutForScreen`).
  - If the new size is wider or taller than 1024, the 1024x1024 filter-effect target is
    released (`ReleaseNewRenderTarget`), as the game would have done at start-up.
- At start-up the sizes still come from the hotuk.ini patch, so a reload gives the same result.
- Image quality, shadows and camera invert still need a restart.

Verified locally on the login screen:
- 2560x1080/Normal → 1920x1080/Largest → back: the game size became 1820x768 → 1068x600 →
  1820x768 with no reload.
- The canvas was resized, the login box re-centred each time, the game's cursor tracked the
  mouse exactly, and the GL error was 0.

Known limits of the live change:
- Textures uploaded before scaling was first turned on don't get the colour-key edge
  bleed (see round 1), so cut-out sprites can show a faint dark edge until the next reload.
  This only applies when switching from Native to a scaled size.
- Anything else the game computes from its size once (e.g. Bellatra/SOD's `haStartPosiX`,
  the help windows' clip box) keeps the old value until a reload.

### Files changed in round 2

`smLib3d\smRend3d.cpp`, `Drawsub.cpp`, `Winmain.cpp`, `sinbaram\sinInterFace.cpp`,
`HoBaram\HoOpening.cpp/.h`, `HoBaram\HoLogin.cpp/.h`, `HoBaram\HoLinkHeader.cpp`,
`ptgfx\ptgfx.h`, `ptgfx\ptgfx_surface.cpp`, `ptplatform\ptplatform.cpp/.h`,
`web\settings.js`.

Deployed to widetest as version `2ba6f4667dce`. The round 1 build you tested is in
`[project]\widescreen_round1_widetest_backup\`.

## Round 3 (2026-12-01): login tile seams, shadows to the draw distance

The user confirmed round 2 works: widescreen, full-width 3D, centred HUD and live switching.
Two issues remained.

### 1. Thin lines between the login screen's tiles

**Cause.** The login art is several 256x256 images drawn side by side, each a flat 2D quad
showing its texture's full 0..1 range. When the picture is scaled up, sharp-bilinear
sampling blends across a texel edge for one screen pixel. At a tile's own edge, the
neighbouring texel is the other side of the same texture: D3D's default address mode is
WRAP. Often that side is transparent, so a faint see-through line appeared at every tile
join. This only happens when scaled; at 1:1 sampling is plain nearest.

**Fix** (`ptgfx_device.cpp` fragment shader). For flat 2D (`v2D`) whose coordinates are
within the texture's 0..1, the sample position is clamped to half a texel inside the texture,
so filtering never reaches across the wrap. Repeating textures (coordinates outside 0..1)
and the 3D world are untouched.

Verified locally at 1920x1080 (game 1366x768), looking at the canvas 1:1: the logo and the
ID/password box tiles join with no lines.

### 2. Shadows end before the draw distance

**Cause.** The shadow map covers one fixed square of +-1000 world units around the player
(`PTSHADOW_HALF_SIZE`), fading out over its last 1/12. The draw distance is 38 cells by
default, 2432 units, and up to 7040 units. Shadows therefore faded in only about 15 cells
from the player, which the wider view made obvious.

**Fix: a second, far shadow map** (`ptgfx_shadow.cpp`, `ptgfx_device.cpp`,
`ptgfx_internal.h`). Making the one map bigger would have blurred the shadows near the
player by 2.4x or more.
- `FarDepthTex`/`FarFBO` on texture unit 9 (`PTSHADOW_FAR_TEX_UNIT`), with
  `FarSize` = the near map's size kept to 2048..4096. At Ultra the near map alone is
  256 MB; the far one is at most 64 MB.
- Its square's half size is the draw distance: `Module.ptOpts.view` cells x 64 + 256,
  clamped 1500..8000 (`FarHalfSize`, read every frame, so the Draw distance slider moves
  it live). Its depth range is `PTSHADOW_DEPTH + FarHalf`, and its centre is snapped to
  its own texel grid (`SnapCentreTo`), as the near one is, so edges don't crawl.
- `BuildMap` draws the same casters (characters, last frame's map objects, map meshes
  within `FarHalf*1.5+1000`) into it after the near map. `DrawList` and `DrawMeshes` now take
  the map's centre and axes as parameters.
- Receiving: the vertex shader derives the far map coordinates from the near ones
  (`vShadow2 = near * uSFarK + uSFarO`; the two maps differ only in scale and centre).
  `sunLight()` uses the near map where it covers, blends into the far map across the near
  map's fade band, and the far map fades out only at the draw distance.
- Without a far map (allocation failed), shadows end at the near map's edge as before. A
  1x1 comparison texture keeps the sampler valid.

Verified locally:
- The far map is allocated ("shadows: far map 4096x4096") and both shaders compile.
- `?shadowtest` renders with "map ready" and GL error 0, with no stray darkening.
- **Not verified in game** (can't log in here): how the far shadows look across the
  distance, and the blend at about 15 cells.

Cost: one more depth pass per frame, with more map geometry when the draw distance is
long. If it's too slow on weak GPUs, a page setting could switch the far map off.

### Files changed in round 3

`ptgfx\ptgfx_device.cpp`, `ptgfx\ptgfx_shadow.cpp`, `ptgfx\ptgfx_internal.h`.

Deployed to widetest as version `bae437edb605`. The round 2 build is in
`[project]\widescreen_round2_widetest_backup\`.

## Round 4 (2026-12-01): item tooltips and UI size Largest

The user tested UI sizes in game (fpsfix, 3440x1440) and reported:
- **Largest:** items didn't line up with the inventory, and item info boxes were broken.
- **Large and Normal:** the HUD was fine, but item info boxes were drawn in two pieces, the
  top part away from the rest.
- **Small and Smaller:** fine, apart from a robe whose aging bar ran off the screen as a long
  line.

### 1. Info boxes split in two (Large, Normal, Largest)

**Cause.** The centred HUD's X shift (round 2) is decided per piece by its own screen y
(`dsHudShiftFor`, y 400 and below), matching the mouse side. An item or skill info box is drawn
as a grid of 16x16 tiles plus one text line each, from its top (possibly high on the screen)
down to the item. Tiles and lines above y 400 stayed at the 800-wide design's position, and
those below moved right with the HUD.

**Fix.** `dsHudForce` / `dsHudForceScope` (`drawsub.h`, `Drawsub.cpp`): while it is alive,
every `dsARRAY_BOTTOM` piece gets the shift whatever its height. It is used for the item info
box (`sinItem.cpp`, `cITEM::Draw` box and `DrawItemText`) and the skill info box
(`sinInterFace.cpp` box, `sinSkill.cpp` text). `dsARRAY_TOP` boxes (shop items, flag 1) and
right-docked pieces are unaffected. Info boxes take no clicks, so there is no mouse side to match.

### 2. Items not lined up at Largest

**Cause.** The open inventory's background is drawn at design y 600-256+56 = 400. At Largest the
game is 600 tall, so the original Y offset is 0 and the background sits at screen y 400 exactly.
The rule was `> 400`, so the background stayed unshifted while the items in it (y > 400)
moved right.

**Fix.** Drawing now shifts from y 400 (`>= 400`). The mouse side keeps `> 400`: the original
`dsMenuCursorPos` already turns clicks between y 400 and 420 into "nothing", so the two still
agree on everything clickable.

### 3. Aging bar running off the screen

**Cause.** The bar is `DrawSprite(..., AgingGage, 0, 0, AgingBarLenght, 4)` with
length = 125 x count / needed. On an item whose count is past its target (this robe), the
source rectangle is wider than the image. DirectDraw refuses such a `BltFast`
(`DDERR_INVALIDRECT`), so the original game drew nothing. The browser renderer stretched the
texture's last column across the screen instead.

**Fix.** Both sides:
- `sinItem.cpp` keeps the length to 0..125, so it shows as a full bar.
- `PtSurface::BltFast` clips a source rectangle to the image. A 1:1 blit never stretches now,
  for any sprite.

### Files changed in round 4

`drawsub.h`, `Drawsub.cpp`, `sinbaram\sinItem.cpp`, `sinbaram\sinSkill.cpp`,
`sinbaram\sinInterFace.cpp`, `ptgfx\ptgfx_surface.cpp`.

Deployed to fpsfix as build `b84bc91c1e05`. Checked: the build starts and the login screen
draws with GL error 0. **Not checked in game** (needs a login): the tooltips at every UI size,
and the inventory at Largest.

## Round 5 (2026-12-02): lines between text box / window tiles, NPC portrait

The user reported thin lines between the tiles of text boxes and windows (since the widescreen
work) and NPC portraits drawn outside their frame.

### 1. Lines between tiles

**Cause.** Round 3 keeps scaled (sharp-bilinear) sampling half a texel inside the *whole*
texture. Many window pieces are only *part* of a texture: a piece cut from a bigger image, or an
image padded up to a power-of-two size. At the edge of such a piece, filtering still blended the
texels next to it (another piece, or the transparent padding): a thin line at every join. Only when
scaled; at 1:1 sampling is plain nearest.

**Fix.**
- `ptgfx_device.cpp`: for one flat 2D quad (z 0, rhw 1, at most 6 vertices), `DrawPrimitive`
  works out the quad's texture range for stage 0 and sends it as `uUVBox`; the fragment shader keeps
  the sample half a texel inside that range too (only stage 0, only flat 2D within 0..1, only when
  scaled). Other draws send an empty box and behave as before.
- `ptgfx_surface.cpp` (`PtGfx_Draw2DQuad`, the DirectDraw Blt/BltFast path the clan menus use):
  `uBox` = the blit's source rectangle, same clamp.

### 2. NPC portrait outside its frame

Not fixed yet. `DrawEachPlayer` (playmain.cpp) draws the frame with `dsDrawTexImage` and the model
with the engine's own clip planes narrowed for the frame (`SMSHIFT_PERSPECTIVE_WIDTH` x3/x4,
`SMMULT_PERSPECTIVE_HEIGHT` x2/x6). Checked and fine on paper: the projection is centred on
`MidX`/`MidY`, `SetDxProjection` gets `WinSizeX/WinSizeY` (the same size the frame uses), the HUD
draw offsets are 0 there, character drawing has all clip planes on, and `SM_CLIPW` still uses the
portrait's shift. By those numbers the clip box is inside the frame. It needs a look in game.

### Files changed in round 5

`ptgfx\ptgfx_device.cpp`, `ptgfx\ptgfx_surface.cpp`, `ptgfx\ptgfx_internal.h` (`u2D_Box`).
Deployed live with the clan fixes as build `9039c7c45f2e` (root and fpsfix). **Not checked in game.**
