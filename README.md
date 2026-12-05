# Castle Bots v0.7.2 (public test)

Castle Bots adds CPU teammates to **Castle Crashers** on Steam (PC) for **local co-op**. It fills empty player slots (P2, P3, and P4) so you can play through the campaign with bots at your side.

This is a **public test / beta**. It works well enough to share, but you should expect rough edges. Please send bug reports (and a log when you can). Nothing here is a finished 1.0 release.

**This is an unofficial fan project. It is not affiliated with, endorsed by, or associated with The Behemoth.** Castle Crashers is a trademark of The Behemoth.

---

## Requirements

- **Castle Crashers** on **Steam (PC / Windows)**
- Windows (the release is a 32-bit `dinput8.dll`)
- Local co-op only. Online / Steam networked multiplayer is **not supported** and has not been tested.

## Install

1. Close Castle Crashers if it is running.
2. Copy `dinput8.dll` into your Castle Crashers game folder. The default Steam path is:

   `C:\Program Files (x86)\Steam\steamapps\common\CastleCrashers`

   (In Steam: right-click Castle Crashers → Manage → Browse local files.)
3. Start the game as usual. If the mod loaded, a `castlebots.log` file will appear in that same folder, and you can open the menu with **F7**.

The player zip also includes a default `castlebots.ini`. If you do not already have one in the game folder, you can copy it in, or just start the game and Castle Bots will create it. If you already have a `castlebots.ini` from an earlier version, keep yours — new settings are added to it automatically on the next launch.

Some antivirus tools flag proxy `dinput8.dll` files like this one. That can be a false positive. The v0.7.2 build is:

- **sha256:** `92b2a6cda7f0e830d972dfc14e4cacb1c18dc3409c9751f19bab409790960f66`
- **Size:** 1,631,232 bytes

If a scanner complains, compare the file's hash before you add an exception.

## Uninstall

Close the game, then delete `dinput8.dll` from the Castle Crashers game folder. That is the only file the mod needs. (If you installed over an older Castle Bots build, you may also see `dinput8.dll.v0.6.x.bak` or `dinput8.dll.v0.7.x.bak` backups; those can be deleted too.) You can also delete `castlebots.ini`, `castlebots.log` and `castlebots.old.log` if you want to remove every trace.

## The F7 menu

Press **F7** in game to open Castle Bots.

- Turn each bot **ON** or **OFF** (P2, P3, P4).
- Pick a character for each bot, including the 32 built-in knights plus any **Character Creator** or **Steam Workshop** characters the game is offering. The counter shows the real total (for example 2/34).
- Optional **Diagnostics** (and a short test-input row when diagnostics are on).

Bots join empty slots at character select, walk to the character you picked, and lock in after you do. You can change a bot's character in F7 after it has joined; it will move to the new one and lock in after you do.

## What the bots can do

A short list of what is in v0.7.2:

- Fight alongside you: melee combos, jump attacks, heavy attacks, magic, and the bow (including jump-arrows).
- Use items they are holding: drink **potions** when their health gets low, throw **bombs** at groups or big targets, and eat **sandwiches** to go beefy (including ripping sandwich doors). The **bow** is their main item; after using another item they switch back to it. The **boomerang** is used only now and then, and never against flying enemies or enemies higher than them. The **horn** is used only at the Hawkster mud and the Flooded Temple door.
- Ride and fire the **catapult**, climb, follow you through doors, and stay with the group.
- **Dig** faint X marks with a shovel when it is safe, then pick up the loot.
- Handle some hazards: step away from lava geysers, **guard with LT** through factory goo streams, stay on the walkway in acid rooms, and dodge dropping crushers.
- Use a set of **boss habits** (safe spots, minions first, punish windows, air juggles on bosses).
- Break out of some grabs: slime engulf, being smashed into the ground, and the desert **sand worm / antlion** (wiggle left and right). Teammates will also hit a worm that is holding an ally.
- Cut grass, break barrels, crates, and grey statues, and pick up gold and food.
- Weapons: bots wait `map_weapon_wait_seconds` (default 2) before picking up a weapon on the map, and only take one that is stronger than theirs. At the blacksmith wall there is no wait, and each bot takes a different weapon from the other bots (and from you when possible).
- Insane mode: on the world map, bots press A on the Insane node when they are on it.
- Wiggle out of **ice** the same way as the sand worm.
- Break **purple crystals**.
- Buy up to 5 **potions** in shops when they can afford them, keeping enough gold for a sandwich if a sandwich door is ahead.
- **Back Off Barbarian**: keep moving around the board (away from corners, edges and each other), hop clear of barbarians and lava, and grab the extra-life potion when it's safe.
- **Arena**: in the arena select menu, bots move to the mode you picked and ready up when you do. They play Melee, Quickdraw (close to arrow range, line up on the target's row, avoid pillars, dodge arrows), Treasure Hunt (chase a pile of loot after a jackpot dig, then go back to digging) and Beefy (mash X in grapples).
- Quitting to the title screen turns every bot off. Their character choices are kept. Turn them back on in the F7 menu when you want them.

## What's new in 0.7.2

Since 0.7.1:

- **Back Off Barbarian:** the bots keep moving around the board instead of sitting in the corners. They hop clear of barbarians and lava, and grab the extra-life potion when it's safe.
- **Arena:** Quickdraw bots close to arrow range, line up on the target's row, avoid pillars, and dodge arrows. In Beefy they mash X when grappling. In Treasure Hunt, when a dig drops a pile of loot the bots chase it (nearest first, higher value first at similar distance, one bot per item) and go back to digging when the screen is clear, or after 20 seconds.
- In the arenas on the world map, the bots fight each other (and you).
- **Item use:** the bow is their main item. The boomerang is rare, and is never used against flying enemies or enemies higher than them. The horn is used only at the Hawkster mud and the Flooded Temple door. After any other item they switch back to the bow. A new setting, `item_wait_seconds` (default 3), is how long a bot waits after an optional combat item (boomerang, bomb) before it may use another one. Needed uses (the shovel at dig spots, the horn at those two doors, and potions) never wait.
- On the world map, bots press A on the Insane node when they are on it.
- Quitting to the CASTLE CRASHERS title screen turns every bot off. Their character choices are kept.
- Seat order is fixed: P2, P3 and P4 keep their seats after you switch modes or leave and come back to character select.
- You can turn the bots off, turn them back on, and change their characters in F7. They walk to the character you picked and lock in after you do.

## Settings file (castlebots.ini)

On the first launch, Castle Bots creates `castlebots.ini` in the game folder next to `dinput8.dll` (with comments explaining each setting). Close the game, edit it in Notepad, then start the game again.

The default file is:

```
; Castle Bots settings (v0.7.2). Edit with the game closed, then start the game.
; Lines starting with ; or # are comments. Bad or missing values fall back to the default
; and are noted once in castlebots.log.

[bots]
; How eager the bots are to chase and hit enemies, 0..100. 50 = default.
; Lower = stay closer to you and only fight enemies near the group; higher = chase further.
aggression = 50

; How often the bots cast magic, 0..100. 50 = default, 0 = never cast on their own.
magic_usage = 50

; Boss air juggles (jump attacks on an airborne boss): 1 = on, 0 = off.
air_juggles = 1

; Most potions a bot buys in a shop when it can afford them, 0..5 (the game holds 5).
; If a sandwich door (beefy ripoff door) is ahead, the bots keep enough gold for a sandwich.
max_potions = 5

; Seconds a weapon lying on the map must be there before a bot may pick it up (lets you grab it first).
; Bots only take a map weapon that is stronger than the one they hold. The blacksmith wall has no wait.
map_weapon_wait_seconds = 2

; Bots pick up weapons (map and blacksmith wall): 1 = on, 0 = off.
weapon_pickup = 1

; Back Off Barbarian: milliseconds a bot waits between hops, 0..5000 (default 1000).
; A bot still hops right away if an enemy is on or next to its tile.
bob_hop_delay_ms = 1000

; Seconds a bot waits after an optional combat item (boomerang, bomb) before it may use another one, 0..60 (default 3).
; Needed uses (shovel at dig spots, the horn at the Hawkster mud / Flooded Temple door, potions) never wait.
item_wait_seconds = 3
```
If a value is out of range or misspelled, or a setting is missing, the bot uses the default and writes one line about it in `castlebots.log`. Deleting the file brings back all defaults (it is recreated on the next launch). New settings are added to an existing `castlebots.ini` automatically on the next launch.

## Known issues and limits

Please treat these as known, not as surprises:

- The **horn** is only used at the Hawkster mud and the Flooded Temple door. The **boomerang** is used only now and then to stun enemies on the ground (never at flying or higher enemies); whether it fetches items or breaks gates for the bots is not confirmed.
- On the **Necromancer**, bots now go for him instead of his revived skeletons unless a skeleton is right next to them. Please report if they still hang back.
- The factory **acid pool** has no named clip in the game data, so its edges are inferred from the crushers. Bots can still get stuck there.
- Custom-character names are read from Character Creator / Workshop files. Slot-to-name matching is best-effort, so two custom names could appear swapped. Locking in a custom skin for a bot may also behave differently than a built-in knight.
- **Online play is not supported.**

## Troubleshooting / Reporting bugs

Castle Bots **always writes a log** while the mod is loaded. You do not have to turn anything on for that, and there is no off switch in this build.

**File name:** `castlebots.log`

**Location:** the Castle Crashers game folder, next to `castle.exe` and `dinput8.dll`. The default Steam path is:

`C:\Program Files (x86)\Steam\steamapps\common\CastleCrashers\castlebots.log`

(If you installed the game somewhere else, it is in that same folder.)

**How it behaves:** by default the log stays small. It records startup, errors, F7 menu changes, character select, level and boss changes, deaths, revives, and when a bot gets stuck or a catapult or door fails — not every step a bot takes. A new session starts with a banner like `==== Castle Bots v0.7.2 ... attached ====`.

If `castlebots.log` is already over about 1 MB when the game starts, that file is renamed to `castlebots.old.log` (replacing any older one) and a fresh `castlebots.log` is started. During play the current file is rotated the same way if it reaches about 1 MB (or about 5 MB with Diagnostics on). At most those two files are kept. Copy the log out after a problem if you want to keep that session.

**F7 Diagnostics:** this is optional, off by default, and not remembered between launches. Leave it off for normal play. Turn it **ON** in the F7 menu before you reproduce a bug if you can. It adds:

- Bot movement and AI decisions (where they walk, what they target, item use)
- Periodic game-state snapshots (about every 3 seconds in a level or at character select): the level and camera, each player's health and position, nearby enemies, pickups, and doors
- Verbose controller / input lines (button and stick changes)
- A **Test** row in the F7 menu (debug input scripts)

The extra lines make the log much larger, which is why Diagnostics stays off unless you are troubleshooting.

**When you report a bug**, please attach:

1. `castlebots.log` (the whole file is fine)
2. A screenshot, if you have one
3. A short description of what happened, and roughly when (so the timestamps in the log can be found)

If you can, turn Diagnostics ON, reproduce the issue once, then copy the log before you keep playing.

## Credits

- **Castle Bots** by **MrRobotoDomoArigato** (GitHub: [MrRobotoDomoArigat0](https://github.com/MrRobotoDomoArigat0))
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (see `src/third_party/minhook/LICENSE.txt`)
- [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut (MIT; see `src/third_party/imgui/LICENSE.txt`)
- Menu type uses a subset of **DejaVu Sans Bold** (see `licenses/DejaVu-LICENSE.txt`)

## License

This project is licensed under the MIT License. See `LICENSE` for details.

---

## Building from source

The player release is just `dinput8.dll`. If you want to build it yourself:

### Tools

- Linux (or WSL) with a **mingw-w64 i686** toolchain:

  `sudo apt-get install g++-mingw-w64-i686 binutils-mingw-w64-i686`

- To run the tests: a **32-bit Wine** prefix, for example:

  `export WINEPREFIX=$HOME/.wine32`

  (Wine must be able to run 32-bit Windows executables.)

Third-party sources (MinHook, Dear ImGui) are already under `src/third_party/`. `./build.sh` will clone them if they are missing.

### Build the DLL

```bash
./build.sh
```

This writes `out/dinput8.dll`. You can also run `make`.

Do not mix a self-built DLL with the hashed public-test file above unless you know you want a different binary.

### Run the tests

```bash
export WINEPREFIX=$HOME/.wine32
bash test/runall.sh
```

`test/runall.sh` links the test suites against `build/*.o` and runs them under Wine. It does not overwrite `out/dinput8.dll`.

See `DESIGN.md` for design notes.
