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
    bool on = false; int cls = 0, dir = 1, stage = 0;   // stage 0 ground string, 1 jump, 2 air string
    const char* ground = ""; int gIdx = 0, gCycles = 0, gCyclesMax = 1; bool thenAir = false;
    int aIdx = 0, rejumps = 0, rejumpMax = 0, presses = 0;
    bool pressed = false, wasAir = false; unsigned short btn = 0;
    unsigned long long start = 0, pressAt = 0, jumpAt = 0;
};
void AirComboStart(AirCombo& c, int cls, int dir, unsigned long long now);
// One tick: fills out while running, returns false (c.on = false) when the string is over. Pure (tests).
bool AirComboStep(AirCombo& c, bool airborne, bool punching, float foeDx, float foeDy, bool foeOk, unsigned long long now, VPadState& out);
int  BotSandwichWanted(const GameSnapshot& gs, int mi, const GsPlayer* lead, bool* reserveOut);   // v0.7.3-test3
// v0.7.3-test3 training room archery: target index (0 top..2 bottom) for the bot in player slot mi, or -1.
int  ArcheryTargetFor(const GameSnapshot& gs, int mi, const bool* isBot);
float ArcheryLaneY(const GsBullseye& b);
float ArcheryJumpBodyY(const GsBullseye& b, float groundY);   // ground y that puts the arrow (y - 30) inside the hit zone
bool GrappleMashTestTick(int slot, const GsPlayer& me, unsigned long long now, VPadState& out);   // v0.7.2 tests
}
