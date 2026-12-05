// v0.7.1 tests: Insane node A press, arena menu follow (stick + select), Back Off Barbarian pacing
// (bob_hop_delay_ms, stay option, emergency hop), primary menu pad guard, character select detection.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gamestate.h"
#include "botconfig.h"
#include "botini.h"
#include "botmenu.h"
#include "bots.h"
#include "xinput_virtual.h"
#include "log.h"
using namespace castlebots;

static int g_fail = 0, g_ok = 0;
static void Check(bool c, const char* what) { if (c) { ++g_ok; printf("  ok   %s\n", what); } else { ++g_fail; printf("  FAIL %s\n", what); } }

// fake pad table for GamePadSampled
static bool s_conn[4], s_bot[4];

static GameSnapshot BobBoard() {
    GameSnapshot gs; gs.bob = true; gs.bobStarted = true; gs.bobMinX = 0; gs.bobMinY = 0; gs.bobW = 7; gs.bobH = 7;
    for (int y = 0; y < 7; ++y) for (int x = 0; x < 7; ++x) { int i = x + y * 7; gs.bobBlocked[i] = 0; gs.bobButton[i] = (unsigned char)((x + 2 * y) % 4); }
    return gs;
}
static const WORD kFace = kPadA | kPadB | kPadX | kPadY;

