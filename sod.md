# SOD (Survive Or Die / Bellatra): findings and plan

Written 2026-12-06. Part 1 is how SOD works today, with file:line references. Part 2 checks what
the user remembered. Part 3 lists bugs. Part 4 is the improvement plan, and Part 5 is the Ricarten
rookie SOD. Part 6 lists the decisions needed before building.

Source paths are under `[project]\src\` (= `C:\SunnyZ\PristonBuild\src`). Server data is under
`[project]\dist\server\`. In the code, SOD is called the "HardCore event".

---

## 1. How it works today

### SOD is switched off on this server right now

- `*EVENT_HARDCORE` turns SOD on (`fileread.cpp:1651`): `1` = only during set real-time windows,
  `2` = any time.
- `dist\server\server.ini` has no such line, so `rsServerConfig.Event_HardCore` is 0.
- With the flag at 0:
  - The entry NPCs do nothing (`SrcServer\OnSever.cpp:5837`).
  - No arena monsters spawn (`OnSever.cpp:7695`).
  - Nobody can enter.

### Places and NPCs

| What | Where |
|---|---|
| Arena | field 30 `Sod\sod-1` (`field.cpp:1900`). Server constants `rsSOD_FIELD 30`, `rsSOD_VILLAGE 9` (`SrcServer\onserver.h:40-41`) |
| Navisko | field 9 `forest\village-1` (`field.cpp:927`); has a gate to field 30 at 21840,1062 (`field.cpp:941`) |
| Entry NPCs (one per team) | `GameServer\NPC\Sod_01..04.NPC`, `*이벤트매표소 1..4` (EventNPC), placed in Navisko (`GameServer\Field\village-1.ase.spc`, also the old-map copy `o_village-1`) |
| "Karina" accountant (clan ownership/tax) | `Sod_05.NPC`, EventNPC 5, placed in Navisko, Ricarten, the office and Pilai |
| Ricarten NPCs `Sod_06..09` | Placed in Ricarten (`village-2.ase.spc`, `o_village-2`, `o_village-2f`). Their comments call them **Ardor** (아르도르), a later rookie SOD. But they are EventNPC 1..4, the same as the Navisko four, so today they would send players into the *Navisko* SOD |
| `Bellatra\bellatra.ini` | Monster list (all placeholder "Hopy"), `*BELATRA_TAX 1`, `*BELATRA_DIVSCORE 100` |
| `Bellatra\ardor.ini` + readme | Readme: "bellatra.ini = SoD in Navisko (lvl 80+), ardor.ini = SoD in Ricarten (lvl 40 - 79)". **No code reads `ardor.ini`**: it came with the server data, not with this source |
| Field 73 `Sod\sod-2` | Already in `field.cpp:2624` ("Bellatra 2"), data and server stage present. **It is the Bellatra arena moved by exactly (−427, −805, +10441)**: same vertex and face counts, every vertex at that offset (checked 2026-12-06). So every room coordinate carries over |

### Entry: NPC, level, fee, time

1. Talking to an EventNPC 1..4 calls `SendOpenEvent` (`SrcServer\Svr_Damge.cpp:621-634` → `OnSever.cpp:5815`).
   - NPC number = team (`sEventParam[0] = NpcTeam-1`, `OnSever.cpp:5827`).
2. The NPC turns you away when:
   - the server's real-time window is closed (`rsHardCoreEventMode`, `OnSever.cpp:5839`);
   - **your level is under 40** (`OnSever.cpp:5852`, hard-coded);
   - it isn't the entry hour: game hour 4 or 5 only (`rsHardCoreEvent_TicketHour = 4`, `OnSever.cpp:4189`, check at `5870`);
   - the team is full: the sum of its members' levels is over 549 (`rsEVENT_TICKET_LEVEL_TOTAL`, `OnSever.cpp:4199`, `5871`).
   When it turns you away, it also shows the current SOD standings.
3. Otherwise it marks you as allowed (`OnSever.cpp:5903`) and sends `SendOpenCollectMoney` (`OnSever.cpp:12830`).
4. The client opens the entry box (`netplay.cpp:3222-3230` → `sinShowEventSmashingTV`). Confirming
   charges **Level × 300 gold** (`SMASHTV_MONEY 300`, `sinbaram\sinMessageBox.cpp:17`, `1812-1823`).
5. The payment is sent as a thrown gold item marked `smTRANSCODE_COLLECTMONEY` (`netplay.cpp:9467`).
6. The server calls `rsEnterHardCoreEvent` (`OnSever.cpp:23526-23532`, also `25291-25301`).
   - It refunds the gold if you are outside game hours 4..6 or the team is full (`OnSever.cpp:5923-5962`).
   - Otherwise it warps you to your team's room centre in field 30 (`OnSever.cpp:5968-5998`).
   - Up to 120 players are tracked (`rsSOD_USER_MAX`).
7. GM shortcut: `/sod_enter <team 0-3>` (`OnSever.cpp:19372`).

### Real-time windows

`EventMonsterTime` (`OnSever.cpp:6132-6221`):
- `*EVENT_HARDCORE 2`: open all day.
- `1` (this build): open from 00:00-06:00 and from 12:00-18:00 server local time.

### Game time and the schedule

- One game minute is 800 ms (`GAME_WORLDTIME_MIN`, `playmain.h:14`), so a game hour is 48 s and a
  game day is 19.2 minutes.
- Day starts at game hour 4 (`GAME_HOUR_DAY`, `playmain.h:18`). **So "daybreak" is exactly the entry hour.**
- Rounds are rows of `sHCoreEvent1..3` (`OnSever.cpp:4254-4331`, struct `onserver.h:345`), fields `StartHour`/`State`/`MaxMonster`/`DelayTime`:

| Round | Starts at game hour | Rooms |
|---|---|---|
| 1-3 | 6, 8, 10 | each team in its own room 0-3 (`rsSod_RoundTable`/`rsSod_RoundRoomTable`, `OnSever.cpp:4155-4172`) |
| 4-6 | 12, 15, 18 | after round 3 the best team goes to room 4 and the second team to room 5; teams 3 and 4 are knocked out and paid (`OnSever.cpp:4956-5045`) |
| 7 | 21 | after round 6 only the best team goes on, to room 6 |
| 8 (boss) | 0 | played only if the top player has at least 50,000 points (`State`), else skipped (`OnSever.cpp:4737-4750`) |

- Then everyone still inside is paid and the ranking is shown (`OnSever.cpp:4752-4913`).
- 30 s later they are sent back to Navisko (`OnSever.cpp:5089-5119`).
- From entry to finish takes about 20 game hours = **~16 real minutes**.
- Monsters spawn per room up to `MaxMonster`; a boss comes near the end of each round (`OnSever.cpp:5129-5211`).
- `bellatra.ini` replaces the monster table when round 1 starts (`rsOpen_SODConfig`, `OnSever.cpp:4559`; parser `fileread.cpp:6809`).

### Scoring

- Kill score = monster EXP ÷ `rsSOD_ScoreDiv` (`OnSever.cpp:9380-9403`).
  - The divisor is 30 in the English build, but `bellatra.ini` sets 100.
  - Bosses count × (round × 2).
  - Summoned monsters don't count.
- It adds to:
  - the player's `EventScore` and kill count `EventCount`;
  - the team score `rsSodTeamScore[team]`.
- Score bags (`SD207`) add 5,000. Other surprise items drop from kills: bomb, clock, ice, rabbit,
  Stygian, Guardian (`rsOpen_SodItem` `OnSever.cpp:8715`, effects `5369-5807`).
- Live HUD:
  - Every 6 s the server sends round, team scores, my score and my team (`rsTransUpdateSod`, `OnSever.cpp:5273`).
  - The client draws them (`DisplaySodScore`, `playsub.cpp:7454`; packet handler `netplay.cpp:12306-12423`).
- Ranking windows (top 32 players by name, class, score and kills; `sinbaram\sinHelp.cpp:2722`):
  - at the end;
  - from the NPCs during play (`rsSod_GetRealTimeScore`, `OnSever.cpp:5217`);
  - GM `/sod_view`.
- Prize = your score in gold minus the tax % (`OnSever.cpp:4808`, `5009`).
  - Default tax is 5 % (`rsSOD_Tax`, `OnSever.cpp:4355`); `bellatra.ini` sets 1 %.
  - The withheld tax goes nowhere.
- Results: `rsSend_ResultSOD` (`OnSever.cpp:15233`) sends each player's result to the data server,
  which logs it to SQL (`bSql_SODRecord`, `SrcServer\DllServer.cpp:1642`). **This server has no SQL
  log, so nothing about SOD is ever saved.**

### Ownership, icon, tax (the "SOD2" clan part)

- The owner is a **clan**, not a character.
  - Originally the clan web site kept clan points from SOD scores in SQL.
  - The top 3 clans got a Bellatra icon. **Clan rank 1 is the operating ("owner") clan.**
  - The tax went to the owner clan's money.
- Clan side, now the in-game clan server (`ClanInGame.cpp`, see `clan.md`):
  - `CNFlag` = clan's rank by `Point`, 1-3 (`ClanInGame.cpp:905`, `978`).
  - The client stores it as `dwClanManageBit` (`netplay.cpp:2414`, `playmain.cpp:2804`) and sends it
    to others (`character.cpp:10690`, `11478`).
- The icon is drawn **above the head, at the right end of the name box**: `Bella_01/02/03.tga`
  (`Park\HoMessageBox.cpp:209-211`, `1106-1123`, called from `Winmain.cpp:5270-5287`).
  It shows only while the name-box frame mode `HoMsgBoxMode` is on (the default).
- Karina (Sod_05) opens the SOD2 box (`netplay.cpp:3225-3227` → `sinbaram\sinSOD2.cpp:611`).
  It asks the clan server `sod2info`, answered by `Page_sod2info` (`ClanInGame.cpp:1419`):
  - index 1: owner clan, its leader and note, tax, and the clan's money for the leader to withdraw;
  - index 3: top 10 clans by points.
- **Nothing on this server ever adds to a clan's `Point` or `ClanMoney`.** So no clan has rank 1-3
  and nobody gets an icon. Karina shows the clan with the most points, which is 0 for every clan.
  The tax shows as 0 (`CTax=0` is hard-coded).
- Not to confuse with: the Bless Castle crown (`character.cpp:8545`, `Clan_CastleMasterFlag`) is the
  castle owner's, not SOD's.

---

## 2. What the user remembered

| Claim | Verdict |
|---|---|
| Enter from Navisko by talking to one of 4 NPCs | **Right**: Sod_01..04 in Navisko. (Ricarten also has 4 more, see above.) |
| Around daybreak | **Right**: entry is game hours 4-5, and game day starts at hour 4. It lasts about 1.5 real minutes, every 19.2 minutes, inside the real-time windows |
| Costs gold | **Right**: Level × 300 gold, charged by the client. The server doesn't check the amount |
| Minimum level 40 | **Right in the code**: `Level < 40` is refused (`OnSever.cpp:5852`). The old server data's readme says 80+ for Navisko and 40-79 for a Ricarten "Ardor" SOD, but this source never had Ardor |
| Each NPC sends you to its own room | **Partly**: each NPC is a *team* with its own room for rounds 1-3. Then the teams are merged by ranking (best 2 teams to rooms 4/5, then the best team alone to room 6) |
| The winner gets an icon above the head / next to the name | **Partly**: it's a **clan** icon at the end of the name box above the head. There are three icons, for the top 3 clans by clan points. The 1st clan is the owner |
| The icon shows they own SOD and collect taxes | **Right in design**: the owner clan's leader collects the tax at Karina. **On this server none of it works**: clan points and tax are never recorded |

---

## 3. Bugs and weak spots found

1. **SOD is off** (no `*EVENT_HARDCORE` in server.ini).
2. **Nothing persists.** Results go only to an SQL log that isn't there. Clan points, ownership and tax never update.
3. **Server trusts the client for the fee and level.**
   - `rsEnterHardCoreEvent` doesn't check the level or the amount.
   - Talking to the NPC sets your team even when it refuses you (`OnSever.cpp:5827`).
   - So a hand-made packet can enter at level 1 for 1 gold.
4. **The arena check ignores the field.** `rsCheckHardCoreEventArea` (`OnSever.cpp:6024`) only looks
   at x/z, so another map at those coordinates counts as "inside SOD". Its height test compares
   fixed-point y with world units (`y >= 1154-32` instead of `1154*256`), so it's effectively no test.
5. **The level cap is hard-coded** (40), and so are the fee (300/level, client), the entry hour, the team cap (549) and the windows.
6. ~~Possible early end of the boss round.~~ **Not a bug** (checked in the code): the end row's
   `StartHour` is 3, not 0. Round 8 starts at game hour 0 and the run ends at game hour 3, so the
   boss round gets its full 3 game hours (about 2.4 real minutes).
7. **The tax is withheld and lost**; Karina shows `CTax=0`.
8. **Ricarten's four NPCs feed the Navisko SOD** (same EventNPC numbers). Once SOD is switched on,
   low-level players there would be refused, and others would land in the Navisko arena.
9. The `bellatra.ini` monster list is all "Hopy" placeholders.

---

## 4. Improvement plan (points tracking at the centre)

### A. Basics

- Settings in server.ini instead of fixed numbers:
  - `*EVENT_HARDCORE`;
  - `*SOD_LEVEL` (40), `*SOD_FEE_PER_LEVEL` (300), `*SOD_ENTRY_HOUR` (4), `*SOD_TEAM_LEVELS` (549);
  - `*SOD_HOURS` (real-time windows).
- The server checks level and fee when you pay, and refunds if wrong. The client shows the server's fee.
- The arena check includes the field and the correct height units.
- Confirm and fix the boss-round timing.

### B. The SOD ledger (new `SodScore.cpp`, server)

Plain text files like the clans' (`DataServer\Sod\<arena>\`), no SQL.

- **`runs.log`** gets one line per player per run, appended:
  - date, run id, arena, character, account, class, level;
  - clan at entry, team;
  - score, kills, last round reached, knocked out in round N, prize, tax paid.
- **`totals.txt`** is rewritten safely (tmp → txt, keep .bak):
  - per character: runs, wins, best score, total score;
  - per clan: season points, all-time points, runs, best run.
- **Clan points**: at the end of each run, each clan gets its members' scores for that run (the
  sum). Players without a clan count only for themselves.
- **Season and ownership** (recommended):
  - A season is `*SOD_SEASON_DAYS` (7) long.
  - When it ends, the clan with the most season points becomes the **owner** for the next season.
  - The 2nd and 3rd clans get the 2nd and 3rd icons.
  - Season points then reset; all-time points stay.
  - The owner and the season dates are saved, so a restart doesn't lose them.
- **Tax**: the withheld tax (`*BELATRA_TAX` %) goes to the owner clan's `ClanMoney`. The leader
  withdraws it at Karina; the client box for this already exists.
- **Icon**: `CNFlag` comes from the ledger (owner = 1, 2nd = 2, 3rd = 3) instead of the unused
  clan `Point`. Every online member's icon updates when ownership changes.

### C. Showing it

- **HUD in the arena** (extends the existing one): round number and time to the next round, your
  team's rank, your clan's total in this run.
- **End-of-run window** (existing): adds the top clans of the run and their points, and the season standings.
- **Karina**: real owner, tax rate, money waiting (leader only), and top 10 clans this season.
- **Chat commands**:
  - `/sod`: owner, tax, season end date, your best and your clan's points;
  - `/sod top`: top 10 characters;
  - `/sod clans`: top 10 clans.
- **Server announcements**: "Bellatra opens in Navisko" at the entry hour, the winners at the end,
  and the new owner when a season closes.
- Later, optional: a ranking page on the site, read from a JSON file the server writes.

---

## 5. Rookie SOD in Ricarten ("Ardor")

- **One code path, two arenas.** All SOD state moves into a `SOD_ARENA` struct with two instances.
  Each instance holds:
  - field, home village, room table, area box, level range, ini file and keyword prefix;
  - monster table, team scores, player list, round, run id, owner.
  Every SOD function takes the arena, so the two can never touch each other's state. A player
  carries the arena index.
- **Map**: field 73 `sod-2`. Rooms = Bellatra's rooms + (−427, −805, +10441). The return village is Ricarten (field 3).
  Its normal "Iron Fist" spawns (`sod-2.ASE.spm`) are switched off for the arena, as field 30's are.
- **NPCs**: `Sod_06..09` in Ricarten become EventNPC 11-14 (team 1-4 of the rookie arena). Karina
  shows the arena of the town she stands in.
- **Levels**: rookie = from `*SOD_ROOKIE_LEVEL` up to one below `*SOD_LEVEL`, so nobody fits both
  (see decision 2). Same fee rule, own `*SOD_ROOKIE_...` settings.
- **Monsters**: `Bellatra\ardor.ini` (`*ARDOR_*` keys) is already there. Its list fits levels 40-79,
  so it needs a new list if the rookie range is lower. Names are checked against the server's
  monster list when it loads.
- **Schedule**: same rhythm. The entry hour is a setting, so the two can share daybreak or be
  staggered.
- **Ledger and ownership**: its own files (`DataServer\Sod\Ardor\`), season, owner clan and tax.
- **Its own icon**: three new icons (`Ardor_01..03.tga`, a different colour from the Bellatra ones,
  made from them). `dwClanManageBit` becomes a bit field so a clan can show both.
- **Client**: about 15 places test `rsSOD_FIELD` (death/warp back to Navisko, saving the start
  field, room-to-room warps `playsub.cpp:7307-7317`, item highlight, weather...). They become
  "is a SOD field" and "this arena's village/rooms".

---

## 6. Staging, and decisions needed before building

**Staging problem**:
- `fpsfix\` plays on the *live* server (`config.js` → `/ws.ashx`), so it can only test client changes.
- Almost all of this work is in server.exe.
- Proposal, as the Tier 5 work did: a test server.exe on port 10008, from a copy of
  `dist\server` with its own accounts, and a staging client pointed at it.
- The root `web.config` bridge allows only port 10007, so the staging client needs a bridge that
  allows 10008. `/tier5/` has one.

Decisions:
1. **Ownership rule**: a weekly season (recommended), or the best clan of the last run, or all-time points?
2. **Level split**:
   - Rookie 20-39 and Bellatra 40+ (keeps today's 40), or
   - Rookie 40-79 and Bellatra 80+ (the old server's readme and `ardor.ini`)?
3. **Staging**: OK to run a test server on port 10008 plus a staging client for it?
4. **Scope**: build A + B + D (Ricarten) first, then the display extras in C? Or all of it in one go?

**The user's answers**:
1. Weekly season, just like Bless Castle.
2. Ricarten (Ardor) 40-79, Navisko (Bellatra) 80+.
3. Yes, test server on port 10008.
4. All of it in one go.

---

## 7. What was built (LIVE since 2026-12-07 20:01; commit a13a8ab5)

### Code

| Where | What |
|---|---|
| `SrcServer\SodScore.cpp/.h` (new) | The ledger: run log, totals, season, owner clans, tax, pot, announcements, `/sod` commands, the clan cash withdrawal. Compiled into server.exe and game.wasm (both project files). |
| `SrcServer\OnSever.cpp` | Two arenas (`rsSodArena[2]`, `rsSodSelect`). The server checks level, fee, hour and team on entry, and refunds anything wrong. HUD data (team rank, clan run score, time to next round). The arena check uses the field and the right height units. |
| `ClanInGame.cpp/.h` | The clan icon comes from the ledger. Karina's page shows its own arena's owner, tax and top 10. New `rsClan_*` helpers (money, points, refresh, tell). |
| `SrcServer\Svr_Damge.cpp` | Karina shows the arena of the town she stands in. |
| `fileread.cpp` | The `*SOD_...` settings below. |
| Client (`playsub`, `netplay`, `character`, `playmain`, `record`, `weather`, `sinInvenTory`, `sinMessageBox`) | "Is a SOD field" and "this arena's village/rooms" instead of the fixed Bellatra values. The fee shown is the server's fee. The HUD shows `Next Round m:ss`, `Team Rank N`, `Clan N`. |
| `Park\HoMessageBox.cpp/.h` | Six crown icons. A clan can wear a Bellatra crown and an Ardor crown side by side. |
| `smPacket.h` | `sSOD_SCORE` gained arena, team place, clan score and next-round time. |

`CNFlag` is now a bit field: Bellatra place (1-3) in bits 0-3, Ardor place in bits 4-7.

### Data

- `data\StartImage\MessageBox\BellaBox\Ardor_01-03.tga`: the Ardor crowns. They are the Bella crowns
  with the hue turned to blue/teal; the silver one is tinted pale blue. These are already in the root
  `data\` folder (only the new client uses them).
- Server folder (in both the test server and the live `dist\server`; the old live copies are in `dist\server\backup\sod-before-2026-12-07\`):
  - `Bellatra\bellatra.ini`: 8 real rounds for level 80+. Tax 10 %, score = EXP / 100.
  - `Bellatra\ardor.ini`: 8 rounds for levels 40-79. Tax 10 %, score = EXP / 50.
  - `GameServer\NPC\Sod_06-09.NPC`: Ricarten's four NPCs are now `*이벤트매표소 11..14` (Ardor teams 1-4).
  - `GameServer\NPC\name\Sod_06-09.zhoon`: one more chat line each (about the owner clan).
  - `GameServer\Field\sod-2.ASE.spm/.spp`: Ardor's spawn file is sod-1's, shifted to sod-2.
- Monster names must match the server's `*이름` exactly, spaces included. Some files have names
  with spaces around them, e.g. `" 다크 팬텀 "`. Names the server doesn't know are listed in
  `LogDebug\Sod.log` when the server starts.

### server.ini

```
*EVENT_HARDCORE		2		// 2 = always open; 1 = only in *SOD_HOURS (e.g. *SOD_HOURS 0-6 12-18)
*SOD_ROOKIE				// switch on the Ricarten arena (Ardor)
*SOD_LEVEL		80		// Bellatra from 80; Ardor runs from *SOD_ROOKIE_LEVEL to one below this
*SOD_ROOKIE_LEVEL	40
*SOD_FEE_PER_LEVEL	300		// fee = level x this
*SOD_ROOKIE_FEE_PER_LEVEL	100
*SOD_SEASON_END		0 21		// Sunday 21:00 (local time); "off" = no seasons
*SOD_ANNOUNCE		1
// also: *SOD_ENTRY_HOUR / *SOD_ROOKIE_ENTRY_HOUR (game hour, default 4),
//       *SOD_TEAM_LEVELS / *SOD_ROOKIE_TEAM_LEVELS (default 549)
```

### Files the server writes

`DataServer\Sod\Bellatra\` and `DataServer\Sod\Ardor\`:
- `runs.log`: one line per player per run.
- `totals.txt`: per character and per clan, all-time and this season. It is rewritten safely
  (`.tmp`, then the old file becomes `.bak`).
- `season.txt`: season number and start, owner clans (1st-3rd), tax and pot.
- `history.txt`: one line per closed season.

`LogDebug\Sod.log` is the admin log: settings loaded, unknown monsters, runs, season closes.

### How it plays

- **Entry**: talk to a team NPC (Navisko for Bellatra, Ricarten for Ardor) at game hour 4-5. The
  server checks level, gold, hour and team size. On any refusal, the gold comes back.
- **Points**: each kill scores the monster's EXP / DIVSCORE. A clan's run points are the sum of its
  members' scores (knocked-out players included, not those who left or died).
- **Season** (weekly, like Bless Castle): at the season end, the clans with the most season points
  become 1st (owner), 2nd and 3rd. Their members get that arena's crown. Season points then start
  again; all-time points stay.
- **Tax**: 10 % of every prize goes to the owner clan's money. With no owner yet, it goes into a pot,
  and the next owner gets it at the season end. A clan leader withdraws the money at Karina.
- **Chat**: `/sod`, `/sod top`, `/sod clans`, `/sod me`. Add `ard` (or `ric`) for Ardor, or `bel` (or
  `nav`) for Bellatra; the default is the arena your level fits (under 80: Ardor).
- **Announcements**: when entry opens, when a run ends, and when a season closes.

### Testing on staging

- Client: https://online.priston.world/test/ (its `ws.ashx` connects to port 10008).
- Server: `C:\SunnyZ\SodTest\server\server.exe`; the window title says `TEST ... port 10008`. To stop
  it, use the menu's Quit; the window's X only hides it.
- Build: `$env:CL='/DPT_SERVER_PORT=10008'` and MSBuild with `OutDir=C:\SunnyZ\SodTest\build\bin\`.
  Then copy `server.exe` into `C:\SunnyZ\SodTest\server`.

### Go-live checklist (done 2026-12-07; commit a13a8ab5)

1. Build the normal server.exe and the client. Deploy as usual; the deploy restarts the game server.
2. Copy into `dist\server`: `Bellatra\bellatra.ini`, `Bellatra\ardor.ini`, `GameServer\NPC\Sod_06-09.NPC`,
   `GameServer\NPC\name\Sod_06-09.zhoon`, `GameServer\Field\sod-2.ASE.spm/.spp`, plus the `*SOD_...` lines in server.ini.
3. Make sure `data_manifest.txt` lists the three `Ardor_0N.tga` files.
4. Commit the source files by name (not the server-folder images or `BlessCastle.dat`).
