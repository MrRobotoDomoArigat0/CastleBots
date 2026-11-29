// Wine test for the v0.6.1 behaviours: level-up stat screen driver, boss chest, princess brawl, camera-pan hold.
// SCEN=name or all.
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

struct Pl { float x, y, hp = 100, hpMax = 100, mp = 100; bool alive = true, buried = false; int facing = 1, gold = 0, potions = 0, equipped = 0, revY = 0, num = 0;
            ULONGLONG airUntil = 0; int pinStep = 0, lastDir = 0; bool bow = false; };
struct En { float x, y, hp, hitX = 0, hitW = 0, zoneY = 0, zoneH = 0; bool alive = true, boss = false, objCheck = false, punching = false; int facing = -1; float vx = 0; };
struct Ob { float x, y; int kind; float hp; int hitsBy[4] = {}; };
struct Pk { float x, y; int kind; bool there = true; };

static Pl P[4]; static En E[16]; static int nE; static Ob O[8]; static int nO; static Pk K[4]; static int nK;
static bool storeOn; static float stX, stY, stW; static int stItem, stGold, stLocked, stMode;
static int nSeg; static GsSeg Sg[4];
static ULONGLONG now; static VPadState prevS[3];
static int fails = 0;
static void Check(bool ok, const char* what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }

static void Reset(int bots) {
    for (int i = 0; i < 4; ++i) { P[i] = Pl(); P[i].num = i + 1; P[i].x = 300 + i * 60; P[i].y = 300; }
    nE = nO = nK = 0; storeOn = false; nSeg = 0;
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = k < bots; g_BotConfig.status[k].gamePad = k + 1; BotAiReset(k); prevS[k] = VPadState(); }
    BotAiTestNoEntryGrace(true);
}
static GameSnapshot Snap(int bots) {
    GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = true; gs.entrySeq = 1;
    gs.gameX = -(P[0].x - 424); gs.screenW = 848;
    gs.edgesKnown = true; gs.edgeL = -gs.gameX + 40; gs.edgeR = -gs.gameX + 848 - 40;
    for (int i = 0; i <= bots; ++i) { auto& p = gs.players[i]; const Pl& s = P[i];
        p.present = true; p.alive = s.alive; p.health = s.alive ? s.hp : 0; p.healthMax = s.hpMax; p.magic = s.mp; p.magicMax = 100; p.num = s.num; p.port = i + 1;
        p.x = s.x; p.y = s.y; p.bodyY = now < s.airUntil ? -60 : 0; p.facing = s.facing; p.level = 5; p.weapon = 1; p.human = true; p.buried = s.buried;
        p.gold = s.gold; p.potions = s.potions; p.equipped = s.equipped; p.bow = s.bow; p.airSpin = 0; }
    for (int i = 0; i < nE; ++i) if (E[i].alive) { auto& t = gs.enemies[gs.enemyCount++]; const En& e = E[i];
        t.x = e.x; t.y = e.y; t.health = e.hp; t.healthMax = e.boss ? 1000 : 40; t.boss = e.boss; t.facing = e.facing; t.punching = e.punching;
        t.hitX = e.hitW > 0 ? e.hitX : e.x; t.hitW = e.hitW > 0 ? e.hitW : 20; t.objCheck = e.objCheck; t.zoneY = e.zoneY; t.zoneH = e.zoneH; t.grab = !e.boss;
        float sx = e.x + gs.gameX; t.onScreen = sx > -100 && sx < 948; if (t.onScreen) ++gs.enemiesOnScreen; }
    for (int i = 0; i < nO; ++i) if (O[i].hp > 0) { auto& t = gs.breakables[gs.breakableCount++]; t.x = O[i].x; t.y = O[i].y; t.kind = O[i].kind; t.health = O[i].hp;
        t.hitX = O[i].x; t.hitW = 20; t.w = 20; t.onScreen = true; ++gs.breakablesOnScreen; }
    for (int i = 0; i < nK; ++i) if (K[i].there) { auto& t = gs.pickups[gs.pickupCount++]; t.x = K[i].x; t.y = K[i].y; t.kind = K[i].kind; t.onScreen = true; }
    gs.segCount = nSeg; for (int i = 0; i < nSeg; ++i) gs.segs[i] = Sg[i];
    if (storeOn) { auto& S = gs.stores[gs.storeCount++]; S.x = stX; S.y = stY; S.w = stW; S.item = stItem; S.gold = stGold; S.mode = stMode; S.locked = stLocked; S.num = 1; }
    return gs;
}
// one frame of physics for bot slot k (player index k+1); returns presses
struct Pr { bool X, Y, A, B, RB; bool lt; };
static Pr Step(int k, const VPadState& s) {
    Pl& b = P[k + 1]; const VPadState& pv = prevS[k];
    Pr r{ (s.buttons & kPadX) && !(pv.buttons & kPadX), (s.buttons & kPadY) && !(pv.buttons & kPadY), (s.buttons & kPadA) && !(pv.buttons & kPadA),
          (s.buttons & kPadB) && !(pv.buttons & kPadB), (s.buttons & kPadRB) && !(pv.buttons & kPadRB), s.lt > 128 };
    prevS[k] = s;
    if (!b.alive) return r;
    if (b.buried) {                                   // frames 30..37 advance only on alternating R,L,R,L...
        int dir = s.lx > 16000 ? 1 : (s.lx < -16000 ? -1 : 0);
        int want = (b.pinStep % 2 == 0) ? 1 : -1;
        if (dir == want && dir != b.lastDir) { if (++b.pinStep >= 8) { b.buried = false; printf("[sim] %6llu P%d unburied\n", now, b.num); } }
        b.lastDir = dir; return r;
    }
    if (r.lt) return r;
    if (s.lx > 16000) { b.x += 4; b.facing = 1; } else if (s.lx < -16000) { b.x -= 4; b.facing = -1; }
    if (s.ly > 16000) b.y -= 2; else if (s.ly < -16000) b.y += 2;
    if (r.A && now >= b.airUntil) b.airUntil = now + 500;
    return r;
}
static bool Run(const char* want, const char* name) { return !want || !strcmp(want, "all") || !strcmp(want, name); }

