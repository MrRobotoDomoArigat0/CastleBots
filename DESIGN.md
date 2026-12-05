# Castle Bots — design notes (v0.4.1, 2026-11-20)

Target: Castle Crashers Steam build "Painter Boss Paradise + Update 3.3 (2026)"
`castle.exe` sha256 `c3c9e0aa7a59dc390841c80c63f894719a8618d6ac4cd786ea84c148eac2f75e` (SteamStub 3.1 x86).
All addresses below are for the **Steamless-unpacked image at base 0x400000**
(`castle.unpacked.exe`). In the running game, ASLR moves the base, so the DLL never uses fixed
addresses. It finds things through RTTI class names or the AOB patterns below.

---------------------------------------------------------------------------------------------
## 1. Findings

### 1.1 Unpacking
* Steamless v3.1.0.5 (CLI under mono) → "SteamStub Variant 3.1 (x86)", `.text` encrypted,
  unpacked OK → `castle.unpacked.exe` (for static analysis only; the game runs the packed exe).
* Consequence for the DLL: `dinput8.dll` may be loaded **before** the stub decrypts `.text`.
  System-DLL hooks (d3d9, xinput, dinput) are safe at any time. Hooks on **game code** are installed
  on the first `EndScene` (game code is running ⇒ decrypted).

### 1.2 Engine overview
* Behemoth engine, MSVC 2017/2019, 32-bit. RTTI present (205 classes), e.g. `GameManager`,
  `InputManager`, `PlatformInputPad`, `PlatformInputPadDriverXInput/DInput`,
  `PlatformHidGamePadInputDevice`, `PlatformSteamControllerInputDevice`, `PlatformInputKeyboard`,
  `FlashPad`, `MovieClip`, `SWFNode`, `IFlashGame`.
* **Gameplay logic is ActionScript (AS1/2-style bytecode) inside the encrypted .pak/.cok6 SWFs**,
  run by Behemoth's own Flash VM. Existing CE tables patch AS bytecode in heap (0x30000000–0x40000000):
  `f_Damage`, `f_UpdatePlayerAttributes`, `f_SetTargets` (enemy AI targeting), `f_CheckHealthPots`.
  Native code handles input, rendering, collision BSP (`f_BSPHitTest`, waypoints), saves, and online play.
* Natives exposed to AS are registered by name→atom id (`FUN_004fd530(id,name)` at 0x504000 /
  0x53b280) and dispatched by one big switch: **`NativeDispatch` @ 0x504750**
  (AOB `55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 68 01 00 00 A1 ?? ?? ?? ?? 33 C5 89 45 F0 53 56 57 50 8D 45 F4`).
  Useful atoms: 0xba TryBindUserToController (no-op on PC), 0xbf GetPlayerPort, 0xc5 GetPlayerCharacterType,
  0xc6 GetPlayerCharacterSelected, 0xc7 SetLocalPlayerCharacterType(port,id) (id < 0x48),
  0xcc IsCharacterSelectionMode (`[GM+0x29a4]`), 0xd5 SetPortState, 0xd9 GetLocalPortJoinState (`[GM+0x29e0+port*4]`),
  0xdb GetAnyKeyDown(port), 0xda SetKeyboardMapping. Flash globals: g_nPort1..4State, g_nPlayer1..4Port,
  g_nPort1..4CharId, g_bInLobby, g_bMap, g_bMenu, g_bLoading, p_game, player_pt, weapon_* ...
* Globals block: `DAT_00791284` (session/net manager, GetPlayerCharacterType goes through it),
  `DAT_007912ac` (owner of the 4 player pads: `+4` ready flag, `+8+port*4` → PlatformInputPad).
* Pak format is known: a ZIP holding one Blowfish-ECB entry. The keys are still in this exe at file
  offset 0x1aa6f0 (same keys as ethteck/castlecrashers `decrypt_asset.py`), so we can decrypt
  the paks once we have them.
* Reference projects: glitchkiss/castle-crashers-recomp (native re-implementation of the 2012 PC build:
  AS interpreter, MovieClip layouts, input), ethteck/castlecrashers (pak decrypt),
  JPEXS FFDec 26.4 (has a "Castle Crashers" SWF profile), A1rPun/castle-crashers-resource (CE table).

### 1.3 Input pipeline (verified statically)
```
InputManager (global [0x7912ac]) ── 4 × PlatformInputPad (0x108 bytes), pad i == player PORT i+1
   pad 3 additionally ORs in the keyboard (PlatformInputKeyboard at pad+0xfc)
PlatformInputPad::Sample (vtable[2]) @ 0x4ee790   AOB 55 8B EC 56 8B F1 83 7E 04 03 76 ?? C6 86 04 01
   if pad+0x100 (driver) == 0 → FindNewController() @ 0x42e390 claims the first unclaimed device:
      1. Steam Input controllers (SteamInput006)
      2. XInput user index 0..3 where XInputGetState(i)==ERROR_SUCCESS → new PlatformInputPadDriverXInput(i)
         (caps via XInputGetCapabilitiesEx #108; VID/PID looked up in a 518-entry table @0x5bb460;
          045E:028E = type 0 "Xbox 360")
      3. DirectInput game controllers (non-XInput, filtered with WMI Win32_PNPEntity "IG_")
      4. raw HID game pads (SetupAPI/HID.dll)
   driver vtable[1] polls: XInput driver @0x42f2b0 = XInputGetState(drv+0xc, drv+0x10) → connected
   driver vtable[3] converts state → game bits (pad+0x24 u16 buttons, pad+0x26 u8 stick bits)
xinput: castle.exe LoadLibraryA("xinput1_4.dll") else "xinput1_3.dll" (@0x476730), caches
   XInputGetState @[0x65a1c0], XInputSetState @[0x65a1c4], XInputGetCapabilitiesEx(#108) @[0x65a1bc].
Game button bits (pad+0x24): A 0x2000, B 0x8000, X 0x4000, Y 0x1000, LB 0x100, RB 0x200,
   LT 0x400 (trigger ≥ 0x40), RT 0x800, Start 0x10, Back 0x20, d-pad 1/2/4/8.
   Stick bits (pad+0x26): full up/down/left/right 1/2/4/8, half 0x10/0x20/0x40/0x80.
FlashPad (per port) turns those bits into AS "Key.isDown" codes / button edges for the scripts.
```
**Conclusion: virtual XInput controllers are viable and simplest.** A device that answers
`XInputGetState` is claimed by the next free port exactly like a real pad, and then reads like
one. Nothing needs to be faked in DirectInput, HID or Steam Input. **Implemented** (see §2).

Things to note:
* Port assignment is by claim order: pads 0,1,2,3 sample in order, and each free pad grabs the next
  device. A keyboard player is **always on port 4** (pad 3). A real XInput pad present at startup is claimed first.
* Player number (P1..P4 on screen) is most likely decided by **who joins first** at character select
  (`g_nPlayerNPort` maps player→port). Not verified yet; check it on the first live run. The test mode staggers bots P2→P3→P4 by 0.7 s so they join in that order.
* Unplugging a joined bot's pad mid-game probably triggers the game's "controller disconnected" pause,
  so bots should be toggled off from menus.
* Steam Input: if the user's Xbox pad goes through Steam Input it is claimed via SteamInput006
  (step 1), and our pads still work. If Steam Input remaps XInput for *other* pads, check the log.

### 1.4 Scripts: decrypted and decompiled (v0.4)
* `data/game/*.pak` (96) and `data/levels/*.pak` (62) are zips holding one Blowfish-ECB `.COK6.NREC`
  entry (key derived from the entry name and size; `tools/ethteck-cc/decrypt_asset.py`) → 158 SWFs in `as/swf/`.
  `data/bsps` are not SWFs (collision), skipped.
* JPEXS FFDec 26.5.0 **must** run with `-swfProfile castle_crashers`; without it the output is garbage.
  Output: `as/src2/<SWF>/scripts/...` (137 SWFs have scripts). Game logic: `as/src2/MAIN/scripts/frame_2/DoAction.as`;
  character select: `as/src2/LOBBY/scripts/frame_1/DoAction.as`.

### 1.5 Game state map (script names; all verified in the decompile)
| What | Where | Fields the bots use |
|---|---|---|
| Players | `_root.loader.game.game["p"+n]` n=1..4 (5+ = NPC allies, `npc=true`) | alive, spawned, x, y (depth), body_y (<0 airborne), health/health_max, magic_current/magic_max, level, strength, weapon (id), weapon_strength/defense/magic/agility/level, p_type (character id), port, human, jumping, blocking, punching, magicmode, facing = sign of `_xscale` |
| Enemies | `game["e"+i]` i=1..`_root.total_enemies`; live ones in `_root.enemyArrayOb["e"+k]` | alive, x, y, body_y, health, prey, priority |
| On screen | `f_OnScreen`: `0 < x + game_x ± _width < scaled_screen_width`; `game_x = loader.game.game._x + loader.game._x`, `scaled_screen_width = 848*(100/scale)` | stage 848×480 |
| Pickups | `_root.pickupArrayOb["pickup"+i]` i=1..`total_pickups` | x, y, item_type (10 = auto pickup, 14 = weapon: hold **X** while standing on it), weapon_type, gem_type |
| Breakables | `game["object_pt"+i]` i=1..`total_objects` with `punch==true` | active, health (barrel 3), closed, treasurechest, punch_function (f_HitBarrel / f_HitGeneral) |
| Weapons | `f_WeaponStats(zone, id)` ids 2..86 | strength, defense, magic, agility, critical, magic_type/chance, **level** (equip only if player level ≥ it). Table: `src/weapons_table.h`, `as/weapons_by_strength.md` |
| Lobby | `_root.loader.selectscreen["portrait"+n]`, `loader.lobby_player[n-1]` | player_type (1-based character), selected, can_select, num_chars; active, is_local, local_port |

**Controls (pad bits)**: A jump / accept / join, X light (punch1) / pick up weapon, Y heavy (punch2),
B projectile (bow) / back, LT block (0x400), **RT hold = magic** (RT+B projectile, needs magic stat ≥5, cost 25;
RT+A magic jump, stat ≥20; RT+Y splash/air magic), LB/RB l2/r2, left stick/d-pad move.

**Character select** goes through UI navigation (`f_TryConsumePressed(local_port, idx)`): up = next character (+1),
down = previous (−1), A = select, B = back; only characters unlocked for that player are offered.
`SetLocalPlayerCharacterType` exists but is driven by that UI, so the bot navigates like a player.

**Keyboard** feeds game pad 3 (port 4) through `PlatformInputKeyboard` (vtable rva 0x1cd63c, Update = vt[2]),
which `PlatformInputPad::Sample` ORs into the pad (and forces it "connected"). Flash `Key.isDown` codes per port
reuse small numbers (port 1 up/down = 38/40 = VK_UP/VK_DOWN; port 2 up/down = 9/13 = VK_TAB/VK_RETURN), which is
the likely way the arrow keys reached the P2 portrait. v0.4 removes all keyboard influence while the menu is open.

### 1.6 Script VM layout (castle.exe 2026 build)
Object: +0 vtable, +4 property table {u32 count; Entry* (8 bytes: u16 name id, Cell*) sorted by id}, +0x18 type.
Cell {obj, type, payload}; types: 1 object, 2 bool, 4 int, 8 string, 0x10 float, 0x40 scene, 0x80 array,
0x400 MovieClip, 0x4000 function, 0x80000000 undefined. MovieClip GetMember (vt[3] 0x51cf40): builtin props
(vt[24] 0x51bcb0, thiscall(id, Value*), `_xscale` = 0x4e) → property table → children (first +0xc8, next +0xbc,
name id u16 +0xb2) → table +0x134. Array: +0x20 elements (16 bytes: obj, type, ?, payload@+0xc), +0x24 u16 count.
VM context: +0x58 root clip, +0x2f2c names table (+0x14 count, +0x1c char** by id).

---------------------------------------------------------------------------------------------
## 2. What is implemented (DLL v0.4)

| Module | Role |
|---|---|
| `proxy.cpp` | dinput8 proxy. With Diagnostics ON it logs `EnumDevices` results (name, VID/PID) and `CreateDevice` GUIDs. Only logs, no changes. |
| `xinput_virtual.cpp` | Hooks xinput1_4 (or 1_3): `XInputGetState`, `GetStateEx #100`, `SetState`, `GetCapabilities`, `GetCapabilitiesEx #108`. A bot that is ON becomes a plugged-in Xbox 360 pad (045E:028E) on the **highest free** user index (3→0, skipping real pads). That index sticks, so the same game pad reclaims it. OFF bots and every unowned index pass straight through to real XInput. Real-pad connect/disconnect is logged. |
| `rtti.cpp` | Runtime MSVC RTTI resolver: class name → vtable, object → class name. Verified under Wine against `castle.unpacked.exe`: PlatformInputPad vtable rva 0x1cd664, Sample rva 0xee790. |
| `gamediag.cpp` | Hooks `PlatformInputPad::Sample` (found by RTTI and checked against the AOB prologue; if the bytes differ it doesn't hook). Logs each port's driver class, XInput index, connected flag, and button/stick changes. Bot pads are always logged; human pads stop after 40 changes. Feeds the menu with "XInput #n → game port p". |
| `bots.cpp` | Plugs and unplugs virtual pads to follow the menu. Plays scripted tests: Tap A once, Tap A every 2 s (30 s), Tap Start, Walk right/left, Jump + attack. Runs on bots that are ON, staggered by slot. |
| `menu.cpp` | 25 % bigger, DejaVu Sans Bold (18 px body / 34 px title / 15 px byline & footer), blue selection bar. New rows: per-bot controller status, **Test** (←/→ choose, Enter run), **Diagnostics** (default ON). |

| `inputblock.cpp` (v0.4) | While the menu is open (and 250 ms after it closes; F7 key-down blocks at once): WndProc swallows WM_KEYDOWN/SYSKEYDOWN/CHAR (key-ups pass only for keys the game saw go down, so nothing sticks; Alt+F4 always passes), and the `PlatformInputKeyboard` Update hook zeroes the keyboard buttons/stick after the game reads them, so pad 3 gets no keyboard input. Real controllers are untouched. |
| `gamestate.cpp` (v0.4) | Hooks `MovieClip::CallMethod` (MovieClip vtable[5], prologue checked) with a register-preserving detour. ≤10×/s on the game's script thread it reads players, enemies, pickups, breakables, camera and the character-select portraits straight from script memory (read-only, every pointer checked with VirtualQuery, names resolved from the VM's own name table). Bots read a copy; with Diagnostics ON a summary goes to the log every 3 s (`state:` lines). |
| `bots.cpp` (v0.4) | New tests: **Auto join + pick** (join with A, step up until the portrait shows the menu's character, then A; gives up and keeps the current one if it's locked) and **Follow P1 (preview)** (stays near P1, faces and light-attacks the closest on-screen enemy in reach). |

With every bot OFF, the XInput hooks only pass calls through, and the DInput and Sample hooks only log. Game behaviour is unchanged.

---------------------------------------------------------------------------------------------
## 3. State reading (v0.4 → v0.4.1)
**v0.4.1 performance fix.** v0.4 read the game from inside the CallMethod detour (~10×/s) with one VirtualQuery
per pointer/character and rebuilt a name index every 500 ms → ~10–15 fps and audio crackle. Now:
* the detour is a 6-instruction pass-through (stores the VM context pointer, counts calls; measured +0.2 ns/call);
* reading runs from EndScene (same thread as the script VM; logs show one tid) at 10 Hz when a bot is ON,
  1 Hz with only Diagnostics, never otherwise; 2 ms hard budget per read; 32-entry VirtualQuery region cache;
  name index built once and extended incrementally;
* the logger buffers in memory and a background thread writes every 200 ms (no file I/O on the game thread);
* the pad-sample hook caches the driver class lookup and rate-limits bot pad logs (20 per 5 s);
* `perf:` log line every 10 s (Diagnostics ON): script calls/s, state reads, avg/max ms, over-budget, VirtualQuery count.

**Automatic bots (v0.4.1).** A bot that is ON: at character select waits until a player has locked in a
character, then (one bot at a time, P2 first) taps A to join, finds its portrait (lobby_player by pad, else the
portrait whose overlay appeared / num_chars changed since the tap), steps up/down to the menu character
(verified by portrait.player_type; falls back to counting up-presses), confirms with A. In a level it follows
P1 (or the first other human) and light-attacks the nearest on-screen enemy in reach. The Test row is debug-only
(visible only with Diagnostics ON) and overrides automatic behaviour for 30 s when run.

Previous notes:
Chosen: read script memory directly from a hook on `MovieClip::CallMethod` (runs on the script thread, so the
objects are consistent and not being rebuilt while we read). No game functions are called except the builtin
`_xscale` getter. The earlier "patch a native call into the AS" idea isn't needed.
Open items: confirm the field values against the live log (port numbering, y = depth sign, gameX), and
`_width` for on-screen edges (we use the clip's x only).

---------------------------------------------------------------------------------------------
## 4. Bot behaviour plan (phased)

| Phase | Behaviour | Inputs |
|---|---|---|
| 0 ✅ | Virtual pads, test scripts, diagnostics | — |
| 1 🧪 | **Join + character pick:** at character select (`IsCharacterSelectionMode`), tap A to join, read the cursor's character id (`GetPlayerCharacterType`/`g_nPortNCharId`), and step the stick until it matches the menu choice, then A. Fallback: `SetLocalPlayerCharacterType(port,id)` (atom 0xc7) once the name→id table is known from the AS. | port join state, char id |
| 2 🧪 | **Follow:** keep within ~150 px of the nearest human player (x) and match depth (y). Hold the stick, with a deadzone and hysteresis. Unstick by jumping when x doesn't change for ~1 s. | player x/y |
| 3 | **Fight on-screen enemies only:** target the nearest live enemy inside the camera. Line up depth, face it, use light (X) / heavy (Y) combos, and block (LT) when an enemy is winding up (later). Leash back to the human if it gets too far. | enemy list, hp |
| 4 | **Jump attacks:** jump (A) then X/Y when the target is airborne or flying, or for gaps. | enemy z/airborne |
| 5 | **Magic:** hold RT + face button (from the AS: RT+B projectile, RT+Y splash/air, RT+A magic jump) when magic ≥ cost and enemies ≥ 2 or the target is far. Keep a reserve. | magic |
| 6 | **Weapons:** walk to a dropped weapon and pick it up (hold X on it; type 10 is automatic) only if its strength > the held weapon's (stats table in `src/weapons_table.h`; skip weapons whose level is above the bot's). | items, weapon ids |
| 7 | **Breakables:** a shared token so only one bot at a time goes for the nearest on-screen barrel or pot, and only when no enemies are on screen. | breakables |
| 8 | Tuning: reaction delays, aim jitter, per-character habits. Revive (B on a downed ally) and potions. | — |

The AI runs once per frame on the render thread and writes `VPadState` per bot. The game samples
pads on its own thread, through the XInput hook (guarded by a lock).

---------------------------------------------------------------------------------------------
## 5. Must be verified live (v0.4)
1. Menu open at character select: arrows / Enter / letters do nothing in the game (no join, no portrait change,
   no pause). On close the log says `input: menu closed; N keyboard messages were kept from the game`.
   250 ms later the keyboard works again.
2. Log: `state: MovieClip vtable ..., CallMethod @ 0051B2E0`, `hooks: MovieClip::CallMethod ... MH_OK`,
   `state: script context ... root ... loader ...`.
3. Character select: `state: lobby P1..P4 ...` lines; joining changes `active`, moving changes `char`.
4. In a level: `state: level ... enemies ... pickups ... breakables` and `state:   P1 port 1 char 1 alive pos (x,y) ...`
   lines; walking P1 right should increase x, and the camera value should follow.
5. Test "Auto join + pick" with P2 ON at character select; then "Follow P1 (preview)" in a level.
6. All bots OFF: the game plays as before.

## 6. Not possible to test on the box
The box has no copy of the game, so the hooks inside castle.exe (Sample, keyboard Update, CallMethod)
are checked against the unpacked image (bytes and vtables) and in the Wine harness only for "not
castle.exe → stays off cleanly".

