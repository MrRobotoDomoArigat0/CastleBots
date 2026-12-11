#pragma once
// v0.7.0: castlebots.ini next to the game exe (same folder as the proxy dinput8.dll).
#include <windows.h>
namespace castlebots {

struct BotIni {
    int   aggression = 50;        // 0..100, 50 = default behaviour
    int   magicUsage = 50;        // 0..100, 50 = default casting rate
    bool  airJuggles = true;      // boss air juggles on/off
    int   maxPotions = 5;         // 0..5 potions a bot buys up to when affordable (4-5)
    float mapWeaponWait = 2.0f;   // seconds a weapon on the map must lie there before a bot takes it
    bool  weaponPickup = true;    // bots pick up weapons (map + blacksmith wall) on/off
    float itemWait = 3.0f;        // v0.7.2: seconds between optional combat items (boomerang/bomb), 0..60
    int   bobHopDelayMs = 1000;   // v0.7.1: Back Off Barbarian, ms between a bot's hops (0..5000)
    bool  airCombos = true;       // v0.7.3-test3: air juggle combos on regular enemies (weight classes) on/off
};
extern BotIni g_Ini;

// Reads <exe dir>\castlebots.ini; creates it with commented defaults when missing.
// Invalid / missing values fall back to the default (one Log line each).
void BotIniLoad();
// tests only
void BotIniTestSetPath(const char* path);
bool BotIniParse(const char* text, int len, BotIni& out, char* problems, int probCap);   // returns true if any problem

} // namespace castlebots
