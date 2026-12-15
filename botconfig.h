// Castle Bots - shared bot settings.
// The menu writes these; future bot/AI code reads them.
#pragma once

namespace castlebots {

// Castle Crashers playable roster (PC / Steam version, 32 characters).
// Source: castlecrashers.fandom.com/wiki/Playable_Characters (checked 2026-11-20).
// Order: starter knights first, then roughly the order requested by the mod author.
inline constexpr const char* kCharacterNames[] = {
    "Green Knight",
    "Red Knight",
    "Blue Knight",
    "Orange Knight",
    "Gray Knight",
    "Barbarian",
    "Thief",
    "Fencer",
    "Beekeeper",
    "Industrialist",
    "Alien",
    "Royal Guard",
    "Snakey",
    "Bear",
    "Civilian",
    "Saracen",
    "Conehead",
    "Fire Demon",
    "Iceskimo",
    "Ninja",
    "Stoveface",
    "Skeleton",
    "Peasant",
    "Brute",
    "Cult Minion",
    "Necromancer",
    "King",
    "Hatty Hattington",
    "Open-Faced Gray Knight",
    "Pink Knight",        // DLC: Pink Knight Pack
    "Blacksmith",         // DLC: Legend of the Blacksmith Pack
    "Paint Junior",       // DLC: Painter Boss Paradise (PC only)
};
inline constexpr int kCharacterCount = (int)(sizeof(kCharacterNames) / sizeof(kCharacterNames[0]));

inline constexpr int kBotSlotCount = 3; // P2, P3, P4

struct BotSlot {
    bool enabled   = false; // bot ON/OFF (ON = its virtual controller is plugged in)
    int  character = 0;     // index into kCharacterNames
};

// Debug controller scripts (menu Test row, shown only with Diagnostics ON). While one runs (30 s)
// it replaces the automatic behaviour of every bot that is ON.
enum TestMode : int {
    kTestOff = 0,
    kTestTapA,        // tap A once (join at character select)
    kTestTapARepeat,  // tap A every 2 s (join, then confirm character...)
    kTestTapStart,    // tap Start once
    kTestWalk,        // walk right 1.5 s, then left 1.5 s
    kTestJumpAttack,  // jump (A) then light attack (X) in the air
    kTestModeCount
};
inline constexpr const char* kTestModeNames[kTestModeCount] = {
    "Off", "Tap A once", "Tap A every 2s", "Tap Start once", "Walk right/left", "Jump + attack",
};

// Live status of a bot's virtual controller, written by the input code, shown by the menu.
struct BotStatus {
    int  xinputIndex = -1;   // XInput user index the bot's pad is presented on (-1 = none yet)
    int  gamePad     = -1;   // game InputPad / port index (0-3) that claimed it (-1 = not claimed)
    bool connected   = false;
};

struct BotConfig {
    // Defaults: P2 Red, P3 Blue, P4 Orange Knight (starters, always unlocked).
    BotSlot   slot[kBotSlotCount] = { { false, 1 }, { false, 2 }, { false, 3 } }; // slot[0] = P2, slot[1] = P3, slot[2] = P4
    BotStatus status[kBotSlotCount];
    bool      menuOpen    = false;
    int       testMode    = kTestOff;
    unsigned  testRunId   = 0;     // bumped each time the user runs the selected test
    bool      diagnostics = false; // verbose log (movement, AI, snapshots); off by default, not saved
};

// Single global instance (C++17 inline variable: one definition across the DLL).
// Written only from the game's render thread (EndScene hook).
inline BotConfig g_BotConfig{};

inline int PlayerNumberForSlot(int slot) { return slot + 2; }

} // namespace castlebots
