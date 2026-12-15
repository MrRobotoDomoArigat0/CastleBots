# Castle Bots changelog

## v0.8.1 (2026-12-14)

- Fix: later-level enemies (Saracens, fencers, chainmail knights, industrialists and similar) were mistaken for bosses in bigger parties, because the game raises enemy health with more players and on Insane. Bots now only treat real bosses (the game's boss flag, very wide bodies, Stove Face, and a few boss types with no helmet and very high health) as bosses, so they juggle those enemies again and no longer use boss tactics (safe spots, minions first) on them.
- Bosses and Stove Face are still never juggled and keep their boss tactics.
- The log now explains skipped juggles: when a bot is in reach of an enemy it won't juggle (for example a boss), it writes a short summary line with the reason, the enemy's type, health and width. It writes at most one line per bot every 30 seconds, and never repeats the same one within 2 minutes.

## v0.8.0 (2026-12-13)

- Bots now do basic air juggling. They jump in, launch an enemy and keep hitting it while it is in the air. Light, medium and heavy enemies each get a different juggle.
- Light enemies (like the Barbarians) get the longest juggle: a quick jump-in, then fast strings of X and Y hits, re-jumping to stay with the enemy and turning to follow it as it moves, for several seconds if it keeps going.
- Bots also juggle in the arena and in player fights, not just in the campaign. Against a player they open with a quick run of X hits and use air spins once they have unlocked them. Bosses are still never juggled this way.
- Bots start juggles more often and from a little further away than before.
- Fix: a juggle could carry over into the next level. It now ends on its own if the fight it was in is gone.
- The log now notes when a bot starts and ends a juggle, which helps when reporting a problem.
- Air juggles can still be turned off with air_combos = 0 in castlebots.ini.

## v0.7.9 (2026-12-11)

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

## v0.6.9 (2026-11-28)

The F7 character picker is no longer limited to the 32 built-in knights. It reads the character IDs the game offers at character select, then looks up names for any Character Creator or Steam Workshop add-on (up to 10 extra slots) from the same files the game uses. The menu counter shows the real total (for example 2/34). Replacing a character in a slot keeps the same ID and picks up the new name from those files. Slot-to-name order and locking in a custom skin for a bot are best-effort and may still be wrong in some cases.

## v0.6.8 (2026-11-28)

- Sandwich doors: a beefy bot walks into the door zone and taps fresh X presses (the door ignores a held X) while teammates stay out of the way.
- Grey statues and wooden crates: when no enemies are close, one bot walks over, breaks the object (including crates in a back-wall corner), and grabs the drop.
- Boss sandwiches: in a boss fight, bots eat a sandwich and melee. If a sandwich door is coming up, one bot keeps a sandwich for it.
- Factory goo streams: a bot in a stream holds LT, facing the flow, and moves toward the upper clear path until it is out.
- Acid pit and crushers: stay on the walkway, climb out of the acid by the shortest route, skip revives deep in the acid, and step out from under a dropping crusher. The acid pool itself is not named in the game data, so its edges are inferred from the crushers.
- Magic-weak armored brutes: bots in range open with magic when they have mana, and melee between casts.
- Shovel digging: bots without a shovel pick one up when it is safe. A bot with a shovel goes to the nearest X near the player, one bot per spot, switches to the shovel, presses B, then taps B through the prompt until the item pops out, grabs it, and switches back. Nearby distant enemies do not cancel a dig; a close enemy does, unless the bot is already mashing B. Bots do not swing the shovel in a fight.
- Sand worm / antlion escape: a grabbed bot alternates left and right (holding one direction does not work) until free, then walks clear of the burrow. Nearby teammates attack the worm to help.

## v0.6.7 (2026-11-28)

Parade and Lava World reliability. Removed leftover low-health "cower" / LT-guard behavior. Potions are no longer blocked by combo input. Bots drink more reliably when hurt, and Lava World work includes geyser recovery so they are not left helpless after a toss. (Potion *stock* of 4–5 in shops is still not in this line.)

## v0.6.6 (2026-11-28)

Catapult rider taps X about 450 ms after the power meter starts, so the shot actually fires.

## v0.6.5 (2026-11-28)

Catapults are found by clip name instead of the object list (the object-list scan never saw them). Adds a post-launch trigger, and skips mounting on level 28.

## v0.6.4 (2026-11-27)

Layered AI improvements on top of the existing jump and attack logic, including earlier work on shops, items, and level habits.

## v0.6.3 (2026-11-27)

Shop buying: potions when the bot is short, bombs when short, only while the player is nearby.

## v0.6.2 (2026-11-27)

Follow-up combat and level work from the v0.6.1 plan: tighter fight behavior, items, and camp / follow fixes.

## v0.6.1 (2026-11-20)

Fixes from the first v0.6.0 live run: input and mode issues that showed up in real levels.

## v0.6.0 (2026-11-20)

First "full AI" pass built from the post-v0.5.6 research: follows, fights, uses magic and items, shops at a basic level, handles doors, pickups, and a first set of level / boss habits.

## v0.5.6

Doors, and a virtual-keyboard path in the pause menu so bots can confirm prompts.

## v0.5.5

All bots cut grass and break objects, with one bot per target so they do not pile onto the same barrel.

## v0.5.4

Weapon-wall variety at the Blacksmith.

## v0.5.3

Bots idle while the game is paused or in menus. First Blacksmith weapon-wall support.

## v0.5.2

Grass, food, and gold pickups.

## v0.5.1

Controller port mapping fix, input tracking, level-gated combos, and a hold on shop buying (buying came back later in v0.6.3).

## v0.5.0

First real in-level AI (`src/botai.cpp`): regroup, revive, fight, pick up a better weapon, break objects, and follow.

## v0.4.5

Diagnostics default to off. Default menu characters are Red / Blue / Orange. The character cycle skips knights the lobby does not offer.

## v0.4.4

Replaced expensive `VirtualQuery` pointer checks with guarded memory reads so state reading stays cheap on Windows. Character-select navigation uses feedback from the portrait instead of blind scrolling.

## v0.4.3

Faster, safer Flash name-table indexing, a more reliable search for the game VM context, and a circuit breaker if state reading is too expensive. Bots can still join at character select even before state locks on.

## v0.4.2

State-reader performance: lock onto the Flash context that actually has `_root.loader`, budget work across frames, and a proper join / leave flow at character select. Mid-game drop-in / drop-out is not supported on PC.

## v0.4 / v0.4.1

First playable hook: a proxy `dinput8.dll`, virtual pads, Flash state reading, and an ImGui F7 menu. Early state reads were too slow and often missed the game context; later 0.4.x releases fix that.
