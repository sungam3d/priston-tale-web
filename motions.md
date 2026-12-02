# Character motions (weapon holds)

How the browser client picks a character's animation clip, and the fixes to it.

## How a clip is picked

Each class has a motion table, `data\char\tmABCD\M1Bip.in` … `M8Bip.in`:

| Table | Classes |
|---|---|
| M1 | Fighter, Knight, Mechanician |
| M2 | Archer, Atalanta |
| M3 | Magician |
| M4 | Pikeman, Rogue |
| M5 | Priestess (Priest/Prayer) |
| M6 | Assassin |
| M7 | Shaman |
| M8 | Martial Artist |

The tables are KPT text, added on 2026-11-12.

Each clip in a table has:
- a state: `정지동작` stand (field), `서있기동작` stand (town), `걷는동작` walk, `뛰는동작` run, and variants with suffixes like `1a`/`9b`;
- start and end frames in the class's `m?.smb`;
- `*착용무기`: the weapons the clip is for (item codes like `WP120`, or `없음` for bare hands);
- `*적용직업`: the classes the clip applies to;
- `*해당위치`: town or field.

`smCHAR::SetMotionFromCode` (`src\character.cpp`) works in two passes:
1. It takes the clips of the new state that list the weapon in hand.
2. It picks one of them at random. Several clips are idle variants of the same hold.

If no clip lists the weapon, the old code picked **any** clip of that state at random. That clip could be for a sword, a bow or a staff, so the hold changed on every move.

## 2026-12-02: a different weapon hold on every move

**Reported:** every time you move, the weapon is held differently (seen on a Priestess with a scythe).

**Cause 1 (the main one): the compiled tables were used, not the text.**

Next to each `M?Bip.in` is a compiled `M?Bip.inx` from the v3215 client (dated 2019). Its weapon lists hold that client's **item table positions**, not item codes. Our item table (`sItem`) has a different order and length, so in our game those numbers point at other items.

- The web build is meant to read the text. The `PT_WEB` comment in `fileread.cpp` says so.
- `smModelDecode` still asks `smFindFile` for the `.inx` first. `smFindFile` uses the `.inx` unless the text file is newer.
- In the browser, files not downloaded yet all get the same fixed date. Once the `.inx` has been fetched it is the newer file. So the `.inx` always won.
- Result: the held weapon matched the wrong clips, or none. Then a random clip played.

This is the client-side form of the "m1-8 files don't match the weapons" problem from the original game: the motion table and the item table come from different client versions.

The `.smb` animation files are not the cause. The KPT client's `m1/m4/m6/m7/m8.smb` and several `M?-motion?.smb` are the same size as ours and differ in only a few thousand bytes. The text tables are byte-identical to KPT's. The server does not choose animations.

**Fix:** `src\fileread.cpp`, `smModelDecode`. In the web build, the class motion tables (any file ending in `bip.in`) skip the `.inx` and are always read from text. `AddModelDecode` then resolves the weapon codes against our own item table.

**Cause 2: a few weapon/state combinations have no clip.** A scan of the tables against our weapon codes found these gaps:
- Archer, Atalanta and Assassin: running with 14 of the polearms (WP).
- Priestess: running with 14 axes (WA) and 16 hammers (WH).
- Magician: standing with 25 swords (WS).
- Shaman: walking with 11 swords (WS).
- Martial Artist: several weapons.
- WT140 is in no table.

M3 walk clip 3 lists 54 weapons. Only 52 fit, so WH128 and WH129 drop off.

**Fix:** `src\character.cpp`, `SetMotionFromCode`. When no clip of the state lists the weapon in hand, it now uses the clips of the **nearest weapon of the same kind**: same type (`sinITEM_MASK2`) and closest item number. The hold is then the same on every move. The random pick of any clip is only a last resort, for a weapon type the class has no clip for at all.

Unchanged: the Shaman's phantom (WN1) still falls back to the bare-hand clips, as before.

**Files changed:** `src\fileread.cpp`, `src\character.cpp`, plus `game.js`, `game.wasm` and `version.txt`. The server was not touched or restarted: animation is chosen by the client only. Live as build `b6a5aa950a1b`. The previous `game.js`, `game.wasm` and `version.txt` (`567f2c65033f`) are in `[project]\dist\server\backup\motions-2026-12-02`.

**Result:** the user confirmed in game that the weapon hold is fixed. The same evening, server.exe and game.wasm were rebuilt for a separate crash fix (see fields.md, "server crash on the dense new maps"). That rebuild also carries this change: game.wasm `0e0c3a30e5de`. In server.exe the change is inert.

## 2026-12-02: no attack with the newest ranged weapons

**Reported:** a Priestess with a Titoum Staff ran up to the monster and never attacked. Normal attacks and targeted (right-click) skills both failed. Vigor Ball worked, because it uses its own skill range.

**Cause:** this was item data, not the motion change. The newest ranged weapons had an empty range line (`*사정거리`) in their server item files (`GameServer\OpenItem`):
- staves WM136–139
- phantoms WN134–137
- bows WS136–139
- javelins WT135–138

These are the Degney, Titoum, Ibuki and Anima tiers. For a Priestess or Magician a staff attack is a ranged cast (`ShootingMode`, `character.cpp`), so the attack distance is the character's `Shooting_Range`. That is the sum of the equipped items' ranges, so here it was 0.

**Fix:**
- The 16 item files now have a range equal to the top of their family: staves and phantoms 240, bows and javelins 260. These values apply to newly made items. Backup: `dist\server\backup\ranges-2026-12-02\OpenItem`.
- Items already made carry their stats with them, including range 0. `sinbaram\sinInvenTory.cpp` now gives a ranged weapon (WM, WN, WS1 bow, WT) with range 0 its family's value when it adds up the character's range.
- Live: game.wasm `399714cfdec2`. The server was restarted at 21:03 to reload the item files.

**Test:** reload the page (Ctrl+F5) so the new `version.txt` loads. Then stand, walk and run with a scythe, a spear, an axe and a sword. The hold should not change between moves of the same kind.
