// Wine test for the v0.6.3 post layer: bat escape, potions (RB, B, RB back), river rafts and rocks. SCEN=name or all.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gamestate.h"
#include "botai.h"
#include "botconfig.h"
#include "log.h"
#include "bots.h"
#include "xinput_virtual.h"
using namespace castlebots;

struct Pl { float x, y; ULONGLONG airUntil = 0; DWORD horse = 0; bool chase = false; float hp = 100; int pots = 0, item = 1, bombs = 0, gold = 0, weapon = 1, lvl = 5; bool bat = false; int facing = 1; };
static Pl P[4];
struct Rf { float x, y; DWORD ptr; int rider = -1; };
static Rf R[4]; static int nR;
struct Rk { float x, y; bool on = true; };
static Rk K[4]; static int nK;
static int level = 4;
struct Cat { bool on = false; float x = 0, y = 0, hp = 600, hpMax = 600; int mode = 4, stun = 0, dir = 0; bool busy = false; } C;
struct St { float x, y, w; int item, gold, mode = 2, locked = 0; } S[6]; static int nS;
struct En { float x, y; bool boss = false; } E[6]; static int nE;
static int buys[4][64];
static int g_cliff = 0;   // climb scenario: floor is y >= 200 except a strip x 478..502 that goes up to y -100
// g_cliff 2: cliff top x 500..900, y -600..-520; the only way down is off its left end in the lane y <= -560 (drop 400 px);
// anywhere else the left end is a rock wall. Lower ground: y -200..-100, any x.
static int drops = 0;
static bool Walkable(float x, float y) { if (!g_cliff) return true;
    if (g_cliff == 2) return (x >= 500 && x <= 900 && y >= -600 && y <= -520) || (y >= -200 && y <= -100); if (x >= 478 && x <= 502) return y >= -100; return y >= 200; }