// ---- stat screen simulation (MAP f_StatScreen): edge-triggered buttons, the snapshot lags ~100 ms
struct StatSim { int pos = 1, points = 0, st[4] = {}; bool ays = false, ready = false; int port = 2, playerNum = 2; WORD prevB = 0; int prevLy = 0, prevLx = 0; int presses = 0, afterReady = 0; };
static GameSnapshot StatSnap(const StatSim& S, bool inLevel = false) {
    GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = inLevel; gs.inLobby = false;
    gs.stat.active = !S.ready; gs.stat.ready = S.ready; gs.stat.pos = S.pos; gs.stat.points = S.points; gs.stat.port = S.port; gs.stat.playerNum = S.playerNum;
    gs.stat.areYouSure = S.ays; for (int i = 0; i < 4; ++i) gs.stat.stat[i] = S.st[i];
    return gs;
}
static void StatFeed(StatSim& S, const VPadState& s) {
    WORD b = s.buttons; int ly = s.ly > 16000 ? 1 : (s.ly < -16000 ? -1 : 0), lx = s.lx > 16000 ? 1 : (s.lx < -16000 ? -1 : 0);
    bool up = ((b & kPadUp) && !(S.prevB & kPadUp)) || (ly == 1 && S.prevLy != 1);
    bool dn = ((b & kPadDown) && !(S.prevB & kPadDown)) || (ly == -1 && S.prevLy != -1);
    bool rt = ((b & kPadRight) && !(S.prevB & kPadRight)) || (lx == 1 && S.prevLx != 1);
    bool a = (b & kPadA) && !(S.prevB & kPadA);
    // the game reads the d-pad and the stick as the same "button": one press even if both are held
    if (up || dn || rt || a) { if (S.ready) ++S.afterReady; ++S.presses; }
    if (!S.ready) {
        if (up) S.pos = S.pos == 1 ? 4 : S.pos - 1;
        else if (dn) S.pos = S.pos == 4 ? 1 : S.pos + 1;
        else if (rt) { if (S.points > 0 && S.st[S.pos - 1] < 25) { ++S.st[S.pos - 1]; --S.points; } }
        else if (a) { if (S.points == 0 || S.ays) S.ready = true; else S.ays = true; }
    }
    S.prevB = b; S.prevLy = ly; S.prevLx = lx;
}
static bool RunStat(StatSim& S, int ms, int slot = 0, bool inLevel = false, int* inputs = nullptr) {
    GameSnapshot gs = StatSnap(S, inLevel);
    for (int t = 0; t < ms && !S.ready; t += 16, now += 16) {
        if (t % 96 == 0) gs = StatSnap(S, inLevel);          // ~10 snapshots a second
        else gs.tick = gs.tick;                                 // stale between reads, like the real reader
        VPadState s; bool drv = BotsTestStatDrive(slot, gs, now, s);
        if (!drv) s = VPadState();
        if (inputs && (s.buttons || s.lx || s.ly)) ++*inputs;
        StatFeed(S, s);
    }
    return S.ready;
}