int main() {
    LogInit();
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.status[k].gamePad = k + 1; }

    printf("ini bob_hop_delay_ms\n");
    {
        BotIni o; char prob[1024];
        const char* t = "bob_hop_delay_ms = 750\n";
        BotIniParse(t, (int)strlen(t), o, prob, sizeof(prob));
        Check(o.bobHopDelayMs == 750, "bob_hop_delay_ms = 750 parsed");
        BotIni o2; const char* t2 = "bob_hop_delay_ms = fast\n";
        BotIniParse(t2, (int)strlen(t2), o2, prob, sizeof(prob));
        Check(o2.bobHopDelayMs == 1000 && strstr(prob, "bob_hop_delay_ms"), "invalid value falls back to 1000 and is reported");
        BotIni o3; const char* t3 = "aggression = 50\n";
        BotIniParse(t3, (int)strlen(t3), o3, prob, sizeof(prob));
        Check(o3.bobHopDelayMs == 1000, "missing key (v0.7.0 ini) uses 1000");
    }

    printf("insane node (4 knights on the node, human presses A)\n");
    {
        GameSnapshot gs; gs.mapKnown = true; gs.mapAtGoal = true; gs.mapAction = true; gs.mapGoalInsane = true;
        for (int n = 0; n < 4; ++n) { gs.hud[n].present = gs.hud[n].active = true; gs.hud[n].port = n + 1; }
        gs.mapIconInsane[0] = true;   // the human already pressed
        ULONGLONG now = 1900000; int edges[3] = {}; bool prev[3] = {};
        for (int f = 0; f < 60 * 4; ++f, now += 16) {
            for (int s = 0; s < 3; ++s) {
                VPadState o; bool drove = BotMenuDrive(s, s + 1, gs, now, o);
                bool a = drove && (o.buttons & kPadA);
                if (a && !prev[s]) { ++edges[s]; gs.mapIconInsane[s + 1] = true; }   // the game toggles its icon
                prev[s] = a;
            }
        }
        printf("  A edges P2 %d P3 %d P4 %d\n", edges[0], edges[1], edges[2]);
        Check(edges[0] == 1 && edges[1] == 1 && edges[2] == 1, "each bot presses A exactly once (a 2nd press would toggle Insane off)");
        gs.mapSelected = true; gs.mapAction = false;
        int after = 0;
        for (int f = 0; f < 60; ++f, now += 16) for (int s = 0; s < 3; ++s) { VPadState o; BotMenuDrive(s, s + 1, gs, now, o); if (o.buttons & kPadA) ++after; }
        Check(after == 0, "no A once the node is selected");
        // hud not read (e.g. off-level read missing): the bot must not press blindly
        GameSnapshot g2 = gs; g2.mapSelected = false; g2.mapAction = true; for (int n = 0; n < 4; ++n) g2.hud[n] = GameSnapshot().hud[n];
        int blind = 0;
        for (int f = 0; f < 60; ++f, now += 16) { VPadState o; BotMenuDrive(0, 1, g2, now, o); if (o.buttons & kPadA) ++blind; }
        Check(blind == 0, "no hud -> no press (and it logs why)");
    }

    printf("arena menu follow\n");
    {
        GameSnapshot gs; gs.arenaMenu = true;
        gs.hud[0].present = gs.hud[0].active = true; gs.hud[0].port = 1;   // human (game pad 0)
        gs.hud[1].present = gs.hud[1].active = true; gs.hud[1].port = 2;   // bot P2 (game pad 1)
        gs.arenaSlot[0] = 1; gs.arenaSlot[1] = 1;
        ULONGLONG now = 2300000; int down = 0, up = 0, a = 0; bool pd = false, pu = false, pa = false, stickOk = true;
        for (int f = 0; f < 60 * 10; ++f, now += 16) {
            if (f == 30) gs.arenaSlot[0] = 4;          // human moves down 3
            if (f == 60 * 4) gs.arenaSlot[0] = 2;      // then up 2
            if (f == 60 * 7) gs.arenaSel[0] = true;    // and selects
            VPadState s; BotMenuDrive(0, 1, gs, now, s);
            bool d = (s.buttons & kPadDown) != 0, u = (s.buttons & kPadUp) != 0, aa = (s.buttons & kPadA) != 0;
            if (d && s.ly > -20000) stickOk = false;
            if (u && s.ly < 20000) stickOk = false;
            if (d && !pd) { ++down; if (gs.arenaSlot[1] < 5) ++gs.arenaSlot[1]; }
            if (u && !pu) { ++up; if (gs.arenaSlot[1] > 1) --gs.arenaSlot[1]; }
            if (aa && !pa) { ++a; gs.arenaSel[1] = true; }
            pd = d; pu = u; pa = aa;
        }
        printf("  down %d up %d A %d, bot slot %d\n", down, up, a, gs.arenaSlot[1]);
        Check(down == 3 && up == 2 && gs.arenaSlot[1] == 2, "bot follows the human's cursor down and up");
        Check(stickOk, "d-pad presses come with the stick");
        Check(a == 1 && gs.arenaSel[1], "bot selects (A, fresh edge) once the human selects");
        gs.arenaSel[0] = false; int b = 0; bool pb = false;
        for (int f = 0; f < 60; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, gs, now, s); bool bb = (s.buttons & kPadB) != 0; if (bb && !pb) { ++b; gs.arenaSel[1] = false; } pb = bb; }
        Check(b == 1, "human un-selects -> bot backs out too");
        // slot 5 (Character Select): follows there and selects -> leads into the lobby
        gs.arenaSlot[0] = 5; gs.arenaSel[0] = true; a = 0; pa = false;
        for (int f = 0; f < 60 * 4; ++f, now += 16) {
            VPadState s; BotMenuDrive(0, 1, gs, now, s);
            bool d = (s.buttons & kPadDown) != 0, aa = (s.buttons & kPadA) != 0;
            if (d && !pd) ++gs.arenaSlot[1];
            if (aa && !pa) { ++a; gs.arenaSel[1] = true; }
            pd = d; pa = aa;
        }
        Check(gs.arenaSlot[1] == 5 && a == 1, "follows to Character Select and selects it");
    }

    printf("back off barbarian pacing\n");
    {
        g_Ini.bobHopDelayMs = 1000;
        // (a) enemy far, bot keeps fleeing: no two hops closer than 1000 ms
        GameSnapshot gs = BobBoard();
        auto& P = gs.bobActors[gs.bobActorCount++]; P.used = P.player = true; P.port = 1; P.tx = 2; P.ty = 2;
        auto& E = gs.bobActors[gs.bobActorCount++]; E.used = E.enemy = true; E.tx = 0; E.ty = 0;
        ULONGLONG now = 3000000, lastHop = 0; int hops = 0; bool tooFast = false; WORD prevB = 0;
        static const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
        auto apply = [&](GameSnapshot& g, GameSnapshot::BobActor& A, WORD bt) {
            int btn = (bt & kPadY) ? 0 : (bt & kPadB) ? 1 : (bt & kPadA) ? 2 : 3;
            // the test board repeats a button on two sides (up/down); take the one farther from the enemy at (ex,ey)
            int bx = A.tx, by = A.ty, bd = -1;
            for (int d = 0; d < 4; ++d) { int nx = A.tx + dx[d], ny = A.ty + dy[d];
                if (nx < 0 || ny < 0 || nx > 6 || ny > 6) continue;
                int dd = abs(nx - g.bobActors[1].tx) + abs(ny - g.bobActors[1].ty);
                if (g.bobButton[nx + ny * 7] == btn && dd > bd) { bd = dd; bx = nx; by = ny; } }
            A.tx = bx; A.ty = by; };
        for (int f = 0; f < 60 * 5; ++f, now += 16) {
            VPadState s; BotMenuDrive(0, 1, gs, now, s);
            if ((s.buttons & kFace) && !(prevB & kFace)) {
                if (lastHop && now - lastHop < 1000) tooFast = true;
                lastHop = now; ++hops; apply(gs, P, s.buttons);
            }
            prevB = s.buttons;
        }
        int dist = abs(P.tx) + abs(P.ty);
        printf("  hops %d in 5 s, bot (%d,%d), distance %d\n", hops, P.tx, P.ty, dist);
        Check(hops >= 1 && hops <= 6 && !tooFast, "at least 1000 ms between safe hops");
        Check(dist >= 6, "still ends up far from the enemy");
        // (b) already on the safest tile: stays put
        GameSnapshot g2 = BobBoard(); g2.bobActorCount = 0;
        auto& P2 = g2.bobActors[g2.bobActorCount++]; P2.used = P2.player = true; P2.port = 1; P2.tx = 6; P2.ty = 5;
        auto& E2 = g2.bobActors[g2.bobActorCount++]; E2.used = E2.enemy = true; E2.tx = 0; E2.ty = 0;
        // put a wall around the corner so (6,6) is not better: block (6,6)
        g2.bobBlocked[6 + 6 * 7] = 1;
        GameSnapshot gReset; VPadState tmp; BotMenuDrive(0, 1, gReset, now, tmp);   // leave the bob screen: reset state
        int stayHops = 0; prevB = 0;
        for (int f = 0; f < 60 * 3; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, g2, now, s); if ((s.buttons & kFace) && !(prevB & kFace)) ++stayHops; prevB = s.buttons; }
        printf("  hops from the safest tile: %d\n", stayHops);
        Check(stayHops >= 1 && stayHops <= 4, "v0.7.2: leaves a corner tile (roams, paced by the 1000 ms hop delay); it used to stay forever");
        // (c) emergency: right after a hop, an enemy lands next to it -> hops again at once (< 1000 ms)
        GameSnapshot g3 = BobBoard(); g3.bobActorCount = 0;
        auto& P3 = g3.bobActors[g3.bobActorCount++]; P3.used = P3.player = true; P3.port = 1; P3.tx = 3; P3.ty = 3;
        auto& E3 = g3.bobActors[g3.bobActorCount++]; E3.used = E3.enemy = true; E3.tx = 0; E3.ty = 0;
        BotMenuDrive(0, 1, gReset, now, tmp);
        ULONGLONG first = 0, second = 0; prevB = 0;
        for (int f = 0; f < 60 * 2 && !second; ++f, now += 16) {
            VPadState s; BotMenuDrive(0, 1, g3, now, s);
            if ((s.buttons & kFace) && !(prevB & kFace)) {
                apply(g3, P3, s.buttons);
                if (!first) { first = now; E3.tx = P3.tx - 1 >= 0 ? P3.tx - 1 : P3.tx + 1; E3.ty = P3.ty; }   // enemy right next to it
                else second = now;
            }
            prevB = s.buttons;
        }
        printf("  emergency hop %llu ms after the previous one\n", second ? second - first : 0ULL);
        Check(first && second && second - first < 600, "enemy within 1 tile -> hops right away");
        g_Ini.bobHopDelayMs = 0;   // 0 = old fast behaviour allowed
        BotMenuDrive(0, 1, gReset, now, tmp);
    }

    printf("primary menu pad guard\n");
    {
        bool conn[4] = { true, true, true, true }, bot[4] = { false, true, true, true };
        Check(PrimaryPadFix(3, conn, bot) == 0, "bot pad 3 primary with your pad 0 connected -> back to 0");
        Check(PrimaryPadFix(0, conn, bot) == -1, "your pad primary -> untouched");
        bool conn2[4] = { false, true, true, true };
        Check(PrimaryPadFix(3, conn2, bot) == -1, "no human controller connected -> untouched (keyboard keeps pad 3)");
        bool bot0[4] = {};
        Check(PrimaryPadFix(3, conn, bot0) == -1, "no bots -> untouched");
        // GuardPrimaryPad on a fake GameManager
        static BYTE mgr[0x200] = {};
        *(int*)(mgr + 0x114) = 3; *(int*)(mgr + 0x118) = 3;
        for (int i = 0; i < 4; ++i) { s_conn[i] = true; s_bot[i] = i > 0; }
        GameStateTestSetPrimaryMgr(mgr);
        GuardPrimaryPad();
        Check(*(int*)(mgr + 0x114) == 0 && *(int*)(mgr + 0x118) == 0, "GuardPrimaryPad gives the menus back to game pad 0");
        *(int*)(mgr + 0x114) = 0; *(int*)(mgr + 0x118) = 0; GuardPrimaryPad();
        Check(*(int*)(mgr + 0x114) == 0, "leaves a human primary alone");
        GameStateTestSetPrimaryMgr(nullptr);
    }

    printf("character select detection after Arena\n");
    {
        DWORD now = 5000000;
        GameSnapshot stale; stale.tick = now - 8000; stale.inLevel = true;   // last arena fight, reading went blind
        Check(LobbyNow(true, stale, now, 1), "lobby flag 1 + stale level snapshot -> character select");
        GameSnapshot fresh; fresh.tick = now - 100; fresh.inLevel = true;
        Check(!LobbyNow(true, fresh, now, 1), "fresh level snapshot wins over a lingering flag");
        GameSnapshot oldLobby; oldLobby.tick = now - 8000; oldLobby.inLobby = true;
        Check(!LobbyNow(true, oldLobby, now, 0), "stale lobby snapshot + flag 0 -> not character select");
        GameSnapshot lob; lob.tick = now - 50; lob.inLobby = true;
        Check(LobbyNow(true, lob, now, -1), "fresh lobby read, flag unreadable -> character select");
        Check(LobbyNow(false, GameSnapshot(), now, 1), "no snapshot at all + flag 1 -> character select (join blind)");
        GameSnapshot am; am.tick = now - 50; am.arenaMenu = true;
        Check(!LobbyNow(true, am, now, 1), "arena menu on screen -> not character select");
    }

    LogFlush();
    printf("V071 %s (%d ok, %d failed)\n", g_fail ? "FAIL" : "PASS", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
namespace castlebots {
long GameHumanAPresses() { return 0; }
void VPadSetConnected(int, bool) {}
void VPadSetState(int, const VPadState&) {}
int VPadIndexForSlot(int slot) { return slot + 1; }
int VPadSlotForIndex(int i) { return i - 1; }
bool XInputRealState(int, VPadState& o) { o = VPadState(); return false; }
bool GamePadSampled(int p, unsigned short& b, unsigned char& st, bool& conn, bool& bot, bool& kb) { b = 0; st = 0; conn = s_conn[p]; bot = s_bot[p]; kb = p == 3; return true; }
int GamePadForXInputIndex(int i) { return i; } }
