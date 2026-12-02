# Clans without ASPX / SQL

Goal (the user, 2026-12-02): clans can be made and run entirely in game on online.priston.world.
No clan website, no ASP/ASPX pages, no SQL.

- Clan making requirements (cost, level, ...) are settings in the server's ini.
  server.exe reads `server.ini` (the server's version of the client's `hotuk.ini`):
  `[project]\dist\server\server.ini`.
- Clan icon upload (bmp / jpg / png) from the ClanMaster NPC (`ClanMaster.NPC`); the game
  resizes and converts it to the format the clan mark needs.
- Up to 5 clan owners and 5 vice leaders per clan; regular members have no limit.

Every change and the reason for it goes in this file.

---

## How clans worked originally (findings, 2026-12-02)

- The client's clan menu is `[project]\src\TJBOY\clanmenu\` (`tjclan.cpp`, `cE_Cmake.cpp` = make clan,
  `cE_CJoin.cpp`, `cE_user.cpp`, `clan_Enti.cpp` = NPC start, ...). It asks a clan **web server** for
  everything through `WebDB` (`TJBOY\isaocheck\auth.cpp`, a worker-thread queue) and
  `ISAOCHECK` (`TJBOY\isaocheck\isaocheck.cpp`), which sends raw HTTP GETs and parses the text replies.
- The pages it calls are the old ASP site (copy in `C:\SunnyZ\Websites\[old]\clan.pristonworld.com\[old]`):
  - `ServerMain/isClanMember.asp`, `isCheckClanJang.asp`, `isCheckClanName.asp`, `isCheckClanNum.asp`,
    `isCheckClanwon.asp`, `clanInsertClanWon.asp`, `GetAllMyClanMember.asp`, `clanRemove.asp`,
    `clanWonRelease.asp`, `clanWonSelfLeave.asp`, `ClanSubChipUpdate.asp`, `ClanSubChipRelease.asp`,
    `clanChipChange.asp`, `isKflag.asp`, `isPFlag.asp`, `sod2info.asp`
  - `Clan/clanInsert.aspx` (make a clan)
  - `ClanContent/<clan number>.bmp` (clan marks, 1476 of them in the old copy)
  - All of them sit on a SQL database.
- In the browser the client cannot open raw HTTP sockets to a clan site anyway, so the
  clan menu has had nothing to talk to.

## Decisions (the user, 2026-12-02)

- **Testing:** "Replace live directly": build, then restart the live server.exe with the new build
  (no second test server). The old server.exe and DataServer are backed up first.
- **Extra owners / vices:** menu buttons *and* chat commands. In the leader menu "Appoint sub-chief"
  adds a vice leader (up to 5) and "Hand over" adds an owner (up to 5). Chat: `/clan owner Name`,
  `/clan vice Name`, `/clan member Name`.

## How it works now

```
clan menu (TJBOY\clanmenu)                     server.exe
  WebDB worker thread                            RecvMessage
   ISAOCHECK::isClanMember() etc.                 case smTRANSCODE_CLAN_WEBREQ
    builds "http://ingame/ServerMain/..."  ---->    rsClanWeb_Request()   (ClanInGame.cpp)
    ClanWeb_Request(): waits                         answers like the old .asp page,
  main thread: ClanWeb_Pump() sends it               from DataServer\Clan\clans.txt
  smTRANSCODE_CLAN_WEBREPLY  <--------------------  reply (in parts, 4000 bytes each)
```

- `*CLAN_INGAME` makes the server add a clan "server" called `ingame` to the server list it sends.
  The client only switches its clan menu on when the list names a clan server, and every request to
  `http://ingame/...` now goes to the game server (`IsInGameClanUrl` in `isaocheck.cpp`).
- Only the game's main thread sends packets (the encrypted-packet counter isn't thread safe), so the
  worker thread posts `SWM_CLANWEB` to the game window and waits (15 s at most).
- The reply text is exactly what the old pages (`[old]\clan.pristonworld.com\[old]\ServerMain`) wrote,
  so the clan menu's own parsing code is unchanged.

### Clan data (`[project]\dist\server\DataServer\Clan\`)