## 7. Signatures (AOB, unpacked image; `??` = relocated bytes)
| What | VA | AOB |
|---|---|---|
| PlatformInputPad::Sample | 0x4ee790 | `55 8B EC 56 8B F1 83 7E 04 03 76 0C C6 86 04 01` |
| FindNewController | 0x42e390 | `55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 18 A1 ?? ?? ?? ?? 33 C5 89 45 F0 56 57` |
| XInput loader | 0x476730 | `80 3D ?? ?? ?? ?? 00 74 03 B0 01 C3 56 57 68 ??` |
| Pads[port] accessor | 0x4a6710 | `55 8B EC 80 79 04 00 75 06 33 C0 5D C2 04 00 8B` |
| NativeDispatch | 0x504750 | `55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 68 01 00 00 A1 ?? ?? ?? ?? 33 C5 89 45 F0 53 56 57 50 8D 45 F4 64 A3 00 00 00 00 8B F1 89 B5 CC FE FF FF 8B 7D 0C 8B 5D 10 0F B7 C2` |
| MovieClip::CallMethod (vt[5]) | 0x51b2e0 | `55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 6C` (found by RTTI, bytes checked) |
| PlatformInputKeyboard::Update (vt[2]) | 0x4ec170 | `E8 ?? ?? ?? ?? C2 04 00` |
| XInput driver poll | 0x42f2b0 | `8D 41 10 0F 57 C0 50 0F 11 00 FF 71 0C FF 15 ??` |
| XInput caps lookup | 0x42e700 | `55 8B EC 83 EC 24 A1 ?? ?? ?? ?? 33 C5 89 45 FC 8D 45 DC 50` |
| InputManager pads init | 0x4df520 | `55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 0C 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B C1 89 45 F0 8D 58 08` |

RTTI vtables (rva): PlatformInputPad 0x1cd664, PlatformInputPadDriverXInput 0x1c6254,
PlatformInputPadDriverDInput 0x1c6170, PlatformInputKeyboard 0x1cd63c, InputManager 0x1cc220,
GameManager 0x1ce844, MovieClip 0x1ceb24, PlatformHidGamePadInputDevice 0x1c78c4, PlatformSteamControllerInputDevice 0x1c798c.

Analysis artifacts: `re/` (Ghidra project, `all.c` = full decompile, `input_*.c`, `native_dispatch.c`,
`vtables.json`, `rtti.py`, `aob.py`).

## 8. v0.4.2 changes

**Perf root cause (v0.4.1, avg 17–25 ms per read):** the reader used whichever Flash context called
CallMethod last. That is often a non-game player context, so every read switched names tables, fully
re-indexed ~30k names, and never found `_root.loader`. That is also why the lobby was never detected
and the bot never joined.

**Fixes:**
- The CallMethod detour records a ring of the last 8 distinct contexts. The reader probes them and
  locks onto the one whose root has `loader`, re-probing only if that context fails for 2 s.
- The names index is built incrementally under a frame budget.
- Clips with long child lists get a per-frame child hash map. Lookups use binary search on the
  property and instance tables. Region checks are cached.
- One resumable job (core → enemies → objects → pickups → publish) does at most ~1 ms of work per
  frame and continues on the next frame.
- Reads happen every 100 ms when a bot is ON, every 1 s with diagnostics only, and not at all
  otherwise.
- A perf line every 10 s gives the per-section ms breakdown.
- Fake-VM test (test/statetest.cpp: 30k names, 900 filler clips, 150 enemies, 250 objects): avg
  0.04 ms per frame, 0.29 ms on working frames, max 0.95 ms.

**Join flow:**
- When ON at character select, the bot drops in (A) right away, one bot at a time (P2 first), and
  goes to its menu character.
- It locks in only after a human has locked in, then in P2 → P3 → P4 order. It logs
  "waiting for a human to lock in" every 1 s.
- If the menu character changes before lock-in, it re-navigates.
- OFF at character select: B (un-pick, if locked in), B (leave), then unplug.

**Mid-game:**
- On PC there is no local drop-in or drop-out in a level. LeaveSession exists only in the
  LOBBY/SELECT/QUOFF/ENDRANK scripts.
- MAIN.swf has a console-era HUD "press start" join path that is unverified natively.
- f_RemovePlayer runs only on death or leaving the screen.
- Forcing a removal would mean calling script functions or writing script state, and the native
  session would still hold the port, so it is not done.
- OFF mid-game: the pad stays plugged in and idle (no "controller disconnected" pause), and the bot
  leaves at the next character select.
- ON mid-game: if the bot was not in the session, it waits for the next character select.

## 9. v0.4.3 changes (after the v0.4.2 live run)

**v0.4.2 live log:**
- Context search never locked on ("context searching") and there were 0 snapshots.
- The names section cost 3–10 ms per frame (max 29 ms).
- No `bots:` lines, because Auto() did nothing without game state.

**Root cause of the names cost:** the names index used linear probing with no duplicate check. The
names table holds many duplicate or empty strings, which all hashed to one probe chain. That made
the build quadratic, and the budget was checked only every 256 inserts.

**Fixes:**
- **Name index:** stores the full hash per slot, skips duplicates and empty strings, caps the probe
  length, and checks QPC every 16 entries with a 0.5 ms cap per step. The frame budget is 0.5 ms.
- **Context search:** no index per candidate. For each context in the CallMethod ring it reads the
  root's property ids and top-level child name ids and looks up the strings directly in that
  context's names table. It locks onto the first context with `loader`.
  - It tests at most 3 candidates per 250 ms and re-tests rejected ones every 5 s.
  - Stale entries are recycled when the candidate list is full.
  - It logs once per candidate: names table and size, root, its first property and child names,
    and whether `loader` was found.
- **Circuit breaker:** if the average state cost over 2 s is above 1 ms per frame, state reading is
  turned off for the session, with a log line.
- **Bots no longer need state:**
  - When toggled ON, the bot plugs in its pad, waits 500 ms and taps A (P2 first, one at a time).
  - Without portrait data it navigates by counting up presses from the default character (unverified).
  - It locks in once the state shows a human portrait selected, or once a human pad presses A after
    the bot joined. The A press is seen through the Sample hook, where game bit 0x2000 = A.
  - OFF before lock-in: B, B, unplug. OFF after lock-in with no state: park, i.e. stay plugged in and
    idle.
- Diagnostics now defaults to OFF. Pad and bot lines, human A presses, candidate and perf lines are
  always logged; snapshot dumps only with Diagnostics ON.

## 10. v0.4.4 changes (after the v0.4.3 live run)

**v0.4.3 live run:**
- It locked onto the game context at once: 09BA1CC0, 3696 names, root with `loader`, `players`,
  `hud1-4`.
- 1.1 s later the circuit breaker fired at 5.11 ms per frame.
- Blind navigation then counted absolute "up N from Green" for every menu change, which gave
  endless scrolling.

**Root cause of the 5 ms:** VirtualQuery. Every pointer check went through a region cache that was
reset every frame, so each working frame made one or more VirtualQuery calls. On the user's PC
each call costs about 1–5 ms; the kernel walks page tables for the game's huge regions to compute
RegionSize. All earlier logs fit this:
- v0.4.1: 364 calls for about 1.7 s of work.
- v0.4.2: 1634 calls for 4.2 s.

The cost doesn't show under Wine, where VirtualQuery is fast.

**Fixes:**
- **Guarded reads instead of VirtualQuery:** memory reads are a small asm `rep movsb` copy guarded
  by a vectored exception handler. An access violation inside that copy routine resumes at a fail
  label and the read returns false. The normal path makes no system call.
  - Contexts whose memory can't be read are never retested.
  - The perf line now counts "guarded-read faults".
- **Core read split into steps:** globals, player1-4, hud1-4, lobby_player, portrait1-4. Each step
  resumes on the next frame and is checked against the 0.5 ms budget. Each step is timed; a step
  over 3 ms twice is switched off for the session (logged).
- **Builtin clip property calls (into game code) are timed:** if calls take over 1 ms twice, they
  are switched off.
- **Circuit breaker:** ignores the first 3 s after lock-on. It trips only after two consecutive 2 s
  windows over 1 ms per frame, and logs ms per section, slowest steps, roots time and clip-property
  stats for every slow window.
- **Character select navigation:**
  - It finds the bot's portrait from lobby_player, from what changed after its A press, or as
    portraitN = the bot's game port.
  - It navigates by feedback: press, wait for a fresh read, check `char_index`. If the portrait
    didn't move it stops.
  - It goes the shorter way (up or down) through the portrait's offered list (`characters[]` =
    unlocked characters).
  - If the target isn't offered, it logs and stays. It gives up after one full cycle.
  - Menu changes are debounced by 600 ms.
  - The bot's lobby fields are logged on join, at the start of navigation and on arrival.
- **Blind (no state):** never scrolls; it stays on the default character.
- **Menu:** once character select has been read, cycling skips characters the game doesn't offer.

## 11. v0.4.5 — defaults
- Diagnostics defaults OFF; default characters Red/Blue/Orange (menu idx 1,2,3).
- Menu character cycling skips characters not in the lobby's offered `characters[]`.

## 12. v0.5.0 — real bot AI (src/botai.cpp)
- `BotAiTick(slot, gamePad, snapshot, now)` returns the VPadState for a bot in a level; `BotAiReset` on toggle.
- me = player whose port == gamePad+1; leader = first alive player whose port is not a bot port
  (bot port = slot enabled OR virtual pad still connected, so parked bots are never followed).
- Priority: regroup (>450px from leader or off-screen) > revive (downed on-screen mate, no foe within 120px)
  > fight (nearest on-screen foe within 550px of leader) > better weapon (score str*4+def+mag+agi, level ok,
  on screen, within 400px) > breakable (only g_breaker = lowest active slot) > follow (behind leader,
  offset 70+45*slot px, y+(slot-1)*28). Goal x clamped to screen ±50.
- Fight: reach |dx|<=80 |dy|<16; face-tap; splash (RT,RT+Y) for >=3 foes in 120px, 8s cd; block LT 450ms at
  hp<35% (30%, 2.5s cd); jump attack A,X,X; combo XXXY or YY; magic projectile RT,RT+B at 120-450px with
  mp>=25 (5-8s cd); occasional running jump attack.
- Weapon: hold X 350ms within 25/12px, 3 tries then 30s blacklist. Breakable: X X, 12s give-up. Revive: X X.
- Stuck: <10px progress in 1.2s -> jump; >3 jumps -> blacklist goal 8s (foe 6s).
- Logging: `ai: Pn -> mode` on change (>=400ms apart) + status line every 2s per bot; magic/pickup/stuck events.
- Tests: test/aitest.cpp 2.5D sim (weapon, magic, fight, breakable, revive, follow, stuck, on-screen) passes.

## 13. v0.5.1 — port mapping fix, input tracking, level-gated combos, no shop buying
- Root cause (v0.5.0 live): player clips `loader.game.game.pN` have NO `port` member. f_SpawnPlayer sets
  `pN.hud_pt = _root.hudN`, and the port lives on the HUD (`hudN.port`, from `g_nPlayerNPort`). Our read of
  `pN.port` returned 0 for everyone, so no bot found its player. Fix: the hud step fills
  `players[n-1].port = hudN.port` (snapshot.portsFromHud). Fallback when no port is known at all: humans
  joined first, so active bots in slot order take the last N present players (logged once per bot).
- On entering a level, one snapshot dump is always logged (players/ports/hud/stores), diagnostics or not.
- Shops: `loader.game.game.storeN` (N 1..8; LEVEL8/39 f_Store): a player inside _x.._x+_width, _y.._y+30
  who presses light attack buys. Snapshot reads store _x/_y/_width (builtin ids 0x4c/0x4d/0x54), item, gold,
  mode. A bot within 40 px of a counter never sends X (it becomes Y). Each bot has its own `gold` (later).
