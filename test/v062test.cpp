// Wine test for the v0.6.2 layer (DESIGN 22.e-22.h): small chests, deer chase jumps, mounts, animal orbs, sprint, magic.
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

struct Pl { float x, y; bool alive = true; int facing = 1, num = 0, level = 5; ULONGLONG airUntil = 0; DWORD horse = 0; bool pet = false, dashing = false; int magicPow = 0, punchPow = 0; float mp = 100; };
static Pl P[4];
struct Mt { float x, y; DWORD ptr; int rider = -1; };
static Mt M[4]; static int nM;
struct An { float x, y; int owner = -1; };
static An A_[4]; static int nA;
struct Ob { float x, y; int kind; float hp; };
static Ob O[4]; static int nO;
struct En { float x, y, hp; bool boss = false, beefy = false; };
static En E[4]; static int nE;
static bool autoRun = false; static GsLog LG[3];
static bool wallOn = false;   // v0.6.3 ledge: x 150..450 is blocked below y 130 (a cliff face)
static bool Blocked(float x, float y) { return wallOn && x >= 150 && x <= 450 && y > 130; }
static ULONGLONG now; static VPadState prevS[3]; static int g_seq = 1;
static int fails = 0;
static void Check(bool ok, const char* what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
static bool Run(const char* want, const char* name) { return !want || !strcmp(want, "all") || !strcmp(want, name); }

static void Reset(int bots) {
    ++g_seq;   // a fresh room each scenario (P1's path is per room)
    for (int i = 0; i < 4; ++i) { P[i] = Pl(); P[i].num = i + 1; P[i].x = 300 + i * 60; P[i].y = 300; }
    nM = nA = nO = nE = 0; autoRun = false; wallOn = false; for (auto& l : LG) l = GsLog();
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = k < bots; g_BotConfig.status[k].gamePad = k + 1; BotAiReset(k); prevS[k] = VPadState(); }
    BotAiTestNoEntryGrace(true);
}
static GameSnapshot Snap(int bots) {
    GameSnapshot gs; gs.tick = (DWORD)now; gs.inLevel = true; gs.entrySeq = g_seq; gs.level = autoRun ? 22 : 4;
    gs.gameX = -(P[0].x - 424); gs.screenW = 848;
    gs.edgesKnown = true; gs.edgeL = -gs.gameX + 40; gs.edgeR = -gs.gameX + 848 - 40;
    for (int i = 0; i <= bots; ++i) { auto& p = gs.players[i]; const Pl& s = P[i];
        p.present = true; p.alive = s.alive; p.health = 100; p.healthMax = 100; p.magic = s.mp; p.magicMax = 100; p.num = s.num; p.port = i + 1;
        p.x = s.x; p.y = s.y; p.bodyY = now < s.airUntil ? -60 : 0; p.jumping = now < s.airUntil; p.facing = s.facing; p.level = s.level; p.weapon = 1; p.human = true;
        p.horsePtr = s.horse; p.horseType = s.horse ? (autoRun ? 3 : 2) : 0; p.hasPet = s.pet; p.dashing = s.dashing; p.magicPow = s.magicPow; p.punchPow = s.punchPow; p.airSpin = 0; }
    gs.autoRun = autoRun;
    for (int i = 0; i < nM; ++i) { auto& m = gs.mounts[gs.mountCount++]; m.ptr = M[i].ptr; m.x = M[i].x; m.y = M[i].y; m.h = 44; m.type = 2; m.ridden = M[i].rider >= 0; m.onScreen = true; }
    for (int i = 0; i < nA; ++i) if (A_[i].owner < 0) { auto& a = gs.animals[gs.animalCount++]; a.x = A_[i].x; a.y = A_[i].y; a.type = 3; a.unlock = true; a.onScreen = true; }
    for (int i = 0; i < 3; ++i) gs.logs[i] = LG[i];
    for (int i = 0; i < nO; ++i) if (O[i].hp > 0) { auto& t = gs.breakables[gs.breakableCount++]; t.x = O[i].x; t.y = O[i].y; t.kind = O[i].kind; t.health = O[i].hp; t.healthMax = 3;
        t.hitX = O[i].x; t.hitW = 20; t.w = 20; t.onScreen = true; ++gs.breakablesOnScreen; }
    for (int i = 0; i < nE; ++i) if (E[i].hp > 0) { auto& t = gs.enemies[gs.enemyCount++]; t.x = E[i].x; t.y = E[i].y; t.health = E[i].hp; t.healthMax = E[i].boss ? 1000 : 40;
        t.boss = E[i].boss; t.beefy = E[i].beefy; t.hitX = E[i].x; t.hitW = E[i].boss ? 50 : 20; t.facing = -1; t.onScreen = true; ++gs.enemiesOnScreen; }
    return gs;
}
struct Pr { bool X, Y, A, B, RT; };
static Pr Step(int k, const VPadState& s) {
    Pl& b = P[k + 1]; const VPadState& pv = prevS[k];
    Pr r{ (s.buttons & kPadX) && !(pv.buttons & kPadX), (s.buttons & kPadY) && !(pv.buttons & kPadY), (s.buttons & kPadA) && !(pv.buttons & kPadA),
          (s.buttons & kPadB) && !(pv.buttons & kPadB), s.rt > 128 && pv.rt <= 128 };
    prevS[k] = s;
    if (!autoRun) {
        float sp = b.horse ? 6.f : 4.f;
        float nx = b.x, ny = b.y;
        if (s.lx > 16000) { nx += sp; b.facing = 1; } else if (s.lx < -16000) { nx -= sp; b.facing = -1; }
        if (s.ly > 16000) ny -= 2; else if (s.ly < -16000) ny += 2;
        if (!Blocked(nx, b.y)) b.x = nx;
        if (!Blocked(b.x, ny)) b.y = ny;
    } else { if (s.lx > 16000) b.x += 3; else if (s.lx < -16000) b.x -= 3; if (s.ly > 16000) b.y -= 2; else if (s.ly < -16000) b.y += 2; }
    if (r.A) {
        if (b.horse && !autoRun) { for (int i = 0; i < nM; ++i) if (M[i].ptr == b.horse) { M[i].rider = -1; M[i].x = b.x; M[i].y = b.y; } b.horse = 0; }   // dismount
        else if (now >= b.airUntil) {
            b.airUntil = now + 450;
            if (!b.horse && !autoRun) for (int i = 0; i < nM; ++i) if (M[i].rider < 0 && fabsf(M[i].x - b.x) < 50 && fabsf(M[i].y - b.y) < 20) { M[i].rider = k + 1; b.horse = M[i].ptr; break; }
        }
    }
    if (b.horse && !autoRun) for (int i = 0; i < nM; ++i) if (M[i].ptr == b.horse) { M[i].x = b.x; M[i].y = b.y; }
    if (r.X || r.Y) for (int i = 0; i < nO; ++i) if (O[i].hp > 0 && fabsf(O[i].x - b.x) < 75 && fabsf(O[i].y - b.y) < 20) O[i].hp -= 1;
    return r;
}
// animal orbs: the closest player within |dx|<50,|dy|<20 takes it
static void Orbs(int bots) {
    for (int i = 0; i < nA; ++i) { if (A_[i].owner >= 0) continue; int best = -1; float bd = 1e9f;
        for (int k = 0; k <= bots; ++k) { float dx = fabsf(P[k].x - A_[i].x), dy = fabsf(P[k].y - A_[i].y);
            if (dx < 50 && dy < 20 && !P[k].pet && dx + dy < bd) { bd = dx + dy; best = k; } }
        if (best >= 0) { A_[i].owner = best; P[best].pet = true; printf("[sim] %6llu P%d takes the orb\n", now, best + 1); } }
}

