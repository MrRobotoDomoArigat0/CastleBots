#pragma once
// In-level bot brain: follow the humans, fight on-screen enemies (combos, jump attacks, magic,
// blocking), revive downed teammates, pick up only stronger weapons, one bot at a time on
// breakables, stay on screen and get unstuck.
#include "gamestate.h"
#include "xinput_virtual.h"

namespace castlebots {
VPadState BotAiTick(int slot, int gamePad, const GameSnapshot& gs, unsigned long long now);
void BotAiReset(int slot);
void BotAiInterrupt(int slot);   // drop any queued presses (pause/menu)
bool BotAiClaim(int slot, float& x, float& y);
void BotAiTestNoEntryGrace(bool on);   // tests only
int  BotAiMode(int slot);              // current mode (tests/diag)
int  ArenaModeOf(const GameSnapshot& gs);   // v0.7.2: -1 not an arena battle, else 0 melee/1 quickdraw/2 treasure/3 beefy
bool BoomerangTargetOk(const GsThing& e, const GsPlayer& me);   // v0.7.2 boomerang gate (tests)
bool BoomerangAirNear(const GameSnapshot& gs, const GsPlayer& me);
unsigned short ItemCycleButton(const GsPlayer& me, int want);   // v0.7.3-test2: LB or RB toward `want`, skipping the boomerang when a path exists; 0 if already there
bool ArenaSameTeam(const GameSnapshot& gs, int a, int b);   // v0.7.3: allies? (same flag, unless every player has the same flag = map arena free-for-all)
bool VsRulesOn(const GameSnapshot& gs);   // v0.7.3 tests
int  LootValue(const GsThing& p);   // v0.7.2d: gold a coin/gem pickup is worth
bool TreasureLootTestTick(int slot, int gamePad, const GameSnapshot& gs, unsigned long long now, VPadState& out);   // v0.7.2d tests
// v0.7.3-test3 air juggle combos (ini air_combos). Weight classes from the enemy's toss data (see EnemyWeightClass).
enum { kWtNone = 0, kWtLight, kWtMedium, kWtHeavy, kWtBeefy, kWtUnjuggleable };
int  EnemyWeightClass(const GsThing& e);
const char* WeightClassName(int cls);
struct AirCombo {
    bool on = false; int cls = 0, dir = 1, stage = 0;   // stage 0 ground string, 1 jump, 2 air string, 3 heavy spin (2nd A), 4 heavy: wait until low
    const char* ground = ""; int gIdx = 0, gCycles = 0, gCyclesMax = 1; bool thenAir = false;
    int aIdx = 0, rejumps = 0, rejumpMax = 0, presses = 0;
    bool pressed = false, wasAir = false; unsigned short btn = 0;
    unsigned long long start = 0, pressAt = 0, jumpAt = 0;
    // v0.8.0-test1: per-class air strings, pacing and target tracking
    const char* air = "XXYY";              // the repeated air string (light/beefy XXYY, medium XYY, heavy YYXX)
    int strings = 0, stringsMax = 0;       // completed air strings (0 = no limit: the re-jump limit and the 4 s cap end it)
    unsigned minGapX = 170, minGapY = 280; bool waitPunch = true;
    bool spin = false, spun = false;       // heavy: A A spin start
    bool salvage = false; int salvIdx = 0; // medium: X Y X A once when the enemy is dropping low
    bool foeAirSeen = false, prevFoeAir = false;
    float foePrevBody = 0, myPrevBody = 0;
    unsigned long long foeGroundSince = 0, lastTick = 0, airMs = 0;
    const char* endReason = "";            // landed / lost / timeout / done
    bool low = false;                      // arena mobs (weight 1-3): light juggle kept lower (half push, 2 re-jumps)
    // v0.8.0-test3 (from play-tested human juggles): fast air strings with per-transition gaps, first hit at the jump's top
    bool fast = false, pvp = false, jumpA = false, apexPending = false;
    unsigned apexMs = 0, capMs = 4000; float apexBody = 0; char lastCh = 0;
};
void AirComboStart(AirCombo& c, int cls, int dir, unsigned long long now, bool spinOk = false, bool low = false, bool pvp = false);
unsigned AirFastGapMs(char prev, char next, bool pvp);   // v0.8.0-test3: ms between two presses of a fast air string
// One tick: fills out while running, returns false (c.on = false, c.endReason set) when the juggle is over. Pure (tests).
// foeBodyY / myBodyY: height above ground (< 0 = in the air) of the target and of the bot (v0.8.0-test1).
bool AirComboStep(AirCombo& c, bool airborne, bool punching, float foeDx, float foeDy, bool foeOk, unsigned long long now, VPadState& out,
                  float foeBodyY = 0, float myBodyY = 0);
int  BotSandwichWanted(const GameSnapshot& gs, int mi, const GsPlayer* lead, bool* reserveOut);   // v0.7.3-test3
// v0.7.3-test3 training room archery: target index (0 top..2 bottom) for the bot in player slot mi, or -1.
int  ArcheryTargetFor(const GameSnapshot& gs, int mi, const bool* isBot);
float ArcheryLaneY(const GsBullseye& b);
float ArcheryJumpBodyY(const GsBullseye& b, float groundY);   // ground y that puts the arrow (y - 30) inside the hit zone
bool GrappleMashTestTick(int slot, const GsPlayer& me, unsigned long long now, VPadState& out);   // v0.7.2 tests
}
