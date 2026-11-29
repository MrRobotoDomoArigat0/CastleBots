# Castle Bots v0.6.9 (public test)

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

Some antivirus tools flag proxy `dinput8.dll` files like this one. That can be a false positive. The official v0.6.9 public-test build is:

- **sha256:** `16dd9b361a0a9112a4cf1ae7cd98cc2481eb03b27edb938595cea5d337e6659f`
- **Size:** 1,465,856 bytes

If a scanner complains, compare the file’s hash before you add an exception.

## Uninstall

Close the game, then delete `dinput8.dll` from the Castle Crashers game folder. That is the only file the mod adds. (If you installed over an older Castle Bots build, you may also see `dinput8.dll.v0.6.x.bak` backups; those can be deleted too.)

## The F7 menu

Press **F7** in game to open Castle Bots.

- Turn each bot **ON** or **OFF** (P2, P3, P4).
- Pick a character for each bot, including the 32 built-in knights plus any **Character Creator** or **Steam Workshop** characters the game is offering. The counter shows the real total (for example 2/34).
- Optional **Diagnostics** (and a short test-input row when diagnostics are on).

Bots join empty slots at character select, walk to the character you picked, and lock in after you do.

## What the bots can do

A short list of what is in v0.6.9:

- Fight alongside you: melee combos, jump attacks, heavy attacks, magic, and the bow (including jump-arrows).
- Use items they are holding: drink **potions** when their health gets low, throw **bombs** at groups or big targets, and eat **sandwiches** to go beefy (including ripping sandwich doors).
- Ride and fire the **catapult**, climb, follow you through doors, and stay with the group.
- **Dig** faint X marks with a shovel when it is safe, then pick up the loot.
- Handle some hazards: step away from lava geysers, **guard with LT** through factory goo streams, stay on the walkway in acid rooms, and dodge dropping crushers.
- Use a set of **boss habits** (safe spots, minions first, punish windows, air juggles on bosses).
- Break out of some grabs: slime engulf, being smashed into the ground, and the desert **sand worm / antlion** (wiggle left and right). Teammates will also hit a worm that is holding an ally.
- Cut grass, break barrels, crates, and grey statues, and pick up gold and food.

## Known issues and limits

Please treat these as known, not as surprises:

- Bots do **not** yet wiggle out of **ice**. If they freeze, they can be stuck until it breaks or they are hit.
- The **horn** and the **boomerang** are not used yet (they will need the same item-switch logic as the shovel).
- On the **Necromancer** (and similar fights with a bubble / invulnerable shield), bots may not attack much while the shield is up, and they may be slow to pile on when it drops.
- Bots drink potions they already have, but they do **not** yet stock up by buying 4–5 potions in shops when they can afford it.
- The factory **acid pool** has no named clip in the game data, so its edges are inferred from the crushers. Bots can still get stuck there.
- Custom-character names are read from Character Creator / Workshop files. Slot-to-name matching is best-effort, so two custom names could appear swapped. Locking in a custom skin for a bot may also behave differently than a built-in knight.
- **Online play is not supported.**

## Troubleshooting / Reporting bugs

Castle Bots **always writes a log** while the mod is loaded. You do not have to turn anything on for that, and there is no off switch in this build.

**File name:** `castlebots.log`

**Location:** the Castle Crashers game folder, next to `castle.exe` and `dinput8.dll`. The default Steam path is:

`C:\Program Files (x86)\Steam\steamapps\common\CastleCrashers\castlebots.log`

(If you installed the game somewhere else, it is in that same folder.)

**How it behaves:** each time you start the game, new lines are **appended** to the same file. It is not overwritten or cleared on launch. A new session starts with a banner like `==== Castle Bots v0.6.9 ... attached ====`, so you can tell play sessions apart. Because the file grows over many sessions, you can rename or delete it first if you want a fresh log for the next run. Copy it out after a problem if you want to keep that session.

**F7 Diagnostics:** this is optional and off by default. Turn it **ON** in the F7 menu before you reproduce a bug if you can. It adds:

- Periodic game-state snapshots to the log (about every 3 seconds while you are in a level or at character select): the level and camera, each player's health and position, nearby enemies, pickups, and doors
- Verbose controller / input lines (button and stick changes)
- A **Test** row in the F7 menu (debug input scripts)

The extra lines make the log larger, but they are very helpful when something goes wrong.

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

See `DESIGN.md` for design notes and `CHANGELOG.md` for a version history.
