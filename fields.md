# Fields (maps) and monster spawns

Notes on the maps (fields) of online.priston.world: which ones the game has, which were added and how,
and where their monsters come from. Add every change to a field or its spawns here, with the reason.

## How fields work here (short)

- **Field list:** `[project]\src\field.cpp`, `InitField()`. A field's number is its place in that list
  (`/field <number>` warps there). The same list is built into **both** `server.exe` and `game.wasm`, so
  a new field needs both rebuilt.
- **Stage (map) files:** `data\Field\<folder>\<name>.smd` for the browser, and a copy of the stage
  `.smd` in `[project]\dist\server\Field\<folder>\` for the server (it needs the ground for monsters).
- **Server spawn files** in `[project]\dist\server\GameServer\Field\`, named after the stage
  (`<name>.ase.<ext>`):
  - `.spm` monster list (text, Korean keywords, cp949): `*최대동시출현수` max monsters on the map,
    `*출현간격` spawn interval, `*출현수` monsters per spawn, `*출연자 "name" weight` a monster and how often
    it comes, `*출연자두목 "boss" "minion" count hours...` a boss, the monsters that come with it and the
    game hours it appears.
  - `.spp` spawn points: 200 records of 3 ints (state, x, z). GMs can add/remove points in game, which
    rewrites the file, so scripts here never overwrite an existing `.spp`.
  - `.spc` NPCs (none for the new maps).
- **Monsters:** one `.inf` per monster in `GameServer\Monster\` (Korean keywords, cp949). The `*이름` name
  is what `.spm` files use. `*모양파일` points at the model in `char\monster\<folder>\` (the game reads the
  `.inx` next to it); the model has to be in both `data\char\monster\` and the server's `char\monster\`.
  The server loads every `*.inf` in the folder itself (not subfolders: `removed\` holds retired ones).
- **Position:** every map has its own place in one big world. Two maps must not overlap, because the
  server picks the map at a position by asking each stage for ground there (`FindStageField`). A map can
  be moved by a multiple of 16384 units (the collision grid wraps there), see `web\port_old_maps.py`.

## Change log

### 2026-12-08: ten Laxe Lore maps, whole (fields 84-93, LIVE 2026-12-08 07:19)

Source: the Laxe Lore client (Gamebryo NIFs), converted by `web\port_laxe_maps.py` (readers `web\llnif.py`,
`web\lltex.py`). Each map is one stage, not split into pieces.

- **Engine:** stage files are now "SMD Stage data Ver 0.80", with 32-bit vertex numbers in faces
  (`smSTAGE_FACE.Vertex` is DWORD). The old 65,535-vertex limit per stage is gone. Ver 0.72 files still load
  (widened on load), and `SaveFile` writes 0.80. This is in both server.exe and game.wasm.
- **Place:** x 196608, z from -163840 in steps of 32768 (one slot per map, in field order); no overlap with
  other maps.
- **Client stage** (`data\Field\LL\<name>\<name>.smd`): terrain, all placed props, decoration (grass/flowers)
  thinned to fit about 700k faces, and a water plane where the map has one. The textures are LL's own, as tga.
- **Server stage** (`dist\server\Field\LL\...`): terrain faces only, to keep server.exe's memory low.
- Minimaps `Field\map\LL_<name>.tga`, titles `Field\Title\LL_<name>t.tga` (`web\make_ll_titles.ps1`).
- Fields: `web\gen_ll_fields.py` writes the block in `field.cpp` from the converter's report.
- Not done: monsters, NPCs, warp gates (use `/field 84`...), LL lightmaps, animated water.
- Live 2026-12-08 07:19 at the user's "deploy to live": server.exe, game.wasm `8426f114f2dc`, both manifests. Backup: `dist\server\backup\ll-maps-2026-12-08` (old server.exe, game.js/wasm, version.txt, data_manifest.txt).

### 2026-12-02 (evening): server crash on the dense new maps

server.exe crashed twice after the new fields went live. The watchdog restarted it at 20:15 and at 20:37.

The dump shows the crash in `smSTAGE3D::CheckNextMove` (`smLib3d\smStage3d.cpp`), on the path that moves monsters. That function asks `MakeAreaFaceList` for the map faces near the character. The faces went into a fixed list of 1000 entries (`SMSFACE_MAX`), and nothing checked the size. The newer maps are far more detailed than the old ones, so a 2×2-cell area can hold more than 1000 faces. The list then ran past its end, and entry 1000 was a garbage pointer.

**Fix:** the list now holds 16384 entries, and filling it stops at the end instead of overrunning. This is in both server.exe and game.wasm, since the browser client runs the same code when the player walks.

- Live: server.exe (restarted 20:44 via server_stop.bat / server_start.bat), and game.wasm build `0e0c3a30e5de`.
- Backup: `dist\server\backup\facelist-2026-12-02` holds the old server.exe, game.js, game.wasm, version.txt and the crash dump.

### 2026-12-02: seven maps from the newer client (fields 77-83)

Source: the Field folder of the KPT 3.39.1 test client
(`Downloads\KPT-PristonTale(Test)-v3.39.1-2026-10-31\PristonTale(Test)`). Its stage files have the same
format as ours (SMD Stage 0.72, models SMD 0.62). Compared with `data\Field`, it has seven maps this game
didn't have. Monsters and bosses per map are from <https://pristonworld.com/EPT/maps.html>; that site
gives only names and levels, no stats and no boss hours for these maps.

Backup of everything changed (taken before the change): `[project]\dist\server\backup\fields-2026-12-02\`
(GameServer, DataServer, server.exe, field.cpp, data_manifest.txt, the live game.js / game.wasm /
version.txt).

| File | What | Why |
|---|---|---|
| `[project]\src\field.cpp` | Fields 77-83 added after Sea of Abyss (76): stage, minimap/title name, kind, music, arrival point | The game only knows fields that are in this list |
| `data\Field\...` (804 files) | Every file of the new client's Field folder that `data\Field` lacked: the 7 new stages and their textures, minimap (`Field\map\*.tga`) and title (`Field\Title\*t.tga`) images, plus a few props/textures of existing maps (Ricarten `world_ani*`, Forever Fall `ani_world*`; copied but not placed yet) | The browser loads the maps from here |
| `data\Field\Oblivion\oblivion.smd`, `[project]\dist\server\Field\Oblivion\oblivion.smd` | Beach of Oblivion moved by +131072 on z (to x -19010..-1477, z 144361..161553) | At its own position it overlaps Lost Temple and Ruin 3 (587 and 135 shared 256-unit tiles of ground): the server would have mixed the maps up |
| `[project]\dist\server\Field\<folder>\*.smd` | The 7 new stage files | The server needs the ground |
| `data\char\monster\<35 folders>`, `[project]\dist\server\char\monster\<same>` | Models of the new monsters from the new client (Igniculus, LavaArmor, ... Samsara, BS_Midranda, R_Ground) | Monsters can't be shown or spawned without a model |
| `GameServer\Monster\<lv>_<name>.inf` (40 new) | The monsters and bosses of the new maps (list below) | No server data for them existed; the new client has none either |
| `GameServer\Monster\FlameMaiden.inf` -> `GameServer\Monster\removed\` | Old stand-in Flame Maiden (level 140, not a boss, used by no map) retired | It had the same name as the new boss `132_FlameMaiden.inf` |
| `GameServer\Field\HeartOfFire.ase.spm`, `CrystalNest.ase.spm`, `LandofNurwn.ase.spm`, `Oblivion.ase.spm`, `Stemple.ase.spm`, `endless_4.ase.spm` | Monster and boss lists | So monsters and bosses spawn |
| `GameServer\Field\<same names>.ase.spp` | Spawn points: 60 per map (43 in Endless Tower 4), on walkable ground, at least 650 apart, none within 700 of the arrival point | Monsters only appear at spawn points |
| `[project]\src\web\add_new_fields.py` (new) | Does the file copying, the Oblivion move, the spawn points and the model copying | Repeatable; reruns skip what is there (and never overwrite a `.spp`) |
| `[project]\src\web\make_new_monsters.py` (new) | Writes the 40 `.inf` and the 5 new-monster `.spm` files | The stats and lists live in one place |
| `data_manifest.txt` | Regenerated (27358 -> 28326 files) | Players only download files listed there |
| `[project]\dist\server\server.exe`, `game.js`, `game.wasm`, `version.txt` (site root and `fpsfix\`) | Rebuilt with the new field list (build `567f2c65033f`); server restarted with `server_stop.bat` / `server_start.bat` | Both halves need the new list |

**Monster stats.** The newer client has the models but no server data, and pristonworld lists only
levels. So the stats are scaled from this server's own monsters of the same tier:

- normal monsters from Sathla (Sea of Abyss, level 124): attack 920-1020 +30 per level above 124,
  defence 2400 +40/level, accuracy 2800 +60/level, absorb 90 (+1 per 4 levels, max 95), EXP 3.2 M x1.06
  per level; drops are Sathla's.
- bosses from Midranda (level 130): attack 1600-1900 +40/level above 130, defence 2200 +40/level,
  absorb 97, EXP 5 M x1.08 per level; drops are Midranda's.
- HP is 30000 for all, like every monster of this tier here (it is a 16-bit value).
- Resistances follow the map: fire map high fire / low ice, crystal map the opposite, Temple of Abyss
  copies Sea of Abyss.
- Sound: none (`*효과음` left out). Our sound table (`fileread.cpp`) has no codes for these monsters;
  the Sea of Abyss and Ancient Weapon monsters run the same way. Picking another monster's code would also
  give them that monster's special attack effects.
- Temple of Abyss uses this server's Sea of Abyss models (Dey, Koon, Crios, Arhdyra, Sathla, Faugn, Witch
  Lord) for its "Injured/Insane/Broken" monsters, and the existing `130_Midranda.inf` as its boss.

**Boss hours** (game hours; pristonworld gives none for these maps except Temple of Abyss, 01/07/13/19):
Flame Maiden 0 6 12 18, Aragonian 3 9 15 21, Deius 4 10 16 22, Samsara 5 11 17 23, Midranda 1 7 13 19,
Devil Shy (Endless Tower 4) 0 5 10 15 20. Each boss comes with 2 of its map's monsters.

**Not from a source, guessed:**

- **Endless Tower 4** (`endless_4`): no site lists its monsters, so it uses floor 3's list (`dun-9`).
- **R_Ground** ("Rival Ground", the KPT clan/PvP arena with red and blue crystal towers): no monsters.
  Its crystals (`char\monster\R_Ground\R_Ground_R/B`) are copied but not placed: the KPT rival battle rules
  aren't in this game.
- Sky and music: the new client's own choices aren't known; the maps use our dungeon / day-night sky and
  dungeon / forest / desert music.

**What isn't done yet:**

- **No warp gates lead in.** Use `/field <number>` (every account has GM commands on this server) or a
  teleporter. Gate positions of the KPT client aren't in its data files.
- **No field level limit.** The server kicks characters below a field's `LimitLevel`, so none is set.
  Intended entry levels (pristonworld): Heart of Fire 125, Crystal Nest 130, Temple of Abyss 116.
- Oblivion's stage names 7 textures (`candle*.bmp`, `ship_flag02.tga`, `ston_03_06.bmp`, a `.psd`) and
  R_Ground 1 (`Rival_e6.psd`) that the new client doesn't ship either; those faces draw untextured there too.
- The old Temple of Abyss (field 69, `o_Stemple`) still has no spawns; `Stemple.ase.spm/spp` could be
  copied to it, moved by its offset.
- Not yet checked in game (needs a login on the live server).

## All maps by field number

Level range = the levels of the map's normal monsters (from its `.spm` and the monsters' `.inf`).
Boss hours are game hours; "every" = every hour. A boss name ending in `?` is named in the `.spm` but has
no `.inf` (it never spawns). Fields 44-70 are the 1753 client's maps (see `web\port_old_maps.py`).
Generated from the server files on 2026-12-02.

| # | Map | Stage | Levels | Monsters (level) | Boss (level, hours) |
|---|---|---|---|---|---|
| 0 | Acasia Forest | forest\fore-3 | 5-33 | Mushroom Ghost 5, Hobgoblin 14, Imp 11, Haunting Plant 17, Cyclops 33, Doral 12 | Platin Mav 28 (every); Hell Plant 45 (every) |
| 1 | Bamboo Forest | forest\fore-2 | 6-17 | MiniG 10, Imp 11, Ghost 8, Haunting Plant 17, Doral 12, Arma 6 | Eed 25 (every) |
| 2 | Garden of Freedom | forest\fore-1 | 4-14 | Hopy 4, Cuepy 5, Arma 6, Mushroom Ghost 5, Hobgoblin 14 | Zzangpy 4 (every) |
| 3 | Ricarten | ricarten\village-2 | 19-40 | Bargon 40, Ghoul 32, Mephit 23, Zombi 19 (night) | - |
| 4 | Refuge of the Ancients | Ruin\ruin-4 | 8-28 | Skeleton 18, Zombi 19, PlantLord 28, MiniG 10, Scorpion 27, Hobgoblin 14, Ghost 8 | Mekhist 23 (every); Slayer 50 (0 3 6 9 12 15 18 21) |
| 5 | Castle of the Lost | Ruin\ruin-3 | 16-28 | Zombi 19, Skeleton 18, PlantLord 28, Cokris 21, Mephit 23, Mutant Tree 16 | Cyclops 33 (11) |
| 6 | Ruinen Village | Ruin\ruin-2 | 19-33 | Cokris 21, Zombi 19, PlantLord 28, Cyclops 33, Mephit 23, Decoy 31 | Grave Shakins 32 (13 19 22 1); Bauton 40 (12 18 21 2) |
| 7 | Cursed Land | Ruin\ruin-1 | 27-40 | Skeleton Archer 37, Leech 30, Scorpion 27, Cyclops 33, Bargon 40, Decoy 31 | Guilty Gorden 43 (11) |
| 8 | Forgotten Land | desert\De-1 | 32-40 | Bargon 40, Buma 36, Cyclops 33, Ghoul 32, Crypt 38, Skeleton Archer 37, Armored Beetle 35 | Apostasy 53 (13 16 19 22 2); Fright Nemyun 47 (14 17 20 23 3); El Rasi Kun 44 (15 18 21 1 4) |
| 9 | Navisko Town | forest\village-1 | 23-40 | Bargon 40, Ghoul 32, MiniG Silver 25, Mephit 23 (night) | - |
| 10 | Oasis | desert\De-2 | 40-59 | Titan 53, Mighty Goblin 43, Cyclops Knight 47, Bargon 40, Skeleton Ranger 44, Head Cutter 59 | Vega Demir 59 (every); Ancient Golem 70 (0 3 6 9 12 15 18 21) |
| 11 | Battlefield of the Ancients | desert\De-3 | 44-59 | Skeleton Ranger 44, Avelisk-S 56, Greven 50, Cyclops Knight 47, Head Cutter 59, Titan 53 | Slayon 66 (14 18 22 2); Hellsing 69 (12 16) |
| 12 | Forbidden Land | desert\De-4 | 38-73 | Stone Giant 73, SandLem 55, Crypt 38, Avelisk-L 61, Slaughter 66, Figon 69 | Vermum Actarun 73 (12 14 16 18 20 22 24 2 4) |
| 13 | Ancient Prison 1 | dungeon\dun-1 | 32-59 | Skeleton Archer 37, Skeleton Warrior 49, Web 34, Ghoul 32, Head Cutter 59, Buma 36 | Vega Demitri 59 (14-17, 19-24, 1-3) |
| 14 | Ancient Prison 2 | dungeon\dun-2 | 34-66 | Skeleton Ranger 44, Skeleton Knight 54, Web 34, Head Cutter 59, Slaughter 66, Mummy 64 | Unholy Knight 54 (every); Royal Mummy 70 (0 3 6 9 12 15 18 21) |
| 15 | Ancient Prison 3 | dungeon\dun-3 | 34-86 | Slaughter 66, Hopy King 86, Figon 69, Illusion Knight 67, Mummy 64, Skeleton Knight 54, Web 34 | Bloody Rose 67 (14 16 18 20 22 0 2) |
| 16 | Office (GM room) | room\office | 15-28 | Corrupt 18, Devilish Tree 28, Bee Dog 22, Mutant Tree 16, Mutant Rabie 15 | - |
| 17 | Forest of the Spirits | forever-fall\forever-fall-04 | 14-28 | Corrupt 18, Devilish Tree 28, Bee Dog 22, Mutant Tree 16, Mutant Rabie 15, NorthGoblin 14 | - |
| 18 | Land of Dusk | forever-fall\forever-fall-03 | 5-17 | Mush 5, Haunting Maple 17, NorthGoblin 14, Egan 8, Mutant Rabie 15, Doral 12, Sen 7 | - |
| 19 | Valley of Tranquility | forever-fall\forever-fall-02 | 7-17 | Sen 7, Haunting Maple 17, Egan 8, Mutant Tree 16, Mutant Plant 12, Doral 12 | - |
| 20 | Road of the Wind | forever-fall\forever-fall-01 | 4-14 | Rabie 4, Tobie 4, Mush 5, Zeldy 5, NorthGoblin 14 | - |
| 21 | Pillai Town | forever-fall\pilai | 4-14 | Rabie 4, Tobie 4, Mush 5, Zeldy 5, NorthGoblin 14 | - |
| 22 | Cursed Temple 1 | dungeon\dun-4 | 48-79 | Sliver 72, Naz 69, Hulk 48, Slaughter 66, Stygian 79, Dawlin 77, Avelisk Lord 70, Shadow 79, Succubus 75 | STYX Archon 86 (every) |
| 23 | Cursed Temple 2 | dungeon\dun-5 | 72-100 | Dusk 75, Dawlin 77, Incubus 82, Shadow 79, Ratoo 100, Omicron 79, Dark Specter 87, Sliver 72 | RaSha's 100 (every); Omicronos 100 (0 3 6 9 12 15 18 21) |
| 24 | Mushroom Cave | cave\Tcave | 44-62 | Skeleton Ranger 44, Evil Snail 50, Muffin 52, Vampiric Bat 49, Evil Plant 60, Thorn Crawler 62, Mire Keeper 57, Dark Knight 55 | - |
| 25 | Beehive Cave | cave\Mcave | 44-62 | Skeleton Ranger 44, Dire Bee 52, Mudy Golem 54, Solid Snail 60, Evil Plant 60, BeEvil 62, Mire Keeper 57, Dark Knight 55 | - |
| 26 | Dark Sanctuary | cave\Dcave | 55-74 | Witch 71, Thorn Crawler 62, Mire Keeper 57, Nightmare 67, Dark Knight 55, Doom Guard 69, Heavy Goblin 72, Stone Golem 74 | Dark Stalker 90 (0 3 6 9 12 15 18 21) |
| 27 | Railroad of Chaos | Iron\iron-1 | 81-100 | Avelin 82, Chain Golem 83, DeadZone 85, Grotesque 100, Hyper Machine 84, Vampiric Machine 85, Rampage 84, Iron Guard 81 | Babel 104 (1 4 7 10 13 16 19 22); Morgonia 103 (every) |
| 28 | Heart of Perum | Iron\iron-2 | 87-100 | Omega 88, Mountain 89, Runic Guardian 87, Sadnesst 88, Iron Fist 100, Morgon 87, D-Machine 89, Metron 88 | Babel 104 (0 3 6 9 12 15 18 21); Blue Mountain 105 (every) |
| 29 | Eura Village | Ice\ice_ura | - | - | - |
| 30 | Bellatra | Sod\sod-1 | 34 | Web 34 | - |
| 31 | Gallubia Valley | Ice\ice1 | 92-100 | Ice Goblin 93, Frost 97, Mystic Spinel 92, Chaos Cara 100, Frozen 95, Cold Eye 94, Ice Golem 96 | Hobgoblin 70 (every); Valento 110 (0 3 6 9 12 15 18 21); Redeye 107 (every) |
| 32 | Quest room | quest\quest_IV | 15-28 | Corrupt 18, Devilish Tree 28, Bee Dog 22, Mutant Tree 16, Mutant Rabie 15 | - |
| 33 | Bless Castle | castle\castle | 110-130 | Valento 110, Kelvezu 130, Mokova 120, Devil Shy 120, Tulla 130, Draxos 130, Greedy 130, Midranda 130, Ouroboros 130 | - |
| 34 | Greedy Lake | Greedy\Greedy | 72-85 | Spider Trooper 85, Lizard Folk 80, String Lei 76, Mummy Lord 79, Omu 73, Great Greven 72, Strider 82 | - |
| 35 | Frozen Sanctuary | Ice\ice_2 | 96-104 | Blizzard Giant 99, Incubus Summoner 96, Cyclops Warrior 97, Devil Bird 104, Turtle Cannon 98, Frost 97, Ice Golem 96 | Turtle Dragon 109 (every) |
| 36 | Kelvezu's Lair | Boss\Boss | 92-104 | Blizzard Giant 99, Incubus Summoner 96, Cyclops Warrior 97, Devil Bird 104, Turtle Cannon 98, Frost 97, Ice Golem 96, Mystic Spinel 92, Chaos Cara 100 | Kelvezu 130 (0 4 8 12 16 20) |
| 37 | Land of Chaos (Lost Island) | lost\lostisland | 101-106 | Bloody Knight 106, Dark Phalanx 105, Dark Mage 104, Dark Guard 103, Fire Worm 101, Chimera 102, Hell Hound 102 | Bone Hound 110 (every) |
| 38 | Lost Temple | Losttemple\lost_temple | 102-110 | Bloody Knight 106, Temple Guard 110, King Spider 105, Seto 107, Chimera 102, Dark Guard 103 | Mokova 120 (2 7 12 17 22) |
| 39 | Action field (fall game) | Fall_Game\fall_game | - | - | - |
| 40 | Endless Tower 1 | endless\dun-7 | 80-110 | Revived Fighter 107, Revived Pikeman 107, Revived Archer 107, Revived Mechanician 107, Dead Hopy 80, Hobogolem 110 | - |
| 41 | Endless Tower 2 | endless\dun-8 | 80-112 | Revived Knight 107, Revived Priestess 107, Revived Magician 107, Revived Atalanta 107, Dead Hopy 80, Gorgon 112 | - |
| 42 | Cursed Temple 3 | dungeon\Dun-6a | 72-100 | Niken 82, Mimic 83, Incubus 82, King Bat 85, Ratoo 100, Goblin Shaman 87, Hest 100, Dark Specter 87, Sliver 72 | Fury 110 (every) |
| 43 | Endless Tower 3 | endless\dun-9 | 109-117 | Ruca 109, Naz Senior 110, Igolation 111, Kakoa 111, Sprin 112, Undead Maple 115, Xetan 117 | Devil Shy 120 (0 5 10 15 20) |
| 44 | old Acasia Forest | old\forest\o_fore-3 | 5-33 | as 0 | as 0 |
| 45 | old Bamboo Forest | old\forest\o_fore-2 | 6-17 | as 1 | as 1 |
| 46 | old Garden of Freedom | old\forest\o_fore-1 | 4-14 | as 2 | as 2 |
| 47 | old Ricarten | old\Ricarten\o_village-2 | 19-40 | as 3 | - |
| 48 | old Refuge of the Ancients | old\Ruin\o_ruin-4 | 8-28 | as 4 | as 4 |
| 49 | old Castle of the Lost | old\Ruin\o_ruin-3 | 16-28 | as 5 | as 5 |
| 50 | old Ruinen Village | old\Ruin\o_ruin-2 | 19-33 | as 6 | as 6 |
| 51 | old Cursed Land | old\Ruin\o_ruin-1 | 27-40 | as 7 | as 7 |
| 52 | old Forgotten Land | old\desert\o_De-1 | 32-40 | as 8 | as 8 |
| 53 | old Navisko Town | old\forest\o_village-1 | 23-40 | as 9 | - |
| 54 | old Oasis | old\desert\o_De-2 | 40-59 | as 10 | as 10 |
| 55 | old Battlefield of the Ancients | old\desert\o_De-3 | 44-59 | as 11 | as 11 |
| 56 | old Forbidden Land | old\desert\o_De-4 | 38-73 | as 12 | as 12 |
| 57 | old Ancient Prison 1 | old\dungeon\o_dun-1 | 32-59 | as 13 | as 13 |
| 58 | old Ancient Prison 2 | old\dungeon\o_dun-2 | 34-66 | as 14 | as 14 |
| 59 | old Ancient Prison 3 | old\dungeon\o_dun-3 | 34-86 | as 15 | as 15 |
| 60 | old Office | old\Room\o_office | 15-28 | as 16 | - |
| 61 | old Forest of the Spirits | old\forever-fall\o_forever-fall-04 | 14-28 | as 17 | - |
| 62 | old Land of Dusk | old\forever-fall\o_forever-fall-03 | 5-17 | as 18 | - |
| 63 | old Valley of Tranquility | old\forever-fall\o_forever-fall-02 | 7-17 | as 19 | - |
| 64 | old Road of the Wind | old\forever-fall\o_forever-fall-01 | 4-14 | as 20 | - |
| 65 | old Pillai Town | old\forever-fall\o_pilai | 4-14 | as 21 | - |
| 66 | old Eura Village | old\Ice\o_ice_ura | - | - | - |
| 67 | old Bless Castle | old\castle\o_castle | - | - | - |
| 68 | old Sea of Abyss | old\SeaA\o_SeaA | 119-124 | as 76 | Yagditha 130 (1 7 13 19); Spooky (every) |
| 69 | old Temple of Abyss | old\SeaA\o_Stemple | - | - (no spawns yet) | - |
| 70 | old Ricarten (forest version) | old\forest\o_village-2f | 19-40 | as 3 | - |
| 71 | Ancient Weapon | AncientW\ancientW | 115-121 | T-Technician 115, T-Soldier 115, T-Bomber 116, T-Elite 117, Nihil 118, Acero 119, Chalybs 121 | Greedy 130 (5 13 21); Spooky (every) |
| 72 | Ice Mine | Mine\mine-1 | 111-120 | Undead Miner 111, Undead Manager 112, Mine Bat 115, Tarantulika 118, Ice Worm 113, Ice Serpent 120, Seal Crasher 112, Mine Golem 117 | Tulla 130 (3 8 13 18 23) |
| 73 | Bellatra 2 | Sod\sod-2 | 100 | Iron Fist 100 | - |
| 74 | Secret Laboratory | Slab\Slab | 113-120 | L-Engineer 114, L-Technician 113, L-Guardian 118, I-Soldier 115, I-Bomber 117, I-Technician 113, I-Elite 120 | Draxos 130 (4 12 20); Spooky (every) |
| 75 | Action field (swamp) | swamp\swamp | - | - | - |
| 76 | Sea of Abyss | SeaA\SeaA | 119-124 | Dey 119, Gurkob 119, Koon 120, Faugn 121, Shogoth 122, Arhdyra 123, Sathla 124 | Yagditha 130 (1 7 13 19); Spooky (every) |
| **77** | **Heart of Fire** (new) | HeartOfFire\HeartOfFire | 126-131 | Igniculus 126, Lava Armor 126, Lava Archer 127, Insec 128, Lava Golem 129, Lava Giant 130, Flamo 131 | Flame Maiden 132 (0 6 12 18) |
| **78** | **Crystal Nest** (new) | CrystalNest\CrystalNest | 129-134 | Amesyst 129, Quartz Bat 129, Quartz Saurus 130, Korpion 130, Amonk 132, Undead Slave 133, Crystal Wraith 134 | Aragonian 135 (3 9 15 21) |
| **79** | **Land of Nurn** (new) | LandofNurwn\LandofNurwn | 134-139 | Tus 134, Tis 134, Raeda 135, Granzium 136, Roblanco 137, Oblanco 138, Silas 139 | Deius 140 (4 10 16 22) |
| **80** | **Beach of Oblivion** (new, moved) | Oblivion\Oblivion | 139-144 | Perma 139, Bydream 139, Mel 140, Gem 140, Verdom 141, Materum 142, Moros 143, Domina 144 | Samsara 145 (5 11 17 23) |
| **81** | **Temple of Abyss** (new) | SeaA\Stemple | 122-127 | Injured Dey 122, Injured Koon 122, Insane Crios 123, Broken Arhdyra 124, Injured Sathla 125, Insane Faugn 126, Insane Witch Lord 127 | Midranda 130 (1 7 13 19) |
| **82** | **Endless Tower 4** (new) | endless\endless_4 | 109-117 | floor 3's list (no source for this floor) | Devil Shy 120 (0 5 10 15 20) |
| **83** | **Rival Ground** (new) | R_Ground\R_Ground | - | - (PvP arena) | - |
| **84** | **Spirits Island** (Laxe Lore 10001) | LL\SpritsIsland | - | - | - |
| **85** | **Spirits Island, 2nd version** (Laxe Lore 20001, autumn) | LL\SpritsIsland2 | - | - | - |
| **86** | **Wind Forest** (Laxe Lore 10002) | LL\WindForest | - | - | - |
| **87** | **Wind Forest, 2nd version** (Laxe Lore 20002) | LL\WindForest2 | - | - | - |
| **88** | **Spirits Valley** (Laxe Lore 10003) | LL\SpritsValley | - | - | - |
| **89** | **Wind Forest Village** (Laxe Lore 10006) | LL\WindVillage | - | - | - |
| **90** | **Laxe Dungeon 1** (Laxe Lore 10004) | LL\LLDungeon1 | - | - | - |
| **91** | **Laxe Dungeon 2** (Laxe Lore 10005) | LL\LLDungeon2 | - | - | - |
| **92** | **Laxe Cave 1** (Laxe Lore 10009) | LL\LLCave1 | - | - | - |
| **93** | **Laxe Cave 2** (Laxe Lore 10011) | LL\LLCave2 | - | - | - |

"Spooky" (level 8, with 8 "Spooky Scary Skeletons", every hour) is an event boss someone added to fields
68, 71, 74 and 76 before this change.