- Combos: X,X,X from level 1 (plus a single Y now and then); from level 8, 35%: uppercut X,Y then A + X,X.
- `track:` lines (src/track.cpp): per human pad, on change of buttons/stick (real XInput incl. analog %,
  plus the game's sampled bits) or the player's state, max 5/s: pos, h, hp, mp, lvl, weapon, facing, flags.

## 14. v0.5.2 — grass, food, gold
- Grass (MAIN f_RegisterGrass): `_root.grass["g"+n]`, n = 1.._root.grass_total; each has x, y, w (= _width/2),
  cut. A melee swing cuts it when |attacker.y - y| < 20 and the swing box overlaps x-w..x+w (may drop food/gold).
  New snapshot phase kJobGrass puts uncut tufts in breakables[] with kind 2 (grassCount/grassOnScreen).
- Breaker bot (lowest active slot) takes breakables + grass only when no enemy is on screen, target on screen
  and within 400 px of the leader; nearest first; grass approach offset 30 px, reach w+45 / |dy|<14, give up
  per target after 6 s (objects 12 s), blacklisted 20 s. Status line shows breakables/grass counts.
- Pickups are collected by walking over them (|dx|<50, |dy|<20, on the ground). f_GetPickup: food = item_type
  2..7 and 15..28 (7/20/21 heal 50%, 15..17 heal 1, others 10%); gold/gems = 8, 9, 13.
- Food: a bot under 50% hp goes for the nearest on-screen food (within 400 px of the leader) only if it is
  the neediest bot and no human is under 60%; otherwise it leaves it and, while a human is low, sidesteps
  food on its path. Priority: after revive, before fight. Decisions logged.
- Gold: when idle (after breakables, before follow) the bot nearest to an on-screen coin/gem collects it.
- 6 s no-collect timeout for food/gold -> 15 s blacklist.

## 15. v0.5.3 — bots idle while paused / in menus; Blacksmith weapon wall

**Bug:** pausing the game left bots pressing buttons, so their input drove the pause menu.

**Engine pause (reverse-engineered from castle.unpacked.exe):**
- app object = `*(image+0x391294)`; `*(*(app+0x190)+0x70)` is the main Flash context (checked == our ctx → "engine ok").
- `FUN_0050a1d0` (pause on/off): ORs a reason into app+0x3c, sets app+0x7ac = pause screen (app+0x7b0) and sets byte **ctx+0x2f3d = 1**; unpausing clears them.
- Globals `std::map<ushort,int>` at app+0x814 (head=*map, root=head[1]; node +0 left, +8 right, +0xd isNil, +0x10 key, +0x14 value).
  Ids: g_nPort1..4State 0xf7–0xfa (2 = paused), g_nPausePlayer 0x110, g_bNoPause 0x10f, g_bLoadIcon 0x114, g_bLoading 0x115, g_bMap 0x118, g_bMenu 0x119, g_bInLobby 0x11e, g_bHudHidden 0x11f.

**Rule (`GameUiBlocked`)**, read every frame while a bot is ON:
- Always: ctx+0x2f3d == 1, or (engine ok) any port state == 2 → neutral.
- In a level only: loading == 1; pause mask / pause screen nonzero; menu == 1 or map == 1. Each of these counts only after it has been seen at 0 in this level, so a flag that never clears can't freeze the bots.
- bots.cpp: the snapshot is older than 350 ms → neutral ("game state is stale"); Start/Back are never sent; `BotAiInterrupt` drops any queued combo. The log shows `ui: …` lines on change and `bots: Pn idle (reason)`.

**Weapon wall (LEVEL15_NEW `f_CheckGetWeapon`):**
- `game.w2..w86` (field `locked`, `_x`) plus `game.counter`. A player with x > counter._x and y < counter._y gets the nearest weapon within 50 px; punch equips it if it's unlocked and level ≥ weapon level.
- `kJobRack` reads the wall, cached for 3 s.
- The AI (mode kRack, one bot = `g_racker`, only when there are no enemies on screen):
  - picks the best-scoring unlocked weapon with level ≤ the bot's level that beats its current weapon;
  - walks to (x, counterY−30) and presses X;
  - checks the weapon changed; otherwise retries once, then skips it; gives up after 12 s.
  - Every taken or failed id is remembered (no swap loops).
- The shop no-X rule is unchanged.

**Tests:**
- statetest PAUSETEST (fake app + map), bot input in frames per phase: running 189/248, ctx paused 0/186, port paused 0/124, resumed 92/92, unreadable state 20/92 (stops within ~350 ms).
- aitest RACK at LEVEL 3/12/30: takes the best allowed weapon (3/24/26), never one above its level, 1 press. RACKDENY=26 → 2 tries, skips it, takes the next best (7).

## 16. v0.5.4 — weapon wall variety

User feedback on v0.5.3: every bot took the hammer (the strongest). Now:
- **Choosing:** at its turn (still one bot at a time), each bot draws a weighted random pick (weight 4 + min(score gain, 8)) from weapons that are:
  - unlocked, with level ≤ the bot's level;
  - score ≥ current and summed stats (str+def+mag+agi) ≥ current, so no downgrade;
  - not the bot's current weapon;
  - not held by another bot, and not picked by another active bot (`rackPick`).

  If none qualify, the bot keeps its weapon and logs it once.
- **One choice per visit:** any weapon change after its X press counts as its choice (`rackDone`). The choice resets, along with `rackTried`, when the bot leaves the wall level. A failed take (no change after 2 tries) rules that weapon out and the bot picks again.
- **Aiming:** X takes the wall weapon nearest the player, so the bot stops for 250 ms, nudges with 40 ms pulses until it is within min(10, half the gap to the neighbouring weapon − 3) px, then presses.
- **Log:** `ai: Pn weapon wall: holding W (score, lvl) | N choices: id(lvl, score)… | picked X`, then `took weapon X from the wall (was W)`, or `(aimed at Y …)`, or `keeping weapon W (…)`.
- Field weapon pickups keep the "only if stronger" rule.
- **Test:** `test/racktest.cpp` (3 bots). Seeds 1–12, mixed levels 3/12/30 and pre-equipped bots: 3 distinct weapons, no downgrade, no over-level weapon, 1 take each, 0 mis-aimed takes.

## 17. v0.5.5 — all bots cut grass / break things, one bot per target

- **Who goes:** the single `g_breaker` is gone. With no enemies on screen, any bot may go after an on-screen tuft or breakable within 400 px of the leader. (Food, gold, weapon wall and fighting still come first, in the same priority order as before.)
- **Claims:** the per-slot globals `g_claimOn/X/Y/D` hold each bot's target and its distance to it.
  - A bot takes the nearest target that no other active bot (seen within 1 s) has claimed. A claim matches a target within ±12 px.
  - Its own current claim gets a 40 px bonus, so it doesn't flip between targets.
  - **Takeover:** if a bot is 60+ px closer than the claimer, it takes the target over. The farther bot's claim is cleared and it re-picks on its next tick.
  - **Release:** a claim is dropped when the bot leaves break mode (target cut, broken or gone; per-bot timeout, which blacklists the target; or the bot switches to another task). `BotAiReset` also clears it.
- **Log:** `ai: Pn claims the grass at (x,y)`, `takes over … from Pm (d vs d px away)`, `releases the claim at (x,y) (reason)`.
- **Test:** `test/grasstest.cpp`, 3 bots and 5 tufts.
  - Spread layout: all cut by 1.9 s.
  - Clustered layout: all cut by 1.7 s, with one takeover.
  - Both: 3 bots working at once, 0 frames with two bots claiming the same tuft.
- `BotAiClaim()` is exposed for tests.

## 18. v0.5.6 — doors and the keyboard in the pause menu

### How rooms change (from frame_2/DoAction.as)
- **Portal doors**: clips `game.game.doorN` (N ≤ `_root.num_portals`), gate state `_root.portalN` (`open`, `target_level`,
  `spawn_portal_num`). `f_MoveCharH/V` call `f_XBPortalThing` whenever a moving character stands on floor
  `n_groundtype == 400` (the doorway BSP). If `main.portals_active` (off while a leash is set) and the nearest door's
  portal is open, the level fades and `f_ChangeLevel` runs. Any player character counts, bots included.
- **Exit zones**: `f_RegisterExit` fills `_root.exits.sN` (x, y, w = _width/2, h = _height/2, dug). A human, non-NPC
  player inside |dx|≤w, |dy|≤h with no right leash changes the room.
- **Entry**: camera starts at `door[spawn_portal_num]`; `f_PlayersEnter` walks players to `pN_start[<n>]`. Every player
  appears at the leader's spot next to the door, so a bot's first follow step "behind" the human lands on floor 400.
  Root cause of the bounce, reproduced against v0.5.5 in doortest: "ROOM CHANGE caused by P2" 160 ms after entry.

### Fix
- gamestate reads doors/portals/exits/start spot and `n_groundtype` per player; `entrySeq` bumps on every room entry.
- Entry grace: all bots fully neutral ≥1.5 s after entry and until P1 moves >60 px (enemy within 90 px or 15 s also
  releases). Logs "entered a new room…", "moving again (…)".
- Door side: interior direction = toward the start spot (or away from another door >150 px off). Follow spots go on the
  interior side; a bot already inside stays put; goals in a zone are flipped inside; pickups/grass/food in zones are skipped.
- DoorGuard (last word on the stick): standing on floor 400 without P1 there → full neutral; otherwise any x/y step into
  a door/exit zone is cancelled. Log "ai: door zone …". Bots step through only when P1 is at that door.

### Keyboard in the pause menu
- `PlatformInputPad::Sample` (0x4ee790) ORs the keyboard device (pad+0xfc, normally pad 3 = port 4) into that pad, so
  the bot's virtual pad never masks the keyboard.
- The pause menu belongs to the port that opened it (GameManager `*(0x791284)+0x118`; menu input filters on menu+0xe).
  Paused from the controller (port 1) → only port 1 is read, so keyboard arrows on port 4 are ignored (vanilla).
- Fix (gamediag): while paused, if the owner is a connected human pad other than the keyboard's port and a bot drives
  the keyboard's port, the +0xfc pointer is moved to the owner's pad (inside the Sample hook, on that pad's turn) and moved
  back on unpause. Logs "input: pause menu belongs to port N", "input: keyboard now feeds port N",
  "input: keyboard while paused: …". Wine test: test/kbtest.cpp (fake pads with the game's combine rule).

## 19. Research notes after the v0.5.6 live run — planned items, nothing built yet

Sources: pc/castlebots_v056_run1.log (v0.5.6 session 20:56:40–21:18:50 MT; copied while the game was running),
video/table.mp4 (recorded about 21:19 MT) and video/dummies.mp4 (about 21:21 MT). Both videos come after the end of the
log copy, so no video moment has matching log lines. Both rooms are level 2 (Home Castle: tavern and barracks).

### 19.1 Room entry (door fix) — live result
- Two entries, no bot-caused room change or bounce.
- Level 13 (20:57:23): entered through door 1 (−127,−349), walk-in spot (20,−349), and all three bots logged "holding still".
  P1 then paused at 20:57:25 for 73 s while the walk-in was still pending. The 15 s grace timer kept running during the
  pause, so at unpause the bots were released ("15 s passed") while everyone still stood on the entry door. P1 was on the
  door, so LeaderAtDoor() switched both the guard and the room-side rule off. Follow goals went *behind* P1 to x −197…−245,
  outside the door, and the bots pushed left ("stuck going left … dropping that goal") until the game finished the walk-in
  at 20:58:49. No bounce, apparently because the game holds players until the walk-in starts. It was still the wrong behaviour.
  - Fix: freeze the grace clock while paused or loading.
  - Fix: during entry, never count the entry door as "leader at door".
  - Fix: always clamp follow goals to the interior side of the entry door.
- Level 2 (20:58:56): released after 2 s ("P1 walked away from the door"), which is correct. The 13 → 2 change was P1
  walking back out.

### 19.2 Pause-menu keyboard — why the hand-off never ran
- The run logged "the pause menu belongs to port 4" for all 5 pauses. That includes 21:00:11, where the track line shows
  pad 0 pressing Start. No "keyboard now feeds port 1" line was ever logged.
- GameManager +0x118 is **not** the pauser:
  - the constructor sets it to 3 (0x4eee00);
  - 0x4f4500 recomputes it as "first player of type 2" (default 3);
  - 0x4f4590 sets it together with flag +0x110, which looks like a controller-lost event.
  - PauseMenu (0x55bde1) reads it only in that +0x110 branch.
  - Owner == home pad, so KeyboardWantPad() always returned the home pad.
- Keyboard bits did reach pad 3 while paused: 45 "keyboard while paused" lines, with stick byte 0x01/0x02 alternating
  (the arrow presses). A keyboard B (0x8000) closed the pause at 20:59:32, so port 4 is heard for Back.
- Encoding note: the controller d-pad arrives as *buttons* 0x0001 Up / 0x0002 Down / 0x0004 Left / 0x0008 Right. The
  keyboard arrows arrive in the *stick byte* (+0x26) as 0x01/0x02.
- Most likely cause: the menu navigates only for the port that opened it (port 1). Whether the stick-byte encoding also
  matters is still open.
- Plan (the user asked to keep the hand-off for now; removal is planned):
  - find the real owner: the port argument passed to 0x50a1d0 (forwarded to [0x791294]+0x878 → 0x50b860), or the menu's own port field;
  - vanilla check: P4 off, pause with the controller, press the arrows;
  - then remove the hand-off or fix it.

### 19.3 Barrels
- **How they're placed:** level clips call `_root.f_AddObject(this); _root.f_SetBarrel(this);`. This is in LEVEL2 (sprite
  165) and levels 8, 9, 29, 34, 36, 40, 58 and 60. `f_AddObject` stores the clip as `loader.game.game["object"+n]`,
  n = 1..`_root.object_index`. `f_UpdateObject` sets x = _x, y = _y, w = _width/2, h = _height.
- **f_SetBarrel:** `health = 3`, `punch`, `active`, `uniquehit`, `punch_function = f_HitBarrel` (arrows too).
- **f_HitBarrel:** −1 health per connecting hit. At 0 it drops `item_type` (or a random item 2..6), sets
  `active = false` and plays "die". So 3 hits, as the user thought.
- **Hit test (`f_PunchHit`):** it loops over every `objectN` with `punch && active`. The attack box must overlap
  hitzone.x ± w, and the attacker's y must be inside the prop's depth band. In practice: stand on the barrel's y (±15),
  30–60 px to one side, face it, tap X.
- **How the human did it** (track lines, level 2, 20:59:44–21:00:03):
  - stood still facing left at (−316,−32) and tapped X three times about 0.2 s apart;
  - stepped up and right along the row and repeated at (−282,−73), (−257,−93), (−232,−133);
  - plain X taps; no combo was needed.
- **Why bots ignored them:** our objects phase reads `game2.object_ptN` for n = 1..`_root.total_objects`. Only
  `f_StaticRange` rebuilds that list, and its only AS caller is the explosion branch of `f_KidToss`, so the list is
  stale or empty. The log shows "breakables 0" all through level 2 even though barrels were present.
  Fix: walk `game2.objectN` for n = 1..`_root.object_index`.
- **Targeting:** tag the kind by comparing the clip's `punch_function` with the `_root.f_HitBarrel`,
  `f_HitRoundTable` and `f_HitRoundTableChair` function objects. Only those are fair game. Leave doors (f_SetDoor,
  WoodDoor, PadlockDoor, LavarockDoor), stone walls, chests, towers and generators to the human.
- **AI:**
  - reuse the grass claim table: one bot per barrel, takeover at 60 px, release when `active` goes false;
  - only when no enemies are on screen, the barrel is on screen, and it is outside door zones;
  - approach (x ∓ 45, y) and face the barrel;
  - X taps about 200 ms apart, re-reading health between taps;
  - give up after 6 s.

### 19.4 Tables and obstacles (jump sooner)
- **Tables are BSP floor, not objects.** At level init, `f_BuildLineList` collects every clip with `bsp1`/`bsp2` children
  into `_root.a_linelist`: line segments {x1, y1, x2, y2, n_type}. The BSP is then built from that list.
  - n_type 1000 = table top (raised 20 px); 1001 = the blocking part.
  - `f_PlainMCH`/`MCV` only let a character onto a 1000 area when `body._y < −20`, i.e. it is in the air higher than 20 px.
    Otherwise the step is blocked.
  - On the table, `n_groundtype = 1000` and `body_table_y = −20`. `f_TableMCH` auto-jumps the character off when it
    walks past the edge.
- **Why bots push for 2–3 s:** our stuck check needs <10 px total movement for 1200 ms. A bot moving diagonally slides
  along the table edge, so it keeps "moving", and the 1.2 s timer may restart several times. The jump is also a short
  150 ms A tap, which may not clear 20 px every time.
- **Plan:**
  1. Read `_root.a_linelist` once per level entry. Cache the table segments (1000/1001) and the walls (type 0).
  2. Each tick, ray-test the next ~40 px of intended motion, in x and in y separately (this also catches the depth
     edges), against the table segments. On a hit, while not airborne: hold A about 250 ms while keeping the stick
     pressed, so the bot lands on top.
  3. Fallback: per-axis blocked test. If |Δ| < 2 px on a commanded axis for 150 ms, jump at once, no 1.2 s wait.
  4. Path choice: if the goal is beyond the table and the table run is short, go over it. If going round is ≤1.3× the
     direct distance, go round. Once over/around is chosen, keep that choice for 1.5 s (fixes Blue turning back at the
     table end and dropping off the side he came from). Never set a follow or claim goal *on* a 1000 area unless P1 is
     standing there.

### 19.5 Bots stuck against the right screen edge (new bug, video 0:11–0:24)
- **Cause, from the AS:** players, bots included (they are `human`), cannot move past `main.left + 40·scale_mod` /
  `main.right − 40·scale_mod`. That check is `f_SZ_PlayerWithinSafeScreen` (EDGE_MARGIN = 40), and
  `main.left/right` follow `camera_x` and the zoom (`scale_mod`, `scaled_screen_width = 848·100/scale`).
- Our clamp uses `scrL/scrR = −game_x ± (848 − 50)` and assumes zoom 100 with no 40·scale_mod margin. When the room camera
  is zoomed or bounded, scrR lies past the real wall. A goal clamped there can never be reached, so the bot runs and
  stuck-jumps against the invisible edge. Off-screen targets (gold, food) whose x is beyond `main.right` do the same.
  The stuck → blacklist path only drops that one goal point, so a new follow goal at the same clamp gets chosen again.
- This can't be confirmed against log lines; the video is after the log copy.
- **Plan:**
  - read `_root.main.left/right/safe_screen_size/scale_mod` (and `camera_x`);
  - clamp every goal to `[left + 40·sm + 20, right − 40·sm − 20]`;
  - skip targets outside that span;
  - if pinned at the edge for more than 0.5 s with no progress, step back toward P1 rather than jump.

### 19.6 Training dummies (barracks, level 2)
- **AS:** LEVEL2 sprite 73 = `f_AddObject + f_SetDummy`:
  - `punch = true`, `active`, no `health`;
  - `punch_function = f_HitDummy`, which only plays "hit_front" (unbreakable).
  - Sprite 60 is a bullseye: `punch = true`, `arrowhit_function = f_ArrowHitBullseye`, no health.
  - The breaking, gold-dropping, ceiling-respawning dummies the user saw (log targets and horned sacks, about 6 hits)
    are not scripted in LEVEL2's AS or in MAIN. They are probably clip timelines or another object type. They need a
    live dump.
- **Why the bots stood idle (inferred, no log for that moment):**
  - the dummies are not in the enemy list (`enemies 0` on every level-2 line);
  - they are not breakables: the stale `object_pt` list (19.3), and the health>0 filter drops the no-health dummy;
  - so the bots stay in follow mode. When P1 stood still, each bot was inside its follow deadband (|dx| < 40, |dy| < 20)
    and sent nothing. The entry hold had released at 20:58:58.
- **Plan:**
  - Diagnostics first: on level entry, log every `objectN` with name, `punch`, `active`, `health`, `_currentframe`, x and
    y, plus a few of their child names. Then identify the dummies and how they count hits and respawn.
  - Behaviour:
    - when no enemies are on screen and P1 is within about 300 px, each bot claims a different dummy (claim table, nearest
      free);
    - it walks to the dummy's y, ±45 px to the side, and faces it;
    - it does 3–6 hits: X taps, sometimes an X,X,X combo, from level 8 sometimes X then Y. It may break the dummy.
  - Then it releases the claim, puts that dummy on cooldown (about 20 s per bot), and goes back to following.
  - Caps:
    - at most 2 visits per dummy per bot per room entry;
    - stop all dummy play when P1 moves more than 350 px away or an enemy appears;
    - respawned dummies count as the same spot (key by x/y rounded to 20 px), so bots don't farm the respawns.
  - No XP comes from dummies, so this is cosmetic play. Keep it low priority below gold and food.

### 19.7 Dynamic follow formation
- **Problem:** fixed per-bot slots (side × offset by bot index) bunch the bots on one side of P1. The user's screenshot
  shows all three overlapping to P1's left.
- **Plan:**
  1. Each tick, build 4–6 candidate slots around P1:
     - behind and in front at ±90 px;
     - diagonals at ±70 px with depth ±35;
     - one further back at ±150 px.
     Drop slots that are inside a door/exit zone, beyond the entry door's interior side, outside the clamped screen span
     (19.5), on a table (19.4), or overlapping P1's hit lane during a fight.
  2. Slot claims: a bot that enters follow mode (returning from fight, gold, food, grass, barrel or dummy) takes the
     nearest free slot. Ties go to the bot that arrived first.
  3. Hysteresis:
     - keep the claimed slot while it's valid;
     - switch only when another free slot is more than 60 px closer for 500 ms, or the slot became invalid;
     - re-anchor the slot set to P1 only after P1 moves more than 40 px, so bots don't jitter as P1 shuffles.
  4. Spacing: if two bots end up closer than 30 px, the later one shifts to the next free slot.
  5. Log "ai: P2 takes follow slot k (x,y)" when a slot is taken or changed.

### 19.8 Other notes from the run
- Perf is fine: state work averages 0.011 ms/frame, max 0.49 ms, 0 frames over 0.5 ms. No errors.
- "seems stuck" (P2 ×9, P3 ×12, P4 ×13) mostly comes from tavern tables and furniture (19.4). P3 stuck-jumped on gold at
  (201,−202), probably on or behind a table.
- No fights, magic, combos, food, weapon pickups or grass happened in this session (no enemies; grass 0/4 was off screen),
  so those still need live verification.

### 19.x Facing-independent follow (user request 2026-11-20)
When P1 turns around, the bots currently run to P1's other side, because follow spots are relative to P1's facing. Planned: follow spots are relative to P1's position only (room-side and dynamic-slot rules still apply). A bot keeps its spot when P1 turns, and moves only if P1 walks away (beyond the re-centre threshold) or its spot becomes invalid (door zone, screen edge, table).

### 19.y Shop buying (user request 2026-11-20)
In shops (store counters `storeN`, item on a pedestal with a gold price sign; buy by standing at the item and pressing X), a bot buys only if its own gold is at least the price. Potions only when its own HP is low; weapons only if stronger than the bot's current weapon (weapons_table). Keep unique claims so two bots don't go for the same item at once, and never block the human at the counter. Until built, the existing no-X-near-shop guard stays.

### 19.z More magic, cluster-aware (user request 2026-11-20)
Raise the base magic chance. Count enemies in the bot's facing cone and depth band (e.g. within ~200 px forward, ±30 px depth). With 3 or more, cast with high priority when mana allows; with 2, a moderate chance; with 1, low chance, keeping a reserve so mana isn't spent on lone enemies. Respect the cast cooldown, and log `ai: Pn magic on cluster (n)`.
User clarification: the magic bar regenerates within seconds, so mana isn't a real limiter. Don't spam: use a per-bot cast cooldown of about 4-6 s (randomized), shorter for clusters of 3 or more (about 3 s), and for a single enemy a low chance with a cooldown of 8 s or more. Mana reserve still applies but is secondary.

### 19.w Arrows with B (user request 2026-11-20)
If a bot has arrows (read the per-player arrow count; the bow/arrows are a separate item), fire with B at enemies on the bot's depth line (±14 px) and beyond melee range (>130 px), facing them, with a cooldown of about 1-1.5 s. Don't fire when the human is in the line of fire? (Friendly fire is likely off, so this is just to avoid waste.) Skip the shot when the arrow count is 0. Arrows also break barrels (they count as hits), so they can be used for barrels when idle at range. Log `ai: Pn fires arrow`.
Bow/arrow pickups on the ground: when one is on screen and there's no close enemy, the nearest bot claims it (unique claim, like grass) and walks over to collect it. It yields if P1 is closer or moving toward it. The pickup type id still has to be identified from a live object dump.

### 19.v Revive fix (live bug 2026-11-20, high priority)
User: "if a player or bot dies they need to go revive them as soon as possible by tapping Y over their body". The user had to revive 2 bots themselves. Current code (botai.cpp) is wrong in two ways: (1) it presses X, but revive is Y; (2) it only switches to revive when no enemy is within 120 px (`down && near120 == 0`), so in fights it never revives. Fix: revive becomes top priority (above fight and food; only regroup when off-screen beats it), the nearest living bot claims each downed player (unique claim), it approaches to |dx|<40, |dy|<12 and taps Y repeatedly until the target is alive, then resumes. Verify the down-detection (`!alive && health<=0`) against the live log, and include P1.

### 19.u Double jump / air spin (user request 2026-11-20)
Pressing A then A again in the air does a mid-air spinning sword attack, which works like a double jump. Find in the ActionScript when it becomes available (likely tied to level or agility; the user's level-1 Green Knight has it, so it may always be available). Use it (a) to clear tables and obstacles (second A at the jump apex, ~200 ms) and (b) as an air attack on enemies close by or during a juggle. Respect the attack cadence, without spamming.

### 19.t Boss targeting: war machine / battering-ram boss (user report 2026-11-20)
On the wheeled war machine boss (ram head at the front, boss HP bar at the bottom of the screen), the bots attack the far/back side and hit nothing. Hits land at the ram head and along the lower front side under the head (the user's screenshot shows damage numbers there). They should target the head's damageable hitbox, re-reading it every frame because the boss moves on wheels, approach from the front at the head's depth, and step out of the charge path. General rule: for bosses, find the damageable child hitbox in the ActionScript and aim at it rather than the root position.

### 19.s Throws (user report 2026-11-20, about 21:40 MT)
The user threw an enemy: get close to an enemy and press Y with a direction held. Check the 21:40 track: lines in the next log for the exact input (grab range, stick direction, timing), then add an occasional throw (prefer throwing toward other enemies or away from the party; never at bosses) with a cooldown.

### 19.r Breakable log gates (user request 2026-11-20)
In the barbarian village, wooden log-wall gates (a skull on top) are breakable obstacles that block progress. When one is on screen and no enemies are close, bots attack it with melee or magic (free choice, magic respecting the cooldown), spread out along the gate so they don't stack. Identify gate objects in the ActionScript (they have HP and break into pieces) and keep them distinct from room-change doors/portals (ground type 400 and exit zones), which stay off-limits. Note: section 19 earlier listed "doors" as off-limits breakables. That rule is for room doors only, not breakable gates.
User tip: jump combos work well on log gates. A jumps followed by repeated presses (A then Y×6, or A then X×8, about 90-110 ms apart) keep the bot airborne and hitting. Gate attack pattern: randomly pick a jump+Y-spam, jump+X-spam, ground X combo or magic (cooldown applies).

### 19.q Mash out of the boss smash / pinned state (user report 2026-11-20)
The Barbarian Boss (barbarian village) can smash a player into the ground (they end up stuck head-down). The player escapes by wiggling the move stick left and right. Find the pinned/stuck state in the ActionScript (it likely counts stick direction changes). While a bot is in that state, alternate full left and full right on the stick every ~60-80 ms (no buttons) until it's released, then log `ai: Pn mashed free`. Check whether the same applies to other grab or stuck states.

## 20. Run 2 analysis (castlebots_v056_run2.log, 2026-11-20 21:18–21:47 MT) — research only, nothing built

Levels this session: 13 (21:22:55), 19 (21:26:41), 11 (21:29:51, war machine boss hp 650 from 21:35:22), 12 (21:43:55), 7 (21:44:18, Barbarian Boss hp 650). Game exited 21:47:48 MT after a quit from the pause menu.

### 20.1 War machine boss (level 11, 21:35–21:39 MT)
- The bots target the enemy *root* (x ± 55 px, root y). Boss hp 650 → 565 (21:37:21) → 461 (21:38:46); the log can't attribute who did the damage.
- The root jumped around (x 2316 ↔ 3351) as the cart rolled. The bots kept "nearest ~60 px", i.e. they parked at root ± 55 on whichever side was nearer to them, often behind the cart, which matches the user's report.
- The game's melee test (`f_MeleeCheckHit`, frame_2 ~16303) hits an enemy when the swing box overlaps **`e.x + e.zone._x * (e._xscale/100)` ± `e.w`**, the swing's y passes `e.fp_CheckYSpace` (humanoid: |e.y − y| ≤ 30 + g_nHumanoidZCheck; objects/large: y within `e.zone.y ± e.zone.h`), the vertical band overlaps `e.body_y + e._y − e.h … e.body_y + e._y`, and `!e.nohit && !e.jumping`.
- Fix (19.t): read `zone._x`, `_xscale`, `w`, and `zone.y/h` for the target. Aim at hit-centre ± (w + 25) on the side the boss faces (its head), with y clamped into the y band. Refresh every frame and skip while `nohit`.
- P2 kept fighting at 3% hp (21:37:16–21:38:10) and died. Add low-hp behaviour (block/back off, use a potion if one is equipped).
- Magic splash fired three times in about 1 s by all bots when "3 enemies close". Cooldown needed (19.z).

### 20.2 Barbarian Boss (level 7, 21:44:18–21:47:23 MT): why it went bad
Main cause: **bots pinned by the smash and never escaped.** The position stays frozen while the AI keeps holding one direction and logging "seems stuck; jumping …" / "stuck going …":
- P2 at (134,-80): 21:45:23 → ~21:46:12 (about 50 s), through follow, regroup, and revive P4 modes.
- P3 at (-394,-3): about 21:46:02 → 21:46:44.
- P4 at (-257,-32): 21:46:04 → 21:46:26; then at (51,-124): 21:46:34 → 21:46:58 (while in "revive P1").
- P2 at (-186,-104) with **hp 0 but not flagged down**: 21:46:23 → 21:47:11. It cycled revive/food/fight while dead-ish (pinned at 0 hp; the death resolves only after release). At 21:47:11 it logs "is down".

Knock-on effects:
- Leash breaks (P1 moves 400–600 px away) give regroup/revive goals that a pinned bot can't reach. Then 8 s goal blacklists.
- P1 (human) went down at 21:46:18 at (-30,-92). No bot reached them: they were pinned or flipping revive↔fight (near120).

Deaths: P2 down about 21:44:40–21:45:23 (revived), P4 about 21:45:39–21:45:44 and 21:45:51–21:45:58, P1 21:46:18 (never revived), P2 21:47:11. The user quit at 21:47:20.

### 20.3 Pinned ("burried") mechanics (ActionScript)
- The smash sets `burried=true; nohit=true; gotoAndStop("burried")`.
- In `PLAYER/scripts/DefineSprite_1680` frames 30–37, each frame has an enterFrame that advances **only if a specific direction is held**: 30 R, 31 L, 32 R, 33 L, 34 R, 35 L, 36 R, 37 L. Frame 30 `stop()`s for human-controlled players (all our bots count as human). Frame 41 clears `burried/nohit` and calls `f_EndHang`.
- So escape = **R, L, R, L, R, L, R, L**. Each must be held for at least 1 game frame (≥ 34 ms at 30 fps). Holding one direction gets you nowhere, which is exactly what the bots did.
- Fix (19.q): detect pinned by reading the `burried` property (preferred; or the `_currentframe` label). Fallback heuristic: h == 0, position unchanged > 600 ms while a stick is held. Then alternate full R / full L every ~70 ms, starting with R, no buttons, max 3 s, and log `ai: Pn mashed free`. Suppress the stuck/jump/blacklist logic while pinned.

### 20.4 Human inputs (track lines)
- Revive: Y×2–4 standing on/next to the body.
  - 21:33:42: |dx| 20, dy 0.
  - 21:38:46: |dx| 20.
  - 21:39:07–09: dx 0, Y×4 over ~1.2 s.
  - The game needs |dx| < 60, |dy| < 20, on the ground (frame_2 f_StompRange; only fp_Fierce = **Y** reaches it; X never revives).
- Throw: ~21:40:08–09 and 21:41:39–40. Y with the stick held toward/away (±90+), then up, right next to an enemy. Game rule: enemy within |dx| < 30, |dy| < 20, not knocked down, `grab && !beefy` → `fp_ThrowAction`. A knocked-down enemy gets stomped instead.
- A-A air spin: 21:38:54–21:39:07, A then A again while airborne.
- Log gate: 21:42:36–47, A then Y spam while airborne (h −144 … −18), staying up.
- Stick wiggle: there was no human pin this session, so we have no human wiggle sample. The AS above is authoritative.
- Pause menu: at 21:47:17 the pause was opened from the **keyboard** (port 4). Keyboard down×5 + A then worked and quit the level. This supports the user's theory: the keyboard works when its own port paused. A controller pause still owns the menu to that pad.

### 20.5 Down / revive detection
Detection works ("Pn is down (hp 0); waiting for a revive" at the right times). Bots failed to revive because:
1. they press X, not Y;
2. revive only when `near120 == 0`, so they flip revive↔fight every few hundred ms in a fight;
3. several bots go to one body (no claim);
4. stuck/pinned bots get goals blacklisted;
5. a bot with hp ≤ 0 that is not flagged down (pinned at 0 hp) still picks revive/food/fight. Treat hp ≤ 0 as "not acting" except for the mash-out.

### 20.6 Arrows / bow (ActionScript)
- B = `button_projectile` uses the **equipped item** `zone.equippeditem`:
  - 1 = bow (requires `hud_pt.item_unlocks[1]`, unlimited arrows; there is no arrow count);
  - 8 = bombs (`zone.bombs`);
  - 9 = potion (`zone.healthpots`, heals when hp < max).
- Items cycle with `button_l2`/`button_r2` (`f_ItemToggle`).
- Bow pickup = ground item `item_type == 11` (f_GetPickup): it sets `item_unlocks[1]=true; equippeditem=1`.
- Weapon drops are 10/14; 14 needs X held (button_punch1). Gold is 8/9/13.
- So 19.w becomes: fire B only when `equippeditem == 1 && item_unlocks[1]`. Go collect `item_type 11` items with a unique claim. Optionally use the potion item (9) at low hp.

### 20.7 Recommended v0.6.0 build order (worst failures first)
1. **Revive with Y, top priority**: claim one body per bot; ignore near120; approach |dx| < 40, |dy| < 12; tap Y every ~150 ms until alive. Include P1. Treat hp ≤ 0 as not-acting.
2. **Mash out of the pin**: read `burried`, alternate R/L at ~70 ms, and suspend stuck/blacklist/leash logic while pinned.
3. **Boss hitbox targeting** from `zone._x / w / zone.y / h`, on the facing side, refreshed every frame.
4. **Low-hp survival**: back off/block at < 15% hp in a boss fight, and drink a potion if equipped.
5. **Magic cooldown** (19.z), to stop the triple splash.
6. **Edge clamp / jump sooner on obstacles** (19.4, 19.5), plus the barrel object-list fix (19.3) and log gates (19.r).
7. Throws (19.s), bow with B / bow pickup (20.6), A-A air spin (19.u), dummies (19.6).
8. Dynamic facing-independent follow (19.7/19.x), shop buying (19.y), pause hand-off rework (20.4).

## 21. v0.6.0 — everything from sections 19 and 20 (built 2026-11-20 22:23 MT)

User change from the plan: **no backing off at low hp.** Bots keep fighting; under 35% hp, when being attacked (hit in
the last 1.5 s, or an enemy within 90x25 px facing them and swinging / within 70 px) they hold LT (guard) for 400 ms
60% of the time, then attack again (cooldown 0.9–1.3 s). An equipped potion is drunk with B at low hp (RB cycles items
to find it, max 6 presses per 20 s).

Decision order per bot tick (botai.cpp BotAiTickInner):
1. Down (`!alive`): no input. hp <= 0 but not down yet: no input.
2. Pinned (`burried`, or a guess: two stuck-jumps that never left the ground): stick full right/left alternating every
   70 ms (PLAYER frames 30..37 advance on R,L,R,L...). Stuck/blacklist logic and the door guard are suspended.
3. Revive (top priority, ignores enemies): `AssignRevivers` gives every downed player (P1 included; `!alive && health<=0
   && hud_pt.active`, body on screen) the nearest free bot, one bot per body, kept while valid. The bot stands 22 px
   beside the body and taps Y (f_PunchSet2 -> f_StompRange cpr: |dx|<60, |dy|<20, on the ground).
4. Regroup (leash broken) -> food -> **fight** -> better weapon -> bow pickup (item 11, bot without a bow, one bot,
   yields to a closer P1 without one) -> weapon wall -> **shop** -> **gate** -> props/grass -> gold -> **dummy** -> follow.

Fight: aims at the real hit box (enemies: x + zone._x*_xscale/100 +- w; objects: hitzone.x +- hitzone.w), stands
hw+38 px to the side (bosses: the side they face, i.e. the head), depth inside zone.y +- zone.h for f_ObjectCheckYSpace
users (war machine) 10 px in from the edges. In reach = |dx| <= hw+60 and in the band. Big bosses moving > 150 px/s
toward a bot within 380 px make it leave the band by 45 px ("dodging the boss's charge").
Magic: per-bot cooldown 3–3.6 s for 3+ bunched enemies (cone 220 px ahead or within 120), 35% / 4–6 s for 2, 8% / 8–10 s
for a single enemy at >= 50% mp; projectile when 2+ are lined up (4–6 s) or 25% single (8–10 s); any two casts by
different bots >= 800 ms apart; one roll per second. Throws: 25% roll every 5–8 s on a grabbable, standing, non-boss
enemy: step to < 28 px and press Y with the stick toward or away. Bow: B when the bow is equipped (item 1) and the enemy
is lined up 130–450 px away (RB to equip). A,A air spin (combo_unlocks[1]) mixed into attacks and table jumps.

Movement: goals clamped to the real screen edges (main.left/right +- safe_screen_size*scale_mod, 20 px inside);
targets past them skipped. Tables: BSP segments 1000/1001 checked 40 px ahead (20 px in depth) -> jump early (A held
250 ms), committed to that direction for 1.5 s. Blocked (< 3 px in 150 ms while holding a direction) -> jump; at the
screen edge -> step back toward P1 for 600 ms. Follow: 8 facing-independent spots around an anchor that only moves when
P1 moves > 40 px (+-90,0 / +-70,+-35 / +-150,0, far ones last), each claimed by one bot, switch only if another is
60 px closer for 500 ms; spots in door zones, off screen, across a table, or on the door side near a door are skipped.

Objects: game["object"+n] for n = 1.._root.object_index (the old object_pt list was stale). Kinds by punch_function
identity: f_HitBarrel / f_HitRoundTable / f_HitRoundTableChair = prop (X taps, one bot each), f_HitDummy = dummy (each
bot claims a different one, 3–6 hits, 20 s cooldown, max 2 visits per room, leaves when P1 is > 350 px away),
n_health/n_health_max without `locked` = gate (everyone, spread over its depth band; jump+Y spam, jump+X spam, XXX or
magic splash). Room doors/portals stay off-limits (door guard unchanged).
Shop: only with own gold >= price; potion (item 9) only under 50% hp and < 5 potions; a weapon only if stronger and
allowed by level; one bot per counter; never while P1 is within ~100 px of it; X pressed once when the counter is
locked to the bot (mode 3), success checked by gold dropping, max 2 tries. The no-X guard stays for every other case.
Room entry: the hold clock pauses while the bots aren't ticked (game paused); the entry door doesn't count as "P1 at
the door" until 4 s after the hold ends.
Pause-menu keyboard: hand-off removed (vanilla behaviour); see 20.4.

Tests (Wine): doortest 1–4 PASS, grasstest PASS, racktest PASS, kbtest PASS (vanilla), statetest (new fake: objectN,
punch_function ids, gates, dummy, hitzone/zone, main edges, a_BSP, burried/gold) V060 STATE PASS avg ~0.08 ms,
aitest variants (revive is now Y), new v060test: revive, unpin, hitbox + charge dodge, guard, magic cooldown/stagger,
claims (barrels, dummies, bow), shop, table jump, follow spots — all PASS.
Unverified live: burried read, zone/hitzone reads and _xscale facing, function-id classification, main edges, a_BSP
read, RB item cycling, air-spin timing, store lock/buy, combo_unlocks, hud_pt.active.

### 22.a Boss reward chest (user request 2026-11-20, post-v0.6.0)
After a boss fight a giant treasure chest appears (seen after the Barbarian Boss). Bots should attack it (spread around it, X combos, jump+Y/X spam, no magic needed) until it bursts, then collect gold as usual. v0.6.0 excludes chests from breakables, so add an exception for the boss reward chest. Identify it in the object list or ActionScript, and keep ordinary locked chests and room doors excluded.

### 22.b Princess brawl / player-vs-player at the end of a boss level (user request 2026-11-20)
After a boss fight with a princess, all players must fight each other (the winner gets the kiss), and the bots stand idle there in v0.6.0. Detect the brawl state in the ActionScript (a PvP flag, princess present, enemies are crowd only). While it's active, treat the other players (including P1) as fight targets using the normal fight AI (combos, guard, magic, throws, jumps). Spread targets so it isn't 3 bots on P1. Stop at once when the brawl ends (a winner is decided or the flag clears) and go back to normal teammate rules: revive, never hit teammates. Revive logic stays off during the brawl if the game treats KOs differently there; verify.
Winner: if a bot is the last one standing, it walks to the princess (read her position) to trigger the kiss (check whether walking into her is enough or a button is needed). If P1 wins, the bots idle out of the way and never walk to the princess.

### 22.c Level-up stat screen (user report 2026-11-20, BLOCKING)
At the end of a stage, a character who leveled up gets a stat screen (Strength/Magic/Defense/Agility bars, an "xN" points counter, and "A Continue"). The game waits for that player's input, so bot players leave the game stuck there, because the bots send no input in menus. Fix: detect this screen per player (it only appears for players who leveled). For a bot, navigate with the stick/d-pad to the stat that has the fewest points (balanced spending; ties go Strength, Magic, Defense, Agility), press RIGHT once per point to assign it (per the user, "moving a spot to the right"), repeat until the counter is 0, then press A to continue. Read the points and stat levels from game memory and use feedback (check the counter drops) rather than blind presses. This is an exception to the no-input-in-menus rule, for that bot's own stat screen only.

## 22. v0.6.1 (2026-11-20)

### 22.c Level-up stat screen (blocking; done first)
- Source: MAP / MAP_NEW f_InitStatScreen / f_StatScreen. The screen is a child clip of `_root.loader` (sprite 334 on the
  loader's "stats"/"stats2" frames), one player at a time (`loader.stronger_player`). Fields: `player` (= `_root.hudN`;
  `xpgained` = points left, `port` 1-based), `playernum`, `pos` 1..4 (Str, Mag, Def, Agi), `stat1..4.oldstat/newstat`
  (max 25), `areyousure`, `statscreen_ready`, `highlight`.
- gamestate: new job phase `kJobMenus` (map only: not in a level, not character select) scans loader children for a clip
  with `stat4` and fills `GameSnapshot::stat` (active = found, valid and not ready).
- bots.cpp `StatScreenDrive`: only the bot whose pad is the screen's port (`port == gamePad + 1`) presses, and only while
  the screen is up. Waits 800 ms, then per point: target = lowest stat < 25 (ties Str, Mag, Def, Agi); up/down (d-pad +
  stick, shortest way round) until `pos` changes to it, RIGHT until points drop / the stat rises; every press is 100 ms
  + 120 ms release and waits up to 700 ms for the game to show it; 8 failures in a row = gives up and logs. Points 0
  (or everything at 25) -> A, and A again on "are you sure". GameUiBlocked (pause) still zeroes it (logged).
- No other menu input: in a level, character select, other players' screens and the pause menu stay hands-off.

### 22.a Boss chest
- `game.bosschest` (set up by the boss's death clip: f_AddObject + f_SetChest: treasurechest, health 3, uniquehit).
  The objects phase marks it kind 5 (also read directly if it isn't in the objectN list); ordinary chests stay kind 0.
- botai: kind 5 is handled like a gate (everyone may hit it) but first in priority, bots split to both sides (rank
  parity), patterns X combo / jump + Y spam / jump + X spam (no magic). Log: "attacks the BOSS CHEST".

### 22.b Princess brawl
- `_root.vs_fight` (f_VSPrep, active_players > 1; cleared at the score tally). KO in vs is final (death clip stops).
- botai `BotAiTick` wrapper: while vs_fight, each bot picks one other alive player (distance + 200 per other bot already
  on that player; 2.5 s hold, small stickiness) and runs the normal AI on a snapshot copy whose only enemy is that
  player (no props, pickups, shops, rack; downed players marked hud-inactive so no revives). KO'd bot: no input.
- Last one standing (a bot): walks to the princess (clip in game2 with an `achievement` property, found by a budgeted
  child scan; f_KissClosestPlayer needs |dx| < 40, |dy| < 10, on the ground; no button). P1 wins: bots are KO'd anyway.
- vs_fight off -> back to teammate rules immediately (logged).

### v0.6.1 live-log fixes (from the v0.6.0 run)
- Function ids not found on `_root` live: RawCell now also accepts the third cell word for object cells; one-time
  "state: lookup ..." diagnostics for f_HitBarrel, f_ObjectCheckYSpace, a_BSP, object_index; dummy fallback from the
  f_SetDummy signature (no health, has_shadow, weight 2, not uniquehit); objCheck also from `nofight` + zone height
  (f_UnresponsiveDefaults: big bosses like the war machine).
- Camera pans: when P1 is outside the screen edges the bots hold still (no stuck jumps / clamping / pin guesses).
- Pin guess only with an enemy within 220 px or a boss in the room.
- a_BSP still not located live (defined in MAIN frame_3; the new lookup log line will show what the cell is).

### 22.d Glow / taunt with R (user request 2026-11-20, planned)
Holding R (right trigger or RB; check which in track: lines) makes the character glow (green aura), standing or running. It's just for fun: bots sometimes glow at random when idle or following (not mid-fight or during a revive), held for 1-3 s with a cooldown of about 20-40 s per bot. When P1 glows, 0-2 bots copy within about 0.3-1 s (randomised who), and occasionally (about 20%) all 3 join. Make sure R doesn't clash with item cycling (RB) or the use of LT/RT elsewhere.

### 22.e Sprint and sprint attacks (user request 2026-11-20, planned)
There's no sprint button. Holding a direction for about 1 s builds up into a sprint, shown by a bigger dust cloud and footprints spaced further apart. A sprint attack (level 4 or higher) is X (lunge) or Y (dive) while sprinting, and it's strong against bosses and beefy enemies (4 hits). Plan: when catching up, or closing on a target more than about 1.5 screen-widths away, hold the stick steady with no direction wobble so the sprint builds up. Use the sprint X or Y as an opener on bosses and beefies when the bot's level is 4 or higher. Check that follow logic doesn't reset the stick every frame and kill the sprint. Also: the wiki says RT = Magic, so 22.d's glow is just holding the magic button with no attack.

### 22.f Mounts and animal orbs (user request 2026-11-20, planned)
Mounts: a bot rides a free mount (deer, camel, etc.) only if the human isn't riding one or heading for it. How to mount needs checking: walk onto it, maybe with A. A jump dismounts. While riding, all the bot's attacks work: B arrows work, and Y makes the mount attack. Dismount after a timer (about 20-40 s, randomised), or when the bot gets stuck or reaches a door or gate where riding blocks. Only one bot per mount.
Animal orbs (companions, e.g. the green Frogglet in the screenshot): pick one up when the bot has none, and leave it for the human if the human doesn't have one yet. Find out how pickup works: maybe walking over it or pressing a button; it may be a world object that follows its owner. Discover the mount and orb clips (rider/owner field) from the user's track: logs.

### 22.g Small chests + magic frequency (user note 2026-11-20, planned)
Regular small treasure chests (yellow-green, as in the jungle-ruins screenshot) should be broken open by bots like the boss chest (22.a): attack until it opens. Check whether the 22.a detection already covers small chests in the v0.6.1 log. Also, the user reports bots still aren't using magic much in v0.6.1. Review the magic gating (cooldown, mana threshold, bunched-enemy condition) in the log and raise how often they cast without spamming.

### 22.h Deer-ride barn stage: jump the logs (user note 2026-11-20, planned)
On the barn stage the troll chases you and everyone rides deer, with rolling logs coming at you. Bots should jump over the logs: detect an incoming log clip and press A at the right distance, and mirror the human (jump when P1 jumps, or about 0–150 ms after). Riding here is forced, so A jumps rather than dismounts. Look for the log clips and the jump state in the user's run near 11:50 PM on 2026-11-20.
- 22.d update (user, 2026-11-21): the random R glow (the magic mist) happens ONLY when the bot is idle and no enemies are around. Copying the player's glow follows the same rule: never during combat.
- 22.d CANCELLED (user, 2026-11-21 9:04 AM): scrap the whole glow/magic-mist plan; the user is happy with the bots as they are. Do not build it.

## 23. Cross-mod issue review (from Tech/ShreddedBots+CosmicBots and Modder/RageBots, 2026-11-21) — PLAN ONLY, nothing built
Applies / planned:
- 23.a (their #9) Controller counting. XInput has only 4 indices, and bots take free ones from the top down (3, 2, 1). Steam Deck, Steam Input, DS4Windows or DSX duplicates can fill indices, leaving no room for P3/P4 bots. Plan: the F7 menu shows "no free controller slot" per bot instead of failing silently; log the real-pad census; README tells users to turn off Steam Input or close remappers; optional ini HideDuplicatePads (off by default) to mask chosen real indices.
- 23.b (their #2/#3) Steam Remote Play: guests arrive as Steam virtual pads, and a bot could take the index a guest needs. Plan: if steam_api.dll is loaded, query SteamRemotePlay session count (GetProcAddress, no link-time dependency) and refuse to plug in bots (or unplug them) while a session is active; log it. No console window is used (DLL, file log only), so #2's focus issue doesn't apply.
- 23.c (their #3) Title-screen input fallback (Ryan wants this in all mods): after N s at the title with no player added, ini-configurable, 0 = off; skip while Remote Play is active. Needs design for CC's keyboard port 4.
- 23.d (their #8) Standing rules. Bots are already OFF by default and each Pn toggle only affects its own slot. NEW: online play. CC has online co-op and we don't block it. Plan: detect an online lobby (lobby_player is_local == 0 for any player) and keep bots unplugged online. There's no telemetry or Discord in the mod (confirm in the README). README.txt in plain text for Notepad, official Steam copy only.
- 23.e (their #10) Fullscreen overlay. Our ImGui overlay draws inside the game's own D3D9 EndScene, so it should show in exclusive fullscreen too, unlike RageBots' separate-window case. Plan: test in exclusive fullscreen and handle D3D9 Reset/device lost there (alt-tab).
- 23.f (their #19) Health or stats resetting between stages: check that low-health guard logic reads the game's own max health each frame rather than a cached one, and that it survives level-ups (max health grows with stats).
- 23.g (their #21) Learned floor bounds on non-flat floors: CC floors come from level geometry (a_BSP, still unresolved, see table jumping); don't hard-learn depth limits; prefer live reads. Review when a_BSP lands.
- 23.h (their #14) Spawn-pose false hazards: the pinned/buried and stuck detectors should ignore a bot's first ~2.5 s after spawning or reviving. Quick guard.
- 23.i (their #12) Optional mid-game swap of a real pad into a bot slot: possible later, off by default.
Not applicable: #1 (.NET loadFromRemoteSources: we're a native DLL), #4 (CC has no arcade Continue prompt), #6 and #7 (CosmicBots-specific), #11 (single Steam binary), #17 (no friendly fire outside the princess brawl), #22 (magic doesn't drain recoverable health). #13 (caged enemies) and #20 (heavy-enemy lanes) are worth watching in logs, but there are no known cases yet.
- 23.j BUG (user, 2026-11-21, deferred): with all bots ON, sometimes only 3 of the players showed up and it took a couple of game restarts to get all of them. Likely related to 23.a (no free XInput index, or a sticky index colliding with a real pad or the keyboard port). Check the xinput: "plugged in"/"no free index" lines in that session's log. User says: worry about it later, focus on gameplay first.

### 22.i Air combos / juggling (user request 2026-11-21, feasibility asked, planned)
The user wants bots to juggle airborne enemies. The source inputs came from an AI summary and need checking against the wiki Combos page and the user's track: logs. Rough ideas: an uppercut launcher (X then Y), then jump plus a Y,Y heavy loop / X,Y,Y flight loop; A,A spin on heavyweights. Needs: the enemy's airborne/height field and weight class (light/medium/heavy/beefy) read live, combo unlock levels per bot, and input timing paced to animations (not raw presses). Approach: after a launcher, if the target is airborne and in reach, run a small juggle state machine with a timeout and abort if a hit fails to connect. Keep it occasional and mixed with normal attacks, not every fight.
- 22.i ON HOLD (user, 2026-11-21 10:04 PM): NOT in the next build; only pick it up when the user asks about air combos again.
- RULE (user, 2026-11-21 10:05 PM): do NOT change the bots' current jumping and attacking behavior — it's good. New features (sprint attacks, mount attacks, chests, deer log jumps) must layer on top without altering the existing jump/attack logic.
- 22.g UPDATE (user, 2026-11-24): DROP "use magic more". Keep current magic behavior as is, EXCEPT: only increase magic use when the bot's magic damage (Magic stat) exceeds its weapon damage (Strength stat/weapon). Otherwise, no change to magic. Small-chest breaking stays in the plan.

## 24. v0.6.2 changelog (built 2026-11-27 MT) — sections 22.e–22.h
Not in this build: air combos (22.i), the glow (cancelled), the §23 cross-mod fixes, the 3-of-4 bug.
The v0.6.1 jump/attack brain (`BotAiTickBody`/`BotAiTickInner`) is unchanged; the new behaviour is a layer
(`BotAiTickLayer`, botai.cpp) that runs on its finished output. The only edits inside the brain are: kind 6 handled
like kind 5 (chests), the magic chance/cooldown numbers when magic beats the weapon, and saving the goal (`tgtX/tgtY`).

**Game state (gamestate.cpp)**: new `kJobRide` phase after Doors (budgeted, resumable):
* mounts `horse1..`, `mount21..`, `mount31..`, `mount41..` (counts `total_horses`/`total_mount2..4`, ≤6 each, active only),
  ridden = a player's `horse` points at it (or its `rider`'s `horse` does and the rider is alive);
* players: `horse` (+ `h`, `mount_type`), `pet`, `dashing`, `magic_pow`, `punch_pow_low`, `hud_pt.animal_unlocks[]`;
* free animal orbs `animal1..` (`total_animals`, state 150, no owner; ignore_timer ones are listed too);
* `_root.AutoRun`; deer chase (AutoRun or level 22): `log1..3` (_x/_y, `hitzone` box, `top`/`bottom` gap), `monster` x;
* objects: an ordinary chest (`treasurechest`, health > 0, not locked) is breakable kind **6**;
* snapshot every 33 ms (not 100) while the deer chase's logs are on screen;
* log lines (for checking the live fields): `state: mounts …`, `state: free animal orbs …`, `state: P# is riding / is on foot`,
  `state: P# has/lost an animal orb`, `state: P# sprinting (dashing)`, `state: AutoRun ON…`, `state: logN at …` (every 4 s).
* `Indexed()` got the horse/mount2/mount3/mount4/animal name tables (without them the reads would have been inert).

**22.e sprint**: on a catch-up of > 300 px (follow, regroup, fight, gold, food, weapon) with no buttons, the stick is
locked full-tilt in one direction until < 120 px, the goal flips side, or the brain lets go for > 250 ms (no doors
within 260 px, no edge-back, no camera-pan hold, no queue). If the game's `dashing` flag is known to read (seen true once)
and is still false after 1.2 s: one tap-and-hold boost (50/60/50 ms), at most every 3 s. Opener (level ≥ 4, `dashing`):
a boss/beefy enemy straight ahead (gap hw+30..hw+140, |dy| < 16) → sprint X (lunge) or sprint Y (dive), 50/50, 6 s cooldown.

**22.f mounts**: a bot with nothing to do (follow/idle/gold, entry hold over) walks to a free, on-screen mount within
300 px that no human is within 120 px of (or within 250 px and facing), not claimed by another bot, not in a door zone;
at |dx| < 18, |dy| < 6 it taps A (f_HorseWaitCheck). 3 tries / 8 s, then the spot is skipped for 30 s.
Riding: the brain's A presses are removed (A dismounts); 30 % of fight X presses become Y (mount attack / rider
heavy); B arrows (bow equipped only) at foes 120–600 px ahead in line, every 2–3.5 s. Dismount (A) after 20–40 s, when
stuck 1.5 s, in gate/weapon-wall/shop/weapon mode, within 200 px of a door, or when it is a reviver; then no mounts
for 30–60 s. If `horse` still reads set after 3 dismount presses, it is treated as stale (ignored until it changes).

**22.f orbs**: while any human has no pet, bots keep out of a 100×40 px box around every free orb (stick steered
off it). When every human has a pet, the nearest pet-less bot walks to an orb it can take (`unlock` or its unlock bit;
unknown unlocks = try) within 350 px; 6 s / 8 s timeouts, then skipped for 30 s.

**22.g**: small chests (kind 6) are hit like the boss chest (both sides, chest patterns, no magic), priority after
the boss chest (-5000 vs -10000). Magic: if `magic_pow` > `punch_pow_low` (both read): 2-enemy splash 60 % (was 35),
single-target splash at mp ≥ 35 % with 25 % (was 50 %/8 %), single projectile 45 % (was 25 %), cast cooldowns × 0.6;
otherwise exactly the v0.6.0 rules. Logged once per change (`ai: P# magic beats its weapon…`).

**22.h deer chase** (AutoRun, or level 22 while riding with logs): the brain's A is removed (no stuck jumps in the
intro; no A at all until the bot is on the deer). Per log, the gap from the bot to the log's slanted hit edge
(f_DiagonalCollision) and its closing speed are tracked across snapshots and extrapolated to the frame; A (110 ms) when
contact is 0–180 ms away or the edge is already on the bot, if the bot's depth is inside the hitzone. Logs with a
top/bottom gap: no jump, the bot steers into the gap from 700 px out. P1's jump → the bot jumps 0–150 ms later.
≥ 550 ms between presses. The bot stays at ≥ P1.x − 30 and ≥ troll.x + 15.

**Tests**: test/v062test.cpp (chest, deer ×3, mount ×4, orb ×2, sprint ×2, magic) and statetest V062 STATE
(mounts, orbs, chest kind 6, player fields; DEER=1 adds AutoRun, logs, hitzone, gap, troll). statetest's
breakable count is now 28 (the ordinary chest counts). Build: `EXCL="gamediag xinput_virtual hooks" test/mk.sh` for
statetest, v061test, v062test.

## 22.i v0.6.3 (built 2026-11-27 MT)
Layered on top (BotAiTickLayer -> post layer); existing jump/attack logic untouched.
- **Ledge unstick**: no closer to P1 for 3 s while walking -> walk P1's recorded path (trail, per room); no path -> two-leg probes
  (up then toward P1, down then toward, away then toward).
- **Deer wiggle**: the layer owns stick x in AutoRun: one target, 40 px deadband + hysteresis (was flipping at P1.x-30).
- **Bat**: player clip frame 189 ("bathead") -> tap X every 50 ms until free (f_AnyButtonPressed counts press edges).
- **Potions**: hp < 40 %, potions > 0, on the ground, not mid-combo: RB until item 9, B, RB back to the previous item (bow). 8 s cooldown.
- **River (LEVEL23, also _root.level 102 once the Catfish spawns; `kingboat` tells them apart)**: board free rafts log1..4
  (A when |dx|<30 |dy|<12; chasejump so A doesn't dismount; one bot per raft; leave one P1 is next to); rocks rock1..4:
  step out of the lane, jump if < 160 px.
- **Catfish** (p_game.boss; f_Boss/f_HitCatFish): hits outside stun_timer do 25 % (his "guard"). Priority:
  1. hairball p_game.punch1_1 active -> go break it (overrides everything; it spawns at boss.x-250, drifts x-3/frame, breaks on the boat at boat.x+200);
  2. charge (moving > 25 px/snapshot) in our lane -> step > 34 px out, hold until he's past;
  3. bear slap (mode 4/2 -> 1) -> keep moving, no guard;
  4. stun_timer > 18 -> the brain unloads (combos, magic by the magic-vs-weapon rule); 1..18 -> back off with LT;
  5. else stand in the boat's lane (cannonball stuns only if |dy| < 25 to him; he chases his prey's y) at boat.x+420+25*slot,
     never within 230 px of him, face him and hold LT (guard) while he jabs (mode 4 / busy). A free raft within 220 px: board it first.
  Fields read: boss x,y,health,health_max,mode,stun_timer,busy,default_y; kingboat x,_y; punch1_1 active,x,_y. Logged as `state: catfish ...`.
  Unverified in game: kingboat._y as the cannon lane, boat front ~ boat.x+200, LT = guard.
- **Tests**: test/v063test.cpp (bat, potion x2, raft x2, rock, catfish: hairball, guard, stun, bear, charge). Build with test/mk.sh.

#### 22.i (cont.) Shop buying + bombs (v0.6.3, NOT installed)
- Cause of "bots never buy at the thieves' store" (log 2026-11-27 15:15:52): store reading was fine (4 stands, prices, mode 2),
  but the v0.6.0 "want" rules only took a potion below 50% hp or a stronger weapon. Bombs (item 8) were never wanted, the
  bots were at full hp, and stand 41 is a weapon weaker than theirs, so nothing qualified and they just followed P1.
- Fix (brain shop pick): potion if potions < 2 (or < 5 when below 50% hp); bombs if bombs < 3; weapons unchanged. A bot only
  shops while P1 is within 650 px of the stand, so it leaves when P1 leaves. Unchanged: own gold >= price, one bot per stand
  (g_shopClaim), never a stand P1 is at/near, one purchase per stand per room visit, X only at a locked (mode 3) stand.
- Bombs (post layer, same state machine as potions, o.potItem 8/9): in fight mode, on the ground, no magic/jump/guard on the
  pad, not in a store/AutoRun, 6 s cooldown, with 3+ enemies within 130 px x / 35 px y (or a boss/beefy close): drop the queued
  X/Y combo, RB until equipped == 8, B, then RB back to the previous item (the bow). After the last bomb equipped becomes 0,
  and it keeps pressing RB until it's back on the bow.
- Tests: v063test `shop` (thieves' store layout from the log: bombs + potion bought, no weak weapon, caps, P1's stand untouched;
  P1 far away -> follow, no buying) and `bomb` (throw one, back to bow; last bomb -> bow; lone enemy -> no bomb). All suites pass.

#### 22.i (cont.) Vine climb + door in the middle of a room (v0.6.3, NOT installed)
- Vine climb (level 20, rainy cliff, log 15:35:34-15:36:12): P1 jumped onto a narrow strip at about x 5476-5530 and
  climbed from y -145 to -501. The bots' follow slots were 60-110 px to the side (goals like (5445,-485)), so they walked
  straight up into the rock beside the vine and stopped at y -240..-266 with x 5447-5468, 10-30 px left of the strip.
  The 13 s after that was a pause. On the 2nd try P1 came back down, and P2 drew a slot on the right (5531,-219) that
  happened to line up with the vine, so the others then followed. Fix (layer): when P1 is 110+ px above and P1's
  recorded path from the point nearest the bot rises 100+ px with little sideways travel (< 0.8 x rise), the bot walks
  P1's exact points one by one at once (no 3 s wait). On steep bits it lines up within 14 px of x before pushing up,
  leaves out the brain's stuck jumps unless there's been no progress for 0.9 s, and stops once it's up with P1. Players
  don't block each other in this game, so there's no one-at-a-time queue.
- Cave not following (level 21, 15:37:35-15:38:05): the bots stood still for 30 s at (1912,-438), (1919,-501) and
  (1860,-470), logging "won't walk into door 3" and "seems stuck". Door 3 (the one they came in by, x 1701) sits in
  the middle of the room, with door 1 at 281 and door 4 at 4220, and the walk-in spot was unknown. DoorInterior took
  "the side the other door is on", which was door 1, so it treated left as the room. That put everything 0-300 px right
  of door 3, which is where the bots were and the way P1 went, inside the door zone, and DoorGuard zeroed the stick
  (and the jumps). Fix: when a door has doors/exits on both sides, the room is the side P1 is on (or just the small
  60 px box while P1 is right at it).
- Tests: v063test `climb` (vine strip; both bots up in about 6.7 s vs about 11 s with the plain unstick; door in the
  middle: the old code reproduces the exact freeze at x 1912/1919/1860, the new code follows; going back past the door
  works). All suites pass.

### (cont.) Vine/ledge descent (level 20, 15:45 MT log)
Cause: P1 walked the cliff top in the back lane (y ~-570..-583) and stepped off at x ~5510-5530, dropping to y -171.
The bots were standing in the front lane (y -529/-530). From there the wall blocked them at x ~5600, and the old unstick
logic just kept stuck-jumping left. Fix: the climb layer also triggers for P1 going DOWN. It follows P1's trail point by
point, and when it finds a drop (one trail step of 90+ px down) it first moves onto the lane P1 stepped off from (the
point before the drop), then pushes in the travel direction plus "down" to step off. Non-drop paths need a rise of 100 px
going up or 140 px going down, with sideways span < 0.8x the rise. Tests: drop scenario 2.0/1.8 s (old code 5.2 s),
vine-down 2.7 s, vine-up 7.0 s (old unstick ~11 s).

## 25. v0.6.3 changelog (built 2026-11-27 MT)
Included:
- Ledge unstick: after 3 s with no progress, follow P1's recorded trail.
- Deer wiggle, bat (22.x), potions (drink when hurt), river logs/rocks/raft, Catfish boss handling.
- Shops: bots buy with X. Potions if < 2 (or < 5 when below 50% hp), bombs if < 3, only while P1 is within 650 px of the stand.
- Bombs: thrown at 3+ grouped enemies or a close boss/beefy enemy (6 s cooldown). RB to select, B to throw, RB back to the previous item.
- Cave door fix: a door in the middle of a room uses P1's side for "interior", so bots no longer freeze in the door zone.
- Vine climb up and down, plus ledge drops, following P1's exact path.
NOT included (by user decision): Bear Boss layer; safer revives and low-hp caution (scratched: "i do not want them to cower too much").

## 26. v0.6.4 changelog (built 2026-11-27 MT)
Layered on v0.6.3: a new outermost layer `BotAiTickLayer` wraps the old one (renamed `BotAiTickLayer063`). Jump/attack logic is unchanged.
- **Slime (blob) escape.** PLAYER_NEW frames 187 `blobbed` / 188 `beefy_blobbed` with `player.hostage` set. The escape sub-clip (DefineSprite_1942/1945) steps on Key right, then left, 8 alternating steps, then `f_HitSlime` frees the player. The bot now outputs only the stick, ±32000 left/right alternating every 50 ms. It overrides every other layer (no buttons, no up/down) and logs "is engulfed by a slime" / "is out of the slime (N ms)". Before this, the v0.6.x "pinned" wiggle never fired for slimes (log 16:00–16:05).
- **Projectile guard (LT).** gamestate scans `game.fx1..total_fx` (≤ 220, only while enemies are on screen). A flying enemy projectile is one with `shadow_pt.active`, a non-player and non-npc owner, not `unblockable` / `splashattack`, and |speed_x| ≥ 1. Its velocity is measured between snapshots.
  - Triggers when the projectile is in the bot's lane (|dy| < 14), closing, and will hit within 0.45 s.
  - If the bot faces the wrong way it turns first, then holds LT with the stick neutral. That is the game's block rule: speed_x ≤ 0 needs _xscale > 0, and vice versa.
  - The guard lasts at most 0.9 s, ends 120 ms after the last threat, and has a 600 ms cooldown.
  - Never used while jumping, riding, buried, bat-headed, pinned, climbing, drinking, reviving, in a shop, in the Catfish fight, or on auto-run. It does nothing without a real projectile, so bots don't become passive.
- **Ripoff doors ("you aren't beefy enough").** These are read from `_root.ripoffs.sN` (active, !busy, the ripoff x/y/w/h box). Only a **beefy** player (`player.beefy`, the sandwich form; f_GoBeefy → f_PunchSet200) can pull one off. Strength does not matter.
  - A beefy bot with no enemies on screen walks into the box on its side, faces the door and taps X.
  - Every other bot ignores it, as before.
- **Catapult (LEVEL28).** Catapult objects are recognised by their local `f_Shoot`; labels are stand 2, walkto 3, shoot_rock 4, wait 5, shoot_knight 6.
  - Only the non-npc catapult (catapult2, the one with the green arrow) loads players, and only one at a time. It needs |dx| < 30, |dy| < 10, body_y > -20, **not on a horse** and not beefy. The npc catapult only takes the King's knights.
  - A player who lands while any alive player is still on the near side is stopped (f_PlayerStop). The camera then goes back and the catapult returns to "wait". The level does not go on until **every** alive player has been fired.
  - Launch phase is the players' catapult in frames 4..6 with the bot still left of catapult.x + 250. During it the core mount logic dismounts with the new reason 6, "a catapult is ready (riders can't be launched)", and won't seek mounts.
  - The v0.6.4 layer then walks each bot onto the catapult spot, one bot at a time, using a claim. A bot yields if any other player is on the spot and otherwise waits just behind it.
  - Cause of the 16:11–16:16 stall: bots rode in, and "ride time is up" dismounts were followed by immediate remounts, so the catapult never loaded them. Orange (P4) was fired at 16:15:18 and the level then waited for the rest.
- New state logs: catapults (count / ready), ripoff door, slime on/off, "enemy projectile in flight" (throttled).
- Tests: test/v064test.cpp covers blob, arrow (in-lane, from behind, other lane, receding, riding, jumping, volley, none), catapult (1 and 3 mounted bots, not-launch-phase), and ripoff door (not beefy, beefy, beefy with enemies). All earlier suites still pass.
- Unverified in game: the projectile velocity sampling, that LT held through the impact blocks it, the cost of the fx scan, the catapult frame numbers read via _currentframe, and the walk-on precision at the real catapult spot.

## 27. v0.6.5 changelog (built 2026-11-28 MT)
Hotfix for the LEVEL28 catapult: v0.6.4 was installed and tested live the next morning, and the bots still did not go in after P1 (Green) had already launched.
- **Root cause (log 2026-11-28 11:19–11:24).** v0.6.4 attached at 11:19:44. The session never logged a single `state: catapults` line, so the launch-phase logic never ran. Blue stayed mounted; the bots regrouped toward P1, who was already over the wall at (5598,−212) while they were still on the approach (x 4560–4710, y around −700). The camera was locked (edges 4206..4934).
  - The v0.6.4 detector looked for `game.objectN` with a `f_Shoot` cell. Catapults are named timeline clips (`p_game.catapult1` / `catapult2`) that call `f_AddObject` later, so they are not in the room-entry object list (object_index 3). `RawCell("f_Shoot")` also fails when that name isn't interned (same class of problem as other level-only function ids).
- **Detection.** Read `p_game.catapult1` and `catapult2` by name. Keep the objectN scan as a backup. `ready` also treats an unread frame (0) plus `active == false` as "wait" (the wait-frame script sets `active = false` and plays the green arrow). Logs both catapults whenever their frame or ready flag changes, and logs a miss if none are found on level 28.
- **Launch trigger.** The launch phase now also starts when any living player has already gone over: `oncatapult` / `catapulted` / `catapulted2`, or a player well to the right and much higher than this bot (P1 at (5598,−212) vs bots at y ~−700). Bots then take turns walking onto the players' (non-npc) catapult. A leftover enemy on screen no longer blocks this, and an unread frame no longer makes them wait forever.
- **Safety net (user suggestion):** on the whole of LEVEL28, bots do not mount, and a mounted bot dismounts. So even if catapult detection misses again, they stay on foot and can walk in. Dismount reason 6 is now "this stage: stay off mounts (a catapult can't launch a rider)".
- Tests added in test/v064test.cpp: unread frame after P1 has launched; enemy still on screen; level 28 with no catapults in the snapshot (dismount and stay off). The old "stay mounted during walkto" case is now the safety-net check.

## 28. v0.6.6 changelog (built 2026-11-28 MT)
Hotfix: v0.6.5 got a bot onto the LEVEL28 catapult, but it sat there on the power-meter prompt and never fired.
- **Cause (log 11:36:31–11:37).** P2 (Red) walked onto catapult2 at (4664,−756) at 11:36:31; the clip went to frame 6 (`shoot_knight`). The game then stops on `setpow` (sprite 259 frame 50) and shows the blue X prompt plus a red meter. Firing is `f_AnyButtonPressed` on the rider — an edge on X, Y, A or B. Power is `meter._currentframe` (sweet spot 14–16, achievement MaximumFirepower); `speed_toss_x` is a fixed 15, `speed_toss_y` uses the percent. v0.6.5 treated frame 6 as "someone is already being fired" and had the rider "wait for its turn" with the stick only, so Red never pressed a button.
- **Fix.** If this bot is on the players' catapult (`player.oncatapult`, or standing on it in frame 6), keep the stick neutral and, after ~450 ms (time for the meter to reach mid), tap X for 80 ms, then release and retry every 500 ms if still sitting there. The first button edge is enough; holding or mashing only counts once (`zone.punched` stays set until the button is released). Other bots keep waiting and do not attack or jump on an occupied catapult.
- State logs: "is on the catapult (press a button to fire)", "has been launched over the wall", "taps X to fire the catapult".
- Tests: boarding now waits for an X edge; new `fire` cases cover a bot already on the meter prompt, the 450 ms delay, and a nearby bot not pressing X.

## 29. v0.6.7 changelog (built 2026-11-28 MT)
User approved the build at 1:07 PM MT: "see if you can do all of this and the fixes mentioned earlier and build". Everything below (bombs vs fliers, jump-arrow, Parade layer, cower removal, mid-fight potions, wrong-way running, sandwiches, lava geysers, boss habits) is in v0.6.7. Unverified-in-game notes under each item still apply.

Playthrough notes after v0.6.6 was installed (user, 11:39 AM MT 2026-11-28): bots were wasting bombs on flying enemies, and the jump-arrow (jump + fire the bow) would be useful. Code and tests only; no release until asked.

- **Bombs vs fliers.** Item 8 (`f_Punch` / `f_Shoot` `general_projectile`) is thrown straight up: `speed_x = 0`, `speed_y = -20`, `gravity = 3`, starts at `body_y - 50`, and lands at the thrower's x. Damage is `2 × max(punch_pow_high, magic_pow)`. That blast cannot reach a target that is clearly in the air, so throwing at a flock of bats/birds/bees is a waste.
  - `GsThing` now reads `enemy.flying`, `stun_timer` and `blocking`. In MAIN.swf, `.flying = true` is set on bees (`f_SpawnBee`, hover target around `body_y = -100`; `f_BeeWalk` can land and take off). Bats and birds may not use that flag, so a `body_y < -50` is treated as airborne too (a short hop is only around -20).
  - The bomb trigger (3+ close, or a boss/beefy close, 6 s cooldown, same RB/B/RB-back cycle) only counts enemies the blast can reach: `body_y > -40`, or a **stunned flying boss** with `body_y > -80` (its hitbox may still overlap the ground blast). Airborne regulars and a flying boss that is still up do not count and are never the reason to throw.
- **Jump-arrow.** In `f_Punch`, B with `equippeditem == 1` while jumping does `freeze = true`, `f_SetFloat(zone, 11)` (pauses the fall for 11 frames), then `gotoAndStop("bow")` — the same bow clip as a ground shot, not the NPC `"bowup"` / `f_ShootArrowArched` cinematic. The arrow starts higher (`f_Shoot` uses `punch_pt + body._y`). Default player arrow: `arrow_pow = 2+_loc3_`, `arrow_speed_x = 21+_loc3_*1.15`, `arrow_speed_y = -5`, `arrow_gravity = 1`. If agility ≥ 25, a *ground* shot is nearly flat. `f_ProjectileHitArrow` (unless `arrowplink`) applies damage with `DMGFLAG_JUGGLE` and a small knockback (`random(10)+2` horizontal, `-(random(10)+5)` vertical) — a juggle, not a hard knockdown.
  - Layered on top in `BotAiTickLayer`: when the bow is equipped and there is a reason (a flier, a high target, or sometimes a blocking foe at mid range, 70–450 px), the bot taps A, waits until airborne, then taps B, then recovers. 4–6 s cooldown, not every swing. Existing jump, melee, air-spin, jump-X and ground-bow logic is unchanged.
  - Skipped while riding, on the catapult, climbing (`o.climb`), drinking or in the bomb cycle (`o.pot`), shopping, bat-grabbed, buried, blobbed, pinned, on auto-run, in vs-fight, or in the Catfish fight.
- Tests in `test/v064test.cpp` (`bomb`, `jumparrow`, `parade`, `potion`, `cower`). Earlier suites should still pass.
- **Unverified in game:** whether bats/birds set `flying` (body_y is the fallback); whether any flying boss actually has `stun_timer`; that a jump-arrow's higher start and slight upward arc reliably hits fliers / clears a shield; the 70–450 px window and 4–6 s cooldown feeling right in a real fight; that bots still bomb a grounded pack when fliers are also on screen.

### Parade (LEVEL35) — v0.6.7, from the 11:53–11:55 wipe
User (12:03 PM MT 2026-11-28): "we just got stomped on the parade level with the boss, we didnt even make it", plus a carriage/Giant Troll strategy guide.

- **Log (castlebots-2026-11-28-1204, v0.6.6 attached 11:42:58).** Parade is LEVEL35, entered 11:53:42. The party arrived already almost dead from the wedding (LEVEL29): P1 20/338, P4 19/239, P3 83/298 (27%), P2 97/239. No potions were drunk. They immediately fought a ~272 hp enemy at the spawn (635, −935) — that matches a 4-player-scaled Conehead (`f_SetEnemyHealth(170)`), not the troll (sprite 203: `health_max = 350 + 150 * active_players` = 950 at 4 players; the troll clip is hidden at frame 1 until events frame 686 `gotoAndStop(2)`). The conehead's hp barely moved (272→271).
  - **Deaths:** P4 down 11:54:30, P2 down 11:54:37, P1 hp 0 at 11:54:38 on the deck then fell (y −921 → −763, body_y −164) and was DOWN at 11:54:39; P3 died 11:54:45 while trying to revive P1 off the carriage. A living player who falls is launched back (`f_CarriageFallOff`); a dead one stays on the lower plane. P1 had already fallen and been launched back once at 11:54:08 while at 20 hp.
  - **Cowering:** 12× `hp N% and under attack -> guarding (LT)` (P3/P4/P2). That leftover low-hp guard kept them turtling instead of fighting or drinking. Also 11× "seems stuck; jumping", and bots *held still* when P1 went outside the screen edges (the fall/launch looked like a camera pan).
  - **Ranged at the troll:** almost none. One ground bow shot, one magic projectile, six magic splashes (melee clusters). They did throw boarders (forward and backward). One enemy projectile was logged at 11:54:33 (fx200 at 575,−934, −750 px/s) — a conehead bomb or thief arrow, not the laser (the laser is a clip, not an fx). Level-up screens 11:54:48–11:55:00, then a continue into LEVEL27 (shop) at 11:55:14 with full hp.
- **ActionScript (LEVEL35).** Deck = `p_game.topl/bottoml/topr/bottomr`. Laser at `monster.body.body.body.laser` (and laser2): frames 2–60 charge (sound `s_TrollLazer`), 61–121 beam (`active`, 30 lightning + juggle if `body_y > -100` and x in the beam; block only with LT **facing left**, `_xscale < 0`), frame 122 clears. `f_HitBoss` (punch or arrow) interrupts: `gotoAndPlay("hit")`, stop the sound, `body.active = false`. Coneheads use `fp_Ranged = f_EnemyQuickBomb` (`projectile_type` 22, shadow is the landing). Thieves are archers (`f_ShootArrow`) and can be grabbed and thrown; throw toward the troll (usually left, behind the eastbound carriage). After the troll dies, `events` play `"die"`, the carriage crashes at the cave, portal 2 goes to LEVEL37.
- **Layer (on top of v0.6.6 + bombs/jump-arrow).** In `BotAiTickLayer` while `gs.parade`: sidestep bomb landings in depth; short LT facing left only while the beam is out; knock close boarders off the deck; when the troll is charging (or no close boarder), shoot him (bow, sometimes jump-arrow, or RT+B) and melee only if in reach; throw grabbed boarders toward the troll; stay on the deck and do not follow a fallen P1 or hold still for a "camera pan"; no low-hp LT cower (removed globally, not only here). Once the troll is down, follow P1 into the cave.
- **Unverified in game:** that `monster` frame 2 / laser frames are readable live; bomb shadows vs. the fx scan; deck clip coordinates in world space; whether the beam's "facing left" rule holds if the troll is ever on the right; that staying on the deck during a fall-off doesn't look stuck; follow-into-cave after the crash.


### Low-hp cower removed globally; potions mid-fight (v0.6.7)
User (Nov 27): "i do not want them to cower too much" — safer revives and low-health caution were already scrapped, but the 11:53 parade wipe log still had 12× `hp N% and under attack -> guarding (LT)`.

- **Cower.** The leftover fight-body path (hp < 35% and under attack → hold LT 400 ms) is gone everywhere, not only on the Parade. Ground bow shots are no longer skipped at low hp (`!low` removed). Kept: projectile LT (imminent hit only), Catfish guard jabs, and the Parade eye-beam LT (face left, max 0.9 s, only while the beam is out). Food courtesy (leave food for a hurt human) is unchanged — that is not cowering.
- **Why nobody drank on LEVEL35 / late LEVEL29.** Inventory, not a missed `healthpots` read (`GetNum(p, "healthpots")` was fine earlier in the same session).
  - P4 drank their last potion on LEVEL28 at 11:46:54 (1 → 0) via the v0.6.3 cycle (`hp 38% with 1 potion`).
  - P2 drank their last at 11:47:10 (1 → 0), same path.
  - P3 used their last at the start of LEVEL29, 11:48:49–11:48:52 (33% → 100%), via the *old* fight-body sip (`switching item with RB to find a potion` / `drinking a potion (0 left)`), because they were mid-combo and the 063 cycle would not start.
  - There is no shop on the wedding → parade path. By 11:52:39 P3 was at 29% then 12%, 8%, 4% with zero potions; they entered LEVEL35 at 11:53:42 already empty (P2 97/239, P3 83/298, P4 19/239). After the wipe they immediately bought potions at the LEVEL27 shop (11:55:21–11:55:25). Shop rules still keep 2 on hand (5 if below 50%); they simply never saw a stand after spending the one they each carried.
- **Code bug (would have blocked a drink even with potions mid-fight).** The v0.6.3 cycle required `a.qn == 0 && !out.buttons` (a quiet pad). In a fight the core is almost always mid-combo or pressing X/Y, and the leftover LT cower also occupied the pad, so the 40% cycle often never armed. The old 35% body sip could still fire in a gap (as P3 did at 11:48:49) but it was a single B tap, not the RB/B/RB-back cycle, and it raced with the 063 layer. Between 35% and 40%, only the blocked 063 path could drink.
- **Fix.** The 063 cycle now starts mid-fight the same way bombs already do: drop the queued combo (`a.qn = 0`) and take the pad. Still skipped while jumping, buried, blobbed, riding, on a catapult, climbing, pinned, reviving, in a shop, on auto-run, or during the Parade eye beam (LT has to win there). The duplicate fight-body 35% sip and the low-hp LT cower are removed, so there is one potion path (below 40%, 8 s cooldown).
- **Unverified in game:** drinking mid-combat and on the carriage once they actually have potions; that skipping the drink during the eye beam feels right; that they still bomb / jump-arrow / fight immediately after the 8 s cooldown.

### Wrong-way running (v0.6.7, from the 12:30 PM lava screenshot)
User (12:30 PM MT 2026-11-28): "sometimes a bot will just run the opposite direction like this I dont know why." Screenshot: lava/volcano (LEVEL30), P1 Green / Blue / Orange on the far right, Red (P2) on the far left running left (black cat pet; Orange's weapon HUD showed NADA — the empty icon while beefy).

- **Cause (castlebots-2026-11-28-1230 / 1238, v0.6.6).** Not a geyser dodge and not a camera-pan hold. At 12:29:22 P2 went `-> gold (type 9) at (3304,-838)` while P1 was at 3427 and P2 at 3553 — the coin was on the opposite side of P1. Then follow slot 4 at 3242, further left. P1 sprinted right (3336 → 3972 by 12:29:26, 4361 by 12:29:30, 4807 by 12:29:32). At 12:29:27 unstick started: "stuck 404 px from P1; walking P1's path from (3633,-834) (78 of 96 points)" — the nearest trail point was behind P2 (~3769) and the trail still contained P1's leftward dip, so P2 walked left. By 12:29:32 P2 was in regroup at 3889 with goal P1 4684, edges 3821..4741, then stuck at 3858 (left of edgeL 3872) until the pause at 12:29:40.
- **Fix.** Don't chase gold or food that sits on the other side of P1 (more than 80 px past them). Unstick skips trail points behind the bot, away from P1, and falls back to a point closer to P1 than the bot is; while walking the trail it also skips points that go away from P1. At the start of `BotAiTickLayer`, if P1 is clearly one way and the bot is within 80 px of the opposite screen edge with the stick pointing further that way, force the stick toward P1 (`ai: P%d at the trailing edge; turning back toward P1`). The pad is 24 px inside the walkable edge (a wider 80 px pad was pulling them off mounts that were still on screen). Revive is still allowed to go that way. Blob/bat/catapult/buried handle themselves after the clamp.

### Sandwiches (v0.6.7)
User (12:26–12:32 PM MT): found a sandwich in the shop, then "the sandwhich turns you into like a giant hulk think and i ripped off a door here with tapping X, lets make sure bots take advantage of that."

- **ActionScript.** Shop `store.item == 11`, 15 gold at the LEVEL26 store they used (`store4`). Inventory is `player.beefies` (max 9). World pickups of `item_type` 12 also increment `beefies` and unlock item 11. B with `equippeditem == 11` in `f_Punch` (not the horse path): if `beefies > 0` and not already `beefy`, `beefies--`, `beefy_timer = 301`, `f_GoBeefy`. Item 11 is disabled on levels 23 and 102 (`f_RestrictPlayerSandwiches`). NADA on the weapon HUD is the empty icon while beefy.
- **Shop.** One sandwich for the whole party, and only after that bot already meets its potion minimum (2, or 5 if below 50% hp). The lowest-number bot who can afford it and has potions ok buys it. Nobody buys if any present player already has `beefies > 0` (including P1).
- **Doors.** If nobody is beefy, a bot that holds a sandwich walks to a ready ripoff door (same 600/200 window as the beefy rip) and, once close, RB-cycles to item 11 and taps B (`ate a sandwich`; no 8 s potion cooldown). Then the existing beefy-X rip takes over. If someone is already beefy, that player (if a bot) rips the door and the others do not eat. A beefy bot still fights normally when there is no door, or when enemies are on screen — the sandwich is not used in a regular fight.
- `GsPlayer.beefies` is now read from `player.beefies`.

### Lava World (LEVEL30) slaughter — v0.6.7, from the 12:20–12:38 runs
User (12:38 PM MT 2026-11-28): "after that please check why the team keeps getting slaughtered in lava world."

- **Log (castlebots-2026-11-28-1238, v0.6.6, 12:27:31–12:38:04 MT).** Two attempts. Entered LEVEL30 at 12:27:31 at full hp (P2 329/329, P3 273/273, P4 270/270). First wipe 12:34:14–12:34:35 at the last stretch (x ~9000–9510). Level-up screens 12:34:38–12:34:51, then a continue re-entered LEVEL30 from the start (camera x −96) at 12:34:54 with full hp again (P3 now 304/304). Second wipe 12:37:45–12:37:59 around x 6200–6850; user paused at 12:38:04.
- **Damage.** The big hits are Fire Demon / Mini-Volcano boss attacks, not the geyser's 5 dmg. Across both runs the logged drops were mostly **34** (33 times) and **68** (11 times, a double or a heavy), plus 42–44 and 84–87. Geyser/fire ticks did happen but were a small part of the hp lost (first run: one 5, three 6s, eight 1s — `f_FireClock` ticks 1 dmg every 30 frames while `fire_timer` is on). "seems stuck; jumping" is constant on this stage and matches the geyser juggle (`DMGFLAG_JUGGLE`, `speed_toss_y = -(40+random(6))`): they get launched, eat a 34/68 while helpless, and hop in place.
- **Potions.** P2 and P3 drank their last potions at 12:28:36–12:28:37 at 27% and 25% (`drinking a potion (0 left)`, the old mid-combo body sip). P4 drank their last at 12:29:15 (1 → 0) via the 063 cycle at 34%. After that, **zero potions** for the rest of the first run and the whole second run (inventory carries through a continue). There is no shop on LEVEL30. The mid-fight drink fix already pending would not have helped here — they were empty.
- **Cower (still in the installed v0.6.6).** The leftover low-hp LT fired in both wipes, e.g. P4 `hp 25% and under attack -> guarding (LT)` at 12:34:29 and `hp 6%` at 12:37:49, instead of attacking or stepping out. Already removed in the pending cower change.
- **Deaths, first run.**
  - 12:33:09 P3 down at the mid Mini-Volcano (boss at ~6711,−945, 384 hp, later 90). P3 was at 31/273 (11%) at 12:32:58 after a 43, then 30, then died. P4 revived P3 by 12:33:12.
  - 12:33:29 P4 down (30/273 after a 34 at 7917,−790); P2 revived them by 12:33:30.
  - 12:34:14–12:34:35 wipe at the end boss (~9227,−838, 384 hp, down to 24 by 12:34:30). P2 and P4 hit 0 together at 12:34:14; P3 started a revive; P1 also went down (P4 then P2 tried to revive P1 at 9510,−801). P4 and P3 died again at 12:34:32–12:34:33, P2 at 12:34:35 while still tapping Y on P1. They almost killed the last boss (24 hp) and wiped on the bodies.
  - Same pattern at 12:32:44: all three sprinted into the 384-hp volcano at 6711 and opened with sprint Y dives / lunges while dodging its charge and taking projectile hits.
- **Deaths, second run (no potions).** Similar Fire Demon stretch (320-hp "boss"-tagged demons at 1033, 3092, 4184, 5022). At 12:37:37 they engaged the mid volcano (6688,−933, 384 hp). P1 went down; P2 revived P1 at 12:37:45 already at 26/329 (7.9%) after a 68, then died at 12:37:47. P3 came to revive P2. P4 cowed at 6% then died at 12:37:51 (x 6274). P3 took 43 then 34 *while standing on P2's body* (48 → 14) and died at 12:37:57 just after getting P2 up. P2, now reviving P4, took a 78 and died at 12:37:59. Full wipe.
- **What the bots were doing.** Fighting (and often sprint-diving) Fire Demons and Mini-Volcanoes in the geyser lanes; chasing gold behind P1 (see wrong-way, 12:28:47 P4 gold at 2320 while the group was further right, 12:29:22 P2 gold at 3304); unstick/stuck-jump loops; reviving on top of the volcano / in the hazard; turtling with LT at low hp; empty potion belt after the first minute.
- **Fix.** Scan p_game children for `geyser=true` on LEVEL30 and LEVEL47 (there is no registry). A spout is erupting when its fire child `zone` is placed, or (fallback) LEVEL30 frames 50–257 / LEVEL47 frames 185–391. If a bot is in the blast (|dy|<16 and |dx|<halfW+24), step in **depth** out of the |dy|<10 lane; keep attacking; no LT; don't change lx (so the trailing-edge clamp still holds). Idle (non-erupting) geysers are ignored. This does not add a Mini-Volcano / Fire Demon boss layer and does not make them cower or refuse a revive — it only gets them off the spout so a juggle doesn't feed a 34/68 into a wipe. The pending no-cower and mid-fight drink fixes still apply; they cannot drink on this stage once empty.
- **Unverified in game:** that p_game children with `geyser=true` are discoverable live (same class of miss as the v0.6.4 catapult scan, though this walk is by property, not name); typical `zone._width`; LEVEL47 frame ranges; lava *walls* (sprite 459 `f_FireWallBurn`, no `geyser` flag — not scanned yet); whether a depth step during a revive still lets Y connect; that standing just outside |dy|<10 is enough when several spouts overlap.

### Boss habits (v0.6.7) — from a solo all-bosses video (user, 12:5x PM MT)
Six habits layered in `BotAiTickLayer` (before the projectile guard) and the core fight target pick. No LT anywhere in them.

- **Reads.** `GsThing` gains `mode`, `stunned`, and for LEVEL10 `digging` / `spinning` / `slapping` (boss-sized enemies only). `GameSnapshot.bossFight` = `_root.boss_fight`. In boss fights on any level, `bombLands` is filled from enemy fx: lobs with an active `shadow_pt` (gravity ≥ 1.5, or ≥ 1 and |speed_x| < 14), Parade `projectile_type` 22, and any fx with a `crosshair` (its x/y).
- **Level → boss map used (from the AS):** LEVEL3 snake boss with the eye laser (`eyes.gotoAndPlay("laser")`, modes 5–7); LEVEL7 Barbarian boss; LEVEL10 Corn (`f_CornBoss`); LEVEL11 War Machine (`f_SpawnWarMachine`, `f_WarMachineShoot` with `bomb_crosshair`); LEVEL21 Pipistrello (`f_BatBoss*`); LEVEL23 Catfish (own v0.6.3 layer); LEVEL29 Groom/organ (`f_OrganCannonFire`, `bomb_crosshair`, `zone.stunned` at the organ); LEVEL30 Volcano (`f_Boss` modes 1–4, hands `punch1_1` / `punch2_1`); LEVEL35 Parade troll; LEVEL36 Cyclops and LEVEL55 Undead Cyclops (mode 3 chase + `punch1_1`, mode 5 charge `punch1_2`); LEVEL51 Frost King; LEVEL53 Painter; LEVEL50/58 wizard-type bosses.
1. **Step out of line, then punish.** A boss is "attacking in a line" when `punching` (MAIN sets it in the punch frames), Corn `slapping`/`spinning` (`f_PlayersToSide(zone, ±230, 20)`: anyone in its lane within 230 px), LEVEL3 modes 5–7 (eye laser, the boss turns to face left and sweeps from the bottom: get **behind** it, opposite its facing), or LEVEL36/55 mode 5 (cyclops charge). In front of it, in reach, and in its lane (±30 px, or its depth band): step in depth out of the lane. When the attack ends, a 1.4 s punish window counts as a stun window. Also, approaching a boss from more than 120 px out in its lane, the bot comes in on a diagonal (off-axis) and lines up only when close.
2. **Landing markers.** Any bombLand within 70 px / 40 depth: step in depth away (any boss fight; the Parade keeps its own bomb sidestep). Grounded: LEVEL11 / LEVEL29 crosshair cannonballs; generic shadow lobs. Lava geysers (LEVEL30/47) use the geyser dodge above.
3. **Stun windows all-in.** `stun_timer > 0` (Catfish), `stunned` (Groom at the organ, grab victims), Corn surfaced (not digging/spinning/slapping, on the ground), Pipistrello landed (mode 4, body_y 0), or the punish window: rush to the boss's side, RT+Y magic splash first if mp ≥ 25 (3 s cooldown), then X X X Y combos.
4. **Minions first.** In a boss fight (or the Parade), a non-boss enemy within 240 px / 70 depth of the bot is the target before the boss.
5. **Safe spots.** War Machine: core picks the rear (opposite its facing), and the layer walks around wide in depth to get there if there is room on screen. Parade: with the troll up and no close boarder, move to the front (right) edge of the roof and shoot from there; no melee at the troll on the deck.
6. **Air juggles (approved now).** A boss with body_y between −25 and −170 (juggled or hovering low), not `nohit`, within reach: A, then X ×4 in the air; 1.6 s cooldown; the jump-arrow waits while a juggle runs.
- Tests: `v064test` `boss` (lane step + no LT, punish combos, LEVEL3 get-behind, crosshair step-off, stunned rush + magic, Corn surfaced all-in, add before boss, War Machine rear, air juggle, Parade front edge). All suites pass.
- **Not found / unverified:** no separate Dragon boss clip or breath state was found in the level scripts, so the Dragon's "hold the bottom edge" rule is covered only by the generic line step; Necromancer dive shadow, Volcano pillar spots and Evil Wizard red circles are not separate readable markers in the AS (no named FX) — they are covered only if they are shadow lobs. Bear post-tornado dizziness and the Barbarian potion drink are not read. Whether `punching` stays on for whole boss swings (could make bots step out too often); whether `mode` reads correctly live; air-juggle reach on wide bosses.

## 30. v0.6.8 changelog (built 2026-11-28 MT)
User approved the build at 2:35 PM MT: "build and install please game is closed". Everything below (sandwich door mash, statues/crates, boss sandwiches, factory goo, acid/crushers, magic-weak brute, shovel digging, sand-worm / antlion escape) is in v0.6.8. Unverified-in-game notes under each item still apply.

Playthrough notes after v0.6.7 was installed (1:22 PM MT 2026-11-28). User reports from the 1:28–2:35 PM MT run (t176u–t187u). Implemented in `src/` + `test/v064test.cpp` on top of v0.6.7.

- **Sandwich door mash.** A beefy punch in the door box starts PLAYER `DefineSprite_1995` / PLAYER `DefineSprite_1772` `"ripoff"` (door goes to `"pull"`). `f_AnyButtonPressed` needs a fresh punch/jump/projectile **edge**; 9 edges go from frame 1 to 10 (`s_BeefyDoorRip`). `ready` goes false once `busy` is set, so the AI stays on an active/busy door (not only a ready one), stands still, and taps X on ~80 ms down / ~150 ms up. Eat only when already close. Other bots stay clear. Don't walk off a mid-fight boss to a distant door (reserved sandwich is for later).
- **Statues (kind 7) and crates (kind 1).** Grey Lava World figures are `f_SetGeneral` / `f_SetTombstone`. Wooden crates are `f_SetBarrel` / `f_HitBarrel` (health 3, plank shrapnel + an item). When no foe is close: one bot walks to the object's depth (including a back-wall corner), stands on the open side, taps X, then loots the drop.
- **Boss-fight sandwiches.** If the boss health bar is on and a bot has a sandwich and is not already beefy, it eats and melees with X (no bow / jump-arrow). If a ripoff door is ahead, the highest-number bot holding a sandwich keeps it; the others may eat.
- **Factory goo (LEVEL58, also if the clips appear elsewhere).** `f_Shoot(..., "industrial_poison", 40–90, ±12, 0, 0)` from pipe emitters (`DefineSprite_258`) and Industrialists (`DefineSprite_460`). User-approved LT exception: hold LT facing the source and walk in depth to the upper clear path / P1's lane; release once there. No 0.9 s cap. Proj scan no longer skips all fx when `enemiesOnScreen==0`.
- **Acid pool and crushers (LEVEL58).** Crushers are `p_game.spike1..spike6` (`DefineSprite_377`); a drop is `active` plus clip frame 3..50 or the body coming down. Smash: `|dx|<70`, `|dy|<20`, 60 melee + juggle. No named acid-pool clip was found in the AS; the walkway is the depth band of the spikes, and off that band in their x-span is treated as the pool (no-go). Bots path the walkway / ledges, exit the pool toward it by the shortest path (usually depth) instead of chasing, skip a deep-acid revive, and step out from under a dropping crusher. Limitation: the pool itself is inferred, not a named clip.
- **Magic-weak enemies (data-driven).** The industrial "beefy guy" is `f_SpawnBrute` (clip `"e_human"`, `helmet` / `e_type` = 14, `resists[DMG_MELEE] = 80`, other elements 50). LEVEL58 then calls `f_MakeEnemyBeefy` (`beefy = true`). The hooded add next to him is `f_SpawnIndustrialist` (`e_type` 11), not in the table. `GsThing.eType` is read from `e_type` (fallback `helmet`). Table `kMagicWeak` in `botai.cpp` starts with `{ "brute", 14 }`. When one is within ~300 px and the bot has mp ≥ 25, RT+Y splash is the primary attack (face him, line up in depth); melee between casts. Add a row to the table to cover another type later.
- **Shovel / dig spots (t184u–t186u).** Shovel is `equippeditem` 2 (`hud_pt.item_unlocks[2]`). Desert LEVEL41 gives it via `f_GetShovel` on `p_game.shovel1..4` (clip goes to `"blank"` after pickup). Spots are `_root.shovelspots.s1..sN` from `f_RegisterShovelSpot` (`dug`, `x`, `y`) — the X is a faint scratch, so we read the registry, not pixels. B on the ground (`body_y >= -1`) goes to player `"dig"` (frame 118). `f_ShovelCheck` (`|dy|<10`, 0–40 px in front, not overlapping) redirects to `"dig2"` (frame 119, body `DefineSprite_1102` / `DefineSprite_1305`). At body frame 34 the clip stops and a red B bubble (`u_temp = 4`) appears; `f_ShovelMash` advances one body frame per `f_AnyButtonPressed` edge (a hold does nothing). 5 edges reach frame 39, which sets `prey.dug`, `"blank"`s the X, and spawns the loot. Mr. Buddy (`animal_type` 24) skips the mash (`gotoAndStop("finish")`). Bots with a shovel walk to an undug on-screen spot when no foe is within ~250 px (scorpions further away are fine), one bot per spot, stay near P1, stand so the X is in front, cycle RB to the shovel, press B, then tap B 80/150 until it finishes, loot, and cycle back. If the shovel is equipped in a close fight, they cycle off it and never swing it as a weapon. Bots without a shovel will walk over a visible `p_game.shovelN` pickup.
- **Sand worm / antlion grab (t187u).** The desert "sand worm" is the antlion (`f_InitAntlion` / `f_Antlion` / `f_HitAntlion`), spawned as `p_game.ant1..ant4` on LEVEL41 (LEVEL54 has the same pit helper). It is not a scorpion (`f_ScorpionWalk`). When a non-beefy player is within `|dx|<50` of `zone.x+head_x` and `|dy|<25`, it sets `player.captor`, `nohit`, and `gotoAndStop("antlion")` (player clip **163**). The escape is PLAYER `DefineSprite_1671` / PLAYER_NEW `DefineSprite_1894`: frames 1-5 play, frame 6 stops if `human`, then **8** `Key.isDown` steps (not edges): frames 6/8/10/12 need stick right (`captor.speed_x=8`), 7/9/11/13 need left (`speed_x=-8`). Frame 14 jumps free and sets `captor.shot_timer=90` (~3 s before it can grab again). A hold in one direction only advances a single frame. The yellow arrow+stick prompt flips with those frames (even = right, odd = left). The worm also deals 5 melee every 15 frames while chewing. `f_AntlionPit` is a suction zone toward the burrow center, not the grab itself. Other L/R `Key.isDown` escapes already have handlers (slime blob clips 187/188, `burried` 173); beefy/ripoff/bat put `captor` on the other object and use a different mash, so this is not generalized to every `captor`. Bots in clip 163 wiggle full-stick L/R (follow `body` frame 6..13 when it is the mash clip, else 50 ms starting with right), press nothing else, then walk out of the burrow (~90/50 px) for 1.2 s. A close teammate attacks the enemy with `hostage` set (`GsThing.holding`).

## 31. v0.6.9 changelog (built 2026-11-28 MT)
User approved the build at 3:08 PM MT: "yeah lets build and install". The F7 menu now lists Character Creator / Workshop characters the game offers, after the 32 built-in knights, and bots can pick them. Unverified-in-game notes under Limits still apply.

- **How the user's characters are installed (PC, read only).** They are Character Creator ("pbp") characters, not game files: `Steam\userdata\<uid>\204360\remote\ccpbp_config.dat` is XML: `<savesmap><save slot="1"><local>aliceblue</local></save><save slot="2"><id>3750412886</id></save></savesmap>` (+ activelist). A *local* one lives in `CastleCrashers\data\pbplocal\<name>\pbp.xml` (`<character displayname="UNTITLED">`, plus `painting.png`); a *workshop* one is `steamapps\workshop\content\204360\<id>\<CHARACTER NAME>` (an obfuscated "PKTB" blob; the file name is the character's name, e.g. `BLACK KNIGHT`).
- **How the game lists them.** LOBBY/SELECT build `portraitN.characters[]` from every id 1..`save_data_info.num_characters` (72) that `IsCharacterUnlockedForPlayer` says is unlocked. 1..32 built-ins (`num_characters_noaddons`), 33..42 add-on slots (`num_characters_safe` 42, `num_character_addons` 10; `f_SafePlayerType` wraps larger ids back into them), the Character Creator characters fill them in order. The player's `p_type` is that id. The live log of the user's lobby shows `offered [1,2,3,4,5,29,30,32,33,34]`, so his two custom characters are ids 33 and 34. Portraits/names for them are native (`AttachSkinGraphic`, `LobbySkinCharAvail`, `LobbyTrySelectChar`; `f_ShowCustomCharErrorPopup` codes 1,2,3,8,9 = custom-skin problems), so no name exists in the script world.
- **Picker.** Roster = 32 built-ins (old order) + custom ids the game offers (33+, sorted). IDs come from the game's own lobby list (`g_offered`, now 80 wide, `kGsMaxChars`) once character select was read, from the files before that. Names come from the files (slot n -> id 32 + n; assumption: not provable from script, the log only shows which ids exist). Menu counter shows the real total (`n/34`), nav skips ids the game doesn't offer, `GameCharIdForMenuIndex` returns the custom id, bots' lobby navigation already walks `chars[]` to any id. Lobby arrays widened 40 -> 80. Test: `v064test` `roster`.
- **Limits / unverified.** (a) slot n -> id 32+n ordering is assumed; (b) Steam root is taken as 3 folders up from castle.exe, else `%ProgramFiles(x86)%\Steam` (no registry lookup), and a game in a second library still finds the workshop folder (same `steamapps`) but not `userdata` unless Steam is on the default path; (c) names are shown ASCII-only (the menu font is a Latin subset); (d) whether `LobbyTrySelectChar` accepts a bot's A on a custom skin in a local game is not verified live.

## 32. v0.6.9 log update (built 2026-11-28 MT) — quieter default logs

Built into the v0.6.9 public-test dll (banner: "v0.6.9 (2026-11-28 log update)"). Default `castlebots.log` writing is tightened so casual play does not produce multi-megabyte logs.

- **Default (Diagnostics off):** session banner, hook init success or failure, errors and warnings, F7 settings changes, character select / lock-in, level and boss start/end, bot deaths and revives, stuck-detect (rate-limited), and catapult or door failures. Identical lines are written at most once per 5 s, then a "repeated N more time(s)" count.
- **F7 Diagnostics ON:** bot movement and AI decisions, input lines, 3 s state snapshots, and other target / hazard chatter. Diagnostics stays off by default and is not saved between launches.
- **Size:** on launch, if `castlebots.log` is over 1 MB it is renamed to `castlebots.old.log` (replacing any previous one) and a new log is started. During a session the same rotation happens at 1 MB (5 MB with Diagnostics on). At most two files are kept.
- **Estimate:** from real play logs, a typical 1-hour session of essential lines only is about 70 KB, well under the cap.
- **Tests:** `test/logtest.cpp` (suppression, rate limiting, rotation).

## 33. v0.7.0 (built 2026-12-04 MT)

Ryan approved the build and install ([pt230u], [pt231u]). New files: `src/botini.cpp/.h` (settings file) and `src/botmenu.cpp/.h` (bots outside levels: world map Insane node, arena select menu, Back Off Barbarian). Banner: "Castle Bots v0.7.0 (2026-12-04)".

1. **Weapons.**
   - Blacksmith wall: no wait. `taken[]` = weapons held by other bots or another bot's current pick; human players' weapons are avoided when possible. Passes: (0) better-or-equal and not a human's weapon, (1) any distinct not a human's, (2) any distinct. A downgrade is only allowed when another bot already holds this bot's weapon (`dupHeld`), so bots that already have different weapons don't trade down. Random weights `4+dw` with `dw` clamped to [-3, 8]. Fixes maxed-stat bots never taking a wall weapon: they now take a distinct one.
   - Map weapons: `MapWeaponReady` records when each pickup first appears (per room entry, type and position). A bot may go for it only after `map_weapon_wait_seconds` (default 2) and only if `Score` is strictly greater than its current weapon and its level allows it. `weapon_pickup=0` turns off map and wall pickups. One bot per map weapon (`g_wepClaim`, lower bot slot wins).
2. **Insane node (world map).** Map cursor (`loader.map` → node layer → cursor) `goal` = insane, cursor `action`, cursor at goal, not `selected`. Each bot presses A (100 ms down, fresh edge) for its hud (`zone["c"+hud].insane`); it stops when that hud's insane icon is on and gives up after 4 tries, so it never toggles Insane back off. A on other nodes is never pressed.
3. **`castlebots.ini`** next to `castle.exe`. Created with commented defaults if missing (`CREATE_NEW`, never overwrites). Keys: `aggression` 0..100 (50), `magic_usage` 0..100 (50; scales the bot's own magic chances, 0 = never), `air_juggles` (1; boss air juggle), `max_potions` 0..5 (5), `map_weapon_wait_seconds` 0..60 (2), `weapon_pickup` (1). Booleans accept 1/0/on/off/yes/no/true/false; UTF-8 BOM and inline `;`/`#` comments are fine. Invalid, missing or unknown keys: default, and one `ini:` Log line listing them. Aggression scales the 550 px chase-from-the-humans leash (`550 * aggression/50`, floor 0.2).
4. **Potions.** Shop potions: buy up to `max_potions` when affordable. If a ready sandwich (beefy ripoff) door is ahead, no one in the party holds a sandwich, and the sandwich price is known from the shop, a purchase that would leave less than the sandwich price is skipped.
5. **Horn** (equippeditem 6, `item_unlocks[6]`). Uses the shared RB / B / RB-back item cycle. Spots: LEVEL20 Hawkster hut and LEVEL31 top of Snow World when standing in `p_game.mud` (LEVEL31 only if `hawksterfound` is not true); LEVEL45 Flooded Temple when `bossdoor1.closed` (horn frame 37 opens it from anywhere). Combat use was **dropped**: PLAYER horn frame 14 applies `force_y` to the player blowing it, so it launches the blower, not enemies.
6. **Boomerang** (equippeditem 3). In a fight, thrown at an enemy ahead (60..420 px, |dy| < 40) to stun it (`f_ProjectileHitBoomerang` sets `stunned`). With no enemies on screen, thrown toward pickups ahead or a gate (breakable kind 3) ahead. Cooldown 5 s; not thrown while one is out (`boomeranged`). Fetching items and breaking gates with it are **not confirmed** in the ActionScript.
7. **Ice freeze.** Player clips 84 `freeze` / 85 `freeze_beefy`. The body (DefineSprite_915) waits at frame 8 and advances on held stick: even frames 8..16 need right, odd 9..15 need left, frame 17 `f_EndFrozen`. Shares the antlion wiggle (full stick R/L, follow the body frame).
8. **Purple crystals.** Objects whose `punch_function` is `f_HitGenerator` are breakable kind 8 and are treated like statues/props to break.
9. **Necromancer (LEVEL56).** He is an Evil Knight (`f_SpawnEvilKnight`), health 3000+1000/player, with no bubble (the bubble belongs to the Evil Wizard). The likely cause was the v0.6.7 "minions first" rule together with his revived skeleton waves. In level 56 an add now comes before the boss only if it is within 90 px x / 40 px y of the bot. The decompile has `if(!console_version) e_boss.health = 1;`, which looks like a decompiler artifact.
10. **Back Off Barbarian.** Separate movie (`o_game`, no loader). Tile `n_button` 0..3 is the control that hops onto that tile: 0 = up key (yellow Y icon), 1 = right (red B), 2 = down (green A), 3 = left (blue X). The hop uses `a_moves[DIR_*]` indexed by the neighbour's `n_button`. We press the matching d-pad direction and face button. Bots find their actor by `n_portIndex == gamePad`. Each decision: BFS distance from enemies (current tile and previous tile while they move); score = min(enemy distance, 12)*10, lava -60, enemy within 1 hop -100, 2 hops -35, previous enemy tile within 1 hop -20, exits*3, potion on the tile +40 if enemy distance >= 3. Occupied tiles are skipped. Taps are 70 ms down every 160 ms. In the PC lobby, any key joins, so bots tap A every 900 ms until the round starts. **Unverified:** how the engine maps XInput pads to the Flash `Key.isDown` codes that Back Off reads on PC (ports 1..3 are bound to WASD-style keys), so in-game testing is needed.
11. **Arena.** Select menu (AMENU): each hud's `stats1["hud"+n].currentslot` 1..5 (1 melee, 2 quickdraw, 3 treasure, 4 beefy, 5 exit), `hud.arenaselected` = ready. A bot follows the first active non-bot hud: it moves by the shortest way around 1..5, presses A when that human is ready on the same slot, and presses B if it is ready but the human un-readied. Battles (`_root.arenabattle`), mode from `p_game.specialmode` (else `_root.arena_mode`): melee = normal fight against players with a different `flag`; quickdraw = face the nearest opponent, shoot B, step out of incoming arrows in depth, go for flaming arrow pickups (no cover logic yet); treasure = shovel dig logic with the vs flag cleared (everyone has the shovel); beefy = before transforming, stand 35 px from the nearest chicken and press X (reach/eat), otherwise reach-grab an opponent; once beefy, normal fight. The decompile's `if(!console_version) _root.arena_mode = 1;` in the arena levels looks like a decompiler artifact; if it's real, PC arena would always be quickdraw.

Tests: `test/v070test.cpp` (ini parse, map weapon grace, Insane node, arena menu, Back Off hops); `test/runall.sh` now includes v070test.

## 34. v0.7.1 (source + tests, 2026-12-04 MT; not built for release yet)
- **Huds read off-level** (gamestate.cpp): the hud step returned early outside levels, so `HudForPad` always failed on
  the world map and the arena menu. Root cause of both "bots ignore the Arena menu" and "bots don't press A on the
  Insane node". Bots now log (normal log, every 3 s) when they can't find their hud.
- **Map cursor** found via `GetObj(g,"c1") && GetObj(g,"goal")`: c1..c4 are placed child clips (sprite 544), which
  `TableFind` (property table only) never sees, so `mapKnown` stayed false. `mapAtGoal` = within 40 px (f_Goal accepts input there).
  Insane press/node lines promoted to `Log()`.
- **Arena menu**: up/down presses also push the stick (ly ±30000), 120 ms down / 400 ms gap, straight up/down (no wrap
  assumption); A once the human selects, B if the human un-selects; follows to slot 5 (Character Select).
- **Back Off Barbarian**: `bob_hop_delay_ms` (ini, default 1000, 0..5000; appended to an old ini on load). Staying is scored
  like a neighbour; no hop if the current tile is at least as safe. Emergency hop at once (min 250 ms after the last hop)
  when an enemy is on or next to the bot's tile.
- **Primary menu pad guard**: GameManager +0x114/+0x118 = the pad owning the native menus. A mouse message sets it to pad 3
  (keyboard/mouse pad) and with the P4 bot's virtual pad on pad 3 it sticks, locking the human controller out (keyboard only).
  `GuardPrimaryPad()` moves it to the first connected non-bot pad whenever it points at a bot pad; mouse messages are also
  swallowed while the F7 menu is open. Skipped in tests unless a fake mgr is set.
- **Character select detection**: `LobbyNow()` also uses the native g_bInLobby flag (app+0x814 key 0x11e), read even with no
  context locked; a stale lobby read with flag 0 is dropped and a stale "in level" snapshot doesn't block joining.
- Tests: new test/v071test.cpp (27 checks); v070test ini text gains `bob_hop_delay_ms`.

## 35. v0.7.2 (2026-12-04) — roaming, map diagnostics, arena fixes, item discipline

- **Back Off Barbarian (`BobDrive`)**: tile score = barbarian distance (cap 7 hops, x9) with -100 when a barbarian is on/next to it, -30 at 2 hops, -20 near the barbarian's previous tile, lava -60;
  edge/corner penalty (-10 per missing exit, -12 for corners), per-bot visit heat map (cools over 8 s, x10 penalty), -14/-5 next to another bot, small pull to the board middle, and the extra-life potion
  (the only item; `f_Potion_New`, spawns when someone is down, `f_lifeTimer` 12..20 s) +40 per hop closer / +90 on it when this bot is the closest player and can make it in time and the tile is >= 2 hops from a barbarian.
  Staying is allowed ~1.5 s (linger penalty 40/s) or when every move is unsafe. Emergency hop, `bob_hop_delay_ms` pacing, never onto an occupied tile are unchanged. Essential log every 5 s.
- **World map (Insane)**: `FindMapCursor` is a BFS under `loader.map`/`loader`; `mapScan` 0..4 + `mapNodes`; native `g_bMap`/`g_bMenu` flags (`GameUiMapFlag/MenuFlag`);
  `BotsTick` classifies the screen (`kSc*`) and logs every change with the reason the Insane press is/isn't happening (`BotMenuMapWhy`); `BotMenuMapBlind` copies the human's A presses when the map can't be read.
- **Arena**: `ArenaModeOf` (specialmode, else weapon 99/100/101). Opponent targeting with sticky 2.5 s targets. Quickdraw: arrow reach = 19 frames x `arrow_speed_x` (21 + 1.15*agility),
  shoot inside 0.9x, stand off at 0.65x, lane tolerance +-20, pillar (breakables kind 1/3/7, half width counted) between = no shot and walk past it staying >= 50 px off its lane, dodge enemy arrows, stuck jump.
- **Beefy grapple**: `GsPlayer.grappling` (`player.grappler`) -> `GrappleMashTick` taps X 33 ms down / 33 ms up (~15 Hz; each press is a fresh edge for `f_AnyButtonPressed`) in levels and arenas.
- **Items**: bow = main item. Boomerang only on grounded targets (`BoomerangTargetOk`: not flying, bodyY >= -12, not above the thrower), never with a flier/airborne enemy within 520 px, 35 % roll, >= 40 s between throws.
  Horn: only the Hawkster mud / Flooded Temple door (scripted, 12 s, never throttled). Bombs 20 s. After an optional combat item (boomerang/bomb) `itemNext` holds further optional switches for 10 s (t250u);
  needed uses (shovel digs, scripted horn, potions) ignore it. The v0.6.8 shovel/dig path is untouched; the bow snap and boomerang are suppressed while `cb_DigBusy` (v064test dig regression); the cycle returns to the bow (`potPrev` = bow). A stray non-bow item is tapped back to the bow
  (<= 6 RB tries, then a 30 s rest). Potions stay an emergency (hp < 40 %, 8 s). Essential `item switch:` log lines (5 s rate limit).

### 35b. v0.7.2b — Insane node, round 3 (Ryan's 16:06 log)
- Log: map read fine (scan 4, cursor found, at-goal 1, action 1) but "node insane 0" while standing on the node, then "menu driver skipped: game paused" right after the human's A.
- Cause 1: `goal.name == "insane"` was read as a string through `StrOf`, whose AS string layout is a guess; it never matched in game. MAP_NEW f_MapInit marks the node as `node103` (`name = "insane"`,
  `ntext = 374`, `f_SetNode(node103, 50)`). Now `mapGoalInsane` = goal is `node103` of the cursor's parent clip (the BFS records the parent = `zone._parent`) OR `goal.ntext == 374` OR the old string compare;
  `mapInsaneHow`/`mapGoalText`/`mapGoalLevel` go into the scene log.
- Cause 2: the engine's paused byte (ctx+0x2f3d) came up on the map after the A press; `GameUiBlocked` reported "game paused" and both the menu-driver gate and the final neutral gate in `BotsTick` silenced the bots.
  `MapPauseIgnorable`: on the world map that one reason is ignored unless the pause owner is the bot's own pad ("a player paused" still blocks).
- Fallback: `BotMenuMapBlind` now also runs on a readable map whenever the Insane check is uncertain (`BotMenuMapUncertain`), copies each human A once (staggered), and never presses when the bot's own flag clip
  (`zone["c"+hud].insane`, `BotMenuMapOwnFlag`) is already set; when detection is sure only the normal driver presses (no double press = no toggle-off).

## 35c. Title menu switches all bots off (v0.7.2c)
Signal: native flag g_bExitGame, app+0x814 std::map key 0x113 (found from castle.exe's registration code: push "g_bExitGame", push 0x113). The engine sets it when the player quits to the title menu. MAIN f_Init clears it when a new game starts. BotsMainMenuCheck() acts only on its 0->1 edge. A 1 seen at startup without an earlier 0, a flag that stays at 1, or -1 (unreadable) does nothing. Character select and the world map never set it. On the edge, each active slot gets enabled=false, BotAiReset, VPadSetConnected(false), and its join, pick, park, leave and in-game state cleared. The character choice is kept. One log line: "bots: back at the main menu, all bots switched off".

## 35d. Seat order, lobby recovery, Treasure Hunt jackpot (v0.7.2d)
**Why the pads were reversed (found in xinput_virtual.cpp's comment, not in the notes):** VPadSetConnected took the *highest free* XInput index first (3, 2, 1, 0) "to keep low indices for real controllers Windows may assign later". With P2 plugged in first it got 3, P3 got 2, P4 got 1. Nothing to do with the keyboard (it rides on game pad 3 regardless) or GuardPrimaryPad (that is written per game pad and does not care which XInput index).
**Why it swapped seats:** castle.exe's FindNewController claims the first unclaimed connected XInput index in ascending order. At first plug-in the claim order is chronological (P2's 3 first, so seat 2), but whenever the game re-enumerates (mode switch, re-entering the lobby) it goes ascending: index 1 (the P4 bot) takes seat 2, index 3 (P2) ends on seat 4. F7 showed the old claim, the lobby showed the new one.
**Fix:** VPadPickIndex(slot, taken, real): P2 -> 1, P3 -> 2, P4 -> 3, whatever the plug-in order; if a real pad sits on the wanted index, fall back to the lowest free of 1, 2, 3, 0. Index 0 stays with the human. Caveats: a real second controller hot-plugged later while a bot owns its index is hidden behind the bot (same as before for P4 on 1); a keyboard-only player has no pad on 0, so the first bot is then game pad 0 (unchanged behaviour).
**Character select recovery:** the lobby can be rebuilt (map -> back) in under the 3 s that resets per-slot state, so the bots kept "joined + confirmed" while every seat was a red X again. LobbyResync (each tick, fresh portraits): the stored portrait follows the portrait whose local_port is the bot's game pad; no seat for 1.5 s -> forget the join and join again; seat without a check mark for 1.5 s while confirmed -> back to kPickReady (confirms as soon as a human has locked in; max 6 tries). A stale snapshot with the map flag up (the flag is also 1 in character select) keeps the screen "character select" for 2 s after it was last read. Character ids were fine (the log's `portrait char 17, wanted 17` is Stoveface; menu order is not id order).
**Treasure Hunt jackpot:** a dig in arena treasure rolls 1 in 4 for FX "supertreasure" (PLAYER DefineSprite_1102 / PLAYER_NEW 1305 frame 39); FX DefineSprite_1911 then calls f_GoldDrop 23 times at random spots in p_game.goldspace (item_type 8 coin, 9 gem with gem_type 1..12, 13 whale gem). Walking within 50 x 20 px picks an item up; value 5 (coin), 5 + gem_type (gem; 12 and 13 = 1), and in specialmode 2 f_GetGold damages every other player by that value. kGsMaxPickups 24 -> 64, GsThing.gem = gem_type. TreasureLoot (before the layer in BotAiTick, arena mode 2 only): 4+ gold items on screen = jackpot; target = lowest (distance + 2 * y distance) - 5 * value, sticky bonus 60 for the current target, an item another bot claimed within 800 ms is skipped when that bot is a lower slot; ends when none are left or after 20 s (then 12 s pause), mid-dig / stuck / dead bots are left alone. Essential log lines at the start and end of the chase.

## 35e. Unreadable character select, early lock-in, A-copy gating (v0.7.2e)
**Report:** bots switched off at the title menu, turned on again in F7, characters picked: the bots stayed on the default knights and locked in (green checks) before the human did. Log: "no character select data; staying on the default character" after every change; "you pressed A on the map; copying it" while F7 was open and at character select; "world map: the game reports paused" every 5 s at character select.
**Root causes.** (1) F7 input was counted as "human pressed A": GameHumanAPresses() rose on Enter / pad A pressed to operate the menu. That counter feeds HumanLockedIn() (bots lock in once a human A has happened since they joined) and the blind world-map mirror. (2) The blind mirror ran whenever the scene was MapBlind (map flag 1 and not lobby), which is also what an unreadable character select looks like (g_bMap is 1 in both). (3) kPickConfirm pressed A with no check of the portrait. (4) Character select unreadable: with every bot off GameStateTick does no work, so after the title menu reloaded the game movie nothing refreshed the cached context, names index, step-off flags or circuit breaker (all "for this session"). The exact stale item is inferred (no PC log was available): the names table can be reloaded at the same address with new contents, which the old pointer-change check never noticed.
**Fixes.** gamediag: HumanInputCounts(menuOpen, now, blockedAt) drops the human-A edge while InputBlockActive() and for 300 ms after. bots: MapBlindAllowed(mapF, menuF, lobbyF, exitF, now, lastLobbyAt, f7At, inGameSeen) = map 1, menu != 1, lobby 0, exit != 1, no portraits read for 3 s, F7 closed 300 ms, and the bot has seen a game since the last title menu. The confirm: kPickReady/kPickConfirm press A only on the verified wanted character; otherwise wait kConfirmBlindMs = 10 s from reaching Ready (rate-limited "not confirming yet" line), then confirm on whatever it has with an essential "confirming after 10 s on whatever it has (portrait char X, wanted Y)" line. The human-locked-in turn rule is checked first on every path, and the v0.7.2d LobbyResync re-confirm path resets readyAt/forced. gamestate: GameStateRelock(why) (queued, done at the top of GameStateTick, even while reading was disabled): clears g_ctxMain, per-context status, the job, the names index (NamesForget), step-off flags and strikes, the circuit breaker, callback window counters; logs the old state (context known, names indexed/target, steps off, disabled). Triggers: BotsMainMenuCheck 0->1 edge (also with no bot on), BotsTick self-heal (bots on, scene stale/none/map-blind/other for 4 s; at most every 15 s, then 60 s after 3 tries), and state reading resuming after > 4 s idle (light relock, keeps the names index). NamesSigCheck: five name ids are hashed when the index completes; a mismatch on any later tick rebuilds the index (log line).
**Tests (v072test, 151 checks):** F7 + 300 ms tail not counted; MapBlindAllowed matrix; replays with an unreadable screen (no confirm in 15 s with no human; human locks in -> no confirm until 10 s after Ready, then all three confirm), a wrong/unoffered character with the screen readable, the verified-character prompt confirm, no confirm before a human locks in, and the re-confirm path; relock log line. Not testable without the game: the real names-table reload.


## 36. v0.7.3-test1 — map arenas are a free-for-all
**Report:** from the world map into an arena (level 24, log "arena battle, vs_fight mode 0 (specialmode 0)"), the bots did not fight the other players.
**Cause (from the decompiled scripts; no PC log of the target lines):** MAIN f_SetDefaultPlayerInfo gives players team flags `player_num + 1` only when GetGameMode() == 3 (the main-menu Arena); in every other mode it sets `zone.flag = 1` for everyone, and f_TeamCheck / the damage code (`GetGameMode() != 3 or flags differ`) let every hit land. The bots' target pick (v0.7.0) skipped any player with the same non-zero flag, so in a map arena all other players counted as allies: no target, no fight. A second blocker: BotAiTickBody's room-entry grace (hold still until P1 walks away, up to 15 s) also ran at the start of the arena level.
**Fix:** ArenaSameTeam(gs, a, b): same non-zero flag AND not every present player has the same flag (all equal = free-for-all). Used by the vs path and ArenaSpecial. VsRulesOn(gs): vs_fight, or a melee arena battle (specialmode 0) on levels 24/46-49 even before vs_fight is read; the vs copy of the snapshot sets vsFight so the brawl rules (no pickups/shops/revives) apply. The entry grace is skipped when vsFight. Essential log: "bots: Pn arena melee (level L, vs_fight V): fighting the other players - everyone has the same team colour, so it's every player for themselves" and a rate-limited "players alive but none is an opponent". Levels with `arenabattle` set: 24, 46, 47, 48, 49 (MAP/MAP_NEW clear it on entry to the map).
**Not changed:** the princess walk when one player is left (needs the princess clip; harmless in arenas), quickdraw/treasure/beefy drivers.
