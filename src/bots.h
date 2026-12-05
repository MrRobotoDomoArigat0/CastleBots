#pragma once
// Bot controller driver. Today: plugs/unplugs each bot's virtual pad to follow the menu and
// plays the scripted test chosen in the menu. Later: the AI (see DESIGN.md) writes VPadState here.
namespace castlebots {
void BotsTick();   // once per rendered frame (render thread)
struct GameSnapshot; struct VPadState;
// test hook: run the level-up stat screen driver on a given snapshot
bool BotsTestStatDrive(int slot, const GameSnapshot& gs, unsigned long long now, VPadState& out);
// v0.7.1: is character select up? (movie portraits, or the game's g_bInLobby flag while the reading is blind/stale)
int BotsScene();
bool BotsMainMenuCheck(int exitFlag);   // v0.7.2c: g_bExitGame 0->1 = back at the title menu -> all bots OFF
void BotsTestResetMainMenu();
void BotsTestSetScene(int sc);   // tests: 6 = world map, 7 = world map (not readable), 2 = lobby, 3 = level
bool MapPauseIgnorable(int slot, const char* why);   // v0.7.2b   // v0.7.2 current screen classification (enum in bots.cpp)
VPadState BotsTestLobbyAuto(int slot, const GameSnapshot& gs, unsigned long long now);   // v0.7.2d tests
void BotsTestLobbyState(int slot, bool* joined, bool* confirmed, int* portrait);
void BotsTestLobbyReset();
bool MapBlindAllowed(int mapF, int menuF, int lobbyF, int exitF, unsigned long long now, unsigned long long lastLobbyAt, unsigned long long f7At, bool inGameSeen);   // v0.7.2e
bool LobbyNow(bool haveGs, const GameSnapshot& gs, unsigned long now, int uiLobbyFlag);
}