int main2();
int main() {
    LogInit();
    const char* scen = getenv("SCEN");
    // ------------------------------------------------------------ stat screen
    if (Run(scen, "stat")) {
        printf("== stat: P2's level-up screen, 5 points, stats Str 3 Mag 1 Def 2 Agi 2; row 1\n");
        g_BotConfig.slot[0].enabled = true; g_BotConfig.status[0].gamePad = 1;      // port 2
        StatSim S; S.points = 5; S.st[0] = 3; S.st[1] = 1; S.st[2] = 2; S.st[3] = 2; now = 1000000;
        bool ok = RunStat(S, 20000);
        Check(ok, "screen accepted (statscreen_ready)");
        Check(S.points == 0, "all points spent");
        Check(S.st[0] == 4 && S.st[1] == 3 && S.st[2] == 3 && S.st[3] == 3, "balanced: lowest first, ties Str>Mag>Def>Agi (4/3/3/3)");
        printf("  (final %d/%d/%d/%d, %d presses, %d after ready)\n", S.st[0], S.st[1], S.st[2], S.st[3], S.presses, S.afterReady);
        // once ready, the bot leaves the pad alone
        int after = 0; for (int t = 0; t < 2000; t += 16, now += 16) { GameSnapshot gs = StatSnap(S); VPadState s; if (BotsTestStatDrive(0, gs, now, s) && (s.buttons || s.lx || s.ly)) ++after; }
        Check(after == 0, "no input after the screen is done");

        printf("== stat: P1's screen (port 1) is up: the bot must not touch it\n");
        StatSim H; H.port = 1; H.playerNum = 1; H.points = 3; now = 2000000; int inputs = 0;
        RunStat(H, 5000, 0, false, &inputs);
        Check(inputs == 0 && H.points == 3 && !H.ays, "no presses on someone else's stat screen");

        printf("== stat: the same data while in a level (not the stat screen): no presses\n");
        StatSim L; L.points = 3; now = 3000000; inputs = 0;
        RunStat(L, 4000, 0, true, &inputs);
        Check(inputs == 0, "no presses in a level");

        printf("== stat: all stats at 25 with points left: A, then A again at 'are you sure'\n");
        StatSim M; M.points = 2; for (int i = 0; i < 4; ++i) M.st[i] = 25; now = 4000000;
        ok = RunStat(M, 8000);
        Check(ok && M.points == 2 && M.ays, "accepted through 'are you sure'");

        printf("== stat: row 4 start, 1 point, Agility lowest -> no moves, one RIGHT then A\n");
        StatSim R; R.pos = 4; R.points = 1; R.st[0] = 5; R.st[1] = 5; R.st[2] = 5; R.st[3] = 2; now = 5000000;
        ok = RunStat(R, 8000);
        Check(ok && R.st[3] == 3 && R.presses == 2, "exactly RIGHT + A");
        printf("  (%d presses)\n", R.presses);

        printf("== stat: row 1 start, Agility lowest -> goes UP once (wraps) rather than down three times\n");
        StatSim W; W.pos = 1; W.points = 1; W.st[0] = 5; W.st[1] = 5; W.st[2] = 5; W.st[3] = 2; now = 6000000;
        ok = RunStat(W, 8000);
        Check(ok && W.st[3] == 3 && W.presses == 3, "UP, RIGHT, A");
        printf("  (%d presses)\n", W.presses);
    }
    return main2();
}