- `clans.txt`: every clan, rewritten on each change (`clans.tmp` -> `clans.txt`, the old one kept as
  `clans.bak`). Tab-separated lines: `CLAN id markver regitime money points name`, `NOTE`, `FOUNDER`,
  `MEMBER rank job level jointime userid charname` (rank 2 owner, 1 vice leader, 0 member). Edit it
  only while server.exe is stopped. Back it up with the rest of `DataServer`.
- `Mark\<mark number>.bmp`: the clan marks, 32x32 24-bit BMP (3126 bytes, the format of the old
  `ClanContent\*.bmp`).
- Clan mark number (the character's ClassClan) = `1 VV CCCCCC`: `1` = this server, `VV` = mark
  version, `CCCCCC` = clan id. A new mark raises `VV`, so every client sees a new number and fetches
  the picture again (the client caches marks in `savedata\clanDATA`). `GetClanCode()` drops `VV`, so
  the clan code (Bless Castle, same-clan checks) stays the same.

### Ranks

| Rank | How many | Menu | Can |
|---|---|---|---|
| Founder | 1 (the first owner) | leader | everything; the only one who disbands the clan or changes another owner's rank |
| Owner | up to `*CLAN_MAX_OWNERS` (5), founder included | leader | invite, remove members and vice leaders, appoint vice leaders, make owners, upload the clan mark |
| Vice leader | up to `*CLAN_MAX_VICES` (5) | sub-chief | invite; remove members; upload the mark only with `*CLAN_MARK_VICE` |
| Member | no limit (`*CLAN_MAX_MEMBERS 0`) | member | leave |

- Every owner gets the leader menu: the client takes `CZang=` as the leader, so each owner is sent
  their own name there. Each vice leader is sent their own name as `CSubChip=`.
- An owner who isn't the founder and uses "Disband" (or deletes the character) only leaves the
  clan; the clan stays. The founder can't leave, only disband.
- The client's member list holds 100 names (`CLANWON_MAX`), so the menu lists the first 99:
  owners, then vice leaders, then members. `/clan list` in chat lists everyone.

## Changes

All on 2026-12-02.

| File | Change | Why |
|---|---|---|
| `[project]\src\ClanInGame.cpp`, `ClanInGame.h` (new) | Client link (`ClanWeb_Request/Pump/RecvReply`, `ClanWeb_PickMark`) and the server's clan store: the old pages as `Page_*` functions, mark upload, `/clan` commands | The whole in-game clan system in one file, compiled into both game.wasm and server.exe |
| `smPacket.h` | `smTRANSCODE_CLAN_WEBREQ/WEBREPLY/MARKUP` (0x50320C20-22), `TRANS_CLAN_WEB`, `TRANS_CLAN_MARK`; `rsSERVER_CONFIG` fields `ClanInGame`, `ClanMakeMoney`, `ClanMakeLevel`, `ClanMaxOwners`, `ClanMaxVices`, `ClanMaxMembers`, `ClanMarkVice` | Packets for the requests and the mark, and the settings |
| `fileread.cpp` | Reads `*CLAN_INGAME`, `*CLAN_MAKE_MONEY`, `*CLAN_MAKE_LEVEL`, `*CLAN_MAX_OWNERS`, `*CLAN_MAX_VICES`, `*CLAN_MAX_MEMBERS`, `*CLAN_MARK_VICE` (defaults 500000 / 40 / 5 / 5 / 0); with `*CLAN_INGAME` adds the `ingame` clan server to the server list | Settings in server.ini; the client needs a clan server in the list to open its clan menu |
| `SrcServer\OnSever.cpp` | Cases for the two new client packets; `RecvCommand` hands `/clan ...` to `rsClanWeb_Command` first | Server side of the link, chat commands |
| `netplay.cpp` | Case for `smTRANSCODE_CLAN_WEBREPLY`; `ClanWeb_Pump()` each frame in `NetWorkPlay` | Client receives replies; sends a waiting request / mark |
| `Winmain.cpp` | `SWM_CLANWEB` case in the window procedure calls `ClanWeb_Pump()` | The worker thread wakes the main thread to send (also works at character select, where `NetWorkPlay` doesn't run) |
| `TJBOY\isaocheck\isaocheck.cpp` | `GetHttpRequest`, `connect_WEBdb`, `connect_WEBdb_1` (and the notice one) send `http://ingame/...` URLs through `ClanWeb_Request` | Every clan page request goes to the game server; other URLs unchanged |
| `TJBOY\isaocheck\auth.cpp` | `web_DB_ip_port_init` sets `g_ClanInGame` when the clan server is `ingame` | The menu knows it is talking to in-game clans |
| `TJBOY\clanmenu\clan_Enti.cpp` | Level check uses `g_ClanMakeLevel` (from `CLevel=` in the server's answer) instead of the fixed `CLAN_MAKELEVEL` 40 | Level requirement comes from server.ini |
| `TJBOY\clanmenu\cE_chip.cpp` | "Clan mark" button opens the picture picker (`ClanWeb_PickMark`); "Hand over" is free (no 300,000 gold check or charge) | Mark upload from the clan NPC; making an owner shouldn't cost gold |
| `TJBOY\clanmenu\tjclan.cpp` | `ClanWeb_SetTexts()` replaces texts from `ClanText.msg`: cost with `%d` gold, "You need level N", "Make another owner?" for Hand over, "vice leader" | The data file has fixed numbers (500,000 won, level 50) and describes Hand over as giving the clan away |
| `PristonServer.vcxproj`, `PristonTale.vcxproj` | `ClanInGame.cpp/.h` added | Built into server.exe and (through build_web.py, which reads PristonTale.vcxproj) game.wasm |
| `ptgfx\ptgfx_internal.h`, `Winmain.cpp` | `ptplatform\ptperf.h` included in every build, not only the browser one | The Windows build (server.exe) no longer compiled since the frame-rate work (`PTP_*` undeclared). `ptperf.h` already makes `PTPERF_*` empty outside the browser |
| `[project]\dist\server\server.ini` | The `*CLAN_...` block | The clan settings the user asked for |

### Clan mark upload

Owners press **Clan mark** in the clan NPC's leader menu. The browser's file picker opens (bmp, jpg,
png, gif, webp; 20 MB at most). The page draws the whole picture into 32x32 (aspect kept, centred on
black, big pictures shrunk in halves first so it isn't grainy), writes the 24-bit BMP the clan mark
uses and the game sends it (`smTRANSCODE_CLAN_MARKUP`). The server checks the format and that the
sender is an owner, saves it as the next mark version and tells the online members, whose clients
fetch the new mark. A new clan starts with a coloured shield until someone uploads a mark.
The Windows game.exe has no picker (the browser game is the one players use).

### Server checks

Every request is checked against the player who sent it, not the names in the URL: the character
in the world (or, at character select, a character of the same account). Making a clan checks the
level on the server. Gold is checked and taken by the client, as the original game did: the
server's copy of a player's gold isn't kept up to date.

### Deployed live (2026-12-02, 11:27)

- Backups first: `[project]\dist\server\backup\preclan_20261202\` (the old server.exe and a copy of
  `DataServer`).
- server.exe: built `bin\ReleaseGL\server.exe` (Release GL). Stopped the live one and copied the new
  one in; the watchdog started it at 11:27:46 and it listens on 10007 again.
- **How the server was stopped:** `CloseMainWindow` (what `server_stop.bat` does) only *hides* the
  server window (`WM_CLOSE` -> `SW_HIDE` in OnSever.cpp). The world keeps running. The real exit is
  the window menu's **Quit** (`WM_COMMAND ID_QUIT` = 40004). It writes every connected player's record
  to file (`RemoveAll`) and exits. That's what was used: `server.stop` flag on, post `ID_QUIT` to the
  server window, wait for the exit, copy the exe, remove the flag. `server_stop.bat` and README's
  "closing the window saves everyone" are wrong about this.
- Browser client: build `e406bc2a2465` (game.js, game.wasm, game.html -> game.html and index.html,
  version.txt) copied to the site root and to `fpsfix\`. The old client files (b84bc91c1e05) are in
  the session scratchpad. Open pages show the "new version" notice and pick it up on reload.
- Not tested in game yet: logging in to the live world means making an account there.

### Stopping the server properly (2026-12-02, after the deploy)

The user asked for `server_stop.bat` to really stop the server. The server window's X hides it to
its tray icon on purpose (double-click the icon to show it again), so server.exe stays as it is and
the scripts changed:

| File | Change | Why |
|---|---|---|
| `[project]\dist\server\server_quit.ps1` (new) | Finds the server.exe window (top-level, with the menu, title "...GameServer...") and posts the menu's Quit (`WM_COMMAND` 40004), then waits. `-Id` for one process, `-Check` only reports the window it found | One correct way to stop the server, shared by every script. Quit saves everyone (`RemoveAll`) |
| `server_stop.bat` | `server.stop` flag, then `server_quit.ps1` | It used `CloseMainWindow`, which only hid the window: the world kept running |
| `server_restart.bat` (new) | Removes the flag, `server_quit.ps1`; the watchdog starts it again | "Close the window to restart" never worked; this is the restart |
| `server_watchdog.ps1` | A second server.exe is quit with `server_quit.ps1` (ended only if that fails); comments fixed | Same `CloseMainWindow` mistake. The running watchdog keeps its old code until it restarts (sign-in or task restart) |
| `install_autostart.ps1` | Quits running servers with `server_quit.ps1`, and only the server.exe in this folder | Same mistake; it also used to close *any* process named server.exe (another site's server, for one) |
| `README.md`, `BUILDING.md` | Stop / restart / deploy steps use the scripts; the X only hides the window | They said closing the window saves everyone and stops it |

Tested: `server_quit.ps1 -Check` finds the live server's window. The Quit message itself is the one
sent by hand for the deploy, which saved and exited.

### Minimum level to make a clan

Already a setting: `*CLAN_MAKE_LEVEL` (default 40). In `server.ini` it now sits first under
"Requirements to make a clan" with the comment "minimum character level". The clan NPC turns
lower characters away (the client gets the level from the server: `CLevel=` in the isClanMember
answer), and the server checks it again when the clan is made. Change it, then `server_restart.bat`.

### Clan names with symbols (2026-12-02, live 11:44)

The user couldn't make a clan called `\m/^_^\m/`: "we need special characters, there is no SQL any more".
Two things blocked it: the client's clan name box removed every symbol as it was typed, and my
server check allowed only letters and a few symbols.

| File | Change | Why |
|---|---|---|
| `ClanInGame.cpp` `ClanNameOk` | Any character is allowed except spaces, control characters and `=`; 2-19 bytes | No SQL to protect. Spaces: the client reads each `Key=value` of a reply only up to a space. `=`: the key/value mark (a name like `xCSubChip=y` would confuse the client's reply reading). 19: the client's `cldata.name` is 20 bytes |
| `ClanInGame.cpp` `ParseArgs` / `NextArg` | `&` starts the next argument only when `name=` follows it | Names may contain `&`; since they can't contain `=`, `clName=Tom&Jerry&expl=...` reads as one name |
| `ClanInGame.cpp` | Whisper "Clan names are 2-19 characters. Any symbol is fine except spaces and =." when a name is refused | The menu only says "name already exists" |
| `TJBOY\clanmenu\cE_Cmake.cpp` `KeyFilter` | With in-game clans: only spaces, control characters and `=` are taken out (2-byte characters kept); the old letters-only filter and `IsENG` are skipped | The box removed `\ / ^ _` and every other symbol |
| `TJBOY\clanmenu\cE_Cmake.cpp` | `GetWindowText( hFocusWnd, cldata.name, sizeof(cldata.name) )` instead of 64 | Old bug: it read up to 64 bytes into the 20-byte name, so a long name ran over the next fields |

Known: the Bellatra page's reply (`sod2info`) separates fields with `|`, so a clan name with `|`
shows cut short there only.

Deployed with the new scripts: `server.stop` flag + `server_quit.ps1` (it quit the server cleanly),
new server.exe, flag removed; the watchdog started it at 11:44:38. Client build `93f3c02a7aa5` on the
site root and `fpsfix\`.

### Keeping a clan: `*CLAN_MIN_COUNT` / `*CLAN_REMOVE_DAYS` (2026-12-02)

The user asked for the original game's rule as settings: a clan needs `*CLAN_MIN_COUNT` members
(default 6, owners and vice leaders included; 0 or 1 = no rule). With fewer, it has
`*CLAN_REMOVE_DAYS` (default 10) to recruit, then the server removes it. They also reported the
rule's text running off the bottom of its box (under the OK/Cancel buttons).

How it works:
- Each clan has `BELOW <time>` in `clans.txt` from the moment it has too few members (a new clan:
  when it is made). Reaching the minimum clears it; going under again starts a fresh countdown.
- Once a minute (`rsClanWeb_Tick`, from the server's `WM_TIMER`) clans that have been under for
  the full number of days are removed: their members are told in chat, their clients refresh, and
  a line goes to `DataServer\Clan\removed.log`.
- While under, the server sends `CStats=0`: the original "not officially registered yet" state, so
  the clan NPC shows the days left (hours and minutes on the last day). The client counts 10 days from
  `CSec`, so the server sets `CSec = 864000 - seconds left`; that gives the right days/hours for any
  `*CLAN_REMOVE_DAYS` (more than 10 days makes CSec negative, which the client's math handles).
  `CMinCnt=` / `CRemoveDays=` in the replies give the client the numbers for its texts.
- The original greyed out "Hand over" and "Appoint sub-chief" while a clan was unregistered. With
  in-game clans they stay usable, so a small clan can still get its owners and vice leaders.

| File | Change | Why |
|---|---|---|
| `smPacket.h`, `fileread.cpp` | `ClanMinCount` / `ClanRemoveDays`, read from `*CLAN_MIN_COUNT` / `*CLAN_REMOVE_DAYS` (defaults 6 / 10) | The settings |
| `ClanInGame.cpp` | `dwBelowSince` per clan (`BELOW` line), `ClanUpdateMinState`, `ClanRemoveExpired`, `rsClanWeb_Tick`; `isClanMember` sends `CStats`/`CSec` from it and `CMinCnt`/`CRemoveDays`; a new clan's founder is told the rule in chat | The rule itself |
| `SrcServer\OnSever.cpp` | `rsClanWeb_Tick()` in the server window's `WM_TIMER` | Checks the clans once a minute |
| `TJBOY\clanmenu\clan_Enti.cpp` | `ClanWeb_ParseRules(data)` in the three places the client reads a clan reply | Gets the numbers for the texts |
| `TJBOY\clanmenu\tjclan.cpp` `ClanWeb_SetTexts` | New short texts (6 lines at most, about 30 characters wide) with the server's numbers: before making a clan (`szMsg5`, the one in the screenshot), after (`szClanMakeFinishMsg`, which said "limited to 15 persons"), days / hours left (`szMsg6`, `szMsg7`), after removing members (`szRemoveShowrtClanWonResultMsg`, `szClanWon6Down`) | The old texts were too long for the box and said 6 and 10 |
| `TJBOY\clanmenu\cE_chip.cpp` | The "not registered" checks that grey out Hand over / Appoint sub-chief are skipped for in-game clans; the "too few members" warning when removing members uses the server's minimum instead of a fixed 6 | See above |
| `TJBOY\clanmenu\cE_CJoin.cpp` `CheckClanWon` | In-game clans: no client-side member cap | The client had its own cap from the leader's level (15 at level 40, +1 every 2 levels, **0 below level 40**: with `*CLAN_MAKE_LEVEL 1` a low-level owner couldn't invite anyone). The server's `*CLAN_MAX_MEMBERS` decides |
| `[project]\dist\server\server.ini` | `*CLAN_MIN_COUNT 6`, `*CLAN_REMOVE_DAYS 10` under "Requirements to keep a clan" | The settings the user asked for |

Deployed live: server.exe quit with `server_quit.ps1` and replaced at 11:57, back up at 12:00:51 on
10007; client build `fad27558c201` on the site root and `fpsfix\`. There were no clans yet, so no
countdown started. Not tested in game.

### Round of fixes after the first test (2026-12-02, live 12:32, client build `9039c7c45f2e`)

The user tested with two characters (SunnyZ founder, TestChar invited) and reported: no way to
upload the clan mark; Sub Chief doesn't work (Delegate does); the vice / second character gets
error (45) at the clan NPC; SunnyZ got error (30) after delegating; text boxes have lines between
their tiles; the NPC portrait sticks out of its frame. They asked to go through all error codes.

| Problem | Cause | Fix |
|---|---|---|
| Error (45) for members / vice leaders at the NPC; also (44), (101)-(103), (31)-(33), (52)/(64) for the same reason | The menu reads the member list with the **leader's** name (`ReadClan( ..., cldata.ClanZang_Name )`) and passes the leader's name for invites. My server check allowed only the player's own character name -> `Code=100` | `ClanActor()` in `ClanInGame.cpp`: in the world the acting character is always the player's own, whatever name the menu sent; at character select it is the named character if it belongs to the account. The member list is given to anyone in the same clan as the name asked about |
| Error (30) and other "unexpected answer" errors; "Recv TimeOut" lines | The clan menu's worker thread (`AUTH_MainLoop`, auth.cpp) suspended itself with `SuspendThread` and was woken with `ResumeThread`. A wake-up that came just before the suspend was lost: the thread slept for good (`Resume()` returns early once the flag says running), so requests went unanswered or the menu read a stale answer | The worker now waits on its flag (`while ( flag==FLAG_WAIT ) Sleep(10)`), which can't miss a wake-up; `flag`/`state` are `volatile` |
| Clan mark box black, no mark beside names | `clan_Enti.cpp` checked the cached mark with `CreateFile(...)` and `if((fp!=NULL)&&(fp2!=NULL))`, but CreateFile fails with `INVALID_HANDLE_VALUE`, not NULL: the client always thought it had the mark and never fetched it (and never closed the handles) | `ClanMarkFilesOk()` in the 3 places: checks `INVALID_HANDLE_VALUE` and closes both handles |
| No clan mark upload | The leader menu's Clan mark button had been switched off (`menuPos[2]` = -1) | With in-game clans the mark box itself is the button (`menuPos[2]` = the 69x59 box; the box's own 16x16 hit area is turned off so it can't catch the click first). Clicking it opens the picture picker |
| Sub Chief | The menu was made for one sub-chief: picking someone while a sub-chief existed first **released** that one and then appointed the new one; picking the sub-chief only offered "release" | The member list now carries `CVices=a,b,c` (before the `CMem=` lines: the client reads every line after the first `CMem=` as a name). Picking a vice leader releases that one; picking anyone else appoints. Nobody else is touched |
| Possible overflow | `ParsigClanWon` copied the whole member reply into 2048 bytes; `GetWindowText` wrote up to 64 into the 20-byte clan name (fixed earlier) | The copy is cut at the buffer size; the server stops the list before 2000 bytes; a reply with no member line no longer reads garbage |
| Clan note in Korean | The clan making box sends `설명없음.` ("no description") as the note | Such a note becomes the clan name (new clans, and existing ones when clans.txt loads) |
| Clan Master NPC said "level 50 and 500,000 gold", "the higher level a chief is, the more members" | `GameServer\NPC\name\Real_ClanMaster.zhoon` | New lines: make/look after a clan, owners click the mark box to upload a mark, `/clan list` (old file in `backup\preclan_20261202\`) |

New: **`LogDebug\Clan.log`** (server folder) has one line per clan request: time, account/character,
the page and its query, and the answer (`|` for line breaks; marks as a byte count). Rolls over to
`Clan.old.log` at 5 MB. With it any clan error number can be traced. The client also prints
`[clan] no answer from the server in 15 s` to the page log (F12) when a request times out.

#### Clan menu error numbers

Every "Unknown error has occured. (N)" the clan menu can show, with the request that leads to it.
"refused" = the server answered `Code=100` (not allowed / bad request), "no answer" = timeout or a
reply without `Code=` (the `default` case), "conn" = no connection (`ISAO_ERR_TCP_CONNECT`).

| N | Menu step | Request (page) | Answer that leads there |
|---|---|---|---|
| 0, 1, 2 | Make clan: already lead one? | isCheckClanJang | conn / refused / no answer |
| 3, 4, 5 | Make clan: name check | isCheckClanName | refused / conn / no answer |
| 6-11 | Make clan | clanInsert | 0 failed, 2 already in a clan, 3 name taken, refused, conn, no answer |
| 12-16, 17-21 | Remove members | clanWonRelease | 0 not allowed, 2, refused, conn, no answer |
| 15, 65, 66 | Fetch the mark after making | ClanContent bmp | conn / no mark (2) |
| 22-26 | Disband | clanRemove | 0 not the owner, 2, refused, conn, no answer |
| 27-30, 40-43, 84-89 | Flags after menus (leader / member) | isPFlag / isKflag | 0 not in a clan, no answer |
| 31-33, 44-46, 101-103 | Read the member list (leader / member / Sub Chief) | GetAllMyClanMember | 0 not in a clan, refused, conn |
| 34-39 | Leave the clan | clanWonSelfLeave | 0, 2, 4 founder can't leave, refused, conn, no answer |
| 48, 49, 73-75 | Fetch the clan mark | ClanContent bmp | no mark (2), conn, no answer |
| 49-54, 64 | Invite | clanInsertClanWon | 2, 3, 4 clan full, refused, conn, no answer, 0 not allowed |
| 55-58, 67-69 | Talk to the NPC / join check | isClanMember | conn / no answer / refused |
| 59, 60, 70-72 | Clan refresh | GetAllMyClanMember | refused, conn, no answer |
| 60-63 | Notice | ReadNotice | (not used: answered Code=0) |
| 76-83 | Hand over (make owner) | clanChipChange | refused, conn, no answer, 6/5 owner limit, 4, 3, 2 not a member |
| 90-94, 100 | Appoint sub-chief | ClanSubChipUpdate | 0 not allowed, 2, refused, conn, no answer, 3 vice limit |
| 95-99 | Release sub-chief | ClanSubChipRelease | 0 not allowed, 2 not a vice, refused, conn, no answer |

When the server refuses something it also whispers the reason in chat (limits, ranks, names).

### Clan window (2026-12-02, client `aaa91b5e485d`)

The user asked for a better clan interface that shows every member. `web\clan.js` (also in the site
root and `fpsfix\`, listed in `shell.html` and `make_site.py`) is a panel over the game: clan mark
(click it to change, for owners / vice leaders with `*CLAN_MARK_VICE`), name, founder, counts
against the limits, the keep-a-clan countdown, and every member with online dot, rank, level and
class (sortable). Per member: Make owner / vice / member and Remove, as the rank rules allow;
Leave / Disband. Remove, leave and disband need a second click. Opens with Alt+C, the Clan button under
the game, or `/clan` in chat (`/clan help` for the commands). Refreshes every 15 s while open.

Link: the page puts `Module.ptClanUiReq` ("list", "rank <hex name> <0-2>", "kick <hex name>",
"leave", "disband"); `ClanWeb_Pump` sends it as `smTRANSCODE_CLAN_UIREQ` (0x50320C23, defined in
`ClanInGame.h`); `rsClanWeb_UiRequest` runs it with the same `Page_*` / `ClanSetRank` rules and
answers with the clan as JSON (`smTRANSCODE_CLAN_UIREPLY` 0x50320C24, cp949, decoded by the page as
euc-kr; names also as hex so the page never writes cp949; the mark as base64). Logged in
`LogDebug\Clan.log` as `clanwindow`. **Not tested in game.**

### Checked from the server log (2026-12-02, 12:46-12:48)

`LogDebug\Clan.log` after the user's testing with SunnyZ and TestChar: member lists load for both
(no `Code=100`, so error 45 is gone), the mark is fetched (3126 bytes) and is at version 3 (the
uploads worked), and the clan window's `list` requests arrive. The NPC portrait question was put
aside by the user (no test login).

### Not done / known limits

- Gold for making a clan is taken by the client (see above), not checked by the server.
- The client keeps 100 member names, so the menu shows 99; `/clan list` shows all.
- No clan points/Bellatra rankings yet (`sod2info` answers from the points field, which is 0).
