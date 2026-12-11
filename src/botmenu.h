#pragma once
#include "gamestate.h"
#include "xinput_virtual.h"
namespace castlebots {
// v0.7.0: world map Insane node, arena select menu, Back Off Barbarian. Returns true if it drives the pad.
bool BotMenuDrive(int slot, int gamePad, const GameSnapshot& gs, unsigned long long now, VPadState& out);
// v0.7.2: why the Insane press isn't happening for this game pad (nullptr = it is, or already pressed)
const char* BotMenuMapWhy(const GameSnapshot& gs, int gamePad);
// v0.7.2: the world map can't be read (cursor not found / snapshot stale) but the game says it's up: mirror the
// human's A presses (the human toggles Insane on the node, so the bots toggle it too). active=false resets.
// ownFlag: this bot's own Insane flag clip (zone["c"+hud].insane): 1 set, 0 not set, -1 unreadable. Never presses when it is set.
bool BotMenuMapBlind(int slot, bool active, long humanAPresses, int ownFlag, unsigned long long now, VPadState& out);
bool BotMenuMapUncertain(const GameSnapshot& gs, int gamePad);   // v0.7.2b: map read but the Insane check says no -> mirror the human's A
int  BotMenuMapOwnFlag(const GameSnapshot& gs, int gamePad);
}
