#pragma once
// Bot controller driver. Today: plugs/unplugs each bot's virtual pad to follow the menu and
// plays the scripted test chosen in the menu. Later: the AI (see DESIGN.md) writes VPadState here.
namespace castlebots {
void BotsTick();   // once per rendered frame (render thread)
struct GameSnapshot; struct VPadState;
// test hook: run the level-up stat screen driver on a given snapshot
bool BotsTestStatDrive(int slot, const GameSnapshot& gs, unsigned long long now, VPadState& out);
}
