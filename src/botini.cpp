#include "botini.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

namespace castlebots {

BotIni g_Ini;
static char g_testPath[MAX_PATH] = {};
void BotIniTestSetPath(const char* path) { lstrcpynA(g_testPath, path, MAX_PATH); }

static const char* kDefaultIni =
    "; Castle Bots settings (v0.8.0). Edit with the game closed, then start the game.\r\n"
    "; Lines starting with ; or # are comments. Bad or missing values fall back to the default\r\n"
    "; and are noted once in castlebots.log.\r\n"
    "\r\n"
    "[bots]\r\n"
    "; How eager the bots are to chase and hit enemies, 0..100. 50 = default.\r\n"
    "; Lower = stay closer to you and only fight enemies near the group; higher = chase further.\r\n"
    "aggression = 50\r\n"
    "\r\n"
    "; How often the bots cast magic, 0..100. 50 = default, 0 = never cast on their own.\r\n"
    "magic_usage = 50\r\n"
    "\r\n"
    "; Boss air juggles (jump attacks on an airborne boss): 1 = on, 0 = off.\r\n"
    "air_juggles = 1\r\n"
    "\r\n"
    "; Most potions a bot buys in a shop when it can afford them, 0..5 (the game holds 5).\r\n"
    "; If a sandwich door (beefy ripoff door) is ahead, the bots keep enough gold for a sandwich.\r\n"
    "max_potions = 5\r\n"
    "\r\n"
    "; Seconds a weapon lying on the map must be there before a bot may pick it up (lets you grab it first).\r\n"
    "; Bots only take a map weapon that is stronger than the one they hold. The blacksmith wall has no wait.\r\n"
    "map_weapon_wait_seconds = 2\r\n"
    "\r\n"
    "; Bots pick up weapons (map and blacksmith wall): 1 = on, 0 = off.\r\n"
    "weapon_pickup = 1\r\n"
    "\r\n"
    "; Back Off Barbarian: milliseconds a bot waits between hops, 0..5000 (default 1000).\r\n"
    "; A bot still hops right away if an enemy is on or next to its tile.\r\n"
    "bob_hop_delay_ms = 1000\r\n"
    "\r\n"
    "; Seconds a bot waits after an optional combat item (boomerang, bomb) before it may use another one, 0..60 (default 3).\r\n"
    "; Needed uses (shovel at dig spots, the horn at the Hawkster mud / Flooded Temple door, potions) never wait.\r\n"
    "item_wait_seconds = 3\r\n"
    "\r\n"
    "; Air juggle combos on regular enemies: 1 = on, 0 = off (default 1). The bots launch and juggle enemies by weight\r\n"
    "; (light: jump, then X X X Y Y repeated; medium: X Y Y; heavy: Y Y X X; beefy: X X X Y then the air string).\r\n"
    "; Also used in the arena and against players. Never vs bosses (see air_juggles for the boss juggles).\r\n"
    "air_combos = 1\r\n";

static void Trim(char* s) {
    char* p = s; while (*p && isspace((unsigned char)*p)) ++p;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
}

static void Problem(char* problems, int cap, const char* key, const char* val, const char* why) {
    if (!problems || cap <= 0) return;
    int o = (int)strlen(problems);
    if (o < cap - 1) _snprintf(problems + o, cap - o - 1, "%s%s='%s' %s", o ? "; " : "", key, val, why);
    problems[cap - 1] = 0;
}

static bool ParseNum(const char* v, double& out) {
    if (!*v) return false;
    char* end = nullptr;
    double d = strtod(v, &end);
    if (end == v) return false;
    while (*end && isspace((unsigned char)*end)) ++end;
    if (*end) return false;
    out = d; return true;
}
static bool ParseBool(const char* v, bool& out) {
    char b[16]; int n = 0;
    for (; v[n] && n < 15; ++n) b[n] = (char)tolower((unsigned char)v[n]);
    b[n] = 0;
    if (!strcmp(b, "1") || !strcmp(b, "on") || !strcmp(b, "yes") || !strcmp(b, "true")) { out = true; return true; }
    if (!strcmp(b, "0") || !strcmp(b, "off") || !strcmp(b, "no") || !strcmp(b, "false")) { out = false; return true; }
    return false;
}

bool BotIniParse(const char* text, int len, BotIni& out, char* problems, int probCap) {
    out = BotIni();
    if (problems && probCap) problems[0] = 0;
    bool seen[8] = {};
    int i = 0;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) i = 3;   // UTF-8 BOM
    while (i < len) {
        int e = i; while (e < len && text[e] != '\n') ++e;
        char line[256]; int n = e - i; if (n > 255) n = 255;
        memcpy(line, text + i, n); line[n] = 0;
        i = e + 1;
        Trim(line);
        if (!line[0] || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        char* eq = strchr(line, '=');
        if (!eq) { Problem(problems, probCap, line, "", "has no '='"); continue; }
        *eq = 0;
        char* key = line; char* val = eq + 1;
        Trim(key); Trim(val);
        for (char* k = key; *k; ++k) *k = (char)tolower((unsigned char)*k);
        // strip inline comment
        for (char* v = val; *v; ++v) if (*v == ';' || *v == '#') { *v = 0; break; }
        Trim(val);
        double d;
        if (!strcmp(key, "aggression")) {
            seen[0] = true;
            if (ParseNum(val, d) && d >= 0 && d <= 100) out.aggression = (int)(d + 0.5);
            else Problem(problems, probCap, key, val, "is not 0..100, using 50");
        } else if (!strcmp(key, "magic_usage")) {
            seen[1] = true;
            if (ParseNum(val, d) && d >= 0 && d <= 100) out.magicUsage = (int)(d + 0.5);
            else Problem(problems, probCap, key, val, "is not 0..100, using 50");
        } else if (!strcmp(key, "air_juggles")) {
            seen[2] = true; bool b;
            if (ParseBool(val, b)) out.airJuggles = b;
            else Problem(problems, probCap, key, val, "is not 0/1, using 1");
        } else if (!strcmp(key, "max_potions")) {
            seen[3] = true;
            if (ParseNum(val, d) && d >= 0 && d <= 5 && d == (int)d) out.maxPotions = (int)d;
            else Problem(problems, probCap, key, val, "is not 0..5, using 5");
        } else if (!strcmp(key, "map_weapon_wait_seconds")) {
            seen[4] = true;
            if (ParseNum(val, d) && d >= 0 && d <= 60) out.mapWeaponWait = (float)d;
            else Problem(problems, probCap, key, val, "is not 0..60, using 2");
        } else if (!strcmp(key, "weapon_pickup")) {
            seen[5] = true; bool b;
            if (ParseBool(val, b)) out.weaponPickup = b;
            else Problem(problems, probCap, key, val, "is not 0/1, using 1");
        } else if (!strcmp(key, "bob_hop_delay_ms")) {
            seen[6] = true;
            if (ParseNum(val, d) && d >= 0 && d <= 5000 && d == (int)d) out.bobHopDelayMs = (int)d;
            else Problem(problems, probCap, key, val, "is not 0..5000, using 1000");
        } else if (!strcmp(key, "air_combos")) {   // v0.7.3-test3 (older inis get it appended at load; not counted as missing)
            bool b;
            if (ParseBool(val, b)) out.airCombos = b;
            else Problem(problems, probCap, key, val, "is not 0/1, using 1");
        } else if (!strcmp(key, "item_wait_seconds")) {
            seen[7] = true;
            if (ParseNum(val, d) && d >= 0 && d <= 60) out.itemWait = (float)d;
            else Problem(problems, probCap, key, val, "is not 0..60, using 3");
        } else {
            Problem(problems, probCap, key, val, "is not a known setting, ignored");
        }
    }
    static const char* kNames[8] = { "aggression", "magic_usage", "air_juggles", "max_potions", "map_weapon_wait_seconds", "weapon_pickup", "bob_hop_delay_ms", "item_wait_seconds" };
    for (int k = 0; k < 8; ++k) if (!seen[k]) Problem(problems, probCap, kNames[k], "", "is missing, using the default");
    return problems && problems[0];
}

static void IniPath(char* out) {
    if (g_testPath[0]) { lstrcpynA(out, g_testPath, MAX_PATH); return; }
    char exe[MAX_PATH] = {};
    DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) { lstrcpynA(out, "castlebots.ini", MAX_PATH); return; }
    char* slash = nullptr;
    for (char* p = exe; *p; ++p) if (*p == '\\' || *p == '/') slash = p;
    if (slash) slash[1] = '\0'; else exe[0] = '\0';
    _snprintf(out, MAX_PATH - 1, "%scastlebots.ini", exe);
    out[MAX_PATH - 1] = 0;
}