int main2() {
    const char* scen = getenv("SCEN");
    // ------------------------------------------------------------ boss chest
    if (Run(scen, "chest")) {
        printf("== chest: boss dead, giant chest (12 hp for the test, one hit per 250 ms) at x 700; 3 bots attack until it bursts\n");
        Reset(3); P[0].x = 500; P[1].x = 400; P[2].x = 450; P[3].x = 550;
        nO = 1; O[0] = Ob{ 700, 300, 5, 12 };   // 12 hp here so there is time to see the spread
        ULONGLONG t0 = now = 7000000, burstAt = 0, hitCd = 0; int sides[2] = {}, hitters[4] = {};
        for (int f = 0; f < 60 * 15 && !burstAt; ++f, now += 16) {
            GameSnapshot gs = Snap(3);
            for (int k = 0; k < 3; ++k) {
                VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s); Pl& b = P[k + 1];
                if (getenv("DBG") && k == 1 && f % 15 == 0) printf("[dbg] %d P3 (%.0f,%.0f) f%d lx %d ly %d b %x\n", f, b.x, b.y, b.facing, s.lx, s.ly, s.buttons);
                if ((r.X || r.Y) && fabsf(b.x - 700) < 20 + 80 && fabsf(b.y - 300) < 16 && (700 - b.x) * b.facing > 0 && now >= hitCd) {
                    hitCd = now + 250; ++hitters[k + 1];
                    if (--O[0].hp <= 0) burstAt = now - t0;
                }
            }
        }
        for (int k = 1; k <= 3; ++k) { if (P[k].x < 700) ++sides[0]; else ++sides[1]; }
        Check(burstAt > 0, "the chest bursts");
        Check(burstAt > 0 && burstAt < 10000, "within 10 s");
        printf("  (burst after %llu ms; hits by P2 %d P3 %d P4 %d; bots left/right of it %d/%d)\n", burstAt, hitters[1], hitters[2], hitters[3], sides[0], sides[1]);
        Check(sides[0] > 0 && sides[1] > 0, "bots spread to both sides");
    }
    // ------------------------------------------------------------ brawl
    if (Run(scen, "brawl")) {
        printf("== brawl: vs_fight on; P1 + 3 bots; bots spread their targets, KO'd bots go quiet, the winner walks to the princess\n");
        Reset(3); P[0].x = 500; P[1].x = 380; P[2].x = 620; P[3].x = 700; P[3].y = 330;
        int onP1 = 0, onBot = 0, deadInput = 0, attacksOn[4] = {}; float prX = 850, prY = 280;
        now = 8000000;
        auto snap = [&]() { GameSnapshot gs = Snap(3); gs.vsFight = true; gs.princessKnown = true; gs.princessX = prX; gs.princessY = prY;
                            for (int i = 0; i < 4; ++i) gs.players[i].hudActive = true; return gs; };
        for (int f = 0; f < 60 * 6; ++f, now += 16) {
            GameSnapshot gs = snap();
            for (int k = 0; k < 3; ++k) {
                VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s); Pl& b = P[k + 1];
                if (!b.alive) continue;
                if (r.X || r.Y) {                       // who is it swinging at?
                    int best = -1; float bd = 90;
                    for (int i = 0; i < 4; ++i) if (i != k + 1 && P[i].alive) { float d = fabsf(P[i].x - b.x); if (fabsf(P[i].y - b.y) < 25 && d < bd) { bd = d; best = i; } }
                    if (best >= 0) { ++attacksOn[best]; if (best == 0) ++onP1; else ++onBot; }
                }
            }
        }
        printf("  (swings at P1 %d, P2 %d, P3 %d, P4 %d)\n", attacksOn[0], attacksOn[1], attacksOn[2], attacksOn[3]);
        Check(onP1 + onBot > 10, "bots fight during the brawl");
        Check(onBot > 0, "bots fight each other too (not only P1)");
        Check(onP1 < (onP1 + onBot) * 3 / 4, "not everyone piles on P1");
        // KO: P1 and P2 are out; P4 out -> P3 wins
        P[0].alive = false; P[0].hp = 0; P[1].alive = false; P[1].hp = 0; P[3].alive = false; P[3].hp = 0;
        ULONGLONG kissAt = 0, t0 = now; int reviveTries = 0;
        for (int f = 0; f < 60 * 10 && !kissAt; ++f, now += 16) {
            GameSnapshot gs = snap();
            for (int k = 0; k < 3; ++k) {
                VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s); Pl& b = P[k + 1];
                if (!b.alive && (s.buttons || s.lx || s.ly || s.lt || s.rt)) ++deadInput;
                if (b.alive && r.Y) ++reviveTries;
                if (b.alive && fabsf(b.x - prX) < 40 && fabsf(b.y - prY) < 10 && now >= b.airUntil) kissAt = now - t0;
            }
        }
        Check(deadInput == 0, "KO'd bots send no input");
        Check(reviveTries == 0, "no revive attempts in the brawl");
        Check(kissAt > 0, "the winner reaches the princess (|dx| < 40, |dy| < 10)");
        printf("  (kiss after %llu ms; P3 at %.0f,%.0f)\n", kissAt, P[2].x, P[2].y);
        // brawl over: teammates again (P1 alive, no enemies): nobody swings at P1
        Reset(3); P[0].x = 500; P[1].x = 470; P[2].x = 530; P[3].x = 560;
        int swingsNearP1 = 0;
        for (int f = 0; f < 60 * 3; ++f, now += 16) {
            GameSnapshot gs = Snap(3);
            for (int k = 0; k < 3; ++k) { VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s); if ((r.X) && fabsf(P[k + 1].x - P[0].x) < 80) ++swingsNearP1; }
        }
        Check(swingsNearP1 == 0, "after the brawl: back to teammates (no swings at P1)");
    }
    // ------------------------------------------------------------ camera pan
    if (Run(scen, "pan")) {
        printf("== pan: P1 walks off past the screen edge during a camera pan; the bot holds still (no stuck jumps, no pin guess)\n");
        Reset(1); P[0].x = 900; P[1].x = 300;
        int moves = 0, jumps = 0; now = 9000000;
        for (int f = 0; f < 60 * 4; ++f, now += 16) {
            GameSnapshot gs = Snap(1); gs.edgeL = 100; gs.edgeR = 700; gs.gameX = -0;
            VPadState s = BotAiTick(0, 1, gs, now); Pr r = Step(0, s);
            if (s.lx || s.ly) ++moves; if (r.A) ++jumps;
        }
        Check(moves == 0 && jumps == 0, "no walking or jumping while P1 is outside the edges");
        printf("  (moves %d, jumps %d)\n", moves, jumps);
    }
    LogFlush();
    printf(fails ? "V061 FAIL (%d)\n" : "V061 PASS\n", fails);
    return fails ? 1 : 0;
}
namespace castlebots {
long GameHumanAPresses() { return 0; }
void VPadSetConnected(int, bool) {}
void VPadSetState(int, const VPadState&) {}
int VPadIndexForSlot(int slot) { return slot + 1; }
int VPadSlotForIndex(int i) { return i - 1; }
bool XInputRealState(int, VPadState& o) { o = VPadState(); return false; }
bool GamePadSampled(int, unsigned short& b, unsigned char& st, bool& conn, bool& bot, bool& kb) { b = 0; st = 0; conn = false; bot = false; kb = false; return false; }
int GamePadForXInputIndex(int i) { return i; } }
