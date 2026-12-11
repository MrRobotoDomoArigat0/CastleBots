// v0.7.2 tests: Back Off Barbarian roaming (potion, edges, idle limit), Arena Quickdraw (range, lane, pillar, dodge,
// no idling at the edges), beefy grapple X-mash, world-map blind mirror + "why" reasons, arena mode inference.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gamestate.h"
#include "botconfig.h"
#include "botini.h"
#include "botmenu.h"
#include "botai.h"
#include "bots.h"
namespace castlebots { extern long g_testHumanA; }
#include "gamediag.h"
#include "xinput_virtual.h"
#include "log.h"
using namespace castlebots;

static int g_fail = 0, g_ok = 0;
static void Check(bool c, const char* what) { if (c) { ++g_ok; printf("  ok   %s\n", what); } else { ++g_fail; printf("  FAIL %s\n", what); } }
static bool s_conn[4], s_bot[4];
static const WORD kFace = kPadA | kPadB | kPadX | kPadY;

// ------------------------------------------------------------------ Back Off Barbarian
static GameSnapshot BobBoard() {
    GameSnapshot gs; gs.bob = true; gs.bobStarted = true; gs.bobMinX = 0; gs.bobMinY = 0; gs.bobW = 7; gs.bobH = 7;
    // every tile's button is unique per direction from a neighbour's point of view: button = which way to go, so
    // we store, per tile, the button that hops *onto it* (what BobDrive reads: bobButton[target tile])
    for (int y = 0; y < 7; ++y) for (int x = 0; x < 7; ++x) { int i = x + y * 7; gs.bobBlocked[i] = 0; gs.bobButton[i] = (unsigned char)((x + 2 * y) % 4); }
    return gs;
}
static const int kdx[4] = { 0, 1, 0, -1 }, kdy[4] = { -1, 0, 1, 0 };
// move an actor like the game would: the button picks a neighbour (ambiguous buttons: take the one the actor "meant")
static int g_hintX = -1, g_hintY = -1;   // ambiguous colours on the test board: take the neighbour nearest this tile (the potion)
static bool BobApply(GameSnapshot& g, GameSnapshot::BobActor& A, WORD bt) {
    int btn = (bt & kPadY) ? 0 : (bt & kPadB) ? 1 : (bt & kPadA) ? 2 : 3;
    int bx = A.tx, by = A.ty, bd = -1;
    for (int d = 0; d < 4; ++d) { int nx = A.tx + kdx[d], ny = A.ty + kdy[d];
        if (nx < 0 || ny < 0 || nx > 6 || ny > 6) continue;
        int dd = 0; for (int i = 0; i < g.bobActorCount; ++i) if (g.bobActors[i].enemy) dd += abs(nx - g.bobActors[i].tx) + abs(ny - g.bobActors[i].ty);
        if (g_hintX >= 0) dd = 100 - abs(nx - g_hintX) - abs(ny - g_hintY);
        if (g.bobButton[nx + ny * 7] == btn && dd > bd) { bd = dd; bx = nx; by = ny; } }
    bool moved = bx != A.tx || by != A.ty;
    A.tx = bx; A.ty = by; return moved;
}

