// Wine test for the v0.6.0 behaviours: revive (Y, one bot per body), unpin (R/L wiggle), hitbox aiming,
// low-hp guard, magic cooldown + stagger, and unique claims (barrels, dummies, bow, shop). SCEN=name or all.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gamestate.h"
#include "botai.h"
#include "botconfig.h"
#include "log.h"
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

int main() {
    LogInit();
    const char* scen = getenv("SCEN");
    // ------------------------------------------------------------ revive
    if (Run(scen, "revive")) {
        printf("== revive: P1 and P3 down, enemies near the bodies; P2 and P4 must each take one body, tap Y\n");
        Reset(3);
        P[0].alive = false; P[0].x = 500; P[2].alive = false; P[2].x = 760; P[1].x = 380; P[3].x = 900; P[3].y = 320;
        nE = 2; E[0] = En{ 530, 300, 40 }; E[1] = En{ 790, 305, 40 };
        int yBy[4][4] = {}, xWhileRev = 0, downInput = 0; ULONGLONG t0 = now = 100000;
        for (int f = 0; f < 60 * 8; ++f, now += 16) {
            GameSnapshot gs = Snap(3);
            for (int k = 0; k < 3; ++k) {
                VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s);
                Pl& b = P[k + 1];
                if (!b.alive && (s.buttons || s.lx || s.ly || s.lt || s.rt)) ++downInput;
                for (int d = 0; d < 4; ++d) if (!P[d].alive && fabsf(P[d].x - b.x) < 60 && fabsf(P[d].y - b.y) < 20 && b.alive && now >= b.airUntil) {
                    if (r.Y && s.rt < 128) { ++yBy[d][k + 1]; if (++P[d].revY >= 3) { P[d].alive = true; P[d].hp = 30; printf("[sim] %6llu P%d revived by P%d\n", now - t0, d + 1, k + 2); } }
                    if (r.X) ++xWhileRev;
                }
            }
        }
        int p1Revivers = 0, p3Revivers = 0; for (int i = 0; i < 4; ++i) { p1Revivers += yBy[0][i] > 0; p3Revivers += yBy[2][i] > 0; }
        Check(P[0].alive && P[2].alive, "both bodies revived");
        Check(p1Revivers == 1 && p3Revivers == 1, "one bot per body (no doubling up)");
        Check(yBy[0][1] > 0 && yBy[2][3] > 0, "nearest bots: P2 revives P1, P4 revives P3");
        Check(downInput == 0, "a downed bot sends no input");
        printf("  (X presses over a body: %d)\n", xWhileRev);
    }
    // ------------------------------------------------------------ unpin
    if (Run(scen, "unpin")) {
        printf("== unpin: P2 smashed into the ground (burried); must alternate right/left until free\n");
        Reset(1);
        P[1].buried = true; nE = 1; E[0] = En{ 900, 300, 500 }; E[0].boss = true; E[0].hitW = 130; E[0].hitX = 900;
        ULONGLONG t0 = now = 200000, freedAt = 0;
        for (int f = 0; f < 60 * 4 && !freedAt; ++f, now += 16) { GameSnapshot gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); Step(0, s); if (!P[1].buried) freedAt = now - t0; }
        Check(freedAt > 0 && freedAt < 1500, "mashed free in under 1.5 s");
        printf("  (freed after %llu ms)\n", freedAt);
    }
    // ------------------------------------------------------------ hitbox
    if (Run(scen, "hitbox")) {
        printf("== hitbox: war-machine-like boss; body x 1100 but hit box x 950 +-130, depth band 300+-40\n");
        Reset(1);
        P[0].x = 600; P[1].x = 500; P[1].y = 420;
        nE = 1; E[0] = En{ 1100, 250, 1000 }; E[0].boss = true; E[0].hitX = 950; E[0].hitW = 130; E[0].objCheck = true; E[0].zoneY = 300; E[0].zoneH = 40; E[0].facing = -1;
        int hits = 0, wasted = 0; now = 300000;
        for (int f = 0; f < 60 * 10; ++f, now += 16) {
            GameSnapshot gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); Pr r = Step(0, s); Pl& b = P[1];
            if (r.X || (r.Y && s.rt < 128)) {
                float lo = b.facing > 0 ? b.x + 10 : b.x - 80, hi = b.facing > 0 ? b.x + 80 : b.x - 10;
                bool inBand = b.y >= 260 && b.y <= 340;
                if (inBand && hi > 950 - 130 && lo < 950 + 130) ++hits; else ++wasted;
            }
        }
        Check(hits >= 8, "lands hits on the hit box (not the body x)");
        Check(wasted <= hits / 3, "few swings at nothing");
        printf("  (hits %d, wasted swings %d, bot at %.0f,%.0f)\n", hits, wasted, P[1].x, P[1].y);
        // charge: boss rolls toward the bot fast; the bot should leave the band
        Reset(1); P[0].x = 400; P[1].x = 600; P[1].y = 300;
        nE = 1; E[0] = En{ 1000, 250, 1000 }; E[0].boss = true; E[0].hitX = 1000; E[0].hitW = 130; E[0].objCheck = true; E[0].zoneY = 300; E[0].zoneH = 40; E[0].facing = -1;
        int inLaneWhenPassing = 0; now = 310000;
        for (int f = 0; f < 60 * 3; ++f, now += 16) {
            if (f > 30) { E[0].x -= 5; E[0].hitX -= 5; }           // ~310 px/s toward the bot
            GameSnapshot gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); Step(0, s);
            if (fabsf(E[0].hitX - P[1].x) < 130 && P[1].y > 260 && P[1].y < 340) ++inLaneWhenPassing;
        }
        Check(inLaneWhenPassing < 15, "gets out of the charge's path");
        printf("  (frames inside the charging hit box: %d, bot y %.0f)\n", inLaneWhenPassing, P[1].y);
    }
    // ------------------------------------------------------------ guard
    if (Run(scen, "guard")) {
        printf("== guard: P2 at 20%% hp, an enemy right next to it swinging; keep fighting, no low-hp LT cower, don't run\n");
        Reset(1); P[1].hp = 20; P[1].x = 500; P[0].x = 450;
        nE = 1; E[0] = En{ 560, 300, 100000 }; E[0].facing = -1; E[0].punching = true;
        int ltFrames = 0, attacks = 0, frames = 0; float maxD = 0; now = 400000;
        for (int f = 0; f < 60 * 8; ++f, now += 16) {
            if (f % 60 == 0) P[1].hp = P[1].hp > 6 ? P[1].hp - 1 : P[1].hp;     // takes chip damage
            GameSnapshot gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); Pr r = Step(0, s);
            ++frames; if (r.lt) ++ltFrames; if (r.X || r.Y) ++attacks;
            float d = fabsf(P[1].x - E[0].x); if (d > maxD) maxD = d;
        }
        Check(ltFrames == 0, "did not hold LT just because hp was low");
        Check(attacks >= 6, "keeps attacking");
        Check(maxD < 140, "doesn't back off");
        printf("  (LT %d/%d frames, attack presses %d, max distance %.0f)\n", ltFrames, frames, attacks, maxD);
    }
    // ------------------------------------------------------------ magic
    if (Run(scen, "magic")) {
        printf("== magic: 3 bots vs a big bunched group for 25 s; per-bot cooldown, staggered, no spam\n");
        Reset(3); P[0].x = 400;
        nE = 8; for (int i = 0; i < 8; ++i) { E[i] = En{ 560.f + (i % 4) * 18, 290.f + (i / 4) * 16, 1e9f }; }
        ULONGLONG casts[3][64]; int nc[3] = {}; ULONGLONG all[200]; int na = 0; now = 500000;
        for (int f = 0; f < 60 * 25; ++f, now += 16) {
            GameSnapshot gs = Snap(3);
            for (int k = 0; k < 3; ++k) { VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s);
                P[k + 1].mp = P[k + 1].mp + 0.08f > 100 ? 100 : P[k + 1].mp + 0.08f;
                if ((r.Y || r.B) && s.rt > 128 && P[k + 1].mp >= 25) { P[k + 1].mp -= 25; if (nc[k] < 64) casts[k][nc[k]++] = now; if (na < 200) all[na++] = now; } }
        }
        ULONGLONG minSelf = ~0ull, minAll = ~0ull;
        for (int k = 0; k < 3; ++k) for (int i = 1; i < nc[k]; ++i) if (casts[k][i] - casts[k][i - 1] < minSelf) minSelf = casts[k][i] - casts[k][i - 1];
        for (int i = 0; i < na; ++i) for (int j = 0; j < na; ++j) if (i != j && all[j] >= all[i] && all[j] - all[i] < minAll) minAll = all[j] - all[i];
        Check(na >= 6, "casts regularly at a bunched group");
        Check(minSelf >= 2900, "per-bot cooldown >= ~3 s");
        Check(minAll >= 750, "bots don't cast at the same moment");
        Check(na <= 3 * 25 / 3 + 3, "no spam");
        printf("  (casts %d: P2 %d P3 %d P4 %d | min gap same bot %llu ms, any two %llu ms)\n", na, nc[0], nc[1], nc[2], minSelf, minAll);
    }
    // ------------------------------------------------------------ claims
    if (Run(scen, "claims")) {
        printf("== claims: 3 barrels, 2 dummies, 1 bow pickup, 3 bots; never two bots on one target\n");
        Reset(3); P[0].x = 500;
        nO = 5; O[0] = Ob{ 420, 300, 1, 3 }; O[1] = Ob{ 600, 320, 1, 3 }; O[2] = Ob{ 700, 280, 1, 3 }; O[3] = Ob{ 350, 340, 4, 1 }; O[4] = Ob{ 760, 340, 4, 1 };
        nK = 1; K[0] = Pk{ 650, 300, 11 };
        int conflicts = 0, bowTouches = 0, barrelBreakers = 0; int dummyHitters[2][4] = {}; now = 600000;
        for (int f = 0; f < 60 * 20; ++f, now += 16) {
            GameSnapshot gs = Snap(3);
            float cx[3], cy[3]; bool cl[3];
            for (int k = 0; k < 3; ++k) { VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s); Pl& b = P[k + 1];
                if (r.X) for (int i = 0; i < nO; ++i) if (O[i].hp > 0 && fabsf(O[i].x - b.x) < 80 && (O[i].x - b.x) * b.facing > 0 && fabsf(O[i].y - b.y) < 18) {
                    ++O[i].hitsBy[k + 1];
                    if (O[i].kind == 1 && --O[i].hp <= 0) printf("[sim] %6llu barrel %d broken by P%d\n", now, i, k + 2);
                    if (O[i].kind == 4 && O[i].hitsBy[k + 1] == 1) dummyHitters[i - 3][k + 1] = 1;
                }
                if (getenv("DBG") && k == atoi(getenv("DBG")) && f % 30 == 0) printf("[dbg] %6llu P%d (%.0f,%.0f) b %04x lx %d ly %d lt %d\n", now, k + 2, b.x, b.y, s.buttons, s.lx, s.ly, s.lt);
                for (int i = 0; i < nK; ++i) if (K[i].there && fabsf(K[i].x - b.x) < 50 && fabsf(K[i].y - b.y) < 20) { K[i].there = false; b.bow = true; ++bowTouches; printf("[sim] %6llu P%d took the bow\n", now, k + 2); }
            }
            for (int k = 0; k < 3; ++k) cl[k] = BotAiClaim(k, cx[k], cy[k]);
            for (int i = 0; i < 3; ++i) for (int j = i + 1; j < 3; ++j) if (cl[i] && cl[j] && fabsf(cx[i] - cx[j]) < 12 && fabsf(cy[i] - cy[j]) < 12) { ++conflicts; printf("[sim] %6llu conflict P%d P%d at (%.0f,%.0f)\n", now, i + 2, j + 2, cx[i], cy[i]); }
        }
        for (int i = 0; i < 3; ++i) { int n = 0; for (int k = 0; k < 4; ++k) n += O[i].hitsBy[k] > 0; if (n > 1) ++barrelBreakers; }
        int d0 = 0, d1 = 0; for (int k = 0; k < 4; ++k) { d0 += dummyHitters[0][k]; d1 += dummyHitters[1][k]; }
        Check(O[0].hp <= 0 && O[1].hp <= 0 && O[2].hp <= 0, "all barrels broken (X taps)");
        Check(conflicts == 0, "no two bots claim one target at once");
        Check(barrelBreakers == 0, "each barrel hit by one bot only");
        Check(bowTouches == 1, "one bot takes the bow");
        Check(d0 >= 1 && d1 >= 1, "both dummies get hit");
        printf("  (claim conflicts %d, dummy hitters %d/%d, bow %d)\n", conflicts, d0, d1, bowTouches);
    }
    // ------------------------------------------------------------ shop
    if (Run(scen, "shop")) {
        printf("== shop: P2 at 40%% hp with 50 gold, potion for 20; P3 has 5 gold; P1 stays away\n");
        Reset(2); P[0].x = 300; P[0].y = 360; P[1].hp = 40; P[1].gold = 50; P[2].gold = 5; P[2].hp = 30;
        storeOn = true; stX = 480; stY = 280; stW = 80; stItem = 9; stGold = 20; stMode = 1; stLocked = 0;
        int bought = 0, pressesP3 = 0; now = 700000;
        for (int f = 0; f < 60 * 12; ++f, now += 16) {
            GameSnapshot gs = Snap(2);
            for (int k = 0; k < 2; ++k) { VPadState s = BotAiTick(k, k + 1, gs, now); Pr r = Step(k, s); Pl& b = P[k + 1];
                bool in = b.x > stX && b.x < stX + stW && b.y > stY && b.y < stY + 30;
                if (in && !stLocked) { stLocked = b.num; stMode = 3; }
                if (!in && stLocked == b.num) { stLocked = 0; stMode = 1; }
                if (in && r.X && stLocked == b.num) { if (k == 1) ++pressesP3; if (b.gold >= stGold) { b.gold -= stGold; ++b.potions; ++bought; printf("[sim] %6llu P%d bought a potion\n", now, b.num); } }
            }
        }
        Check(bought == 1 && P[1].potions == 1, "P2 buys exactly one potion");
        Check(pressesP3 == 0, "P3 (not enough gold) never presses X at the counter");
        // P1 at the counter: no bot goes
        Reset(1); P[0].x = 520; P[0].y = 295; P[1].hp = 40; P[1].gold = 50; storeOn = true; stLocked = 1; stMode = 3; int onCtr = 0; now = 720000;
        for (int f = 0; f < 60 * 5; ++f, now += 16) { GameSnapshot gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); Step(0, s);
            if (P[1].x > stX && P[1].x < stX + stW && P[1].y > stY && P[1].y < stY + 30) ++onCtr; }
        Check(onCtr == 0, "never steps onto the counter while P1 uses it");
    }
    // ------------------------------------------------------------ tables + follow slots
    if (Run(scen, "table")) {
        printf("== table: a table edge between P2 and P1; P2 must jump before touching it and get over\n");
        Reset(1); P[0].x = 900; P[1].x = 500;
        nSeg = 2; Sg[0] = GsSeg{ 640, 260, 640, 340, 1001 }; Sg[1] = GsSeg{ 640, 260, 760, 260, 1000 };
        ULONGLONG jumpAt = 0; float jumpX = 0; int bumps = 0; now = 800000;
        for (int f = 0; f < 60 * 6; ++f, now += 16) {
            GameSnapshot gs = Snap(1); VPadState s = BotAiTick(0, 1, gs, now); float ox = P[1].x; Pr r = Step(0, s);
            if (r.A && !jumpAt) { jumpAt = now; jumpX = P[1].x; }
            bool air = now < P[1].airUntil;
            if (!air && ox < 640 && P[1].x >= 640) { P[1].x = 639; ++bumps; }          // the blocking side
        }
        Check(jumpAt && jumpX < 640 && jumpX > 580, "jumps early (within ~40-60 px of the edge)");
        Check(P[1].x > 700, "gets past the table");
        printf("  (first jump at x %.0f, bumps %d, final x %.0f)\n", jumpX, bumps, P[1].x);
    }
    if (Run(scen, "follow")) {
        printf("== follow: 3 bots idle around P1; distinct spots, >= 30 px apart, no jitter when P1 shuffles\n");
        Reset(3); P[0].x = 600; P[1].x = 300; P[2].x = 900; P[3].x = 620; P[3].y = 380;
        float minSep = 1e9f; int moves = 0; now = 900000;
        for (int f = 0; f < 60 * 8; ++f, now += 16) {
            if (f > 240 && f < 300) P[0].x += (f % 2) ? 1 : -1;     // P1 shuffles in place
            GameSnapshot gs = Snap(3);
            for (int k = 0; k < 3; ++k) { VPadState s = BotAiTick(k, k + 1, gs, now); Step(k, s); if (f > 200 && (s.lx || s.ly)) ++moves; }
            if (f > 200) for (int i = 1; i < 4; ++i) for (int j = i + 1; j < 4; ++j) { float d = fabsf(P[i].x - P[j].x) + fabsf(P[i].y - P[j].y); if (d < minSep) minSep = d; }
        }
        Check(minSep >= 30, "bots keep >= 30 px apart");
        Check(moves < 30, "no jitter once settled");
        printf("  (min separation %.0f, stick frames after settling %d, bots at %.0f,%.0f %.0f,%.0f %.0f,%.0f)\n", minSep, moves, P[1].x, P[1].y, P[2].x, P[2].y, P[3].x, P[3].y);
    }
    printf("V060 RESULT %s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    LogFlush(true);
    return fails;
}