void BotIniLoad() {
    char path[MAX_PATH]; IniPath(path);
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        HANDLE w = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (w != INVALID_HANDLE_VALUE) {
            DWORD wr = 0; WriteFile(w, kDefaultIni, (DWORD)strlen(kDefaultIni), &wr, nullptr);
            CloseHandle(w);
            Log("ini: created %s with the default settings", path);
        } else {
            Log("ini: %s not found and could not be created (err %lu); using defaults", path, GetLastError());
        }
        g_Ini = BotIni();
        return;
    }
    char buf[8192]; DWORD rd = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &rd, nullptr);
    CloseHandle(h);
    buf[rd] = 0;
    char problems[1024];
    bool bad = BotIniParse(buf, (int)rd, g_Ini, problems, sizeof(problems));
    if (bad) Log("ini: %s: %s", path, problems);
    if (!strstr(buf, "bob_hop_delay_ms")) {   // v0.7.1: an ini made by v0.7.0 lacks the new key; append it once
        HANDLE w = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (w != INVALID_HANDLE_VALUE) {
            static const char kAdd[] = "\r\n; Back Off Barbarian: milliseconds a bot waits between hops (0..5000). It still hops at once\r\n"
                                       "; when an enemy gets next to it. Default 1000.\r\nbob_hop_delay_ms = 1000\r\n";
            DWORD wr = 0; WriteFile(w, kAdd, (DWORD)strlen(kAdd), &wr, nullptr); CloseHandle(w);
            Log("ini: added bob_hop_delay_ms = 1000 to %s", path);
        }
    }
    if (!strstr(buf, "item_wait_seconds")) {   // v0.7.2: older inis lack the key; append it once
        HANDLE w = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (w != INVALID_HANDLE_VALUE) {
            static const char kAdd2[] = "\r\n; Seconds a bot waits after an optional combat item (boomerang, bomb) before another one (0..60).\r\n"
                                        "; Needed uses (shovel, scripted horn, potions) never wait. Default 3.\r\nitem_wait_seconds = 3\r\n";
            DWORD wr = 0; WriteFile(w, kAdd2, (DWORD)strlen(kAdd2), &wr, nullptr); CloseHandle(w);
            Log("ini: added item_wait_seconds = 3 to %s", path);
        }
    }
    if (!strstr(buf, "air_combos")) {   // v0.7.3-test3: older inis lack the key; append it once
        HANDLE w = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (w != INVALID_HANDLE_VALUE) {
            static const char kAdd3[] = "\r\n; Air juggle combos on regular enemies: 1 = on, 0 = off (default 1). Also in the arena and vs players; never vs bosses.\r\n"
                                        "air_combos = 1\r\n";
            DWORD wr = 0; WriteFile(w, kAdd3, (DWORD)strlen(kAdd3), &wr, nullptr); CloseHandle(w);
            Log("ini: added air_combos = 1 to %s", path);
        }
    }
    Log("ini: aggression %d, magic usage %d, air juggles %s, max potions %d, map weapon wait %.1f s, weapon pickup %s, bob hop delay %d ms, item wait %.1f s, air combos %s",
        g_Ini.aggression, g_Ini.magicUsage, g_Ini.airJuggles ? "on" : "off", g_Ini.maxPotions, g_Ini.mapWeaponWait,
        g_Ini.weaponPickup ? "on" : "off", g_Ini.bobHopDelayMs, g_Ini.itemWait, g_Ini.airCombos ? "on" : "off");
}

} // namespace castlebots