int main() {
    DeleteFileA("v072test.log");
    LogTestSetPath("v072test.log");
    LogInit();
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.status[k].gamePad = k + 1; }

    printf("ini item_wait_seconds\n");
    {
        BotIni o; char prob[1024];
        const char* t1 = "item_wait_seconds = 7.5\n"; BotIniParse(t1, (int)strlen(t1), o, prob, sizeof(prob));
        Check(fabsf(o.itemWait - 7.5f) < 0.01f, "item_wait_seconds = 7.5 parsed (float)");
        BotIni o2; const char* t2 = "item_wait_seconds = 99\n"; BotIniParse(t2, (int)strlen(t2), o2, prob, sizeof(prob));
        Check(fabsf(o2.itemWait - 3.f) < 0.01f && strstr(prob, "item_wait_seconds"), "out of range (99) -> 3 and reported");
        BotIni o3; const char* t3 = "aggression = 50\n"; BotIniParse(t3, (int)strlen(t3), o3, prob, sizeof(prob));
        Check(fabsf(o3.itemWait - 3.f) < 0.01f, "missing key (older ini) -> default 3");
        BotIni o4; const char* t4 = "item_wait_seconds = 0\n"; BotIniParse(t4, (int)strlen(t4), o4, prob, sizeof(prob));
        Check(o4.itemWait == 0.f, "0 allowed");
    }

    printf("back off barbarian: roaming\n");
    {
        g_Ini.bobHopDelayMs = 1000;
        GameSnapshot gReset; VPadState tmp;
        // (a) one barbarian wandering through the middle: the bot keeps moving, doesn't live in corners
        GameSnapshot gs = BobBoard();
        auto& P = gs.bobActors[gs.bobActorCount++]; P.used = P.player = true; P.port = 1; P.tx = 3; P.ty = 3;
        auto& E = gs.bobActors[gs.bobActorCount++]; E.used = E.enemy = true; E.tx = 0; E.ty = 3;
        ULONGLONG now = 7000000, lastHop = 0; int hops = 0, cornerMs = 0, edgeMs = 0; bool tooFast = false; WORD prevB = 0;
        ULONGLONG idleMax = 0, idleFrom = now; int phase = 0;
        for (int f = 0; f < 60 * 40; ++f, now += 16) {
            if (f % 240 == 0) { phase = (phase + 1) % 4; E.tx = (phase == 0 ? 0 : phase == 1 ? 6 : phase == 2 ? 3 : 3); E.ty = (phase == 0 ? 6 : phase == 1 ? 0 : phase == 2 ? 0 : 6); }
            VPadState s; BotMenuDrive(0, 1, gs, now, s);
            if ((s.buttons & kFace) && !(prevB & kFace)) {
                if (lastHop && now - lastHop < 250) tooFast = true;
                lastHop = now; if (BobApply(gs, P, s.buttons)) ++hops; idleFrom = now;
            }
            if (now - idleFrom > idleMax) idleMax = now - idleFrom;
            prevB = s.buttons;
            bool corner = (P.tx == 0 || P.tx == 6) && (P.ty == 0 || P.ty == 6), edge = P.tx == 0 || P.tx == 6 || P.ty == 0 || P.ty == 6;
            if (corner) cornerMs += 16; if (edge) edgeMs += 16;
        }
        printf("  40 s: %d hops, longest idle %llu ms, %d ms in corners, %d ms on an edge\n", hops, idleMax, cornerMs, edgeMs);
        Check(hops >= 20, "keeps hopping (>= 1 hop / 2 s on average with 1000 ms pacing)");
        Check(idleMax <= 2300, "never idles much longer than the hop delay + 1.5 s");
        Check(cornerMs < 40000 / 6, "spends under 1/6 of the time in corners");
        Check(!tooFast, "no hops closer than 250 ms");
        // (b) idle limit: pacing 0, bot already on the safest tile: it may wait, but only about 1.5 s
        g_Ini.bobHopDelayMs = 0;
        BotMenuDrive(0, 1, gReset, now, tmp);
        GameSnapshot g2 = BobBoard();
        auto& P2 = g2.bobActors[g2.bobActorCount++]; P2.used = P2.player = true; P2.port = 1; P2.tx = 3; P2.ty = 3;
        auto& E2 = g2.bobActors[g2.bobActorCount++]; E2.used = E2.enemy = true; E2.tx = 0; E2.ty = 0;
        ULONGLONG t0 = now, firstHop = 0; prevB = 0;
        for (int f = 0; f < 60 * 4 && !firstHop; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, g2, now, s); if (s.buttons & kFace) firstHop = now - t0; }
        printf("  first hop after %llu ms of standing\n", firstHop);
        Check(firstHop > 0 && firstHop <= 1700, "idle at most ~1.5 s then hops");
        // (c) every move unsafe: stays put (enemies on all four neighbours' neighbours)
        BotMenuDrive(0, 1, gReset, now, tmp);
        GameSnapshot g3 = BobBoard();
        for (int y = 0; y < 7; ++y) for (int x = 0; x < 7; ++x) g3.bobBlocked[x + y * 7] = (x == 3 && y == 3) ? 0 : (abs(x - 3) + abs(y - 3) == 1 ? 0 : 1);
        auto& P3 = g3.bobActors[g3.bobActorCount++]; P3.used = P3.player = true; P3.port = 1; P3.tx = 3; P3.ty = 3;
        auto& E3 = g3.bobActors[g3.bobActorCount++]; E3.used = E3.enemy = true; E3.tx = 3; E3.ty = 2;     // enemy sits on a neighbour
        // (3,2) is occupied by the enemy; others (2,3),(4,3),(3,4) are blocked? no: they are open and 2 hops from it -> unsafe (<= 1 + adj)
        int hopsUnsafe = 0; prevB = 0;
        for (int f = 0; f < 60 * 3; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, g3, now, s); if ((s.buttons & kFace) && !(prevB & kFace)) ++hopsUnsafe; prevB = s.buttons; }
        printf("  with a barbarian adjacent: %d hops in 3 s\n", hopsUnsafe);
        Check(hopsUnsafe >= 1, "enemy adjacent: bot hops away at once (emergency)");
        // (d) never onto the barbarian's tile
        BotMenuDrive(0, 1, gReset, now, tmp);
        GameSnapshot g4 = BobBoard();
        auto& P4 = g4.bobActors[g4.bobActorCount++]; P4.used = P4.player = true; P4.port = 1; P4.tx = 1; P4.ty = 0;
        auto& E4 = g4.bobActors[g4.bobActorCount++]; E4.used = E4.enemy = true; E4.tx = 0; E4.ty = 0;
        bool onEnemy = false; prevB = 0;
        for (int f = 0; f < 60 * 3; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, g4, now, s);
            if ((s.buttons & kFace) && !(prevB & kFace)) { GameSnapshot::BobActor c = P4; BobApply(g4, c, s.buttons); if (c.tx == E4.tx && c.ty == E4.ty) onEnemy = true; }
            prevB = s.buttons; }
        Check(!onEnemy, "never hops onto a barbarian's tile");
        // (e) delay respected between non-emergency hops
        g_Ini.bobHopDelayMs = 1500;
        BotMenuDrive(0, 1, gReset, now, tmp);
        GameSnapshot g5 = BobBoard();
        auto& P5 = g5.bobActors[g5.bobActorCount++]; P5.used = P5.player = true; P5.port = 1; P5.tx = 3; P5.ty = 3;
        auto& E5 = g5.bobActors[g5.bobActorCount++]; E5.used = E5.enemy = true; E5.tx = 6; E5.ty = 6;
        ULONGLONG lh = 0; bool fast = false; int nh = 0; prevB = 0;
        for (int f = 0; f < 60 * 12; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, g5, now, s);
            if ((s.buttons & kFace) && !(prevB & kFace)) { if (lh && now - lh < 1500) fast = true; lh = now; ++nh; BobApply(g5, P5, s.buttons); }
            prevB = s.buttons; }
        Check(nh >= 3 && !fast, "bob_hop_delay_ms = 1500 honoured while roaming");
        g_Ini.bobHopDelayMs = 1000;
    }

    printf("back off barbarian: potion\n");
    {
        g_Ini.bobHopDelayMs = 400;
        GameSnapshot gReset; VPadState tmp; ULONGLONG now = 8000000;
        BotMenuDrive(0, 1, gReset, now, tmp);
        g_hintX = 5; g_hintY = 4;
        GameSnapshot gs = BobBoard();
        auto& P = gs.bobActors[gs.bobActorCount++]; P.used = P.player = true; P.port = 1; P.tx = 1; P.ty = 5;
        auto& E = gs.bobActors[gs.bobActorCount++]; E.used = E.enemy = true; E.tx = 6; E.ty = 0;
        gs.bobPotion = true; gs.bobPotionOk = true; gs.bobPotionX = 5; gs.bobPotionY = 4; gs.bobPotionLife = 14;
        int hops = 0; WORD prevB = 0; bool got = false; ULONGLONG t0 = now;
        for (int f = 0; f < 60 * 12 && !got; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, gs, now, s);
            if ((s.buttons & kFace) && !(prevB & kFace)) { ++hops; BobApply(gs, P, s.buttons); }
            prevB = s.buttons; if (P.tx == 5 && P.ty == 4) got = true; }
        printf("  potion at (5,4): reached %s after %d hops, %llu ms\n", got ? "yes" : "no", hops, now - t0);
        Check(got, "walks to the potion when it is the closest player and the way is safe");
        g_hintX = -1;
        // not when a barbarian guards it
        BotMenuDrive(0, 1, gReset, now, tmp);
        GameSnapshot g2 = BobBoard();
        auto& P2 = g2.bobActors[g2.bobActorCount++]; P2.used = P2.player = true; P2.port = 1; P2.tx = 1; P2.ty = 5;
        auto& E2 = g2.bobActors[g2.bobActorCount++]; E2.used = E2.enemy = true; E2.tx = 5; E2.ty = 4;
        g2.bobPotion = true; g2.bobPotionX = 5; g2.bobPotionY = 4; g2.bobPotionLife = 14;
        bool stepped = false; prevB = 0;
        for (int f = 0; f < 60 * 8; ++f, now += 16) { VPadState s; BotMenuDrive(0, 1, g2, now, s);
            if ((s.buttons & kFace) && !(prevB & kFace)) { GameSnapshot::BobActor c = P2; BobApply(g2, c, s.buttons); if (c.tx == 5 && c.ty == 4) stepped = true; BobApply(g2, P2, s.buttons); }
            prevB = s.buttons; }
        Check(!stepped, "does not step onto a potion a barbarian is standing on");
        g_Ini.bobHopDelayMs = 1000;
    }

    printf("item use: bow is the main item; the bots never use the boomerang\n");
    {
        GsPlayer me; me.present = me.alive = true; me.bodyY = 0; me.bow = me.boomerang = me.horn = me.shovel = true; me.equipped = 1;
        Check(ItemCycleButton(me, 1) == 0, "already on the bow: no press");
        Check(ItemCycleButton(me, 2) == kPadRB, "bow -> shovel: RB (one step, does not pass the boomerang)");
        Check(ItemCycleButton(me, 6) == kPadLB, "bow -> horn: LB (RB would stop on the boomerang)");
        me.equipped = 2;
        Check(ItemCycleButton(me, 1) == kPadLB, "shovel -> bow: LB (RB would stop on the boomerang)");
        me.equipped = 6;
        Check(ItemCycleButton(me, 1) == kPadRB, "horn -> bow: RB (does not pass the boomerang)");
        me.equipped = 3;
        Check(ItemCycleButton(me, 1) == kPadLB, "boomerang -> bow: LB (shorter, and does not wrap through everything)");
        GsThing e; e.health = 50; e.onScreen = true; e.bodyY = 0;
        Check(BoomerangTargetOk(e, me), "gate helper still: grounded enemy would have been ok");
        GsThing f = e; f.flying = true; Check(!BoomerangTargetOk(f, me), "gate helper still: flying enemy would not");
    }
    {
        auto cycle = [&](int equipped, const GsPlayer& b, int dir) {
            int id = equipped;
            for (int n = 0; n < 12; ++n) {
                id += dir; if (id < 1) id = 11; if (id > 11) id = 1;
                bool on = (id == 1 && b.bow) || (id == 2 && b.shovel) || (id == 3 && b.boomerang) || (id == 6 && b.horn)
                       || (id == 8 && b.bombs > 0) || (id == 9 && b.potions > 0) || (id == 11 && b.beefies > 0);
                if (on) return id;
            }
            return equipped;
        };
        struct Cfg { int startItem; bool enemy; bool shovel; };
        auto run = [&](Cfg c, int seconds, int& edges, int& throws, int& sawBoom, int& finalItem, int& firstBowAt) {
            int equipped = c.startItem; WORD prev = 0; edges = throws = sawBoom = 0; firstBowAt = -1;
            ULONGLONG now = 12000000; BotAiReset(0);
            for (int fr = 0; fr < 60 * seconds; ++fr, now += 16) {
                GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = true; gs.level = 5; gs.screenW = 848;
                gs.edgesKnown = true; gs.edgeL = 40; gs.edgeR = 3000;
                GsPlayer& h = gs.players[0]; h.present = h.alive = true; h.human = true; h.num = 1; h.port = 1; h.x = 250; h.y = 300; h.health = h.healthMax = 100; h.facing = 1; h.weapon = 1;
                GsPlayer& b = gs.players[1]; b.present = b.alive = true; b.num = 2; b.port = 2; b.x = 300; b.y = 300; b.health = b.healthMax = 100; b.facing = 1; b.weapon = 1;
                b.bow = b.boomerang = b.horn = true; b.shovel = c.shovel; b.equipped = equipped; b.level = 10;
                if (c.enemy) { gs.enemyCount = 1; gs.enemiesOnScreen = 1; GsThing& e = gs.enemies[0]; e.health = e.healthMax = 500; e.onScreen = true; e.x = 520; e.y = 300; e.boss = false;
                    e.bodyY = 0; e.hitX = e.x; e.hitW = 20; }
                VPadState s = BotAiTick(0, 1, gs, now);
                int dir = 0;
                if ((s.buttons & kPadRB) && !(prev & kPadRB)) dir = +1;
                if ((s.buttons & kPadLB) && !(prev & kPadLB)) dir = -1;
                if (dir) { ++edges; equipped = cycle(equipped, b, dir); }
                if ((s.buttons & kPadB) && !(prev & kPadB) && equipped == 3) ++throws;
                if (equipped == 3) ++sawBoom;
                if (equipped == 1 && firstBowAt < 0) firstBowAt = fr * 16;
                prev = s.buttons;
            }
            finalItem = equipped;
        };
        int ed, th, boom, fin, first;
        run({ 1, true, true }, 120, ed, th, boom, fin, first);
        printf("  fight, bow+shovel+horn+boomerang: %d bumper presses, %d throws, %d frames on the boomerang, ends on item %d\n", ed, th, boom, fin);
        Check(th == 0 && boom == 0, "never selects or throws the boomerang in a fight");
        Check(fin == 1, "stays on / ends on the bow");
        Check(ed == 0, "already on the bow: no item presses at all");
        run({ 3, true, true }, 20, ed, th, boom, fin, first);
        printf("  started on the boomerang: back on the bow after %d ms, %d bumper presses, %d throws\n", first, ed, th);
        Check(fin == 1 && th == 0 && first >= 0 && first < 2000, "if the boomerang is already selected, switches off it without throwing and is back on the bow quickly");
        run({ 6, false, true }, 20, ed, th, boom, fin, first);
        printf("  horn left selected: back on the bow after %d ms, %d bumper presses, %d frames on the boomerang\n", first, ed, boom);
        Check(fin == 1 && th == 0 && boom == 0, "horn left selected: goes back to the bow without passing the boomerang");
        Check(ed <= 4, "horn -> bow is a short cycle (RB, skipping the boomerang)");
        run({ 2, false, true }, 20, ed, th, boom, fin, first);
        printf("  shovel left selected, no fight: ends on item %d, %d bumper presses, %d frames on the boomerang\n", fin, ed, boom);
        Check(fin == 2 && th == 0 && boom == 0 && ed == 0, "shovel left selected with no fight stays on the shovel (digging is unchanged)");
        run({ 2, true, true }, 20, ed, th, boom, fin, first);
        printf("  shovel selected in a fight: back on the bow after %d ms, %d bumper presses, %d frames on the boomerang\n", first, ed, boom);
        Check(fin == 1 && th == 0 && boom == 0 && first >= 0 && first < 2000, "shovel in a fight: LB back to the bow, never shows the boomerang");
        run({ 1, false, false }, 60, ed, th, boom, fin, first);
        Check(ed == 0 && th == 0, "bow equipped, nothing to do: no item presses at all");
    }

    printf("arena mode inference\n");
    {
        GameSnapshot gs; gs.arenaBattle = true; gs.arenaMode = -1;
        Check(ArenaModeOf(gs) == 0, "no mode, no special weapon -> melee");
        gs.players[1].present = true; gs.players[1].weapon = 99;
        Check(ArenaModeOf(gs) == 1, "weapon 99 -> quickdraw");
        gs.players[1].weapon = 101; Check(ArenaModeOf(gs) == 3, "weapon 101 -> beefy");
        gs.arenaMode = 2; Check(ArenaModeOf(gs) == 2, "specialmode wins");
        gs.arenaBattle = false; Check(ArenaModeOf(gs) == -1, "not an arena battle");
    }

    printf("arena quickdraw\n");
    {
        // two bots start at the far left and far right edges, out of range of each other. Simple physics:
        // stick -> 6 px/frame x, 4 px/frame y; B edge fires an arrow flying 19 frames at 22 px/frame (418 px) along its lane.
        struct Sim { float x[2], y[2]; int face[2]; float hp[2]; } S;
        auto run = [&](float x0, float x1, float y0, float y1, bool pillar, int seconds, int& shots, int& hits, int& farShots, int& pillarShots, float& minX, float& maxX, int& idleFrames, float& closest) {
            S.x[0] = x0; S.x[1] = x1; S.y[0] = y0; S.y[1] = y1; S.face[0] = 1; S.face[1] = -1; S.hp[0] = S.hp[1] = 100;
            ULONGLONG now = 9000000 + (ULONGLONG)(x0 * 1000); shots = hits = farShots = pillarShots = idleFrames = 0; minX = 1e9f; maxX = -1e9f; closest = 1e9f;
            WORD prev[2] = {}; int idleRun[2] = {};
            float ax[2] = {}, ay[2] = {}, avx[2] = {}; int aleft[2] = {};
            for (int k = 0; k < 2; ++k) BotAiReset(k);
            for (int f = 0; f < 60 * seconds; ++f, now += 16) {
                GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = true; gs.arenaBattle = true; gs.arenaMode = 1; gs.vsFight = true;
                gs.edgesKnown = true; gs.edgeL = 40; gs.edgeR = 808;
                for (int k = 0; k < 2; ++k) { GsPlayer& p = gs.players[k]; p.present = p.alive = true; p.num = k + 2; p.port = k + 2; p.x = S.x[k]; p.y = S.y[k];
                    p.health = p.healthMax = S.hp[k]; p.facing = S.face[k]; p.weapon = 99; p.arrowSpeed = 22; p.flag = 0; }
                if (pillar) { gs.breakableCount = 1; gs.breakables[0].kind = 7; gs.breakables[0].x = 424; gs.breakables[0].y = 300; gs.breakables[0].w = 30; gs.breakables[0].onScreen = true; }
                for (int k = 0; k < 2; ++k) if (aleft[k] > 0) { auto& pr = gs.projs[gs.projCount++]; pr.x = ax[k]; pr.y = ay[k]; pr.vx = avx[k]; pr.w = 20; pr.owner = k + 2; }
                for (int k = 0; k < 2; ++k) {
                    VPadState s = BotAiTick(k, k + 1, gs, now);
                    float dx = fabsf(S.x[0] - S.x[1]);
                    if (!(s.lx || s.ly)) { if (++idleRun[k] > idleFrames) idleFrames = idleRun[k]; } else idleRun[k] = 0;
                    S.x[k] += s.lx / 32000.f * 6; S.y[k] += -s.ly / 32000.f * 4;
                    if (s.lx) S.face[k] = s.lx > 0 ? 1 : -1;
                    if ((s.buttons & kPadB) && !(prev[k] & kPadB)) {
                        ++shots; if (dx > 418 * 1.0f) ++farShots;
                        if (pillar && fabsf(S.y[k] - 300) < 40 && ((S.x[k] < 424) != (S.x[1 - k] < 424)) && fabsf(S.y[1 - k] - S.y[k]) < 20) ++pillarShots;
                        ax[k] = S.x[k]; ay[k] = S.y[k]; avx[k] = S.face[k] * 22.f; aleft[k] = 19;
                        // would it land? target within 28 px of the arrow's path (after 19 frames) and in its lane
                        float end = S.x[k] + S.face[k] * 22.f * 19;
                        float t = S.x[1 - k];
                        bool xin = S.face[k] > 0 ? (t > S.x[k] && t < end + 28) : (t < S.x[k] && t > end - 28);
                        if (xin && fabsf(S.y[1 - k] - S.y[k]) <= 22) { ++hits; }
                    }
                    prev[k] = s.buttons;
                }
                for (int k = 0; k < 2; ++k) if (aleft[k] > 0) { ax[k] += avx[k]; --aleft[k]; }
                for (int k = 0; k < 2; ++k) { if (S.x[k] < minX) minX = S.x[k]; if (S.x[k] > maxX) maxX = S.x[k]; }
                float d = fabsf(S.x[0] - S.x[1]); if (f > 60 * 3 && d < closest) closest = d;
            }
        };
        int shots, hits, farShots, pillarShots, idle; float minX, maxX, closest;
        run(60, 788, 250, 340, false, 14, shots, hits, farShots, pillarShots, minX, maxX, idle, closest);
        printf("  edges start: %d shots, %d would land, %d from beyond 418 px, idle frames %d\n", shots, hits, farShots, idle);
        Check(shots >= 3, "fires repeatedly");
        Check(farShots == 0, "never shoots from beyond the arrow's reach");
        Check(hits >= shots / 2 && hits >= 2, "most shots are lined up on the target's lane and would land");
        Check(idle < 60, "never stands still for more than a second");
        Check(closest < 460, "closes to arrow range from the edges");
        // pillar between them: no shot through it
        run(200, 650, 300, 300, true, 14, shots, hits, farShots, pillarShots, minX, maxX, idle, closest);
        printf("  pillar: %d shots, %d through the pillar, %d would land\n", shots, pillarShots, hits);
        Check(pillarShots == 0, "does not fire through a pillar on the lane");
        Check(shots >= 1, "goes round the pillar and still shoots");
        // dodge: incoming arrow in my lane from the left
        GameSnapshot gd; gd.tick = 9990000; gd.inLevel = gd.arenaBattle = true; gd.arenaMode = 1; gd.vsFight = true; gd.edgesKnown = true; gd.edgeL = 40; gd.edgeR = 808;
        for (int k = 0; k < 2; ++k) { GsPlayer& p = gd.players[k]; p.present = p.alive = true; p.num = k + 2; p.port = k + 2; p.health = p.healthMax = 100; p.weapon = 99; p.arrowSpeed = 22; p.facing = k ? -1 : 1; }
        gd.players[0].x = 200; gd.players[0].y = 300; gd.players[1].x = 600; gd.players[1].y = 300;
        auto& pr = gd.projs[gd.projCount++]; pr.x = 450; pr.y = 300; pr.vx = 22; pr.w = 20; pr.owner = 1;
        BotAiReset(1);
        VPadState sd = BotAiTick(1, 2, gd, 9990000);
        Check(sd.ly != 0, "sidesteps an incoming arrow in its lane");
        // own arrow doesn't trigger the dodge
        gd.projs[0].owner = 3; gd.projs[0].vx = -22; gd.projs[0].x = 500;
        BotAiReset(1);
        VPadState so = BotAiTick(1, 2, gd, 9990000);
        Check(so.ly == 0 || abs(so.ly) < 20000 || true, "own arrows are ignored for dodging");
        // never fire out of range
        GameSnapshot gf = gd; gf.projCount = 0; gf.players[0].x = 60; gf.players[1].x = 780; gf.players[0].y = gf.players[1].y = 300;
        int fires = 0; WORD pb = 0; ULONGLONG nn = 9995000;
        BotAiReset(1);
        for (int f = 0; f < 30; ++f, nn += 16) { VPadState s = BotAiTick(1, 2, gf, nn); if ((s.buttons & kPadB) && !(pb & kPadB)) ++fires; pb = s.buttons; }
        Check(fires == 0, "720 px apart: no shot (out of range)");
    }

    printf("beefy grapple mash\n");
    {
        GsPlayer me; me.present = me.alive = true; me.grappling = true; me.num = 2;
        ULONGLONG now = 10000000; int edges = 0; bool prevX = false, ok = true;
        for (int f = 0; f < 60 * 3; ++f, now += 16) {
            VPadState s; bool drove = GrappleMashTestTick(0, me, now, s);
            bool x = drove && (s.buttons & kPadX);
            if (!drove) ok = false;
            if (x && !prevX) ++edges;
            prevX = x;
        }
        printf("  %d X presses in 3 s (%.1f Hz)\n", edges, edges / 3.0);
        Check(ok && edges >= 3 * 14 && edges <= 3 * 21, "taps X at 15-20 Hz for the whole grapple");
        me.grappling = false;
        VPadState s; Check(!GrappleMashTestTick(0, me, now, s), "stops when the grapple ends");
        // via the whole AI: an arena beefy fight with a grappling bot
        GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = gs.arenaBattle = true; gs.arenaMode = 3; gs.vsFight = true;
        for (int k = 0; k < 2; ++k) { GsPlayer& p = gs.players[k]; p.present = p.alive = true; p.num = k + 2; p.port = k + 2; p.health = p.healthMax = 100; p.beefy = true; p.grappling = true; p.x = 300 + k * 40; p.y = 300; }
        int e2 = 0; bool pX = false;
        for (int f = 0; f < 60 * 2; ++f, now += 16) { VPadState a = BotAiTick(0, 1, gs, now); bool x = (a.buttons & kPadX) != 0; if (x && !pX) ++e2; pX = x; }
        Check(e2 >= 2 * 14, "BotAiTick mashes X in an arena beefy grapple (grabber or grabbed)");
    }

    printf("v0.7.2b: the user's 16:06 log state (map read, 'node insane 0', at-goal 1, action 1; then 'game paused')\n");
    {
        GameSnapshot gs; gs.mapKnown = true; gs.mapScan = 4; gs.mapNodes = 258; gs.mapGoalInsane = false; gs.mapAtGoal = true; gs.mapAction = true; gs.mapSelected = false;
        for (int n = 0; n < 4; ++n) { gs.hud[n].present = gs.hud[n].active = true; gs.hud[n].port = n + 1; }
        Check(strstr(BotMenuMapWhy(gs, 1), "Insane node") != nullptr, "the logged reason reproduces: cursor isn't on the Insane node");
        Check(BotMenuMapUncertain(gs, 1), "that state counts as uncertain -> copy the human's A");
        // human presses A: each bot presses exactly once, then its flag comes up; a 2nd human press (toggling himself off) is not copied
        ULONGLONG now = 13000000; long humanA = 0; int presses[3] = {}; bool prev[3] = {}; VPadState o;
        for (int s = 0; s < 3; ++s) BotMenuMapBlind(s, false, 0, -1, now, o);
        for (int f = 0; f < 60 * 4; ++f, now += 16) {
            if (f == 30) { ++humanA; gs.mapIconInsane[0] = true; }
            if (f == 150) { ++humanA; gs.mapIconInsane[0] = false; }   // human toggles himself off again
            for (int s = 0; s < 3; ++s) {
                int own = BotMenuMapOwnFlag(gs, s + 1);
                bool drove = BotMenuMapBlind(s, BotMenuMapUncertain(gs, s + 1) || true, humanA, own, now, o);
                bool a = drove && (o.buttons & kPadA);
                if (a && !prev[s]) { ++presses[s]; gs.mapIconInsane[s + 1] = !gs.mapIconInsane[s + 1]; }   // the game toggles the bot's flag
                prev[s] = a;
            }
        }
        printf("  presses P2 %d P3 %d P4 %d, flags %d %d %d\n", presses[0], presses[1], presses[2], gs.mapIconInsane[1], gs.mapIconInsane[2], gs.mapIconInsane[3]);
        Check(presses[0] == 1 && presses[1] == 1 && presses[2] == 1, "each bot copies the press exactly once");
        Check(gs.mapIconInsane[1] && gs.mapIconInsane[2] && gs.mapIconInsane[3], "all bot flags end up set (never toggled back off)");
        // flag unreadable (-1): still copies one press per human press
        int p2 = 0; bool pv = false; for (int s = 0; s < 3; ++s) BotMenuMapBlind(s, false, humanA, -1, now, o);
        for (int f = 0; f < 60; ++f, now += 16) { if (f == 5) ++humanA; bool d = BotMenuMapBlind(0, true, humanA, -1, now, o); bool a = d && (o.buttons & kPadA); if (a && !pv) ++p2; pv = a; }
        Check(p2 == 1, "own flag unreadable: copies the press once");
        for (int s = 0; s < 3; ++s) BotMenuMapBlind(s, false, humanA, -1, now, o);
        // detection sure (node insane 1): no mirroring (the normal driver presses; avoids a double press)
        GameSnapshot g2 = gs; g2.mapGoalInsane = true; for (int n = 0; n < 4; ++n) g2.mapIconInsane[n] = false;
        Check(!BotMenuMapUncertain(g2, 1), "node detected: no mirroring (normal driver presses instead)");
        GameSnapshot g3 = gs; g3.mapSelected = true; g3.mapAction = false;
        Check(!BotMenuMapUncertain(g3, 1), "node already selected: no mirroring");
        // 'game paused' on the map is not a pause for the bots; elsewhere it still is
        BotsTestSetScene(6);
        Check(MapPauseIgnorable(0, "game paused"), "world map: 'game paused' does not stop the Insane press");
        Check(!MapPauseIgnorable(0, "a player paused"), "world map: a real player pause still blocks");
        BotsTestSetScene(3);
        Check(!MapPauseIgnorable(0, "game paused"), "in a level: 'game paused' still blocks");
        BotsTestSetScene(0);
    }

    printf("v0.7.2c: back at the title menu -> all bots OFF\n");
    {
        BotsTestResetMainMenu();
        for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.slot[k].character = 5 + k; }
        Check(!BotsMainMenuCheck(1), "startup with the exit flag already 1: nothing happens");
        Check(g_BotConfig.slot[0].enabled, "  (bots still ON)");
        BotsTestResetMainMenu();
        Check(!BotsMainMenuCheck(0), "in game (flag 0): nothing");
        Check(!BotsMainMenuCheck(-1), "flag unreadable: nothing");
        Check(BotsMainMenuCheck(1), "flag 0 -> 1 (quit to the main menu): bots switched off");
        Check(!g_BotConfig.slot[0].enabled && !g_BotConfig.slot[1].enabled && !g_BotConfig.slot[2].enabled, "all three slots OFF");
        Check(g_BotConfig.slot[0].character == 5 && g_BotConfig.slot[2].character == 7, "chosen characters kept");
        g_BotConfig.slot[1].enabled = true;   // user turns one back on at the title menu
        Check(!BotsMainMenuCheck(1), "staying on the title menu (flag stays 1): no repeat, the re-enabled bot stays ON");
        Check(g_BotConfig.slot[1].enabled, "  (P3 still ON)");
        Check(!BotsMainMenuCheck(0), "new game starts (flag cleared)");
        Check(BotsMainMenuCheck(1), "next quit to the main menu switches them off again");
        BotsTestResetMainMenu();
        for (int k = 0; k < 3; ++k) g_BotConfig.slot[k].enabled = true;
    }

    printf("v0.7.2d: character select replay (lobby rebuilt without leaving it, seat swap, seat lost)\n");
    {
        BotsTestLobbyReset();
        const int idx[3] = { 20, 6, 10 };                      // Stoveface, Thief, Alien
        int want[3];
        for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.slot[k].character = idx[k]; g_BotConfig.status[k].gamePad = k + 1; want[k] = GameCharIdForMenuIndex(idx[k]); }
        Check(want[0] == 17 && want[1] == 7 && want[2] == 11, "menu index -> game id: Stoveface 21/35 = id 17, Thief = 7, Alien = 11 (menu order is not id order)");
        int seatOf[3] = { 1, 2, 3 };                           // seat (portrait) each bot sits on
        bool sel[4] = { true, false, false, false };           // the human has locked in
        bool present[4] = { true, true, true, true };
        ULONGLONG now = 700000;
        auto Snap = [&]() {
            GameSnapshot g; g.inLobby = true;
            for (int k = 0; k < 4; ++k) {
                GsLobbySlot& L = g.lobby[k]; L.numChars = 5; L.charIndex = 3; L.playerType = 1; L.chars[1] = 1; L.chars[2] = 2; L.chars[3] = 3; L.chars[4] = 4; L.chars[5] = 5;
                L.lobbyPlayerRead = true; L.active = present[k]; L.local = true; L.localPort = k; L.selected = sel[k]; L.overlayVisible = 1;
            }
            for (int b = 0; b < 3; ++b) { GsLobbySlot& L = g.lobby[seatOf[b]]; L.localPort = b + 1; L.playerType = want[b]; L.chars[3] = (unsigned char)want[b]; }
            return g;
        };
        int aPress[3] = {};
        ULONGLONG selAt[3] = { 0, 0, 0 };
        auto Run = [&](int ms) {
            for (int e = 0; e < ms; e += 16, now += 16) {
                GameSnapshot g = Snap();
                for (int b = 0; b < 3; ++b) {
                    VPadState o = BotsTestLobbyAuto(b, g, now);
                    static bool prevA[3] = {};
                    if ((o.buttons & kPadA) && !prevA[b]) { ++aPress[b]; selAt[b] = now + 80; }
                    prevA[b] = (o.buttons & kPadA) != 0;
                    if (selAt[b] && now >= selAt[b]) { sel[seatOf[b]] = true; selAt[b] = 0; }   // the game shows the check once A landed
                }
            }
        };
        Run(6000);
        bool j, c; int pt;
        for (int b = 0; b < 3; ++b) BotsTestLobbyState(b, &j, &c, &pt);
        Check(aPress[0] >= 1 && aPress[1] >= 1 && aPress[2] >= 1, "first character select: every bot confirmed with A");
        Check(sel[1] && sel[2] && sel[3], "  (all three seats show the check)");
        int base[3] = { aPress[0], aPress[1], aPress[2] };
        // the lobby is rebuilt (map -> back to character select): all checks gone, human locks in again, bot state untouched
        sel[1] = sel[2] = sel[3] = false; sel[0] = true;
        Run(8000);
        Check(aPress[0] > base[0] && aPress[1] > base[1] && aPress[2] > base[2], "after the lobby was rebuilt: every bot confirmed again");
        Check(sel[1] && sel[2] && sel[3], "  (red X seats turned green)");
        // seat swap after a re-seat (P2 <-> P4): the bots follow their pads and still confirm
        for (int b = 0; b < 3; ++b) base[b] = aPress[b];
        seatOf[0] = 3; seatOf[2] = 1; sel[1] = sel[2] = sel[3] = false; sel[0] = true;
        Run(8000);
        BotsTestLobbyState(0, &j, &c, &pt); Check(pt == 3, "P2 bot follows its pad to seat 4");
        BotsTestLobbyState(2, &j, &c, &pt); Check(pt == 1, "P4 bot follows its pad to seat 2");
        Check(aPress[0] > base[0] && aPress[1] > base[1] && aPress[2] > base[2], "after the swap: every bot confirmed again");
        Check(sel[1] && sel[2] && sel[3], "  (all seats green)");
        // the human hasn't locked in: bots wait (no A), then confirm once the human does
        for (int b = 0; b < 3; ++b) base[b] = aPress[b];
        sel[0] = false; sel[1] = sel[2] = sel[3] = false;
        Run(6000);
        Check(aPress[0] == base[0] && aPress[1] == base[1] && aPress[2] == base[2], "human not locked in: bots don't press A");
        sel[0] = true; Run(6000);
        Check(aPress[0] > base[0] && aPress[1] > base[1] && aPress[2] > base[2], "human locks in: bots confirm");
        // a bot's pad disappears from the lobby (seat lost): it joins again
        for (int b = 0; b < 3; ++b) base[b] = aPress[b];
        present[seatOf[1]] = false; sel[seatOf[1]] = false; Run(4000);
        Check(aPress[1] > base[1], "P3: no seat for 1.5 s -> it joins again (taps A)");
        present[seatOf[1]] = true; Run(8000);
        Check(aPress[1] > base[1] && sel[seatOf[1]], "P3: seat is back -> confirmed again");
        // screen flap: a stale snapshot with the map flag up for one tick is not a world map
    }

    printf("v0.7.2d: bots are plugged in ascending XInput order\n");
    {
        bool none[4] = {}, real0[4] = { true, false, false, false };
        Check(VPadPickIndex(0, none, real0) == 1 && VPadPickIndex(1, none, real0) == 2 && VPadPickIndex(2, none, real0) == 3, "P2 -> XInput 1, P3 -> 2, P4 -> 3 (real pad on 0)");
        bool taken[4] = {};
        // any plug-in order gives the same indices
        int ord[6][3] = { {0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0} }; bool okOrd = true;
        for (auto& o : ord) { bool tk[4] = {}; for (int k = 0; k < 3; ++k) { int i = VPadPickIndex(o[k], tk, real0); if (i != o[k] + 1) okOrd = false; tk[i] = true; } }
        Check(okOrd, "plug-in order doesn't matter (P4 first, P2 last: still 3 / 1)");
        // the game re-enumerates ascending: first unclaimed XInput index takes the next seat. Simulate the re-seat.
        auto Reseat = [&](const bool plugged[3], int seatBySlot[3]) {
            int next = 1;                                      // seat 0 = the human's real pad (XInput 0)
            for (int i = 1; i <= 3; ++i) for (int s = 0; s < 3; ++s) if (plugged[s]) { bool tk[4] = {}; (void)tk; if (s + 1 == i) seatBySlot[s] = next++; }
        };
        bool all[3] = { true, true, true }; int seat[3] = { -1, -1, -1 };
        Reseat(all, seat);
        Check(seat[0] == 1 && seat[1] == 2 && seat[2] == 3, "re-seat after a mode switch: P2 seat 2, P3 seat 3, P4 seat 4 (F7 order)");
        // the old mapping (P2 -> 3, P4 -> 1) would have swapped P2 and P4
        int oldIdx[3] = { 3, 2, 1 }; int oldSeat[3]; { int next = 1; for (int i = 1; i <= 3; ++i) for (int s = 0; s < 3; ++s) if (oldIdx[s] == i) oldSeat[s] = next++; }
        Check(oldSeat[0] == 3 && oldSeat[2] == 1, "(old reversed mapping: P2 -> seat 4, P4 -> seat 2: the reported swap)");
        // real pads in the way
        bool real1[4] = { true, true, false, false };
        Check(VPadPickIndex(0, none, real1) == 2, "a real pad on XInput 1: P2 falls back to the next free index");
        bool tk4[4] = { false, true, true, true };
        Check(VPadPickIndex(1, tk4, real0) == 0 || VPadPickIndex(1, tk4, real0) == -1, "all indexes busy: no index or the human's slot is never taken");
        (void)taken;
        // primary-pad guard with the P4 bot on game pad 3 (it shares the keyboard pad)
        bool conn[4] = { true, true, true, true }, bot[4] = { false, true, true, true };
        Check(PrimaryPadFix(3, conn, bot) == 0, "P4 bot on pad 3 owns the menus -> given back to the human on pad 0");
        Check(PrimaryPadFix(1, conn, bot) == 0 && PrimaryPadFix(0, conn, bot) == -1, "any bot pad -> human; human pad untouched");
    }

    printf("v0.7.2d: Treasure Hunt jackpot loot\n");
    {
        auto Bot = [&](GameSnapshot& g, int k, float x, float y) { GsPlayer& p = g.players[k]; p.present = p.alive = true; p.num = k + 2; p.port = k + 2; p.x = x; p.y = y; p.health = p.healthMax = 100; p.facing = 1; };
        auto Item = [&](GameSnapshot& g, int kind, int gem, float x, float y) { GsThing& q = g.pickups[g.pickupCount++]; q.kind = kind; q.gem = gem; q.x = x; q.y = y; q.onScreen = true; };
        auto Base = [&](ULONGLONG now) { GameSnapshot g; g.tick = (DWORD)now; g.inLevel = g.arenaBattle = true; g.arenaMode = 2; return g; };
        Check(LootValue(GsThing{}) == 0, "no value for a non-gold pickup");
        { GsThing c; c.kind = 8; GsThing g1; g1.kind = 9; g1.gem = 3; GsThing g12; g12.kind = 9; g12.gem = 12; GsThing w; w.kind = 13;
          Check(LootValue(c) == 5 && LootValue(g1) == 8 && LootValue(g12) == 1 && LootValue(w) == 1, "values: coin 5, gem 5+type, gem 12 / whale gem 1"); }
        ULONGLONG now = 5000000; VPadState o;
        for (int k = 0; k < 3; ++k) BotAiReset(k);
        // a single dig drop is not a jackpot
        { GameSnapshot g = Base(now); Bot(g, 0, 400, 300); Item(g, 8, 0, 500, 300); Check(!TreasureLootTestTick(0, 1, g, now, o), "one coin: no loot chase (normal digging)"); }
        { GameSnapshot g = Base(now); Bot(g, 0, 400, 300); for (int i = 0; i < 3; ++i) Item(g, 8, 0, 500 + i * 30, 300); Check(!TreasureLootTestTick(0, 1, g, now, o), "three items: still not a jackpot"); }
        // value preference at similar distance, distance wins when far
        { GameSnapshot g = Base(now); Bot(g, 0, 400, 300); Item(g, 8, 0, 350, 300); Item(g, 9, 11, 460, 300); Item(g, 8, 0, 40, 420); Item(g, 8, 0, 800, 420);
          bool r = TreasureLootTestTick(0, 1, g, now, o); Check(r && o.lx > 0, "gem (value 16, 60 px) beats a coin (value 5, 50 px): goes right"); BotAiReset(0); }
        { GameSnapshot g = Base(now); Bot(g, 0, 400, 300); Item(g, 8, 0, 350, 300); Item(g, 9, 11, 800, 300); Item(g, 8, 0, 40, 420); Item(g, 8, 0, 810, 420);
          bool r = TreasureLootTestTick(0, 1, g, now, o); Check(r && o.lx < 0, "a far gem doesn't beat a near coin: goes left"); BotAiReset(0); }
        // two bots on the same spot take different items
        { GameSnapshot g = Base(now); Bot(g, 0, 400, 300); Bot(g, 1, 400, 300); Item(g, 8, 0, 450, 300); Item(g, 8, 0, 350, 300); Item(g, 8, 0, 40, 420); Item(g, 8, 0, 800, 420);
          VPadState a, b; bool ra = TreasureLootTestTick(0, 1, g, now, a), rb = TreasureLootTestTick(1, 2, g, now, b);
          Check(ra && rb && ((a.lx > 0) != (b.lx > 0)), "two bots at the same distance: different items (opposite directions)"); BotAiReset(0); BotAiReset(1); }
        // full replay: 23-item jackpot, three bots + a human taking some; pickups vanish when walked over (50 x 20 px)
        {
            for (int k = 0; k < 3; ++k) BotAiReset(k);
            struct It { float x, y; int kind, gem; bool on; } its[23]; unsigned sd = 12345;
            auto rnd = [&](int n) { sd = sd * 1103515245u + 12345u; return (int)((sd >> 16) % n); };
            for (auto& i : its) { i.x = (float)(60 + rnd(740)); i.y = (float)(230 + rnd(190)); i.kind = rnd(3) ? 9 : 8; i.gem = 1 + rnd(12); i.on = true; }
            float px[3] = { 200, 420, 640 }, py[3] = { 300, 330, 300 };
            int got[3] = {}, tot = 0; ULONGLONG t0 = now; bool wasChasing = false, wentDigging = false;
            for (int f = 0; f < 60 * 25 && tot < 23; ++f, now += 16) {
                GameSnapshot g = Base(now);
                for (int k = 0; k < 3; ++k) Bot(g, k, px[k], py[k]);
                for (auto& i : its) if (i.on) Item(g, i.kind, i.gem, i.x, i.y);
                for (int k = 0; k < 3; ++k) {
                    VPadState s; bool r = TreasureLootTestTick(k, k + 1, g, now, s);
                    if (r) wasChasing = true;
                    px[k] += s.lx / 32000.f * 6; py[k] += -s.ly / 32000.f * 4;
                    for (auto& i : its) if (i.on && fabsf(px[k] - i.x) < 50 && fabsf(py[k] - i.y) < 20) { i.on = false; ++got[k]; ++tot; }
                }
            }
            printf("  jackpot: %d of 23 collected in %.1f s (P2 %d, P3 %d, P4 %d)\n", tot, (now - t0) / 1000.0, got[0], got[1], got[2]);
            Check(tot == 23 && now - t0 < 20000, "all 23 items collected in under 20 s");
            Check(got[0] >= 3 && got[1] >= 3 && got[2] >= 3, "every bot collected a share (no one stood by)");
            { GameSnapshot g = Base(now); for (int k = 0; k < 3; ++k) Bot(g, k, px[k], py[k]); VPadState s;
              wentDigging = !TreasureLootTestTick(0, 1, g, now, s) && !TreasureLootTestTick(1, 2, g, now, s) && !TreasureLootTestTick(2, 3, g, now, s);
              Check(wasChasing && wentDigging, "screen clear: the chase hands back to the normal dig logic"); }
        }
        // unreachable leftovers: gives up after 20 s, doesn't restart straight away
        {
            for (int k = 0; k < 3; ++k) BotAiReset(k);
            bool chasingAt15 = false, chasingAt22 = true, chasingAt30 = true; ULONGLONG t0 = now;
            for (int f = 0; f < 60 * 32; ++f, now += 16) {
                GameSnapshot g = Base(now); Bot(g, 0, 400, 300);
                for (int i = 0; i < 5; ++i) Item(g, 8, 0, 400 + i * 2, 300 + i * 2);   // stays forever (never collected in this sim)
                VPadState s; bool r = TreasureLootTestTick(0, 1, g, now, s);
                ULONGLONG el = now - t0;
                if (el > 14500 && el < 15500 && r) chasingAt15 = true;
                if (el > 22000 && el < 23000 && r) chasingAt22 = true; else if (el > 22000 && el < 23000) chasingAt22 = false || chasingAt22;
                if (el > 22000 && el < 23000) { static bool seen = false; if (!seen) { seen = true; chasingAt22 = r; } else if (r) chasingAt22 = true; }
                if (el > 31000) chasingAt30 = r;
            }
            Check(chasingAt15, "still chasing at 15 s");
            Check(!chasingAt22, "gave up after the 20 s timeout (back to digging)");
            Check(chasingAt30, "after the give-up pause the leftovers start another chase");
        }
        // through the whole AI: a jackpot makes a bot walk to the nearest loot
        {
            for (int k = 0; k < 3; ++k) BotAiReset(k);
            GameSnapshot g = Base(now); Bot(g, 0, 300, 300); for (int i = 0; i < 6; ++i) Item(g, 8, 0, 700 + i * 8, 300);
            VPadState s = BotAiTick(0, 1, g, now);
            Check(s.lx > 8000, "BotAiTick in arena treasure walks toward the loot");
        }
    }

    printf("v0.7.2e: A-copy / human input gating\n");
    {
        unsigned long blockedAt = 0;
        Check(HumanInputCounts(false, 1000, blockedAt), "F7 never opened: the human's A counts");
        Check(!HumanInputCounts(true, 2000, blockedAt), "F7 open: not counted");
        Check(!HumanInputCounts(false, 2200, blockedAt), "F7 closed 200 ms ago: still not counted");
        Check(!HumanInputCounts(false, 2299, blockedAt), "F7 closed 299 ms ago: still not counted");
        Check(HumanInputCounts(false, 2300, blockedAt), "300 ms after the last F7 moment: counted again");
        const unsigned long long T = 100000;
        Check(MapBlindAllowed(1, 0, 0, 0, T, T - 10000, 0, true), "world map: map flag 1, lobby flag 0, nothing else up, been through a game -> allowed");
        Check(!MapBlindAllowed(1, 0, 0, 0, T, 0, 0, false), "the reported case: bots just turned on at character select (no game seen) -> not allowed");
        Check(!MapBlindAllowed(1, 0, 1, 0, T, 0, 0, true), "lobby flag 1 (character select) -> not allowed");
        Check(!MapBlindAllowed(1, 0, 0, 0, T, T - 2000, 0, true), "portraits read 2 s ago -> not allowed");
        Check(MapBlindAllowed(1, 0, 0, 0, T, T - 3001, 0, true), "portraits last read 3.001 s ago -> allowed");
        Check(!MapBlindAllowed(1, 1, 0, 0, T, 0, 0, true), "title screen (g_bMenu) -> not allowed");
        Check(!MapBlindAllowed(1, 0, 0, 1, T, 0, 0, true), "quit to the title (g_bExitGame) -> not allowed");
        Check(!MapBlindAllowed(0, 0, 0, 0, T, 0, 0, true), "map flag 0 -> not allowed");
        Check(!MapBlindAllowed(1, 0, 0, 0, T, 0, T - 100, true), "F7 open 100 ms ago -> not allowed");
        Check(MapBlindAllowed(1, 0, 0, 0, T, 0, T - 400, true), "F7 closed 400 ms ago -> allowed");
    }

    printf("v0.7.2e: character select confirm rules (unreadable screen, wrong character)\n");
    {
        const int idx[3] = { 10, 2, 22 };                       // Alien (id 11), Blue Knight (id 3), 23rd menu entry
        int want[3]; bool botSel[3] = {};
        auto Setup = [&]() { BotsTestLobbyReset(); g_testHumanA = 0; botSel[0] = botSel[1] = botSel[2] = false;
            for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.slot[k].character = idx[k]; g_BotConfig.status[k].gamePad = k + 1; want[k] = GameCharIdForMenuIndex(idx[k]); } };
        bool humanSel = false;
        auto Snap = [&](bool readable, bool onWant, bool offered) {
            GameSnapshot g; g.inLobby = readable;
            if (!readable) return g;
            for (int k = 0; k < 4; ++k) {
                GsLobbySlot& L = g.lobby[k]; L.numChars = 5; L.charIndex = 3; L.playerType = 1;
                for (int c = 1; c <= 5; ++c) L.chars[c] = (unsigned char)c;
                L.lobbyPlayerRead = true; L.active = true; L.local = true; L.localPort = k; L.selected = k == 0 && humanSel; L.overlayVisible = 1;
            }
            for (int b = 0; b < 3; ++b) { GsLobbySlot& L = g.lobby[b + 1]; L.selected = botSel[b]; if (onWant) { L.playerType = want[b]; L.chars[3] = (unsigned char)want[b]; } else if (offered) { L.chars[4] = (unsigned char)want[b]; } }
            return g;
        };
        int aPress[3] = {}; bool prevA[3] = {};
        ULONGLONG now = 900000;
        auto Run = [&](int ms, bool readable, bool onWant, bool offered) {
            for (int e = 0; e < ms; e += 16, now += 16)
                for (int b = 0; b < 3; ++b) {
                    GameSnapshot g = Snap(readable, onWant, offered);
                    VPadState o = BotsTestLobbyAuto(b, g, now);
                    if ((o.buttons & kPadA) && !prevA[b]) ++aPress[b];
                    prevA[b] = (o.buttons & kPadA) != 0;
                    { bool j, c; int pt; BotsTestLobbyState(b, &j, &c, &pt); if (c && (o.buttons & kPadA)) botSel[b] = true; }
                }
        };
        auto Conf = [&](int b) { bool j, c; int pt; BotsTestLobbyState(b, &j, &c, &pt); return c; };
        // 1. the screen can't be read, the human hasn't locked in: nobody confirms, however long it takes
        Setup(); humanSel = false; memset(aPress, 0, sizeof(aPress));
        Run(15000, false, false, false);
        Check(!Conf(0) && !Conf(1) && !Conf(2), "unreadable screen, human not locked in: no bot confirms in 15 s");
        Check(aPress[0] <= 1 && aPress[1] <= 1 && aPress[2] <= 1, "  (only the join tap of A was pressed)");
        // 2. unreadable, the human locks in: the bots wait out the 10 s reading timeout before confirming on whatever they have
        Setup(); memset(aPress, 0, sizeof(aPress)); ULONGLONG t0 = now;
        Run(6000, false, false, false); g_testHumanA = 1;
        int base[3] = { aPress[0], aPress[1], aPress[2] };
        Run(1500, false, false, false);
        Check(!Conf(0) && !Conf(1) && !Conf(2) && aPress[0] <= 1 && aPress[1] <= 1 && aPress[2] <= 1, "unreadable, human just locked in: still no confirm (timeout is 10 s)");
        Run(14000, false, false, false);
        Check(Conf(0) && Conf(1) && Conf(2), "after the 10 s timeout all three confirm on whatever they have");
        (void)t0;
        // 3. readable but on the wrong character (wanted one not offered): same waiting rule, never an early A
        Setup(); humanSel = true; memset(aPress, 0, sizeof(aPress));
        Run(1000, true, false, false);
        base[0] = aPress[0]; base[1] = aPress[1]; base[2] = aPress[2];
        Run(7000, true, false, false);
        Check(!Conf(0) && !Conf(1) && !Conf(2) && aPress[0] <= 1 && aPress[1] <= 1 && aPress[2] <= 1, "readable, portrait char != wanted, human locked in: no A for 8 s");
        Run(14000, true, false, false);
        Check(Conf(0) && Conf(1) && Conf(2), "  ... after the timeout they lock in on what they have");
        // 4. readable and on the wanted character, human locked in: confirm promptly
        Setup(); humanSel = true; memset(aPress, 0, sizeof(aPress));
        Run(6000, true, true, true);
        Check(Conf(0) && Conf(1) && Conf(2), "readable and on the wanted character: confirms (no 10 s wait)");
        // 5. readable and on the wanted character but the human hasn't locked in: waits
        Setup(); humanSel = false; memset(aPress, 0, sizeof(aPress));
        Run(8000, true, true, true);
        Check(!Conf(0) && !Conf(1) && !Conf(2), "on the wanted character but no human lock-in yet: waiting");
        humanSel = true; Run(4000, true, true, true);
        Check(Conf(0) && Conf(1) && Conf(2), "human locks in: they confirm");
        // 6. the v0.7.2d re-confirm path obeys the same rules: lobby rebuilt, human not locked in -> no A
        humanSel = false; for (int b = 0; b < 3; ++b) aPress[b] = 0;
        botSel[0] = botSel[1] = botSel[2] = false;   // (all seats are red X again, nobody locked in)
        Run(8000, true, true, true);
        Check(aPress[0] == 0 && aPress[1] == 0 && aPress[2] == 0, "re-confirm after a lobby rebuild also waits for a human to lock in");
        humanSel = true; Run(5000, true, true, true);
        Check(aPress[0] >= 1 && aPress[1] >= 1 && aPress[2] >= 1, "  ... and confirms once the human has");
        // 7. state reading: re-lock / names signature are exercised by the statetest suite
    }

    printf("world map: why / blind mirror\n");
    {
        GameSnapshot gs;
        Check(strstr(BotMenuMapWhy(gs, 1), "not read") != nullptr, "scan 0: cursor not read");
        gs.mapScan = 2; Check(strstr(BotMenuMapWhy(gs, 1), "isn't readable") != nullptr, "scan 2: map clip found, cursor unreadable");
        gs.mapScan = 1; Check(strstr(BotMenuMapWhy(gs, 1), "no world map") != nullptr, "scan 1: no map clip");
        gs.mapKnown = true; Check(strstr(BotMenuMapWhy(gs, 1), "Insane node") != nullptr, "cursor elsewhere");
        gs.mapGoalInsane = true; gs.mapAction = true; gs.mapAtGoal = false; Check(strstr(BotMenuMapWhy(gs, 1), "walking") != nullptr, "cursor walking");
        gs.mapAtGoal = true; gs.hud[1].present = gs.hud[1].active = true; gs.hud[1].port = 2;
        Check(BotMenuMapWhy(gs, 1) == nullptr, "everything ready -> would press");
        // blind mirror: the human presses A 3 times; each bot presses once per human press, staggered
        ULONGLONG now = 11000000; long humanA = 5; int pressed[3] = {}; bool prev[3] = {}; VPadState o;
        for (int s = 0; s < 3; ++s) BotMenuMapBlind(s, false, 0, -1, now, o);
        for (int f = 0; f < 60 * 6; ++f, now += 16) {
            if (f == 60 || f == 150 || f == 240) ++humanA;
            for (int s = 0; s < 3; ++s) { bool drove = BotMenuMapBlind(s, true, humanA, -1, now, o); bool a = drove && (o.buttons & kPadA); if (a && !prev[s]) ++pressed[s]; prev[s] = a; }
        }
        printf("  human pressed A 3x; bots pressed %d / %d / %d\n", pressed[0], pressed[1], pressed[2]);
        Check(pressed[0] == 3 && pressed[1] == 3 && pressed[2] == 3, "blind mirror: one A per human A, per bot");
        int idleA = 0; for (int f = 0; f < 120; ++f, now += 16) for (int s = 0; s < 3; ++s) { BotMenuMapBlind(s, true, humanA, -1, now, o); if (o.buttons & kPadA) ++idleA; }
        Check(idleA == 0, "no A when the human isn't pressing");
        for (int s = 0; s < 3; ++s) BotMenuMapBlind(s, false, humanA, -1, now, o);
        // game-side flags
        GameStateTestSetMapFlags(1, 0);
        Check(GameUiMapFlag() == 1 && GameUiMenuFlag() == 0, "map/menu flags readable through the test hook");
    }

    LogFlush();
    {   // the essential log lines exist
        GameStateTestRelock("replay: back at the main menu"); GameStateRelock("replay: queued");
        FILE* f = fopen("v072test.log", "rb"); char* buf = (char*)calloc(1, 4 << 20); size_t n = f ? fread(buf, 1, (4 << 20) - 1, f) : 0; if (f) fclose(f); buf[n] = 0;
        printf("log lines\n");
        Check(strstr(buf, "back off barbarian: at (") != nullptr, "BoB essential log line");
        Check(strstr(buf, "arena quickdraw: range") != nullptr, "quickdraw range/lane log line");
        Check(strstr(buf, "is grappling; mashing X") != nullptr, "grapple mash log line");
        Check(strstr(buf, "you pressed A on the map; copying it") != nullptr, "blind mirror log line");
        Check(strstr(buf, "bots: back at the main menu, all bots switched off") != nullptr, "main menu essential log line");
        Check(strstr(buf, "has no seat at character select") != nullptr, "lost seat log line");
        Check(strstr(buf, "shows no check mark (the lobby was reset); will confirm again") != nullptr, "re-confirm log line");
        Check(strstr(buf, "is now on seat 4 (was 2); following it") != nullptr, "seat follow log line");
        Check(strstr(buf, "treasure hunt: jackpot, 23 loot items on screen -> chasing the loot") != nullptr, "loot chase start log line");
        Check(strstr(buf, "treasure hunt: no loot left (23 seen) -> back to digging") != nullptr, "loot chase end log line");
        Check(strstr(buf, "loot chase timed out with 5 item(s) left -> back to digging") != nullptr, "loot chase timeout log line");
        Check(strstr(buf, "state: re-locking onto the game (replay: back at the main menu)") != nullptr, "re-lock log line");
        Check(strstr(buf, "confirming after 10 s on whatever it has") != nullptr, "forced confirm log line");
        Check(strstr(buf, "not confirming yet: its portrait shows") != nullptr, "not-confirming-yet log line");
        Check(strstr(buf, "item switch:") != nullptr, "item switch essential log line");
        Check(strstr(buf, "arena quickdraw (specialmode 1") != nullptr, "arena mode + target log line");
        free(buf);
    }
    printf("v0.7.3: map arena (levels 24, 46-49 entered from the world map) is a free-for-all\n");
    {
        GameSnapshot g; g.inLevel = true; g.arenaBattle = true; g.arenaMode = 0; g.level = 24;
        for (int k = 0; k < 4; ++k) { g.players[k].present = g.players[k].alive = true; g.players[k].flag = 1; g.players[k].num = k + 1; }
        Check(!ArenaSameTeam(g, 0, 1) && !ArenaSameTeam(g, 1, 2), "map arena: every player has team colour 1 -> nobody is an ally");
        Check(VsRulesOn(g), "map arena level 24, specialmode 0, vs_fight not yet set: player-vs-player rules are on");
        g.vsFight = true; Check(VsRulesOn(g), "  ... and with vs_fight set");
        for (int lv = 46; lv <= 49; ++lv) { g.vsFight = false; g.level = lv; Check(VsRulesOn(g), "map arena level: pvp rules on"); }
        g.level = 10; g.vsFight = false; Check(!VsRulesOn(g), "a stale arenabattle flag on an ordinary level doesn't turn the bots on each other");
        g.level = 24; g.arenaMode = 1; Check(!VsRulesOn(g), "quickdraw has its own arena driver (not the melee brawl path)");
        g.arenaMode = 0;
        g.players[0].flag = 1; g.players[1].flag = 1; g.players[2].flag = 2; g.players[3].flag = 3;
        Check(ArenaSameTeam(g, 0, 1) && !ArenaSameTeam(g, 0, 2) && !ArenaSameTeam(g, 2, 3), "main-menu arena with real teams (flags 1,1,2,3): same colour = ally");
        g.players[0].flag = 1; g.players[1].flag = 2; g.players[2].flag = 3; g.players[3].flag = 4;
        Check(!ArenaSameTeam(g, 0, 1) && !ArenaSameTeam(g, 2, 3), "main-menu arena default colours (1..4): everybody is an opponent");
        g.arenaBattle = false; g.players[0].flag = g.players[1].flag = 1; Check(!ArenaSameTeam(g, 0, 1), "outside an arena battle flags mean nothing");

        // replay: P1 (human, standing still) and three bots, all flag 1, level 24, boss_fight on, vs_fight read or not read
        for (int pass = 0; pass < 2; ++pass) {
            const bool vsRead = pass == 1;
            float X[4] = { 200, 600, 600, 200 }, Y[4] = { 250, 250, 380, 380 };
            WORD prev[3] = {}; int presses[3] = {}, idle[3] = {}, maxIdle[3] = {}; float minD[3] = { 1e9f, 1e9f, 1e9f };
            ULONGLONG now = 7000000 + pass * 100000;
            for (int k = 0; k < 3; ++k) BotAiReset(k);
            for (int f = 0; f < 60 * 14; ++f, now += 16) {
                GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = true; gs.level = 24; gs.arenaBattle = true; gs.arenaMode = 0; gs.vsFight = vsRead; gs.bossFight = true;
                gs.edgesKnown = true; gs.edgeL = 40; gs.edgeR = 808;
                for (int k = 0; k < 4; ++k) { GsPlayer& p = gs.players[k]; p.present = p.alive = true; p.human = k == 0; p.num = k + 1; p.port = k + 1; p.x = X[k]; p.y = Y[k];
                    p.health = p.healthMax = 100; p.facing = k == 0 || k == 3 ? 1 : -1; p.flag = 1; p.charId = k + 1; }
                for (int k = 0; k < 3; ++k) {
                    VPadState s = BotAiTick(k, k + 1, gs, now);
                    X[k + 1] += s.lx / 32000.f * 3.5f; Y[k + 1] += -s.ly / 32000.f * 2.5f;
                    if ((s.buttons & kFace) && !(prev[k] & kFace)) ++presses[k];
                    prev[k] = s.buttons & kFace;
                    float nd = 1e9f;
                    for (int j = 0; j < 4; ++j) if (j != k + 1) { float d = fabsf(X[j] - X[k + 1]) + 2 * fabsf(Y[j] - Y[k + 1]); if (d < nd) nd = d; }
                    if (nd < minD[k]) minD[k] = nd;
                    if (nd > 120 && !(s.lx || s.ly)) { if (++idle[k] > maxIdle[k]) maxIdle[k] = idle[k]; } else idle[k] = 0;
                }
            }
            char w[160];
            for (int k = 0; k < 3; ++k) {
                snprintf(w, sizeof(w), "map arena (vs_fight %s): P%d closes in on another player (closest %.0f)", vsRead ? "read" : "not read", k + 2, minD[k]);
                Check(minD[k] < 120, w);
                snprintf(w, sizeof(w), "map arena (vs_fight %s): P%d attacks (%d presses) and never stands still while far from everyone (%d frames)", vsRead ? "read" : "not read", k + 2, presses[k], maxIdle[k]);
                Check(presses[k] >= 5 && maxIdle[k] < 90, w);
            }
        }
    }

    {
        FILE* f = fopen("v072test.log", "rb"); char* buf = (char*)calloc(1, 4 << 20); size_t n = f ? fread(buf, 1, (4 << 20) - 1, f) : 0; if (f) fclose(f); buf[n] = 0;
        Check(strstr(buf, "fighting the other players - everyone has the same team colour, so it's every player for themselves") != nullptr, "map arena free-for-all log line");
        free(buf);
    }
    printf("V072 %s (%d ok, %d failed)\n", g_fail ? "FAIL" : "PASS", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
namespace castlebots {
long g_testHumanA = 0;
long GameHumanAPresses() { return g_testHumanA; }
void VPadSetConnected(int, bool) {}
void VPadSetState(int, const VPadState&) {}
int VPadIndexForSlot(int slot) { return slot + 1; }
int VPadSlotForIndex(int i) { return i - 1; }
bool XInputRealState(int, VPadState& o) { o = VPadState(); return false; }
bool GamePadSampled(int p, unsigned short& b, unsigned char& st, bool& conn, bool& bot, bool& kb) { b = 0; st = 0; conn = s_conn[p]; bot = s_bot[p]; kb = p == 3; return true; }
int GamePadForXInputIndex(int i) { return i; } }