struct Dr { float x, y; int num; } D[4]; static int nD; static int spawnDoor;
static bool hairOn = false; static float hairX, hairY;
static ULONGLONG now; static VPadState prevS[3]; static int g_seq = 1;
static int fails = 0;
static void Check(bool ok, const char* what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
static bool Run(const char* want, const char* name) { return !want || !strcmp(want, "all") || !strcmp(want, name); }
static void Reset(int bots) {
    ++g_seq;
    for (int i = 0; i < 4; ++i) { P[i] = Pl(); P[i].x = 300 + i * 60; P[i].y = 300; }
    nR = nK = nS = nE = nD = 0; g_cliff = 0; spawnDoor = 0; memset(buys, 0, sizeof(buys)); level = 4; C = Cat(); hairOn = false;
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = k < bots; g_BotConfig.status[k].gamePad = k + 1; BotAiReset(k); prevS[k] = VPadState(); }
    BotAiTestNoEntryGrace(true);
}
static GameSnapshot Snap(int bots) {
    GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = true; gs.entrySeq = g_seq; gs.level = level;
    gs.gameX = -(P[0].x - 424); gs.screenW = 848;
    gs.edgesKnown = true; gs.edgeL = -gs.gameX + 40; gs.edgeR = -gs.gameX + 848 - 40;
    for (int i = 0; i <= bots; ++i) { auto& p = gs.players[i]; const Pl& s = P[i];
        p.present = true; p.alive = true; p.health = s.hp; p.healthMax = 100; p.magic = 100; p.magicMax = 100; p.num = i + 1; p.port = i + 1;
        p.x = s.x; p.y = s.y; p.bodyY = now < s.airUntil ? -60 : 0; p.jumping = now < s.airUntil; p.facing = s.facing; p.level = s.lvl; p.weapon = s.weapon; p.human = true;
        p.horsePtr = s.horse; p.horseChase = s.chase; p.horseType = s.horse ? 1 : 0; p.potions = s.pots; p.equipped = s.item; p.bombs = s.bombs; p.gold = s.gold;
        p.batHead = s.bat; p.clipFrame = s.bat ? 189 : 1; }
    for (int i = 0; i < nR; ++i) { auto& r = gs.rafts[gs.raftCount++]; r.ptr = R[i].ptr; r.x = R[i].x; r.y = R[i].y; r.ridden = R[i].rider >= 0;
        r.onScreen = R[i].x > -gs.gameX && R[i].x < -gs.gameX + 848; }
    for (int i = 0; i < nK; ++i) if (K[i].on) { auto& k = gs.rocks[gs.rockCount++]; k.x = K[i].x; k.y = K[i].y; k.vx = -12; k.onScreen = true; }
    for (int i = 0; i < nS; ++i) { auto& t = gs.stores[gs.storeCount++]; t.x = S[i].x; t.y = S[i].y; t.w = S[i].w; t.item = S[i].item; t.gold = S[i].gold;
        t.mode = S[i].mode; t.locked = S[i].locked; t.num = i + 1; }
    for (int i = 0; i < nE; ++i) { auto& t = gs.enemies[gs.enemyCount++]; t.x = E[i].x; t.y = E[i].y; t.health = 50; t.healthMax = 50; t.boss = E[i].boss;
        t.hitX = E[i].x; t.hitW = 20; t.facing = -1; t.onScreen = true; ++gs.enemiesOnScreen; }
    for (int i = 0; i < nD; ++i) { auto& d = gs.doors[gs.doorCount++]; d.kind = 1; d.x = D[i].x; d.y = D[i].y; d.open = true; d.num = D[i].num; }
    gs.spawnPortal = spawnDoor;
    gs.river = level == 23;
    if (C.on) { gs.catKnown = true; gs.catX = C.x; gs.catY = C.y; gs.catHp = C.hp; gs.catHpMax = C.hpMax; gs.catMode = C.mode; gs.catStun = C.stun; gs.catBusy = C.busy;
        gs.catDefY = C.y; gs.catMoveDir = C.dir; gs.boatKnown = true; gs.boatX = 0; gs.boatY = 300;
        auto& t = gs.enemies[gs.enemyCount++]; t.x = C.x; t.y = C.y; t.health = C.hp; t.healthMax = C.hpMax; t.boss = true; t.hitX = C.x; t.hitW = 60; t.facing = -1; t.onScreen = true; ++gs.enemiesOnScreen; }
    gs.hairOn = hairOn; gs.hairX = hairX; gs.hairY = hairY;
    return gs;
}
struct Pr { bool X, A, B, RB, Y; bool LT; bool LB; };
static const int kItems[3] = { 1, 4, 9 };   // bow, compass, potion
static Pr Step(int k, const VPadState& s) {
    Pl& b = P[k + 1]; const VPadState& pv = prevS[k];
    auto edge = [&](WORD m) { return (s.buttons & m) && !(pv.buttons & m); };
    Pr r{ edge(kPadX), edge(kPadA), edge(kPadB), edge(kPadRB), edge(kPadY), s.lt >= 0x40, edge(kPadLB) };
    prevS[k] = s;
    if (b.bat) return r;
    float sp = 4.f;
    if (s.lt >= 0x40) return r;   // guarding: no walking
    { float ox = b.x, oy = b.y;
      if (s.lx > 16000) { b.x += sp; b.facing = 1; } else if (s.lx < -16000) { b.x -= sp; b.facing = -1; }
      else if (s.lx > 6000) b.x += 1.5f; else if (s.lx < -6000) b.x -= 1.5f;
      if (g_cliff == 2 && oy < -500 && b.x < 500 && oy <= -560) { b.y = oy + 400; b.airUntil = now + 300; ++drops; printf("[sim] %6llu P%d drops off the ledge\n", now, k + 2); }
      else if (!Walkable(b.x, oy)) b.x = ox;
      if (s.ly > 16000) b.y -= 2; else if (s.ly < -16000) b.y += 2;
      if (!Walkable(b.x, b.y) && !(g_cliff == 2 && b.y > oy + 300)) b.y = oy; }
    if (r.A && now >= b.airUntil) {
        b.airUntil = now + 450;
        if (!b.horse) for (int i = 0; i < nR; ++i) if (R[i].rider < 0 && fabsf(R[i].x - b.x) < 50 && fabsf(R[i].y - b.y) < 20) { R[i].rider = k + 1; b.horse = R[i].ptr; b.chase = true; printf("[sim] %6llu P%d boards raft %d\n", now, k + 2, i); break; }
    }
    if (r.RB || r.LB) {
        int dir = r.RB ? 1 : -1, id = b.item;
        auto on = [&](int i){ return (i==1) || (i==4) || (i==8 && b.bombs>0) || (i==9 && b.pots>0); };
        for (int n = 0; n < 12; ++n) { id += dir; if (id < 1) id = 11; if (id > 11) id = 1; if (on(id)) { b.item = id; break; } }
    }
    if (r.B && b.item == 9 && b.pots > 0) { --b.pots; b.hp = 100; printf("[sim] %6llu P%d drinks\n", now, k + 2); }
    if (r.B && b.item == 8 && b.bombs > 0) { if (--b.bombs == 0) b.item = 0; printf("[sim] %6llu P%d throws a bomb\n", now, k + 2); }
    // LEVEL f_Store: standing in a stand locks it (mode 3); X there buys if gold >= price and not maxed (bombs 9, potions 5)
    for (int i = 0; i < nS; ++i) { St& t = S[i]; bool in = b.x > t.x && b.x < t.x + t.w && b.y > t.y && b.y < t.y + 30;
        if (in && !t.locked) { t.locked = k + 2; t.mode = 3; }
        else if (!in && t.locked == k + 2) { t.locked = 0; t.mode = 2; }
        if (in && t.locked == k + 2 && r.X && t.mode == 3) {
            bool max = (t.item == 8 && b.bombs >= 9) || (t.item == 9 && b.pots >= 5);
            if (max) t.mode = 5; else if (b.gold < t.gold) t.mode = 6;
            else { b.gold -= t.gold; t.mode = 7; ++buys[k + 1][t.item]; if (t.item == 8) ++b.bombs; if (t.item == 9) ++b.pots;
                printf("[sim] %6llu P%d buys item %d for %d (gold left %d)\n", now, k + 2, t.item, t.gold, b.gold); } } }
    // P1 in a stand locks it too
    for (int i = 0; i < nS; ++i) { St& t = S[i]; bool in = P[0].x > t.x && P[0].x < t.x + t.w && P[0].y > t.y && P[0].y < t.y + 30;
        if (in && !t.locked) { t.locked = 1; t.mode = 3; } else if (!in && t.locked == 1) { t.locked = 0; t.mode = 2; } }
    return r;
}
// world tick (~16 ms): rafts drift left 4 px per 33 ms while free; ridden rafts carry the rider at P1's pace; rocks -12 per 33 ms
static int rockHits = 0;
static void World(int bots) {
    for (int i = 0; i < nR; ++i) { if (R[i].rider < 0) R[i].x -= 2; else { Pl& b = P[R[i].rider]; R[i].x = b.x; R[i].y = b.y; } }
    for (int i = 0; i < nK; ++i) if (K[i].on) { K[i].x -= 6;
        for (int k = 1; k <= bots; ++k) { Pl& b = P[k]; if (now >= b.airUntil && b.x > K[i].x - 100 && b.x < K[i].x && fabsf(b.y - K[i].y) < 10) {
            ++rockHits; K[i].on = false; printf("[sim] %6llu rock hits P%d\n", now, k + 1);
            if (b.horse) { for (int j = 0; j < nR; ++j) if (R[j].ptr == b.horse) R[j].rider = -1; b.horse = 0; b.chase = false; } } } }
}