int main() {
    LogInit();
    const char* scen = getenv("SCEN");
    if (Run(scen, "chest")) {
        printf("== chest: a small chest (kind 6) on screen, no enemies\n");
        Reset(1); O[nO++] = { 520, 300, 6, 3 };
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 900; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
        Check(O[0].hp <= 0, "the bot broke the small chest");
    }
    if (Run(scen, "deer")) {
        printf("== deer: AutoRun, bot riding the deer; 6 logs roll in at 540 px/s; P1 jumps at 9 s\n");
        Reset(1); autoRun = true; P[0].horse = 0x100; P[1].horse = 0x200; P[0].x = 400; P[1].x = 420;
        int slams = 0, aPress = 0, logsPassed = 0; bool hit[3] = {}; ULONGLONG p1JumpAt = 0, mirrorAt = 0;
        float lx[6] = { 1000, 1700, 2300, 3100, 3600, 4400 }; int li = 0;
        LG[0].present = false;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 760; ++f, now += 16) {
            // one live log at a time in slot 0 (x in game coords; it moves left 540 px/s)
            if (!LG[0].present && li < 6) { LG[0] = GsLog(); LG[0].present = true; LG[0].x = lx[li] - (li ? lx[li - 1] - 300 : 0) + 0; LG[0].x = 1000; LG[0].y = 300;
                LG[0].hz = true; LG[0].hzX = 0; LG[0].hzY = 0; LG[0].hzW = 40; LG[0].hzH = 200; hit[0] = false; ++li; }
            if (LG[0].present) { LG[0].x -= 540.f * 0.016f;
                bool band; float top = LG[0].y + LG[0].hzY - LG[0].hzH / 2; float diag = LG[0].x + LG[0].hzX - LG[0].hzW / 2 + LG[0].hzW * ((P[1].y - top) / LG[0].hzH);
                (void)band;
                if (!hit[0] && diag <= P[1].x && P[1].x < diag + 50 && now >= P[1].airUntil) { hit[0] = true; ++slams; printf("[sim] %6llu SLAM by a log\n", now); }
                if (LG[0].x < 0) { LG[0].present = false; ++logsPassed; } }
            if (f == 560) { P[0].airUntil = now + 450; p1JumpAt = now; }
            if (f % 2 == 0) gs = Snap(1);
            Pr r = Step(0, BotAiTick(0, 1, gs, now));
            if (r.A) { ++aPress; if (p1JumpAt && !mirrorAt && now >= p1JumpAt) mirrorAt = now; }
        }
        printf("  logs %d slams %d A presses %d mirror delay %d ms\n", logsPassed, slams, aPress, mirrorAt ? (int)(mirrorAt - p1JumpAt) : -1);
        Check(logsPassed >= 5 && slams == 0, "the bot jumped every log");
        Check(mirrorAt && mirrorAt - p1JumpAt <= 150 + 40, "the bot jumped within 0-150 ms (+ snapshot lag) of P1");
        Check(aPress <= logsPassed + 3, "no A spam");
        printf("== deer intro: AutoRun but not on the deer yet: no A at all\n");
        Reset(1); autoRun = true; aPress = 0; gs = Snap(1);
        for (int f = 0; f < 300; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); if (Step(0, BotAiTick(0, 1, gs, now)).A) ++aPress; }
        Check(aPress == 0, "no jumps before the bot is riding");
        printf("== deer gap log: a log with a top/bottom gap at y 330..370: steer in, no jump\n");
        Reset(1); autoRun = true; P[0].horse = 0x100; P[1].horse = 0x200; P[1].y = 300; aPress = 0;
        LG[0] = GsLog(); LG[0].present = true; LG[0].x = 1000; LG[0].y = 300; LG[0].gap = true; LG[0].topY = 30; LG[0].bottomY = 70;
        gs = Snap(1); float yAt = 0;
        for (int f = 0; f < 110; ++f, now += 16) { LG[0].x -= 540.f * 0.016f; if (f % 2 == 0) gs = Snap(1); if (Step(0, BotAiTick(0, 1, gs, now)).A) ++aPress; if (LG[0].x < P[1].x && !yAt) yAt = P[1].y; }
        printf("  bot y when the log passed %.0f\n", yAt);
        Check(yAt >= 330 && yAt <= 370, "the bot was inside the gap");
    }
    if (Run(scen, "mount")) {
        printf("== mount: a free mount 180 px from the bot, P1 far from it\n");
        Reset(1); M[nM++] = { 540, 300, 0x500 }; P[0].x = 200;
        int aWhileRiding = 0; ULONGLONG mountedAt = 0, offAt = 0;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 3600; ++f, now += 16) {
            if (f % 6 == 0) gs = Snap(1);
            bool was = P[2 - 1].horse != 0;
            Pr r = Step(0, BotAiTick(0, 1, gs, now));
            if (!was && P[1].horse && !mountedAt) mountedAt = now;
            if (was && !P[1].horse && !offAt) offAt = now;
            if (was && r.A && P[1].horse) ++aWhileRiding;
        }
        printf("  mounted at %d ms, off after %d s\n", (int)(mountedAt ? mountedAt - (now - 3600 * 16) : 0), mountedAt && offAt ? (int)((offAt - mountedAt) / 1000) : -1);
        Check(mountedAt != 0, "the bot got on the free mount");
        Check(offAt && offAt - mountedAt >= 19000 && offAt - mountedAt <= 41500, "it got off after 20-40 s");
        printf("== mount: P1 standing next to the mount: leave it\n");
        Reset(1); M[nM++] = { 540, 300, 0x500 }; P[0].x = 600; P[0].facing = -1;
        gs = Snap(1); bool rode = false;
        for (int f = 0; f < 600; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); rode |= P[1].horse != 0; }
        Check(!rode, "the bot left the mount for P1");
        printf("== mount: two bots, one mount\n");
        Reset(2); M[nM++] = { 520, 300, 0x500 }; P[0].x = 150;
        gs = Snap(2); int riders = 0;
        for (int f = 0; f < 900; ++f, now += 16) { if (f % 6 == 0) gs = Snap(2); for (int k = 0; k < 2; ++k) Step(k, BotAiTick(k, k + 1, gs, now)); }
        for (int k = 1; k <= 2; ++k) riders += P[k].horse != 0;
        Check(riders == 1, "exactly one bot rides it");
        printf("== mount: riding into a fight, X presses sometimes become Y (mount attack), no A\n");
        Reset(1); P[1].horse = 0x500; M[nM++] = { P[1].x, P[1].y, 0x500, 1 }; E[nE++] = { 600, 300, 1e6f };
        gs = Snap(1); int xs = 0, ys = 0, as = 0;
        for (int f = 0; f < 900; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); Pr r = Step(0, BotAiTick(0, 1, gs, now)); xs += r.X; ys += r.Y; as += r.A && P[1].horse; }
        printf("  X %d Y %d A %d\n", xs, ys, as);
        Check(ys > 0 && xs > 0, "both rider swings and mount attacks");
    }
    if (Run(scen, "orb")) {
        printf("== orb: P1 has no pet: the bot never takes the orb\n");
        Reset(1); A_[nA++] = { 450, 300 }; P[0].x = 100;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 900; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); Orbs(1); if (f == 400) P[0].x = 430; }
        Check(!P[1].pet, "the bot left the orb");
        Check(P[0].pet, "P1 got it");
        printf("== orb: P1 has a pet: the bot goes for the orb\n");
        Reset(1); A_[nA++] = { 520, 300 }; P[0].pet = true;
        gs = Snap(1);
        for (int f = 0; f < 900; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); Orbs(1); }
        Check(P[1].pet, "the bot took the orb");
    }
    if (Run(scen, "sprint")) {
        printf("== sprint: P1 900 px away: the stick stays put\n");
        Reset(1); P[0].x = 1300; P[1].x = 300;
        GameSnapshot gs = Snap(1); int flips = 0, zeros = 0; SHORT prev = 0; bool moving = false;
        for (int f = 0; f < 200; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); Step(0, s);
            if (s.lx) moving = true; if (moving && P[1].x < 1000) { if (s.lx != prev && prev) ++flips; if (!s.lx) ++zeros; } prev = s.lx; }
        printf("  stick changes %d, zero frames %d, bot x %.0f\n", flips, zeros, P[1].x);
        Check(flips == 0 && zeros == 0, "steady stick on the catch-up");
        printf("== sprint opener: level 5, sprinting at a boss\n");
        Reset(1); P[0].x = 200; P[1].x = 300; P[1].dashing = true; E[nE++] = { 520, 300, 1000, true };
        gs = Snap(1); int open = 0;
        for (int f = 0; f < 300 && !open; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); Pr r = Step(0, s);
            if ((r.X || r.Y) && abs(s.lx) > 16000 && E[0].x - P[1].x > 60) open = 1; }
        Check(open == 1, "sprint X/Y opener before reaching the boss");
    }
    if (Run(scen, "magic")) {
        printf("== magic: magic power beats the weapon: casts more\n");
        int casts[2] = {};
        for (int v = 0; v < 2; ++v) {
            Reset(1); E[nE++] = { 400, 300, 1e6f }; P[1].x = 340; P[1].magicPow = v ? 30 : 10; P[1].punchPow = 15;
            GameSnapshot gs = Snap(1);
            for (int f = 0; f < 6000; ++f, now += 16) { P[1].mp = 100; if (f % 6 == 0) gs = Snap(1); casts[v] += Step(0, BotAiTick(0, 1, gs, now)).RT; }
        }
        printf("  casts: weapon stronger %d, magic stronger %d\n", casts[0], casts[1]);
        Check(casts[1] > casts[0], "more casting when magic is stronger");
    }
    if (Run(scen, "wiggle")) {
        printf("== deer wiggle: AutoRun, P1 drifts +-60 px; count the bots' left/right stick flips over 12 s\n");
        Reset(3); autoRun = true; for (int i = 0; i < 4; ++i) { P[i].horse = 0x100 + i; P[i].x = 380 - i * 25; P[i].y = 290 + i * 12; }
        GameSnapshot gs = Snap(3); int flips[3] = {}, prevDir[3] = {}; float worst = 0;
        for (int f = 0; f < 750; ++f, now += 16) {
            P[0].x = 400 + 60 * sinf(f * 0.016f * 1.5f);
            if (f % 2 == 0) gs = Snap(3);
            for (int k = 0; k < 3; ++k) { VPadState v = BotAiTick(k, k + 1, gs, now); Step(k, v);
                int d = v.lx > 16000 ? 1 : (v.lx < -16000 ? -1 : 0);
                if (d && prevDir[k] && d != prevDir[k]) ++flips[k];
                if (d) prevDir[k] = d;
                if (f > 200) { float lag = P[0].x - P[k + 1].x; if (lag > worst) worst = lag; } }
        }
        printf("  flips P2 %d P3 %d P4 %d (P1 turns ~6 times), most behind P1 %.0f px\n", flips[0], flips[1], flips[2], worst);
        Check(flips[0] <= 8 && flips[1] <= 8 && flips[2] <= 8, "no rapid left/right flipping");
        Check(worst < 160, "bots keep up with P1");
        printf("== deer wiggle: P1 standing still: the bots settle and the stick goes quiet\n");
        Reset(1); autoRun = true; P[0].horse = 0x100; P[1].horse = 0x200; P[0].x = 400; P[1].x = 300;
        gs = Snap(1); int moves = 0, fl = 0, pd = 0;
        for (int f = 0; f < 600; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); VPadState v = BotAiTick(0, 1, gs, now); Step(0, v);
            int d = v.lx > 16000 ? 1 : (v.lx < -16000 ? -1 : 0); if (f > 200 && d) ++moves; if (d && pd && d != pd) ++fl; if (d) pd = d; }
        printf("  stick frames after settling %d, flips %d, bot x %.0f\n", moves, fl, P[1].x);
        Check(moves == 0 && fl <= 1, "settled: no wiggle");
    }
    if (Run(scen, "ledge")) {
        printf("== ledge: bot on a ledge; the straight line to P1 runs into a cliff face; P1 walked around it\n");
        Reset(1); wallOn = true; P[1].x = 120; P[1].y = 200; P[0].x = 100; P[0].y = 100;
        GameSnapshot gs = Snap(1); ULONGLONG reachedAt = 0; ULONGLONG t0 = now;
        for (int f = 0; f < 2500 && !reachedAt; ++f, now += 16) {
            if (f < 300) { if (P[0].x < 500) P[0].x += 4; else if (P[0].y < 300) P[0].y += 2; }   // P1 walks right on top, then down
            if (f % 6 == 0) gs = Snap(1);
            Step(0, BotAiTick(0, 1, gs, now));
            if (fabsf(P[1].x - P[0].x) + fabsf(P[1].y - P[0].y) < 150 && f > 300) reachedAt = now;
        }
        printf("  bot (%.0f,%.0f) P1 (%.0f,%.0f) reached in %d ms\n", P[1].x, P[1].y, P[0].x, P[0].y, reachedAt ? (int)(reachedAt - t0) : -1);
        Check(reachedAt != 0, "the bot got off the ledge and back to P1 by P1's route");
        printf("== ledge: no route known (P1 teleports): trying other directions still gets around\n");
        Reset(1); wallOn = true; P[1].x = 120; P[1].y = 200; P[0].x = 500; P[0].y = 300;
        gs = Snap(1); reachedAt = 0; t0 = now;
        for (int f = 0; f < 3000 && !reachedAt; ++f, now += 16) { if (f % 6 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now));
            if (fabsf(P[1].x - P[0].x) + fabsf(P[1].y - P[0].y) < 150) reachedAt = now; }
        printf("  bot (%.0f,%.0f) reached in %d ms\n", P[1].x, P[1].y, reachedAt ? (int)(reachedAt - t0) : -1);
        Check(reachedAt != 0, "probing found a way round");
    }
    printf(fails ? "V062 FAIL (%d)\n" : "V062 PASS\n", fails);
    LogFlush();
    return fails ? 1 : 0;
}
namespace castlebots {
long GameHumanAPresses() { return 1; }
void VPadSetConnected(int, bool) {}
void VPadSetState(int, const VPadState&) {}
int VPadIndexForSlot(int slot) { return slot + 1; }
int VPadSlotForIndex(int i) { return i - 1; }
bool XInputRealState(int, VPadState& o) { o = VPadState(); return false; }
bool GamePadSampled(int, unsigned short& b, unsigned char& st, bool& conn, bool& bot, bool& kb) { b = 0; st = 0; conn = true; bot = false; kb = false; return true; }
int GamePadForXInputIndex(int i) { return i; }
}
