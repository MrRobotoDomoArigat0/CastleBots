# Castle Bots v0.8.1

**By [MrRobotoDomoArigato](https://www.youtube.com/@MrRobotoDomoArigato)**

Castle Bots adds CPU teammates to Castle Crashers on Steam (PC) for local co-op. It fills empty player slots (P2, P3, and P4) so you can play through the campaign with bots at your side.

This is an unofficial fan project. It is not affiliated with, endorsed by, or associated with The Behemoth. Castle Crashers is a trademark of The Behemoth.

---

## Requirements

- Castle Crashers on Steam (PC / Windows)
- Windows (the release is a 32-bit dinput8.dll)
- Local co-op only. Online / Steam networked multiplayer is not supported and has not been tested.

## Install

1. Close Castle Crashers if it is running.
2. Copy dinput8.dll into your Castle Crashers game folder. The default Steam path is:

```
C:\Program Files (x86)\Steam\steamapps\common\CastleCrashers
```

   (In Steam: right-click Castle Crashers → Manage → Browse local files.)
3. Start the game as usual. If the mod loaded, a castlebots.log file will appear in that same folder, and you can open the menu with F7.

The zip also includes a default castlebots.ini. If you do not already have one in the game folder, you can copy it in, or just start the game and Castle Bots will create it. If you already have a castlebots.ini from an earlier version, keep yours -- new settings are added to it automatically on the next launch.

Some antivirus tools flag proxy dinput8.dll files like this one. That can be a false positive. The v0.8.1 build is:

- sha256: d7f279273a1070cc07caa550d334b6d53301fdf6bc0eeaeec1adb9d929aa0c1a
- Size: 1,719,808 bytes

If a scanner complains, compare the file's hash before you add an exception.

## Uninstall

Close the game, then delete dinput8.dll from the Castle Crashers game folder. That is the only file the mod needs. (If you installed over an older Castle Bots build, you may also see dinput8.dll.v0.6.x.bak or dinput8.dll.v0.7.x.bak backups; those can be deleted too.) You can also delete castlebots.ini, castlebots.log and castlebots.old.log if you want to remove every trace.

## The F7 menu

Press F7 in game to open Castle Bots.

- Turn each bot ON (P2, P3, P4). Bots turn on in order: Player 3 is greyed out until Player 2 is ON, and Player 4 until Player 3 is ON. Once a bot is ON it stays on (locked) until you return to the main menu, which turns every bot off.
- Pick a character for each bot, including the 32 built-in knights plus any Character Creator or Steam Workshop characters the game is offering. The counter shows the real total (for example 2/34).
- Close menu: the last row. Press Enter on it (or click it) to close the menu, the same as pressing F7 again.

Bots join empty slots at character select, walk to the character you picked, and lock in after you do. You can change a bot's character in F7 after it has joined; it will move to the new one and lock in after you do.

## What the bots can do

A short list of what is in v0.8.1:

- Fight alongside you: melee combos, jump attacks, heavy attacks, magic, and the bow (including jump-arrows).
- Use items they are holding: throw bombs at groups or big targets, and eat sandwiches when their health is low (below 33%) to go beefy and fight aggressively (they also rip sandwich doors when needed). The bow is their main item; after using another item they switch back to it. They do not switch to or throw the boomerang. The horn is used only at the Hawkster mud and the Flooded Temple door.
- Ride and fire the catapult, climb, follow you through doors, and stay with the group.
- Dig faint X marks with a shovel when it is safe, then pick up the loot.
- Handle some hazards: step away from lava geysers, guard with LT through factory goo streams, stay on the walkway in acid rooms, and dodge dropping crushers.
- Use a set of boss habits (safe spots, minions first, punish windows, air juggles on bosses).
- Break out of some grabs: slime engulf, being smashed into the ground, and the desert sand worm / antlion (wiggle left and right). Teammates will also hit a worm that is holding an ally.
- Cut grass, break barrels, crates, and grey statues, and pick up gold and food.
- Weapons: bots wait map_weapon_wait_seconds (default 2) before picking up a weapon on the map, and only take one that is stronger than theirs. At the blacksmith wall there is no wait, and each bot takes a different weapon from the other bots (and from you when possible).
- Insane mode: on the world map, bots press A on the Insane node when they are on it.
- Wiggle out of ice the same way as the sand worm.
- Break purple crystals.
- Buy sandwiches in shops the same way they buy bombs: when a shop offers one, they can afford it and they hold fewer than 3.
- Air juggle combos: they jump in, launch enemies and keep hitting them in the air, with a different juggle for light, medium and heavy enemies. They also juggle in the arena and in player fights. On by default; air_combos = 0 in castlebots.ini turns them off.
- Buy up to 5 potions in shops when they can afford them, keeping enough gold for a sandwich if a sandwich door is ahead.
- Back Off Barbarian: keep moving around the board (away from corners, edges and each other), hop clear of barbarians and lava, and grab the extra-life potion when it's safe.
- Arena: in the arena select menu, bots move to the mode you picked and ready up when you do. They play Melee, Quickdraw (close to arrow range, line up on the target's row, avoid pillars, dodge arrows), Treasure Hunt (chase a pile of loot after a jackpot dig, then go back to digging) and Beefy (go after the chickens first, then fight the other players; mash X in grapples).
- Quitting to the title screen turns every bot off and unlocks them. Their character choices are kept. Turn them back on in the F7 menu when you want them.

## What's new in 0.8.1

- Fix: later-level enemies (Saracens, fencers, chainmail knights, industrialists and similar) were mistaken for bosses in bigger parties, because the game raises enemy health with more players and on Insane. Bots now only treat real bosses (the game's boss flag, very wide bodies, Stove Face, and a few boss types with no helmet and very high health) as bosses, so they juggle those enemies again and no longer use boss tactics (safe spots, minions first) on them.
- Bosses and Stove Face are still never juggled and keep their boss tactics.
- The log now explains skipped juggles: when a bot is in reach of an enemy it won't juggle (for example a boss), it writes a short summary line with the reason, the enemy's type, health and width. It writes at most one line per bot every 30 seconds, and never repeats the same one within 2 minutes.

## What was new in 0.8.0

- Bots now do basic air juggling. They jump in, launch an enemy and keep hitting it while it is in the air. Light, medium and heavy enemies each get a different juggle.
- Light enemies (like the Barbarians) get the longest juggle: a quick jump-in, then fast strings of X and Y hits, re-jumping to stay with the enemy and turning to follow it as it moves, for several seconds if it keeps going.
- Bots also juggle in the arena and in player fights, not just in the campaign. Against a player they open with a quick run of X hits and use air spins once they have unlocked them. Bosses are still never juggled this way.
- Bots start juggles more often and from a little further away than before.
- Fix: a juggle could carry over into the next level. It now ends on its own if the fight it was in is gone.
- The log now notes when a bot starts and ends a juggle, which helps when reporting a problem.
- Air juggles can still be turned off with air_combos = 0 in castlebots.ini.

## What was new in 0.7.9

- Bots now break the purple crystals (levels 53, 55 and 56).
- Sandwich purchase fix: bots buy sandwiches at shops the same way they buy bombs.
- Sandwiches are only eaten when a bot's health is low (below 33%). The bot then fights aggressively while it is beefy. The volcano boss still uses sandwiches, and the sandwich door is unchanged.
- Beefy arena fix: bots go after the chickens instead of fighting each other.
- Menu fix: the F7 menu has a Close menu item, and bots turn on in order (P2, then P3, then P4) and stay locked on until you return to the main menu. This also fixes the character select mix-ups when bots were switched on and off.
- Bots no longer drink potions on their own. The game uses a potion automatically when a player holding one is knocked down.
- Back Off Barbarian: the bots keep hopping every round.
- Back Off Barbarian: fixed bots freezing on wider boards (later rounds).
- Training room: each bot shoots one arrow into its own target.
- Air juggle combos on regular enemies are new and still early. They are on by default and can be turned off with air_combos = 0 in castlebots.ini.

## Settings file (castlebots.ini)

On the first launch, Castle Bots creates castlebots.ini in the game folder next to dinput8.dll (with comments explaining each setting). Close the game, edit it in Notepad, then start the game again.

The default file is:

```ini
; Castle Bots settings (v0.8.1). Edit with the game closed, then start the game.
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

; Air juggle combos on regular enemies: 1 = on, 0 = off (default 1). The bots launch and juggle enemies by weight
; (light: jump, then X X X Y Y repeated; medium: X Y Y; heavy: Y Y X X; beefy: X X X Y then the air string).
; Also used in the arena and against players. Never vs bosses (see air_juggles for the boss juggles).
air_combos = 1
```

If a value is out of range or misspelled, or a setting is missing, the bot uses the default and writes one line about it in castlebots.log. Deleting the file brings back all defaults (it is recreated on the next launch). New settings are added to an existing castlebots.ini automatically on the next launch.

## Known issues and limits

Please treat these as known, not as surprises:

- The horn is only used at the Hawkster mud and the Flooded Temple door. The bots do not switch to or throw the boomerang.
- On the Necromancer, bots now go for him instead of his revived skeletons unless a skeleton is right next to them. Please report if they still hang back.
- The factory acid pool has no named clip in the game data, so its edges are inferred from the crushers. Bots can still get stuck there.
- Custom-character names are read from Character Creator / Workshop files. Slot-to-name matching is best-effort, so two custom names could appear swapped. Locking in a custom skin for a bot may also behave differently than a built-in knight.
- Online play is not supported.

## Troubleshooting / Reporting bugs

Castle Bots always writes a log while the mod is loaded. You do not have to turn anything on for that, and there is no off switch in this build.

File name: castlebots.log

Location: the Castle Crashers game folder, next to castle.exe and dinput8.dll. The default Steam path is:

C:\Program Files (x86)\Steam\steamapps\common\CastleCrashers\castlebots.log

(If you installed the game somewhere else, it is in that same folder.)

How it behaves: by default the log stays small. It records startup, errors, F7 menu changes, character select, level and boss changes, deaths, revives, and when a bot gets stuck or a catapult or door fails -- not every step a bot takes. A new session starts with a banner like ==== Castle Bots v0.8.1 ... attached ====.

If castlebots.log is already over about 1 MB when the game starts, that file is renamed to castlebots.old.log (replacing any older one) and a fresh castlebots.log is started. During play the current file is rotated the same way if it reaches about 1 MB. At most those two files are kept. Copy the log out after a problem if you want to keep that session.

When you report a bug, please attach:

1. castlebots.log (the whole file is fine)
2. A screenshot, if you have one
3. A short description of what happened, and roughly when (so the timestamps in the log can be found)

Copy the log before you keep playing, so the session with the problem is not overwritten.

## Credits

- Castle Bots by MrRobotoDomoArigato (YouTube: https://www.youtube.com/@MrRobotoDomoArigato, GitHub: https://github.com/MrRobotoDomoArigat0)
- MinHook by Tsuda Kageyu (https://github.com/TsudaKageyu/minhook)
- Dear ImGui by Omar Cornut (https://github.com/ocornut/imgui)
- Menu type uses a subset of DejaVu Sans Bold

The license texts for MinHook, Dear ImGui and DejaVu are in THIRD-PARTY-LICENSES.txt, included in this zip.

## License

This project is licensed under the MIT License. See LICENSE.txt for details. Third-party licenses are in THIRD-PARTY-LICENSES.txt.

---

## Building from source

The player release is just `dinput8.dll`. If you want to build it yourself:

### Tools

- Linux (or WSL) with a **mingw-w64 i686** toolchain. The release was built with **llvm-mingw** (the `i686-w64-mingw32-gcc` / `i686-w64-mingw32-g++` wrappers); the regular mingw-w64 i686 also works:

  `sudo apt-get install g++-mingw-w64-i686 binutils-mingw-w64-i686`

- To run the tests: **Wine** that can run 32-bit Windows executables, with a 32-bit Wine prefix, for example:

  `export WINEPREFIX=<your 32-bit Wine prefix>`

Third-party sources (MinHook, Dear ImGui) are already under `src/third_party/`. `./build.sh` will clone them if they are missing.

### Build the DLL

```bash
./build.sh
```

This writes `out/dinput8.dll`. You can also run `make`.

### Run the tests

```bash
export WINEPREFIX=<your 32-bit Wine prefix>
bash test/runall.sh
bash test/kb.sh
```

`test/runall.sh` links the test suites against `build/*.o` and runs them under Wine. It does not overwrite `out/dinput8.dll`. `test/kb.sh` runs the keyboard test. `test/runall.sh` uses your `WINEPREFIX` if it is set, otherwise Wine's default prefix.

