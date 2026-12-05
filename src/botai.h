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
bool ArenaSameTeam(const GameSnapshot& gs, int a, int b);   // v0.7.3: allies? (same flag, unless every player has the same flag = map arena free-for-all)
bool VsRulesOn(const GameSnapshot& gs);   // v0.7.3 tests
int  LootValue(const GsThing& p);   // v0.7.2d: gold a coin/gem pickup is worth
bool TreasureLootTestTick(int slot, int gamePad, const GameSnapshot& gs, unsigned long long now, VPadState& out);   // v0.7.2d tests
bool GrappleMashTestTick(int slot, const GsPlayer& me, unsigned long long now, VPadState& out);   // v0.7.2 tests
}