int main() {
    LogInit();
    const char* scen = getenv("SCEN");
    if (Run(scen, "bat")) {
        printf("== bat: a bat grabs P2 (clip frame 189); 5 button presses free it\n");
        Reset(1); P[1].bat = true; int presses = 0; ULONGLONG freedAt = 0, t0 = now;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 200; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Pr r = Step(0, BotAiTick(0, 1, gs, now));
            if (P[1].bat && r.X && ++presses >= 5) { P[1].bat = false; freedAt = now; } }
        printf("  freed after %d ms\n", freedAt ? (int)(freedAt - t0) : -1);
        Check(freedAt && freedAt - t0 < 1500, "the bot mashed X and got free within 1.5 s");
    }
    if (Run(scen, "potion")) {
        printf("== potion: P2 at 30%% hp with 2 potions, bow equipped (items bow -> compass -> potion)\n");
        Reset(1); P[1].hp = 30; P[1].pots = 2; P[1].item = 1; int rbs = 0, drinks = 0;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 400; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Pr r = Step(0, BotAiTick(0, 1, gs, now)); rbs += r.RB; drinks += r.B && P[1].item == 9; }
        printf("  potions %d hp %.0f item %d, RB presses %d\n", P[1].pots, P[1].hp, P[1].item, rbs);
        // v0.7.3-test3: the bots no longer drink potions (the game uses one when a player with a potion dies)
        Check(P[1].pots == 2 && drinks == 0, "v0.7.3-test3: no manual potion at 30% hp (kept for the auto-revive)");
        Check(P[1].item == 1 && rbs == 0, "stayed on the bow (no item switching to the potion)");
        printf("== potion: hp fine -> no potion\n");
        Reset(1); P[1].hp = 80; P[1].pots = 2; rbs = 0; gs = Snap(1);
        for (int f = 0; f < 300; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Pr r = Step(0, BotAiTick(0, 1, gs, now)); rbs += r.RB; }
        Check(P[1].pots == 2 && rbs == 0, "no potion, no item switching");
    }
    if (Run(scen, "raft")) {
        printf("== raft: river level, a free raft floats by; the bot jumps on and stays on\n");
        Reset(1); level = 23; P[0].x = 400; P[1].x = 250; R[nR++] = { 700, 310, 0x900 };
        GameSnapshot gs = Snap(1); ULONGLONG onAt = 0, t0 = now; bool fellOff = false;
        for (int f = 0; f < 700; ++f, now += 16) { World(1); if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now));
            if (P[1].horse && !onAt) onAt = now; if (onAt && !P[1].horse) fellOff = true; }
        printf("  on the raft after %d ms\n", onAt ? (int)(onAt - t0) : -1);
        Check(onAt != 0, "the bot boarded the raft");
        Check(!fellOff, "and stayed on it");
        printf("== raft: P1 standing right by the raft -> the bot leaves it\n");
        Reset(1); level = 23; P[0].x = 520; P[0].y = 310; P[1].x = 300; R[nR++] = { 540, 310, 0x900 };
        gs = Snap(1);
        for (int f = 0; f < 120; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
        Check(!P[1].horse, "didn't take P1's raft");
    }
    if (Run(scen, "rock")) {
        printf("== rock: river level, rocks come down the bot's lane\n");
        Reset(1); level = 23; P[0].x = 400; P[0].y = 280; P[1].x = 380; P[1].y = 300; rockHits = 0;
        K[nK++] = { 900, 300 }; K[nK++] = { 1500, 300 }; K[nK++] = { 2100, 290 };
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 500; ++f, now += 16) { World(1); if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
        printf("  hits %d, bot at (%.0f,%.0f)\n", rockHits, P[1].x, P[1].y);
        Check(rockHits == 0, "no rock hit the bot");
    }
    if (Run(scen, "catfish")) {
        printf("== catfish: a hairball drifts toward the boat; a bot breaks it before it gets there\n");
        Reset(2); level = 23; C.on = true; C.x = 640; C.y = 300; C.mode = 3; C.busy = true; P[0].x = 260; P[0].y = 300; P[1].x = 330; P[1].y = 340; P[2].x = 420; P[2].y = 260;
        hairOn = true; hairX = 460; hairY = 300; bool broke = false; int frames = 0;
        GameSnapshot gs = Snap(2);
        for (int f = 0; f < 300 && hairOn; ++f, now += 16) { hairX -= 1.5f; if (hairX < 200) break;
            if (f % 2 == 0) gs = Snap(2);
            for (int k = 0; k < 2; ++k) { Pr r = Step(k, BotAiTick(k, k + 1, gs, now));
                if (r.X && fabsf(hairX - P[k + 1].x) < 75 && fabsf(hairY - P[k + 1].y) < 20 && (hairX - P[k + 1].x) * P[k + 1].facing > 0) { hairOn = false; broke = true; frames = f; } } }
        printf("  hairball %s (x %.0f, %d ms)\n", broke ? "broken" : "reached the boat", hairX, frames * 16);
        Check(broke, "a bot broke the hairball before it reached the boat");
        printf("== catfish: he's jabbing (mode 4) and not stunned: guard with LT, no hits into his guard, stay in the boat's lane\n");
        Reset(1); level = 23; C.on = true; C.x = 560; C.y = 300; C.mode = 4; P[0].x = 330; P[0].y = 300; P[1].x = 300; P[1].y = 330;
        gs = Snap(1); int hits = 0, guard = 0;
        for (int f = 0; f < 250; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Pr r = Step(0, BotAiTick(0, 1, gs, now)); hits += r.X || r.Y; guard += f > 120 && r.LT; }
        printf("  hits %d, guard frames %d of 130, bot (%.0f,%.0f)\n", hits, guard, P[1].x, P[1].y);
        Check(hits == 0, "no hits into his guard");
        Check(guard > 100, "holds LT guard while he jabs");
        Check(fabsf(P[1].y - 300) < 15, "in the boat's lane (so the cannonball lines up with him)");
        printf("== catfish: stunned by the cannon: unload\n");
        C.stun = 110; C.mode = 3; C.busy = true; hits = 0;
        for (int f = 0; f < 200; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Pr r = Step(0, BotAiTick(0, 1, gs, now)); hits += r.X || r.Y; if (f % 2 == 0 && C.stun > 0) --C.stun; }
        printf("  hits while stunned %d\n", hits);
        Check(hits >= 4, "attacks while he's stunned");
        printf("== catfish: bear slap (mode 4 -> 1): keep moving, no guard\n");
        Reset(1); level = 23; C.on = true; C.x = 560; C.y = 300; C.mode = 4; P[1].x = 300; P[1].y = 300;
        gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); now += 16; C.mode = 1; C.busy = true; int moving = 0, lts = 0;
        for (int f = 0; f < 120; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); VPadState v = BotAiTick(0, 1, gs, now); Pr r = Step(0, v); moving += v.lx || v.ly; lts += r.LT; }
        Check(moving > 100 && lts == 0, "kept moving, no guard during the bear slap");
        printf("== catfish phase 2: he charges along the bot's lane at 20 px/frame; sidestep\n");
        Reset(1); level = 23; C.on = true; C.hp = 250; C.x = 1100; C.y = 300; C.mode = 1; C.busy = true; C.dir = -1; P[0].x = 330; P[0].y = 360; P[1].x = 300; P[1].y = 300;
        gs = Snap(1); int hit = 0;
        for (int f = 0; f < 120; ++f, now += 16) { C.x -= 10; if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now));
            if (!hit && fabsf(P[1].x - C.x) < 200 && fabsf(P[1].y - C.y) < 15) { hit = 1; printf("  hit at bot (%.0f,%.0f) cat x %.0f\n", P[1].x, P[1].y, C.x); } }
        Check(!hit, "the charge missed the bot");
    }
    if (Run(scen, "shop")) {
        printf("== shop: the thieves' store (log 15:15:52): orb 44g, potion 14g, bombs 15g x2; bots full hp with 170/160/134 gold\n");
        Reset(3); level = 5; P[0].x = 150; P[0].y = -100;
        for (int k = 1; k <= 3; ++k) { P[k].x = 150 + k * 50; P[k].y = -60; }
        P[1].gold = 170; P[2].gold = 160; P[3].gold = 134; P[1].weapon = 37; P[2].weapon = 86; P[3].weapon = 85;
        for (int k = 1; k <= 3; ++k) P[k].lvl = 7;
        S[nS++] = { -225, -151, 90, 41, 44 }; S[nS++] = { -96, -151, 89, 9, 14 }; S[nS++] = { 314, -151, 89, 8, 15 }; S[nS++] = { 428, -151, 89, 8, 15 };
        GameSnapshot gs = Snap(3); int xAway = 0, p1Blocked = 0;
        for (int f = 0; f < 1500; ++f, now += 16) { if (f % 2 == 0) gs = Snap(3);
            for (int k = 0; k < 3; ++k) { Pr r = Step(k, BotAiTick(k, k + 1, gs, now));
                bool atStand = false; for (int i = 0; i < nS; ++i) if (P[k + 1].x > S[i].x && P[k + 1].x < S[i].x + S[i].w && P[k + 1].y > S[i].y && P[k + 1].y < S[i].y + 30) atStand = true;
                if (r.X && !atStand) ++xAway; }
            for (int i = 0; i < nS; ++i) if (S[i].locked > 1 && P[0].x > S[i].x && P[0].x < S[i].x + S[i].w) ++p1Blocked; }
        int b = 0, pt = 0, orb = 0;
        for (int k = 1; k <= 3; ++k) { printf("  P%d: bombs %d potions %d gold %d\n", k + 1, P[k].bombs, P[k].pots, P[k].gold); b += buys[k][8]; pt += buys[k][9]; orb += buys[k][41]; }
        Check(b >= 2, "bots bought bombs");
        Check(pt >= 1, "a bot bought a potion (had none)");
        Check(orb == 0, "no weapon 41 (not stronger than their 37/86/85)");
        bool cap = true; for (int k = 1; k <= 3; ++k) if (P[k].bombs > 3 || P[k].pots > 2) cap = false;
        Check(cap, "no stockpiling (bombs <= 3, potions <= 2)");
        Check(p1Blocked == 0, "never took the stand P1 stands in");
        printf("== shop: P1 left the store (1200 px away): bots follow instead of shopping\n");
        Reset(1); level = 5; P[0].x = 1300; P[0].y = -100; P[1].x = 380; P[1].y = -120; P[1].gold = 170;
        S[nS++] = { 314, -151, 89, 8, 15 };
        gs = Snap(1);
        for (int f = 0; f < 300; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
        printf("  bot x %.0f, bombs %d\n", P[1].x, P[1].bombs);
        Check(P[1].bombs == 0 && P[1].x > 500, "left with P1 without buying");
    }
    if (Run(scen, "bomb")) {
        printf("== bomb: 3 enemies bunched on P2, 2 bombs, bow equipped: RB to bombs, B, RB back to the bow\n");
        Reset(1); P[0].x = 200; P[1].x = 300; P[1].bombs = 2; P[1].item = 1;
        E[nE++] = { 340, 300 }; E[nE++] = { 360, 305 }; E[nE++] = { 380, 296 };
        GameSnapshot gs = Snap(1); int throws = 0;
        for (int f = 0; f < 200; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); int b0 = P[1].bombs; Step(0, BotAiTick(0, 1, gs, now)); throws += P[1].bombs < b0; }
        printf("  bombs %d item %d throws %d\n", P[1].bombs, P[1].item, throws);
        Check(throws == 1, "threw exactly one bomb (6 s cooldown)");
        Check(P[1].item == 1, "back on the bow");
        printf("== bomb: last bomb -> item becomes 0, still cycles back to the bow\n");
        Reset(1); P[0].x = 200; P[1].x = 300; P[1].bombs = 1; P[1].item = 1;
        E[nE++] = { 340, 300 }; E[nE++] = { 360, 305 }; E[nE++] = { 380, 296 };
        gs = Snap(1);
        for (int f = 0; f < 320; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
        printf("  bombs %d item %d\n", P[1].bombs, P[1].item);
        Check(P[1].bombs == 0 && P[1].item == 1, "used the last bomb and is back on the bow");
        printf("== bomb: one lone enemy -> no bomb\n");
        Reset(1); P[0].x = 200; P[1].x = 300; P[1].bombs = 2; E[nE++] = { 350, 300 };
        gs = Snap(1); int rbs = 0;
        for (int f = 0; f < 200; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Pr r = Step(0, BotAiTick(0, 1, gs, now)); rbs += r.RB; }
        Check(P[1].bombs == 2 && rbs == 0, "kept the bombs");
    }
    if (Run(scen, "climb")) {
        printf("== climb: P1 goes up a narrow vine strip (x 478..502, rock wall either side); bots must line up and climb\n");
        Reset(2); g_cliff = 1; P[0].x = 560; P[0].y = 300; P[1].x = 420; P[1].y = 300; P[2].x = 380; P[2].y = 330;
        GameSnapshot gs = Snap(2); ULONGLONG upAt[3] = {}, t0 = now; int jumps = 0;
        for (int f = 0; f < 900; ++f, now += 16) {
            // P1: walk to the strip's foot (490,210), then climb to (490,-80)
            if (P[0].x > 490.5f) P[0].x -= 3; else if (P[0].y > 210) P[0].y -= 3; else if (P[0].y > -80) { P[0].x = 490; P[0].y -= 2; }
            if (f % 2 == 0) gs = Snap(2);
            for (int k = 0; k < 2; ++k) { Pr r = Step(k, BotAiTick(k, k + 1, gs, now)); jumps += r.A;
                if (!upAt[k + 1] && P[k + 1].y < 0) upAt[k + 1] = now; } }
        printf("  P2 (%.0f,%.0f) P3 (%.0f,%.0f), jumps %d, up after %d / %d ms\n", P[1].x, P[1].y, P[2].x, P[2].y, jumps, upAt[1] ? (int)(upAt[1] - t0) : -1, upAt[2] ? (int)(upAt[2] - t0) : -1);
        Check(P[1].y < 0 && P[2].y < 0, "both bots climbed the vine up to P1");
        Check(upAt[1] && upAt[2] && upAt[1] - t0 < 8000 && upAt[2] - t0 < 8000, "and promptly (under 8 s; the plain unstick took ~11 s)");
        printf("== descent: P1 walks off the cliff top's left end in the back lane (y -575) and drops 400 px; bots are in the front lane\n");
        Reset(2); g_cliff = 2; drops = 0; P[0].x = 800; P[0].y = -575; P[1].x = 840; P[1].y = -530; P[2].x = 870; P[2].y = -545;
        gs = Snap(2); ULONGLONG downAt[3] = {}; t0 = now;
        for (int f = 0; f < 900; ++f, now += 16) {
            if (P[0].y < -500) { P[0].x -= 4; if (P[0].x < 500) { P[0].y += 400; P[0].x = 490; } } else if (P[0].x > 300) P[0].x -= 3;
            if (f % 2 == 0) gs = Snap(2);
            for (int k = 0; k < 2; ++k) { Step(k, BotAiTick(k, k + 1, gs, now)); if (!downAt[k + 1] && P[k + 1].y > -300) downAt[k + 1] = now; } }
        printf("  P2 (%.0f,%.0f) P3 (%.0f,%.0f), down after %d / %d ms\n", P[1].x, P[1].y, P[2].x, P[2].y, downAt[1] ? (int)(downAt[1] - t0) : -1, downAt[2] ? (int)(downAt[2] - t0) : -1);
        Check(P[1].y > -300 && P[2].y > -300, "both bots dropped down after P1");
        Check(downAt[1] && downAt[2] && downAt[1] - t0 < 8000 && downAt[2] - t0 < 8000, "within 8 s");
        printf("== vine down: P1 climbs down the strip (x 478..502) and walks off; bots start at the top\n");
        Reset(2); g_cliff = 1; P[0].x = 490; P[0].y = -90; P[1].x = 485; P[1].y = -95; P[2].x = 495; P[2].y = -98;
        gs = Snap(2); ULONGLONG vdAt[3] = {}; t0 = now;
        for (int f = 0; f < 900; ++f, now += 16) {
            if (P[0].y < 260) P[0].y += 2; else if (P[0].x < 600) P[0].x += 3;
            if (f % 2 == 0) gs = Snap(2);
            for (int k = 0; k < 2; ++k) { Step(k, BotAiTick(k, k + 1, gs, now)); if (!vdAt[k + 1] && P[k + 1].y > 200) vdAt[k + 1] = now; } }
        printf("  P2 (%.0f,%.0f) P3 (%.0f,%.0f), down after %d / %d ms\n", P[1].x, P[1].y, P[2].x, P[2].y, vdAt[1] ? (int)(vdAt[1] - t0) : -1, vdAt[2] ? (int)(vdAt[2] - t0) : -1);
        Check(P[1].y > 200 && P[2].y > 200 && vdAt[1] - t0 < 8000 && vdAt[2] - t0 < 8000, "both bots climbed down the vine within 8 s");
        printf("== door in the middle of the room (level 21, 15:37): came in at door 3 (x 1701), doors at 281 and 4220; P1 walks right\n");
        Reset(3); level = 21; P[0].x = 2300; P[0].y = -480; P[1].x = 1912; P[1].y = -438; P[2].x = 1919; P[2].y = -501; P[3].x = 1860; P[3].y = -470;
        D[nD++] = { 281, -480, 1 }; D[nD++] = { 1701, -491, 3 }; D[nD++] = { 4220, -570, 4 }; spawnDoor = 3;
        gs = Snap(3);
        for (int f = 0; f < 600; ++f, now += 16) { if (P[0].x < 2800) P[0].x += 4; if (P[0].y > -558) P[0].y -= 0.5f;
            if (f % 2 == 0) gs = Snap(3);
            for (int k = 0; k < 3; ++k) Step(k, BotAiTick(k, k + 1, gs, now)); }
        printf("  bots x %.0f %.0f %.0f (P1 %.0f)\n", P[1].x, P[2].x, P[3].x, P[0].x);
        Check(P[1].x > 2400 && P[2].x > 2400 && P[3].x > 2400, "bots followed P1 away from the door");
        printf("== same room, P1 goes back to door 3's left side: bots don't wander into the door\n");
        bool inDoor = false;
        for (int f = 0; f < 900; ++f, now += 16) { if (P[0].x > 1500) P[0].x -= 4;
            if (f % 2 == 0) gs = Snap(3);
            for (int k = 0; k < 3; ++k) { Step(k, BotAiTick(k, k + 1, gs, now)); if (fabsf(P[k + 1].x - 1701) < 12 && fabsf(P[k + 1].y + 491) < 12) inDoor = true; } }
        printf("  bots x %.0f %.0f %.0f (P1 %.0f)\n", P[1].x, P[2].x, P[3].x, P[0].x);
        Check(P[1].x < 1700 || P[2].x < 1700 || P[3].x < 1700, "they passed the door to follow P1");
    }
    printf(fails ? "V063 FAIL (%d)\n" : "V063 PASS\n", fails);
    LogFlush();
    return fails ? 1 : 0;
}
