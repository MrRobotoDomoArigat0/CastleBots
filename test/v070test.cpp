// v0.7.0 tests: castlebots.ini parsing, map weapon grace delay, blacksmith distinct weapons (maxed bots),
// world map Insane node A press, arena menu follow, Back Off Barbarian hopping.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "gamestate.h"
#include "botai.h"
#include "botconfig.h"
#include "botini.h"
#include "botmenu.h"
#include "log.h"
using namespace castlebots;

static int g_fail = 0, g_ok = 0;
static void Check(bool c, const char* what) { if (c) { ++g_ok; printf("  ok   %s\n", what); } else { ++g_fail; printf("  FAIL %s\n", what); } }

int main() {
    LogInit();
    BotAiTestNoEntryGrace(true);
    printf("ini\n");
    {
        BotIni o; char prob[1024];
        const char* t = "; c\r\n[bots]\r\naggression = 80\r\nmagic_usage=0\r\nair_juggles = off\r\nmax_potions = 4\r\nmap_weapon_wait_seconds = 3.5\r\nweapon_pickup = 0\r\nbob_hop_delay_ms = 1000\r\nitem_wait_seconds = 2.5\r\n";
        bool bad = BotIniParse(t, (int)strlen(t), o, prob, sizeof(prob));
        Check(!bad && o.aggression == 80 && o.magicUsage == 0 && !o.airJuggles && o.maxPotions == 4 && fabsf(o.mapWeaponWait - 3.5f) < 0.01f && !o.weaponPickup && fabsf(o.itemWait - 2.5f) < 0.01f, "valid ini parsed");
        const char* t2 = "aggression = 500\nmagic_usage = abc\nmax_potions = 9\nmap_weapon_wait_seconds = -1\nfoo = 3\n";
        bad = BotIniParse(t2, (int)strlen(t2), o, prob, sizeof(prob));
        Check(bad && o.aggression == 50 && o.magicUsage == 50 && o.maxPotions == 5 && fabsf(o.mapWeaponWait - 2.f) < 0.01f, "invalid values fall back to defaults");
        Check(strstr(prob, "air_juggles") && strstr(prob, "missing") && strstr(prob, "foo"), "problems list invalid/missing/unknown keys");
        const char* t3 = "\xEF\xBB\xBF" "air_juggles = YES # inline\r\n";
        BotIniParse(t3, (int)strlen(t3), o, prob, sizeof(prob));
        Check(o.airJuggles, "BOM + inline comment + yes");
    }

    // ---- map weapon grace: weapon on the map for < 2 s is ignored, after 2 s taken (stronger only)
    printf("map weapon grace\n");
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.status[k].gamePad = k + 1; }
    {
        // find a strong weapon id
        int strong = 0; float bestSc = -1;
        for (int id = 2; id <= 60; ++id) { int s, d, m, a, lv; if (!WeaponStats(id, s, d, m, a, lv)) continue; float sc = s * 4.f + d + m + a; if (lv <= 1 && sc > bestSc) { bestSc = sc; strong = id; } }
        g_Ini.mapWeaponWait = 2.0f;
        ULONGLONG now = 500000; int tookAt = -1; float bx = 600;
        VPadState prev;
        for (int f = 0; f < 60 * 8; ++f, now += 16) {
            GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = true; gs.entrySeq = 77; gs.screenW = 848;
            auto& h = gs.players[0]; h.present = h.alive = h.human = true; h.health = h.healthMax = 100; h.port = 1; h.num = 1; h.x = 300; h.y = 300;
            auto& b = gs.players[1]; b.present = b.alive = true; b.health = b.healthMax = 100; b.port = 2; b.num = 2; b.x = bx; b.y = 300; b.level = 50; b.weapon = 1;
            auto& p = gs.pickups[gs.pickupCount++]; p.kind = 14; p.weaponType = strong; p.x = 640; p.y = 300; p.onScreen = true;
            VPadState s = BotAiTick(0, 1, gs, now);
            if (s.lx > 16000) bx += 4; else if (s.lx < -16000) bx -= 4;
            bool xEdge = (s.buttons & kPadX) && !(prev.buttons & kPadX);
            if (xEdge && fabsf(bx - 640) < 45 && tookAt < 0) tookAt = f;
            prev = s;
        }
        printf("  strong weapon %d, first X press on it at frame %d (%.2f s), bot x %d, mode %d\n", strong, tookAt, tookAt / 60.0, (int)bx, BotAiMode(0));
        Check(tookAt >= 60 * 2 - 6, "picks the map weapon up, but only after the 2 s grace");
    }

    // ---- world map Insane node
    printf("insane node\n");
    {
        GameSnapshot gs; gs.mapKnown = true; gs.mapAtGoal = true; gs.mapAction = true; gs.mapGoalInsane = true;
        gs.hud[0].present = gs.hud[0].active = true; gs.hud[0].port = 1;
        gs.hud[1].present = gs.hud[1].active = true; gs.hud[1].port = 2;
        ULONGLONG now = 900000; int edges = 0; bool prevA = false; int edgesAfterIcon = 0;
        for (int f = 0; f < 60 * 5; ++f, now += 16) {
            if (f == 60 * 2) gs.mapIconInsane[1] = true;   // the game registered our press
            VPadState s; BotMenuDrive(0, 1, gs, now, s);
            bool a = (s.buttons & kPadA) != 0;
            if (a && !prevA) { ++edges; if (f >= 60 * 2) ++edgesAfterIcon; }
            prevA = a;
        }
        printf("  A edges %d, after icon turned insane %d\n", edges, edgesAfterIcon);
        Check(edges >= 1 && edgesAfterIcon == 0, "presses A (edge) on the Insane node, stops once its icon is insane");
        gs.mapGoalInsane = false;   // another node: never press A
        int e2 = 0; prevA = false;
        for (int f = 0; f < 120; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, gs, now, s); bool a = (s.buttons & kPadA) != 0; if (a && !prevA) ++e2; prevA = a; }
        Check(e2 == 0, "no A on a normal map node");
    }

    // ---- arena menu follow
    printf("arena menu\n");
    {
        GameSnapshot gs; gs.arenaMenu = true;
        gs.hud[0].present = gs.hud[0].active = true; gs.hud[0].port = 1;   // human
        gs.hud[1].present = gs.hud[1].active = true; gs.hud[1].port = 2;   // bot
        gs.arenaSlot[0] = 3; gs.arenaSlot[1] = 1;
        ULONGLONG now = 300000; int down = 0, up = 0, a = 0; bool pd = false, pu = false, pa = false;
        for (int f = 0; f < 60 * 6; ++f, now += 16) {
            VPadState s; BotMenuDrive(0, 1, gs, now, s);
            bool d = (s.buttons & kPadDown) != 0, u = (s.buttons & kPadUp) != 0, aa = (s.buttons & kPadA) != 0;
            if (d && !pd) { ++down; if (gs.arenaSlot[1] < 5) ++gs.arenaSlot[1]; }
            if (u && !pu) { ++up; if (gs.arenaSlot[1] > 1) --gs.arenaSlot[1]; }
            if (aa && !pa) { ++a; gs.arenaSel[1] = true; }
            pd = d; pu = u; pa = aa;
            if (f == 60 * 3) gs.arenaSel[0] = true;   // human readies
        }
        printf("  down %d up %d A %d, bot slot %d\n", down, up, a, gs.arenaSlot[1]);
        Check(gs.arenaSlot[1] == 3 && down == 2, "bot moves to the human's slot");
        Check(a == 1, "bot readies with A once the human is ready");
    }

    // ---- Back Off Barbarian: 7x7 open board, enemy at (0,0), bot at (3,3)
    printf("back off barbarian\n");
    {
        GameSnapshot gs; gs.bob = true; gs.bobStarted = true; gs.bobMinX = 0; gs.bobMinY = 0; gs.bobW = 7; gs.bobH = 7;
        for (int y = 0; y < 7; ++y) for (int x = 0; x < 7; ++x) { int i = x + y * 7; gs.bobBlocked[i] = 0; gs.bobButton[i] = (unsigned char)((x + 2 * y) % 4); }
        auto& P = gs.bobActors[gs.bobActorCount++]; P.used = P.player = true; P.port = 1; P.tx = 3; P.ty = 3;
        auto& E = gs.bobActors[gs.bobActorCount++]; E.used = E.enemy = true; E.tx = 0; E.ty = 0;
        ULONGLONG now = 700000; int hops = 0; WORD prevB = 0; int lastBtn = -1;
        for (int f = 0; f < 60 * 3; ++f, now += 16) {
            VPadState s; bool drove = BotMenuDrive(0, 1, gs, now, s);
            if (!drove) { printf("  not driven\n"); break; }
            WORD face = s.buttons & (kPadA | kPadB | kPadX | kPadY);
            if (face && !(prevB & (kPadA | kPadB | kPadX | kPadY))) {
                ++hops;
                int btn = (s.buttons & kPadY) ? 0 : (s.buttons & kPadB) ? 1 : (s.buttons & kPadA) ? 2 : 3;
                lastBtn = btn;
                // apply the hop: neighbour whose tile button == btn
                static const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
                for (int d = 0; d < 4; ++d) { int nx = P.tx + dx[d], ny = P.ty + dy[d];
                    if (nx < 0 || ny < 0 || nx > 6 || ny > 6) continue;
                    if (gs.bobButton[nx + ny * 7] == btn) { P.tx = nx; P.ty = ny; break; } }
            }
            prevB = s.buttons;
        }
        int dist = abs(P.tx - 0) + abs(P.ty - 0);
        printf("  hops %d, bot now (%d,%d), manhattan to enemy %d\n", hops, P.tx, P.ty, dist);
        Check(hops > 0 && dist >= 6, "hops away from the enemy");
    }
    printf("V070 %s (%d ok, %d failed)\n", g_fail ? "FAIL" : "PASS", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
