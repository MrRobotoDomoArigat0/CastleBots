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
}
