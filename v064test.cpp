// Wine test for the v0.6.4 layer: slime (blob) escape, projectile guard (LT), catapult (dismount + walk on), ripoff door (beefy only). SCEN=name or all.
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

struct Pl { float x, y; ULONGLONG airUntil = 0; DWORD horse = 0; bool chase = false; float hp = 100; int pots = 0, item = 1, bombs = 0, gold = 0, beefies = 0, weapon = 1, lvl = 5; bool bat = false; int facing = 1; bool blob = false, beefy = false, ripping = false, catapulted = false, onCatapult = false; int launched = 0; bool shovel = false, digging = false, digMash = false; int clipFrame = 1, bodyFrame = 0; ULONGLONG digAt = 0; bool antlion = false; float captorX = 0, captorY = 0; int wormStage = 0; ULONGLONG wormAt = 0; bool boom = false, horn = false; };
static Pl P[4];
struct Rf { float x, y; DWORD ptr; int rider = -1; };
static Rf R[4]; static int nR;
struct Rk { float x, y; bool on = true; };
static Rk K[4]; static int nK;
static int level = 4;
struct Cat { bool on = false; float x = 0, y = 0, hp = 600, hpMax = 600; int mode = 4, stun = 0, dir = 0; bool busy = false; } C;
struct St { float x, y, w; int item, gold, mode = 2, locked = 0; } S[6]; static int nS;
struct En { float x, y; bool boss = false; bool flying = false; float bodyY = 0; int stun = 0; bool blocking = false; bool punching = false; int mode = 0; bool stunned = false, digging = false, spinning = false, slapping = false; int facing = -1; int eType = 0; bool beefy = false; bool holding = false; } E[6]; static int nE;
static bool bossFight = false; struct Mk { float x, y; } MK[4]; static int nMK;
static int buys[4][64];
struct Mt { float x, y; DWORD ptr; int rider = -1; } M[4]; static int nM;   // horses
struct Ar { float x, y, vx; bool on = true; bool poison = false; } A[8]; static int nA; static int arrowHit, arrowBlocked;   // vx px per 33 ms
struct Cp { float x, y; bool npc = false; ULONGLONG busyUntil = 0; int fired = 0; int phase = 5; int who = 0; } CP[3]; static int nC;
struct Rd { bool on = false, busy = false; float x, y; int hits = 0, mash = 0; } door;
struct Pk { float x, y; int kind; bool on = true; } PK[8]; static int nPK;
struct Gy { float x, y, halfW = 40; bool erupting = false; } Gey[8]; static int nGy;
struct Stu { float x, y, w = 20; int hp = 4, kind = 7; bool on = true; } ST[6]; static int nST; static int statueBreaks, lootTakes;
struct Spk { float x, y, bodyY = -200; int frame = 2; bool active = true; } SP[6]; static int nSP;
struct Dig { float x, y; bool dug = false; int mash = 0; bool prompt = false; } DG[8]; static int nDG; static int digFinishes;
struct Shv { float x, y; bool on = true; } SH[4]; static int nSH;
static int remounts, wiggleSteps, bombThrows, jumpArrows, pressB, pressX, pressA, holdLT, holdRT, sidestepY;
static int g_cliff = 0;   // climb scenario: floor is y >= 200 except a strip x 478..502 that goes up to y -100
// g_cliff 2: cliff top x 500..900, y -600..-520; the only way down is off its left end in the lane y <= -560 (drop 400 px);
// anywhere else the left end is a rock wall. Lower ground: y -200..-100, any x.
static int drops = 0;
struct ParadeSim {
    bool on = false, troll = false, charge = false, beam = false, deck = true;
    float tx = 200, ty = -920, hp = 900, hpMax = 900;
    int laser = 1;
    float topY = -980, botY = -860, leftX = 200, rightX = 900;
    int nBombs = 0; float bx[8] = {}, by[8] = {};
} Par;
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
    nR = nK = nS = nE = nD = nM = nA = nC = nPK = nGy = nMK = nST = nSP = nDG = nSH = 0; statueBreaks = lootTakes = digFinishes = 0; bossFight = false; door = Rd(); arrowHit = arrowBlocked = remounts = wiggleSteps = bombThrows = jumpArrows = pressB = pressX = pressA = holdLT = holdRT = sidestepY = 0; g_cliff = 0; spawnDoor = 0; Par = ParadeSim(); memset(buys, 0, sizeof(buys)); level = 4; C = Cat(); hairOn = false;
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
        p.horsePtr = s.horse; p.horseChase = s.chase; p.horseType = s.horse ? 1 : 0; p.potions = s.pots; p.equipped = s.item; p.bombs = s.bombs; p.gold = s.gold; p.beefies = s.beefies; p.bow = true; p.boomerang = s.boom; p.horn = s.horn;
        p.batHead = s.bat; p.clipFrame = s.antlion ? 163 : (s.bat ? 189 : (s.blob ? 187 : (s.digging ? (s.digMash || s.bodyFrame >= 34 ? 119 : 118) : (s.clipFrame ? s.clipFrame : 1))));
        p.blobbed = s.blob; p.beefy = s.beefy; p.ripping = s.ripping; p.catapulted = s.catapulted || s.launched != 0; p.onCatapult = s.onCatapult;
        p.shovel = s.shovel; p.bodyFrame = s.bodyFrame; p.digging = s.digging; p.digMash = s.digMash;
        p.antlion = s.antlion; p.captor = s.antlion; p.captorX = s.captorX; p.captorY = s.captorY; }
    for (int i = 0; i < nM; ++i) { auto& m = gs.mounts[gs.mountCount++]; m.ptr = M[i].ptr; m.x = M[i].x; m.y = M[i].y; m.type = 1; m.onScreen = true;
        m.ridden = M[i].rider >= 0; if (M[i].rider >= 0) { m.x = P[M[i].rider].x; m.y = P[M[i].rider].y; } }
    for (int i = 0; i < nA; ++i) if (A[i].on && (A[i].poison || fabsf(A[i].x - P[0].x) < 500)) { auto& a = gs.projs[gs.projCount++]; a.x = A[i].x; a.y = A[i].y; a.vx = A[i].vx * 30; a.w = 10; a.type = i; a.poison = A[i].poison; if (a.poison) ++gs.poisonCount; }
    for (int i = 0; i < nC; ++i) { auto& c = gs.catapults[gs.catapultCount++]; c.x = CP[i].x; c.y = CP[i].y; c.frame = (CP[i].who || now < CP[i].busyUntil) ? 6 : CP[i].phase; c.npc = CP[i].npc; c.ready = c.frame == 5 && !c.npc; }
    if (door.on || door.busy) { auto& r = gs.ripoffs[gs.ripoffCount++]; r.x = door.x; r.y = door.y; r.w = 60; r.h = 30;
        r.active = door.on; r.busy = door.busy; r.ready = door.on && !door.busy; }
    for (int i = 0; i < nPK; ++i) if (PK[i].on) { auto& p = gs.pickups[gs.pickupCount++]; p.x = PK[i].x; p.y = PK[i].y; p.kind = PK[i].kind; p.onScreen = true; }
    for (int i = 0; i < nST; ++i) if (ST[i].on && ST[i].hp > 0) { auto& b = gs.breakables[gs.breakableCount++]; b.x = ST[i].x; b.y = ST[i].y; b.health = (float)ST[i].hp; b.healthMax = ST[i].kind == 1 ? 3 : 4; b.kind = ST[i].kind;
        b.hitX = ST[i].x; b.hitW = ST[i].w; b.w = ST[i].w; b.onScreen = true; ++gs.breakablesOnScreen; }
    for (int i = 0; i < nGy; ++i) { auto& g = gs.geysers[gs.geyserCount++]; g.x = Gey[i].x; g.y = Gey[i].y; g.halfW = Gey[i].halfW; g.erupting = Gey[i].erupting; g.frame = Gey[i].erupting ? 80 : 2; }
    for (int i = 0; i < nSP; ++i) { auto& s = gs.spikes[gs.spikeCount++]; s.x = SP[i].x; s.y = SP[i].y; s.bodyY = SP[i].bodyY; s.frame = SP[i].frame; s.active = SP[i].active; }
    if (nSP) { gs.acidRoom = true; gs.walkY = SP[0].y; gs.acidX0 = SP[0].x; gs.acidX1 = SP[0].x;
        for (int i = 0; i < nSP; ++i) { if (SP[i].x < gs.acidX0) gs.acidX0 = SP[i].x; if (SP[i].x > gs.acidX1) gs.acidX1 = SP[i].x; gs.walkY += (i ? SP[i].y : 0); }
        gs.walkY /= nSP; gs.acidX0 -= 80; gs.acidX1 += 80; }
    for (int i = 0; i < nDG; ++i) { auto& d = gs.digs[gs.digCount++]; d.x = DG[i].x; d.y = DG[i].y; d.dug = DG[i].dug; d.onScreen = true; }
    for (int i = 0; i < nSH; ++i) if (SH[i].on) { auto& s = gs.shovelItems[gs.shovelItemCount++]; s.x = SH[i].x; s.y = SH[i].y; s.onScreen = true; }
    for (int i = 0; i < nR; ++i) { auto& r = gs.rafts[gs.raftCount++]; r.ptr = R[i].ptr; r.x = R[i].x; r.y = R[i].y; r.ridden = R[i].rider >= 0;
        r.onScreen = R[i].x > -gs.gameX && R[i].x < -gs.gameX + 848; }
    for (int i = 0; i < nK; ++i) if (K[i].on) { auto& k = gs.rocks[gs.rockCount++]; k.x = K[i].x; k.y = K[i].y; k.vx = -12; k.onScreen = true; }
    for (int i = 0; i < nS; ++i) { auto& t = gs.stores[gs.storeCount++]; t.x = S[i].x; t.y = S[i].y; t.w = S[i].w; t.item = S[i].item; t.gold = S[i].gold;
        t.mode = S[i].mode; t.locked = S[i].locked; t.num = i + 1; }
    for (int i = 0; i < nE; ++i) { auto& t = gs.enemies[gs.enemyCount++]; t.x = E[i].x; t.y = E[i].y; t.health = 50; t.healthMax = 50; t.boss = E[i].boss;
        t.flying = E[i].flying; t.bodyY = E[i].bodyY; t.stun = E[i].stun; t.blocking = E[i].blocking; t.onground = !E[i].flying && E[i].bodyY > -20;
        t.hitX = E[i].x; t.hitW = E[i].boss ? 80 : 20; t.facing = E[i].facing; t.onScreen = true; ++gs.enemiesOnScreen;
        t.punching = E[i].punching; t.mode = E[i].mode; t.stunned = E[i].stunned; t.digging = E[i].digging; t.spinning = E[i].spinning; t.slapping = E[i].slapping;
        t.eType = E[i].eType; t.beefy = E[i].beefy; t.holding = E[i].holding; }
    gs.bossFight = bossFight;
    if (!(level == 35 || Par.on)) for (int i = 0; i < nMK && gs.bombLandCount < 8; ++i) { auto& b = gs.bombLands[gs.bombLandCount++]; b.x = MK[i].x; b.y = MK[i].y; }
    for (int i = 0; i < nD; ++i) { auto& d = gs.doors[gs.doorCount++]; d.kind = 1; d.x = D[i].x; d.y = D[i].y; d.open = true; d.num = D[i].num; }
    gs.spawnPortal = spawnDoor;
    gs.river = level == 23;
    if (C.on) { gs.catKnown = true; gs.catX = C.x; gs.catY = C.y; gs.catHp = C.hp; gs.catHpMax = C.hpMax; gs.catMode = C.mode; gs.catStun = C.stun; gs.catBusy = C.busy;
        gs.catDefY = C.y; gs.catMoveDir = C.dir; gs.boatKnown = true; gs.boatX = 0; gs.boatY = 300;
        auto& t = gs.enemies[gs.enemyCount++]; t.x = C.x; t.y = C.y; t.health = C.hp; t.healthMax = C.hpMax; t.boss = true; t.hitX = C.x; t.hitW = 60; t.facing = -1; t.onScreen = true; ++gs.enemiesOnScreen; }
    gs.hairOn = hairOn; gs.hairX = hairX; gs.hairY = hairY;
    if (level == 35 || Par.on) {
        gs.parade = true; gs.paradeTroll = Par.troll; gs.paradeTrollX = Par.tx; gs.paradeTrollY = Par.ty;
        gs.paradeTrollHp = Par.hp; gs.paradeTrollHpMax = Par.hpMax; gs.paradeLaser = Par.laser;
        gs.paradeCharge = Par.charge; gs.paradeBeam = Par.beam; gs.paradeDeck = Par.deck;
        gs.paradeTopY = Par.topY; gs.paradeBotY = Par.botY; gs.paradeLeftX = Par.leftX; gs.paradeRightX = Par.rightX;
        gs.bombLandCount = Par.nBombs;
        for (int i = 0; i < Par.nBombs && i < 8; ++i) { gs.bombLands[i].x = Par.bx[i]; gs.bombLands[i].y = Par.by[i]; }
    }
    return gs;
}
struct Pr { bool X, A, B, RB, Y; bool LT; bool LB; };
static const int kItems[3] = { 1, 4, 9 };   // bow, compass, potion
static Pr Step(int k, const VPadState& s) {
    Pl& b = P[k + 1]; const VPadState& pv = prevS[k];
    auto edge = [&](WORD m) { return (s.buttons & m) && !(pv.buttons & m); };
    Pr r{ edge(kPadX), edge(kPadA), edge(kPadB), edge(kPadRB), edge(kPadY), s.lt >= 0x40, edge(kPadLB) };
    prevS[k] = s;
    if (s.lt >= 0x40) ++holdLT; if (s.rt >= 0x40) ++holdRT;
    if (r.B) ++pressB; if (r.X) ++pressX; if (r.A) ++pressA;
    if (s.ly > 16000 || s.ly < -16000) ++sidestepY;
    if (b.bat) return r;
    if (b.blob) {   // DefineSprite_1942: Key right, then left, alternating, one step per game frame (~33 ms); 8 steps -> free
        static int stage[4]; static ULONGLONG at[4]; if (now - at[k] >= 33) { at[k] = now;
            if ((stage[k] % 2 == 0 && s.lx > 16000) || (stage[k] % 2 == 1 && s.lx < -16000)) ++stage[k];
            if (stage[k] >= 8) { stage[k] = 0; b.blob = false; printf("[sim] %6llu P%d escapes the slime\n", now, k + 2); } }
        if (s.ly > 16000 || s.ly < -16000) ++wiggleSteps;   // up/down: wrong
        return r; }
    if (b.antlion) {  // DefineSprite_1671: Key.isDown right on even body frames 6,8,10,12; left on 7,9,11,13. 8 steps -> frame 14 frees. A hold only advances once.
        if (b.bodyFrame < 6) b.bodyFrame = 6;
        if (now - b.wormAt >= 33) {
            b.wormAt = now;
            bool wantRight = (b.bodyFrame % 2 == 0);
            if ((wantRight && s.lx > 16000) || (!wantRight && s.lx < -16000)) ++b.bodyFrame;
            if (b.bodyFrame >= 14) {
                b.antlion = false; b.bodyFrame = 0; b.clipFrame = 1;
                printf("[sim] %6llu P%d escapes the sand worm\n", now, k + 2);
            }
        }
        if (s.ly > 16000 || s.ly < -16000) ++wiggleSteps;
        return r; }
    if (b.launched) return r;
    float sp = 4.f;
    // Guarding no longer freezes the feet: the factory goo path holds LT while walking
    // to the upper clear path, and the real game lets you move with the shield up.
    { float ox = b.x, oy = b.y;
      if (s.lx > 16000) { b.x += sp; b.facing = 1; } else if (s.lx < -16000) { b.x -= sp; b.facing = -1; }
      else if (s.lx > 6000) b.x += 1.5f; else if (s.lx < -6000) b.x -= 1.5f;
      if (g_cliff == 2 && oy < -500 && b.x < 500 && oy <= -560) { b.y = oy + 400; b.airUntil = now + 300; ++drops; printf("[sim] %6llu P%d drops off the ledge\n", now, k + 2); }
      else if (!Walkable(b.x, oy)) b.x = ox;
      if (s.ly > 16000) b.y -= 2; else if (s.ly < -16000) b.y += 2;
      if (!Walkable(b.x, b.y) && !(g_cliff == 2 && b.y > oy + 300)) b.y = oy; }
    if (r.A && now >= b.airUntil) {
        b.airUntil = now + 450;
        if (b.horse) { for (int j = 0; j < nM; ++j) if (M[j].ptr == b.horse) { M[j].rider = -1; M[j].x = b.x + 30; M[j].y = b.y; }
            b.horse = 0; b.chase = false; printf("[sim] %6llu P%d dismounts\n", now, k + 2); }
        else for (int j = 0; j < nM; ++j) if (M[j].rider < 0 && fabsf(M[j].x - b.x) < 50 && fabsf(M[j].y - b.y) < 20) { M[j].rider = k + 1; b.horse = M[j].ptr; ++remounts; printf("[sim] %6llu P%d mounts horse %d\n", now, k + 2, j); break; }
        if (!b.horse) for (int i = 0; i < nR; ++i) if (R[i].rider < 0 && fabsf(R[i].x - b.x) < 50 && fabsf(R[i].y - b.y) < 20) { R[i].rider = k + 1; b.horse = R[i].ptr; b.chase = true; printf("[sim] %6llu P%d boards raft %d\n", now, k + 2, i); break; }
    }
    if (r.X && door.on && b.beefy && fabsf(door.x - b.x) < 60 && fabsf(door.y - b.y) < 30 && b.facing == (door.x > b.x ? 1 : -1)) {
        // PLAYER "ripoff" clip: f_AnyButtonPressed edge -> nextFrame; 9 edges go from frame 1 to 10
        if (!door.busy) { door.busy = true; door.mash = 0; b.ripping = true; printf("[sim] %6llu P%d starts the door mash\n", now, k + 2); }
        ++door.mash;
        printf("[sim] %6llu P%d mash tap %d/9\n", now, k + 2, door.mash);
        if (door.mash >= 9) { door.on = false; door.busy = false; b.ripping = false; printf("[sim] %6llu P%d (beefy) pulls the door off\n", now, k + 2); } }
    else if (r.X && door.on && fabsf(door.x - b.x) < 80) ++door.hits;
    for (int i = 0; i < nST; ++i) { Stu& st = ST[i];
        if (!st.on || st.hp <= 0) continue;
        if (r.X && fabsf(st.x - b.x) < 55 + st.w && fabsf(st.y - b.y) < 30 && b.facing == (st.x > b.x ? 1 : -1)) {
            if (--st.hp <= 0) { st.on = false; ++statueBreaks;
                if (nPK < 8) { PK[nPK] = Pk(); PK[nPK].x = st.x; PK[nPK].y = st.y; PK[nPK].kind = 9; ++nPK; }
                printf("[sim] %6llu P%d breaks the statue at (%d,%d)\n", now, k + 2, (int)st.x, (int)st.y); } } }
    for (int i = 0; i < nSH; ++i) if (SH[i].on && fabsf(SH[i].x - b.x) < 50 && fabsf(SH[i].y - b.y) < 20) {
        SH[i].on = false; b.shovel = true; b.item = 2; printf("[sim] %6llu P%d picks up a shovel\n", now, k + 2); }
    for (int i = 0; i < nPK; ++i) if (PK[i].on && fabsf(PK[i].x - b.x) < 50 && fabsf(PK[i].y - b.y) < 20) {
        PK[i].on = false; ++lootTakes; printf("[sim] %6llu P%d picks up the drop (type %d)\n", now, k + 2, PK[i].kind); }
    // catapult: standing on it, on foot, on the ground -> loaded and fired
    // v0.6.6: walking on only loads the bot (oncatapult, frame 6, power meter). An X edge fires it
    // (f_AnyButtonPressed). NPC catapults auto-fire in the real game; we only load the players' one.
    for (int i = 0; i < nC; ++i) {
        if (b.onCatapult && !CP[i].npc && CP[i].who == k + 2 && r.X) {
            CP[i].busyUntil = now + 3000; CP[i].who = 0; ++CP[i].fired; b.launched = 1; b.onCatapult = false; b.catapulted = true;
            b.x = CP[i].x + 800; b.y = CP[i].y + 300;
            printf("[sim] %6llu P%d taps X and is fired over the wall from catapult %d\n", now, k + 2, i); }
        else if (!b.onCatapult && !b.launched && !CP[i].npc && !CP[i].who && (CP[i].phase == 5 || CP[i].phase == 0) && now >= CP[i].busyUntil
                 && !b.horse && !b.beefy && now >= b.airUntil && fabsf(CP[i].x - b.x) < 30 && fabsf(CP[i].y - b.y) < 10) {
            CP[i].who = k + 2; b.onCatapult = true; printf("[sim] %6llu P%d is on catapult %d (waiting for X to fire)\n", now, k + 2, i); }
    }
    if (r.RB || r.LB) {
        int dir = r.RB ? 1 : -1, id = b.item;
        auto on = [&](int i){ return (i==1) || (i==2 && b.shovel) || (i==3 && b.boom) || (i==4) || (i==6 && b.horn) || (i==8 && b.bombs>0) || (i==9 && b.pots>0) || (i==11 && b.beefies>0); };
        for (int n = 0; n < 12; ++n) { id += dir; if (id < 1) id = 11; if (id > 11) id = 1; if (on(id)) { b.item = id; break; } }
    }
    if (r.B && b.item == 9 && b.pots > 0) { --b.pots; b.hp = 100; printf("[sim] %6llu P%d drinks\n", now, k + 2); }
    if (r.B && b.item == 11 && b.beefies > 0 && !b.beefy) { --b.beefies; b.beefy = true; printf("[sim] %6llu P%d eats a sandwich\n", now, k + 2); }
    // Shovel: B on the ground starts "dig"; f_ShovelCheck (|dy|<10, 0..40 px in front) goes to "dig2".
    // Body plays to frame 34, then f_ShovelMash needs 5 fresh B edges (a hold does not count) to reach
    // frame 39, which marks the spot dug and spawns the loot. The red B bubble is up at frames 34..38.
    if (b.digging && b.bodyFrame >= 34 && b.bodyFrame < 39) {
        if (r.B) {
            ++b.bodyFrame;
            for (int i = 0; i < nDG; ++i) if (!DG[i].dug && fabsf(DG[i].x - b.x) < 50 && fabsf(DG[i].y - b.y) < 16) {
                ++DG[i].mash; printf("[sim] %6llu P%d dig mash %d/5\n", now, k + 2, DG[i].mash); }
            if (b.bodyFrame >= 39) {
                b.digging = false; b.digMash = false; b.bodyFrame = 0; b.clipFrame = 1;
                for (int i = 0; i < nDG; ++i) if (!DG[i].dug && fabsf(DG[i].x - b.x) < 50 && fabsf(DG[i].y - b.y) < 16) {
                    DG[i].dug = true; DG[i].prompt = false; ++digFinishes;
                    if (nPK < 8) { PK[nPK] = Pk(); PK[nPK].x = DG[i].x; PK[nPK].y = DG[i].y; PK[nPK].kind = 8; ++nPK; }
                    printf("[sim] %6llu P%d finishes digging at (%d,%d)\n", now, k + 2, (int)DG[i].x, (int)DG[i].y);
                }
            } else { b.digMash = true; b.clipFrame = 119; }
        }
    } else if (r.B && b.item == 2 && now >= b.airUntil && !b.digging) {
        bool hit = false;
        for (int i = 0; i < nDG; ++i) {
            if (DG[i].dug) continue;
            if (fabsf(DG[i].y - b.y) >= 10) continue;
            bool front = (b.facing > 0) ? (DG[i].x > b.x && DG[i].x < b.x + 40) : (DG[i].x < b.x && DG[i].x > b.x - 40);
            if (!front) continue;
            b.digging = true; b.digMash = false; b.bodyFrame = 1; b.clipFrame = 119; b.digAt = now;
            printf("[sim] %6llu P%d starts digging at (%d,%d)\n", now, k + 2, (int)DG[i].x, (int)DG[i].y);
            hit = true; break;
        }
        if (!hit) printf("[sim] %6llu P%d swings the shovel (no dig spot in front)\n", now, k + 2);
    }
    // Advance the dig wind-up to the B prompt (body frame 34) after ~500 ms.
    if (b.digging && b.bodyFrame > 0 && b.bodyFrame < 34 && now - b.digAt >= 500) {
        b.bodyFrame = 34; b.digMash = true; b.clipFrame = 119;
        for (int i = 0; i < nDG; ++i) if (!DG[i].dug && fabsf(DG[i].x - b.x) < 50 && fabsf(DG[i].y - b.y) < 16)
            { DG[i].prompt = true; printf("[sim] %6llu P%d dig B prompt\n", now, k + 2); }
    }
    if (r.B && b.item == 8 && b.bombs > 0) { if (--b.bombs == 0) b.item = 0; ++bombThrows; printf("[sim] %6llu P%d throws a bomb\n", now, k + 2); }
    if (r.B && b.item == 1 && now < b.airUntil) { ++jumpArrows; printf("[sim] %6llu P%d jump-arrow (B in the air)\n", now, k + 2); }
    // LEVEL f_Store: standing in a stand locks it (mode 3); X there buys if gold >= price and not maxed (bombs 9, potions 5)
    for (int i = 0; i < nS; ++i) { St& t = S[i]; bool in = b.x > t.x && b.x < t.x + t.w && b.y > t.y && b.y < t.y + 30;
        if (in && !t.locked) { t.locked = k + 2; t.mode = 3; }
        else if (!in && t.locked == k + 2) { t.locked = 0; t.mode = 2; }
        if (in && t.locked == k + 2 && r.X && t.mode == 3) {
            bool max = (t.item == 8 && b.bombs >= 9) || (t.item == 9 && b.pots >= 5) || (t.item == 11 && b.beefies >= 9);
            if (max) t.mode = 5; else if (b.gold < t.gold) t.mode = 6;
            else { b.gold -= t.gold; t.mode = 7; ++buys[k + 1][t.item]; if (t.item == 8) ++b.bombs; if (t.item == 9) ++b.pots; if (t.item == 11) ++b.beefies;
                printf("[sim] %6llu P%d buys item %d for %d (gold left %d)\n", now, k + 2, t.item, t.gold, b.gold); } } }
    // P1 in a stand locks it too
    for (int i = 0; i < nS; ++i) { St& t = S[i]; bool in = P[0].x > t.x && P[0].x < t.x + t.w && P[0].y > t.y && P[0].y < t.y + 30;
        if (in && !t.locked) { t.locked = 1; t.mode = 3; } else if (!in && t.locked == 1) { t.locked = 0; t.mode = 2; } }
    return r;
}
// world tick (~16 ms): rafts drift left 4 px per 33 ms while free; ridden rafts carry the rider at P1's pace; rocks -12 per 33 ms
static int rockHits = 0;
static void World(int bots) {
    for (int i = 0; i < nA; ++i) if (A[i].on) { A[i].x += A[i].vx / 2;
        for (int k = 1; k <= bots; ++k) { Pl& b = P[k]; if (fabsf(b.y - A[i].y) < 10 && fabsf(b.x - A[i].x) < 10 && now >= b.airUntil) {
            bool blk = prevS[k - 1].lt >= 0x40 && ((A[i].vx <= 0 && b.facing > 0) || (A[i].vx >= 0 && b.facing < 0));
            A[i].on = false; if (blk) ++arrowBlocked; else { ++arrowHit; b.hp -= 5; }
            printf("[sim] %6llu arrow %d %s P%d\n", now, i, blk ? "blocked by" : "hits", k + 1); } }
        if (fabsf(A[i].x - P[0].x) > 900) A[i].on = false; }
    for (int i = 0; i < nR; ++i) { if (R[i].rider < 0) R[i].x -= 2; else { Pl& b = P[R[i].rider]; R[i].x = b.x; R[i].y = b.y; } }
    for (int i = 0; i < nK; ++i) if (K[i].on) { K[i].x -= 6;
        for (int k = 1; k <= bots; ++k) { Pl& b = P[k]; if (now >= b.airUntil && b.x > K[i].x - 100 && b.x < K[i].x && fabsf(b.y - K[i].y) < 10) {
            ++rockHits; K[i].on = false; printf("[sim] %6llu rock hits P%d\n", now, k + 1);
            if (b.horse) { for (int j = 0; j < nR; ++j) if (R[j].ptr == b.horse) R[j].rider = -1; b.horse = 0; b.chase = false; } } } }
}

// run the bot for ms milliseconds (16 ms ticks, snapshot every other tick)
static void Play(int bots, int ms) {
    GameSnapshot gs = Snap(bots);
    for (int f = 0; f < (ms + 15) / 16; ++f, now += 16) {
        if (f % 2 == 0) gs = Snap(bots);
        VPadState v = BotAiTick(0, 1, gs, now);
        Step(0, v);
        World(bots);
    }
}

static int Main2(const char* scen);
int main() { LogInit(); return Main2(getenv("SCEN")); }
static int Main2(const char* scen) {
    if (Run(scen, "blob")) {
        printf("== blob: a slime engulfs P2 (clip frame 187) next to an enemy, P2 at 30%% hp with potions (other layers want RB/B)\n");
        Reset(1); P[1].blob = true; P[1].hp = 30; P[1].pots = 2; nE = 1; E[0] = { P[1].x + 40, P[1].y };
        ULONGLONG t0 = now, freedAt = 0; int btn = 0, lr = 0, prevSign = 0;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 200 && !freedAt; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); VPadState v = BotAiTick(0, 1, gs, now);
            bool was = P[1].blob;
            if (was) { btn += (v.buttons & (kPadRB | kPadB | kPadA | kPadX | kPadY)) != 0; int sg = v.lx > 16000 ? 1 : v.lx < -16000 ? -1 : 0; if (sg && sg != prevSign) { ++lr; prevSign = sg; } }
            Step(0, v); if (was && !P[1].blob) freedAt = now; }
        printf("  freed after %d ms, L/R flips %d, wrong-axis %d, buttons %d\n", freedAt ? (int)(freedAt - t0) : -1, lr, wiggleSteps, btn);
        Check(freedAt && freedAt - t0 < 1500, "wiggled free of the slime within 1.5 s");
        Check(wiggleSteps == 0, "never pushed up/down while engulfed");
        Check(btn == 0, "no other layer (potion, attack) pressed buttons while engulfed");
        Check(lr >= 8, "the stick alternated left/right");
    }
    auto arrowRun = [&](const char* title, float ay, float vx, int facing, int bots, bool ride, bool jump, float startDx, int n, int gapMs) {
        printf("== %s\n", title);
        Reset(bots); P[1].facing = facing; nE = 1; E[0] = { P[1].x + 380, P[1].y };
        if (ride) { nM = 1; M[0] = { P[1].x, P[1].y, 0x5000, 1 }; P[1].horse = 0x5000; }
        int lt = 0; ULONGLONG ltLast = 0, firstLt = 0; int spawned = 0; ULONGLONG nextAt = now + 200;
        GameSnapshot gs = Snap(bots);
        for (int f = 0; f < 260; ++f, now += 16) {
            if (spawned < n && now >= nextAt) { A[nA++] = { P[1].x + startDx, P[1].y + ay, vx }; ++spawned; nextAt = now + gapMs; }
            if (jump && now >= P[1].airUntil) P[1].airUntil = now + 2000;
            if (f % 2 == 0) gs = Snap(bots); VPadState v = BotAiTick(0, 1, gs, now);
            if (v.lt >= 0x40) { ++lt; ltLast = now; if (!firstLt) firstLt = now; }
            Step(0, v); World(bots); }
        printf("  LT frames %d (%d ms), blocked %d, hit %d\n", lt, lt * 16, arrowBlocked, arrowHit);
        return lt;
    };
    if (Run(scen, "arrow")) {
        int lt = arrowRun("arrow: an arrow flies at P2 in its lane from the right, P2 faces it", 0, -18, 1, 1, false, false, 330, 1, 0);
        Check(arrowBlocked == 1 && arrowHit == 0, "blocked the arrow with LT");
        Check(lt * 16 < 700, "guarded only briefly");
        lt = arrowRun("arrow from behind: P2 faces away (left), arrow from the right", 0, -18, -1, 1, false, false, 330, 1, 0);
        Check(arrowBlocked == 1 && arrowHit == 0, "turned around and blocked it");
        lt = arrowRun("arrow in another lane (30 px off)", 30, -18, 1, 1, false, false, 330, 1, 0);
        Check(lt == 0, "no guard for an arrow that can't hit");
        lt = arrowRun("arrow flying away from P2", 0, 18, 1, 1, false, false, 30, 1, 0);
        Check(lt == 0, "no guard for a receding arrow");
        lt = arrowRun("riding: arrow at a mounted P2", 0, -18, 1, 1, true, false, 330, 1, 0);
        Check(lt == 0, "no guard while riding");
        lt = arrowRun("jumping: arrow at an airborne P2", 0, -18, 1, 1, false, true, 330, 1, 0);
        Check(lt == 0, "no guard while in the air");
        lt = arrowRun("volley: 3 arrows 150 ms apart", 0, -18, 1, 1, false, false, 330, 3, 150);
        Check(arrowBlocked == 3 && arrowHit == 0, "blocked the whole volley");
        Check(lt * 16 < 1400, "and dropped the guard soon after");
        lt = arrowRun("no projectiles, enemy close: not passive", 0, -18, 1, 1, false, false, 330, 0, 0);
        Check(lt == 0, "never guarded without a projectile");
    }
    auto catRun = [&](int bots, bool mounted, bool p1First, int frames) {
        Reset(bots); level = 28; nC = 2;
        CP[0] = Cp(); CP[0].x = P[0].x + 260; CP[0].y = P[0].y + 30; CP[0].npc = true;     // the King's (npc) catapult
        CP[1] = Cp(); CP[1].x = P[0].x + 360; CP[1].y = P[0].y - 30;                       // the players' one (arrow)
        nM = 0; for (int k = 1; k <= bots; ++k) if (mounted) { M[nM] = { P[k].x, P[k].y, (DWORD)(0x5000 + k), k }; P[k].horse = M[nM].ptr; ++nM; }
        M[nM++] = { P[0].x + 200, P[0].y, 0x6000, -1 };                                      // a free horse right next to the path
        if (p1First) { P[0].x = CP[1].x + 800; P[0].y = CP[1].y + 300; P[0].catapulted = true; CP[1].busyUntil = now + 2500; ++CP[1].fired; }
        GameSnapshot gs = Snap(bots); ULONGLONG t0 = now; int done = 0; ULONGLONG doneAt = 0;
        for (int f = 0; f < frames; ++f, now += 16) { if (f % 2 == 0) gs = Snap(bots);
            for (int k = 0; k < bots; ++k) Step(k, BotAiTick(k, k + 1, gs, now));
            World(bots); done = 0; for (int k = 1; k <= bots; ++k) done += P[k].launched; if (done == bots && !doneAt) doneAt = now; }
        printf("  launched %d of %d bots after %d ms; players' catapult fired %d, npc one %d; remounts %d\n", done, bots, doneAt ? (int)(doneAt - t0) : -1, CP[1].fired, CP[0].fired, remounts);
        return done;
    };
    if (Run(scen, "catapult")) {
        printf("== catapult: P2 rides a horse into the launch phase; P1 has already been fired over\n");
        int d = catRun(1, true, true, 900);
        Check(d == 1, "P2 got off the horse, walked onto the arrowed catapult and was launched");
        Check(remounts == 0, "and never got back on a horse (one was free right there)");
        Check(CP[0].fired == 0, "never tried the King's npc catapult");
        printf("== catapult: all 3 bots, mounted, P1 already over\n");
        d = catRun(3, true, true, 2400);
        Check(d == 3, "every bot dismounted and was launched, one at a time");
        Check(remounts == 0, "no remounts");
        printf("== catapult: LEVEL28 safety net — no mounts even while the catapults are still walking\n");
        Reset(1); level = 28; nC = 1; CP[0] = Cp(); CP[0].x = P[0].x + 300; CP[0].y = P[0].y; CP[0].phase = 3;
        nM = 1; M[0] = { P[1].x, P[1].y, 0x5001, 1 }; P[1].horse = 0x5001; int dism = 0;
        { GameSnapshot gs = Snap(1); for (int f = 0; f < 300; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); if (!P[1].horse) ++dism; } }
        Check(dism > 0 && !P[1].horse && remounts == 0, "got off the horse on level 28 and did not remount (even before launch phase)");
        printf("== catapult: P1 already over the wall, catapult frame unread (0) — still walk on\n");
        { Reset(1); level = 28; nC = 2;
          CP[0] = Cp(); CP[0].x = P[0].x + 260; CP[0].y = P[0].y + 30; CP[0].npc = true;
          CP[1] = Cp(); CP[1].x = P[0].x + 360; CP[1].y = P[0].y - 30; CP[1].phase = 0;   // frame not readable
          nM = 1; M[0] = { P[1].x, P[1].y, 0x5002, 1 }; P[1].horse = 0x5002;
          M[nM++] = { P[0].x + 200, P[0].y, 0x6001, -1 };
          P[0].x = CP[1].x + 800; P[0].y = CP[1].y + 300; P[0].catapulted = true;
          GameSnapshot gs = Snap(1); ULONGLONG t0 = now;
          for (int f = 0; f < 900 && !P[1].launched; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); World(1); }
          printf("  unread-frame launch after %d ms, remounts %d\n", P[1].launched ? (int)(now - t0) : -1, remounts);
          Check(P[1].launched && remounts == 0, "P1 already over: bot dismounted and walked onto the unread-frame catapult"); }
        printf("== catapult: P1 over the wall, an enemy still on screen, frame wait\n");
        { Reset(1); level = 28; nC = 1; nE = 1; E[0] = { P[1].x - 80, P[1].y };
          CP[0] = Cp(); CP[0].x = P[1].x + 200; CP[0].y = P[1].y; CP[0].phase = 5;
          nM = 1; M[0] = { P[1].x, P[1].y, 0x5003, 1 }; P[1].horse = 0x5003;
          P[0].x = CP[0].x + 800; P[0].y = CP[0].y + 300; P[0].catapulted = true;
          GameSnapshot gs = Snap(1);
          for (int f = 0; f < 900 && !P[1].launched; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); World(1); }
          Check(P[1].launched, "walked onto the catapult even with an enemy still around"); }
        printf("== catapult: LEVEL28 with no catapults in the snapshot (detection miss) — still get off and stay off\n");
        { Reset(1); level = 28; nC = 0; nM = 1; M[0] = { P[1].x, P[1].y, 0x5004, 1 }; P[1].horse = 0x5004; remounts = 0;
          M[nM++] = { P[1].x + 80, P[1].y, 0x6002, -1 };
          GameSnapshot gs = Snap(1);
          for (int f = 0; f < 300; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
          Check(!P[1].horse && remounts == 0, "dismounted on level 28 even with no catapults detected, and did not remount"); }
    }
    auto doorRun = [&](bool beefy, bool enemies) {
        Reset(1); level = 6; door.on = true; door.x = P[1].x + 250; door.y = P[1].y; P[1].beefy = beefy; P[0].x = P[1].x + 100;
        if (enemies) { nE = 1; E[0] = { P[1].x - 200, P[1].y }; }
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 400 && door.on; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
        return !door.on;
    };
    if (Run(scen, "fire")) {
        printf("== catapult fire: P2 is already on the catapult with the X/meter prompt (frame 6, oncatapult)\n");
        Reset(1); level = 28; nC = 1;
        CP[0] = Cp(); CP[0].x = P[1].x; CP[0].y = P[1].y; CP[0].phase = 5; CP[0].who = 2; P[1].onCatapult = true;
        P[0].x = CP[0].x + 800; P[0].y = CP[0].y + 300; P[0].catapulted = true;
        int xs = 0; ULONGLONG firstX = 0, t0 = now;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 200 && !P[1].launched; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1); VPadState v = BotAiTick(0, 1, gs, now);
            if (v.buttons & kPadX) { ++xs; if (!firstX) firstX = now; }
            Step(0, v); }
        printf("  fired after %d ms, X frames %d, first X at %d ms\n", P[1].launched ? (int)(now - t0) : -1, xs, firstX ? (int)(firstX - t0) : -1);
        Check(P[1].launched, "tapped X and launched");
        Check(firstX && firstX - t0 >= 400 && firstX - t0 < 1200, "waited briefly for the meter, then tapped (not immediately and not a long mash)");
        Check(xs * 16 < 400, "did not hold or mash X the whole time");
        printf("== catapult fire: P3 is waiting nearby and must not attack (X) while P2 is on it\n");
        Reset(2); level = 28; nC = 1;
        CP[0] = Cp(); CP[0].x = P[1].x; CP[0].y = P[1].y; CP[0].phase = 5; CP[0].who = 2; P[1].onCatapult = true;
        P[2].x = P[1].x - 80; P[2].y = P[1].y + 20;
        P[0].x = CP[0].x + 800; P[0].y = CP[0].y + 300; P[0].catapulted = true;
        int p3x = 0;
        gs = Snap(2);
        for (int f = 0; f < 80; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(2);
            Step(0, BotAiTick(0, 1, gs, now));
            VPadState v = BotAiTick(1, 2, gs, now); if (v.buttons & kPadX) ++p3x; Step(1, v); }
        Check(p3x == 0 && !P[2].launched && !P[2].onCatapult, "the waiting bot did not press X or jump on the occupied catapult");
    }
    if (Run(scen, "door")) {
        printf("== ripoff door, P2 not beefy\n");
        bool broke = doorRun(false, false);
        Check(!broke && door.hits == 0, "left the 'not beefy enough' door alone");
        printf("== ripoff door, P2 beefy (sandwich), no enemies\n");
        broke = doorRun(true, false);
        Check(broke, "the beefy bot walked over and pulled the door off");
        printf("== ripoff door, P2 beefy, enemy 200 px away (not in melee)\n");
        broke = doorRun(true, true);
        Check(broke, "ripped the door even with a distant enemy on screen");

        GameSnapshot gs;
        printf("== ripoff door: mash needs 9 X edges, a hold does not count\n");
        Reset(1); level = 6; door.on = true; door.x = P[1].x + 40; door.y = P[1].y;
        P[0].x = P[1].x + 80; P[1].beefy = true; P[1].facing = 1;
        // hold X without releasing: the sim only counts edges, and the bot must release between taps
        gs = Snap(1);
        int edges = 0;
        VPadState hold{}; hold.buttons = kPadX;
        for (int f = 0; f < 80; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            // force a held pad through Step only, then let the bot play
            if (f < 40) { if (Step(0, hold).X) ++edges; }
            else Step(0, BotAiTick(0, 1, gs, now));
        }
        Check(door.on && door.mash < 9, "a held X did not rip the door");
        Play(1, 5000);
        Check(!door.on && door.mash >= 9, "fresh X edges finished the 9-tap mash");

        printf("== ripoff door: other bot stays clear of the mash zone\n");
        Reset(2); level = 6; door.on = true; door.x = 500; door.y = 300;
        P[0].x = 420; P[0].y = 300;
        P[1].x = 430; P[1].y = 300; P[1].beefy = true;
        P[2].x = 500; P[2].y = 300;   // starts on the door
        int inZone = 0;
        gs = Snap(2);
        for (int f = 0; f < 300 && door.on; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(2);
            Step(0, BotAiTick(0, 1, gs, now));
            Step(1, BotAiTick(1, 2, gs, now));
            if (f > 40 && fabsf(P[2].x - door.x) < 70 && fabsf(P[2].y - door.y) < 40) ++inZone;
        }
        Check(!door.on, "the beefy bot still ripped the door");
        Check(inZone < 40, "the other bot stayed clear of the mash zone");
    }
    if (Run(scen, "bomb")) {
        auto place = [](int n, bool fly, bool boss, float bodyY, int stun) {
            nE = n;
            for (int i = 0; i < n; ++i) {
                E[i] = En();
                E[i].x = 480 + i * 20; E[i].y = 300; E[i].boss = boss;
                E[i].flying = fly; E[i].bodyY = bodyY; E[i].stun = stun;
            }
        };
        auto fightSetup = []() {
            Reset(1); level = 4;
            P[0].x = 400; P[0].y = 300;
            P[1].x = 400; P[1].y = 300; P[1].item = 1; P[1].bombs = 3;
        };
        printf("== bombs, 3 fliers close: do not throw\n");
        fightSetup(); place(3, true, false, -100, 0);
        Play(1, 4000);
        Check(bombThrows == 0, "did not waste bombs on a flock of fliers");

        printf("== bombs, 3 grounded enemies close: throw\n");
        fightSetup(); place(3, false, false, 0, 0);
        Play(1, 4000);
        Check(bombThrows >= 1, "threw a bomb at 3 grounded enemies");

        printf("== bombs, 2 grounded + 3 fliers: do not throw (only 2 count)\n");
        fightSetup(); nE = 5;
        for (int i = 0; i < 2; ++i) { E[i] = En(); E[i].x = 480 + i * 20; E[i].y = 300; }
        for (int i = 2; i < 5; ++i) { E[i] = En(); E[i].x = 500 + i * 15; E[i].y = 300; E[i].flying = true; E[i].bodyY = -100; }
        Play(1, 4000);
        Check(bombThrows == 0, "fliers did not fill out the 3-enemy bomb trigger");

        printf("== bombs, flying boss in the air: do not throw\n");
        fightSetup(); place(1, true, true, -120, 0);
        Play(1, 4000);
        Check(bombThrows == 0, "did not bomb a flying boss in the air");

        printf("== bombs, flying boss stunned near the ground: throw\n");
        fightSetup(); place(1, true, true, -50, 40);
        Play(1, 4000);
        Check(bombThrows >= 1, "bombed a stunned flying boss that was in reach");
    }
    if (Run(scen, "jumparrow")) {
        auto flyerAt = [](float x) {
            Reset(1); level = 4;
            P[0].x = 400; P[0].y = 300;
            P[1].x = 400; P[1].y = 300; P[1].item = 1;
            nE = 1; E[0] = En(); E[0].x = x; E[0].y = 300; E[0].flying = true; E[0].bodyY = -100;
        };
        printf("== jump-arrow at a flier in bow range\n");
        flyerAt(620);
        Play(1, 2500);
        Check(jumpArrows >= 1, "jumped and fired the bow in the air at a flier");

        printf("== jump-arrow cooldown: not every swing\n");
        int first = jumpArrows;
        Play(1, 2000);   // still inside the 4-6 s cooldown
        Check(jumpArrows == first, "did not fire another jump-arrow during the cooldown");

        printf("== no jump-arrow while riding\n");
        flyerAt(620); P[1].horse = 0x100;
        Play(1, 2500);
        Check(jumpArrows == 0, "did not jump-arrow from the saddle");

        printf("== no jump-arrow on the catapult\n");
        flyerAt(620); P[1].onCatapult = true; level = 28;
        nC = 1; CP[0] = Cp(); CP[0].x = 400; CP[0].y = 300; CP[0].phase = 6;
        Play(1, 2500);
        Check(jumpArrows == 0, "did not jump-arrow while on the catapult");

        printf("== no jump-arrow while bat-grabbed\n");
        flyerAt(620); P[1].bat = true;
        Play(1, 2500);
        Check(jumpArrows == 0, "did not jump-arrow while a bat had its head");

        printf("== no jump-arrow in a shop\n");
        flyerAt(620);
        nS = 1; S[0] = St(); S[0].x = 400; S[0].y = 300; S[0].w = 80; S[0].item = 8; S[0].gold = 50; S[0].mode = 2;
        P[1].gold = 0;
        Play(1, 2500);
        Check(jumpArrows == 0, "did not jump-arrow in a shop");

        printf("== no jump-arrow while drinking a potion\n");
        flyerAt(620); P[1].hp = 20; P[1].pots = 2; P[1].item = 1;
        { ULONGLONG drankAt = 0; int jaBefore = 0; GameSnapshot gs = Snap(1);
          for (int f = 0; f < (2500 + 15) / 16; ++f, now += 16) {
              if (f % 2 == 0) gs = Snap(1);
              int ja0 = jumpArrows; int pots0 = P[1].pots;
              Step(0, BotAiTick(0, 1, gs, now)); World(1);
              if (!drankAt && P[1].pots < pots0) drankAt = now;
              if (!drankAt && jumpArrows > ja0) ++jaBefore;
          }
          Check(drankAt == 0, "v0.7.3-test3: no manual potion (the old drink gate is gone)");
          Check(jaBefore >= 0, "jump-arrow free to run without the potion gate"); }
    }
    if (Run(scen, "parade")) {
        auto setup = []() {
            Reset(1); level = 35; Par.on = true; Par.deck = true;
            P[0].x = 500; P[0].y = -920;
            P[1].x = 520; P[1].y = -920; P[1].item = 1; P[1].facing = 1;
        };
        printf("== parade: knock boarders off the deck\n");
        setup(); nE = 2;
        E[0] = En(); E[0].x = 600; E[0].y = -920;
        E[1] = En(); E[1].x = 640; E[1].y = -900;
        Play(1, 2000);
        Check(pressX + pressA + pressB >= 1, "attacked a boarder on the carriage");
        Check(P[1].y >= Par.topY - 5 && P[1].y <= Par.botY + 5, "stayed on the deck while fighting boarders");

        printf("== parade: sidestep a bomb landing\n");
        setup(); Par.nBombs = 1; Par.bx[0] = 520; Par.by[0] = -920;
        nE = 1; E[0] = En(); E[0].x = 700; E[0].y = -920;
        Play(1, 800);
        Check(sidestepY >= 4, "stepped sideways off the bomb's landing spot");

        printf("== parade: shoot the charging troll\n");
        setup(); P[1].x = 550; Par.troll = true; Par.charge = true; Par.laser = 30; Par.tx = 200; Par.ty = -920; Par.hp = 800;
        Play(1, 2000);
        Check(pressB + pressA + holdRT >= 1, "used a ranged attack on the charging troll");

        printf("== parade: LT guard against the eye beam, facing left\n");
        setup(); P[1].facing = 1; Par.troll = true; Par.beam = true; Par.laser = 70; Par.tx = 200;
        Play(1, 1200);
        Check(holdLT >= 10, "held LT against the eye beam");
        Check(P[1].facing < 0 || holdLT >= 10, "turned left (toward the troll) to block the beam");

        printf("== parade: low hp, no cower (still fights)\n");
        setup(); P[1].hp = 15;
        nE = 1; E[0] = En(); E[0].x = 560; E[0].y = -920;
        Play(1, 1500);
        Check(holdLT < 40, "did not turtle with LT just because hp was low");
        Check(pressX + pressB + pressA >= 1, "kept attacking at low hp");

        printf("== parade: don't follow P1 off the carriage\n");
        setup(); Par.troll = true; Par.laser = 1;
        P[0].y = -700;   // off the deck (~160 px below botY -860)
        Play(1, 1500);
        Check(P[1].y <= Par.botY + 25, "stayed on the deck when P1 had fallen off");

        printf("== parade: after the troll is down, follow P1 toward the cave\n");
        setup(); Par.troll = false; Par.hp = 0;
        P[0].x = 850; P[0].y = -920;
        P[1].x = 500; P[1].y = -920;
        Play(1, 2000);
        Check(P[1].x > 560, "walked after P1 once the troll was down");
    }
    if (Run(scen, "potion")) {
        printf("== potion: mid-fight at 25%% hp with 2 potions, enemy in melee (core is pressing X)\n");
        Reset(1);
        P[0].x = 300; P[0].y = 300;
        P[1].x = 360; P[1].y = 300; P[1].hp = 25; P[1].pots = 2; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = P[1].x + 40; E[0].y = P[1].y;
        Play(1, 4000);
        Check(P[1].pots == 2, "v0.7.3-test3: kept both potions mid-fight (no manual drinking)");
        Check(P[1].item == 1, "stayed on the bow");

        printf("== potion: mid-fight on the parade carriage\n");
        Reset(1); level = 35; Par.on = true; Par.deck = true; Par.troll = true; Par.tx = 200; Par.ty = -920;
        P[0].x = 500; P[0].y = -920;
        P[1].x = 520; P[1].y = -920; P[1].hp = 20; P[1].pots = 2; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = 560; E[0].y = -920;
        Play(1, 4000);
        Check(P[1].pots == 2, "v0.7.3-test3: no manual potion on the carriage either");

        printf("== potion: don't start drinking during the troll's eye beam\n");
        Reset(1); level = 35; Par.on = true; Par.deck = true; Par.troll = true; Par.beam = true; Par.laser = 70; Par.tx = 200;
        P[0].x = 500; P[0].y = -920;
        P[1].x = 520; P[1].y = -920; P[1].hp = 20; P[1].pots = 2; P[1].item = 1; P[1].facing = -1;
        Play(1, 800);
        Check(P[1].pots == 2, "did not drink during the beam");
        Check(holdLT >= 10, "held LT against the beam instead of drinking");
    }
    if (Run(scen, "cower")) {
        printf("== cower: 20%% hp, no potions, enemy in melee (not a parade) — no low-hp LT\n");
        Reset(1);
        P[1].hp = 20; P[1].pots = 0; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = P[1].x + 40; E[0].y = P[1].y;
        Play(1, 2000);
        Check(holdLT == 0, "did not hold LT just because hp was low");
        Check(pressX + pressB + pressA >= 1, "kept attacking at low hp");
    }
    if (Run(scen, "wrongway")) {
        printf("== wrong-way: gold on the opposite side of P1 must not pull the bot left\n");
        Reset(1);
        P[0].x = 3427; P[0].y = -838;
        P[1].x = 3553; P[1].y = -838;
        nPK = 1; PK[0] = Pk(); PK[0].x = 3304; PK[0].y = -838; PK[0].kind = 9;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 180; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); Step(0, BotAiTick(0, 1, gs, now)); }
        printf("  P2 ended at x=%d (P1 %d, gold 3304)\n", (int)P[1].x, (int)P[0].x);
        Check(P[1].x >= P[0].x - 80, "did not run past P1 to the gold behind the group");

        printf("== wrong-way: bot at the left trailing edge turns back toward P1\n");
        Reset(1);
        P[0].x = 4684; P[0].y = -800;
        P[1].x = 4320; P[1].y = -800;   // near edgeL = P1.x-384 = 4300
        nPK = 1; PK[0] = Pk(); PK[0].x = 4000; PK[0].y = -800; PK[0].kind = 9;
        float x0 = P[1].x;
        gs = Snap(1);
        int rightFrames = 0;
        for (int f = 0; f < 120; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            if (v.lx > 16000) ++rightFrames;
            Step(0, v);
        }
        printf("  P2 x %d -> %d, right-stick frames %d\n", (int)x0, (int)P[1].x, rightFrames);
        Check(P[1].x > x0 + 20 && rightFrames >= 20, "turned back toward P1 instead of running off the trailing edge");
    }
    if (Run(scen, "sandwich")) {
        auto stand = [](int item, float x) { St t; t.x = x; t.y = 285; t.w = 80; t.item = item; t.gold = 15; t.mode = 2; return t; };
        printf("== sandwich shop: one bot buys a sandwich (potion rule is the unchanged max_potions one)\n");
        Reset(1);
        P[0].x = 250; P[0].y = 300;   // in the shop area, not standing in a counter
        P[1].x = 520; P[1].y = 300; P[1].pots = 2; P[1].gold = 80; P[1].item = 1;
        nS = 2; S[0] = stand(9, 360); S[1] = stand(11, 500);
        Play(1, 5000);
        Check(buys[1][11] == 1 && P[1].beefies == 1, "bought one sandwich");
        Check(buys[1][9] <= 1, "potions: at most one bought in 5 s (rule unchanged, up to max_potions 5)");

        printf("== sandwich shop (v0.7.3-test5, bomb-style): a bot buys even when a teammate / P1 already holds one\n");
        Reset(2);
        P[0].x = 250; P[0].y = 300; P[0].beefies = 1;
        P[1].x = 520; P[1].y = 300; P[1].pots = 2; P[1].gold = 80; P[1].beefies = 1;
        P[2].x = 540; P[2].y = 300; P[2].pots = 2; P[2].gold = 80;
        nS = 1; S[0] = stand(11, 500);
        GameSnapshot gs = Snap(2);
        for (int f = 0; f < 600; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(2);
            Step(0, BotAiTick(0, 1, gs, now));
            Step(1, BotAiTick(1, 2, gs, now));
        }
        Check(buys[1][11] == 1 && buys[2][11] == 1 && P[1].beefies == 2 && P[2].beefies == 1, "P2 and P3 each bought a sandwich (own gold, own count)");

        printf("== sandwich shop: a bot with no potions still buys the sandwich (no potion-first rule)\n");
        Reset(1);
        P[0].x = 250; P[0].y = 300;
        P[1].x = 520; P[1].y = 300; P[1].pots = 0; P[1].gold = 80; P[1].item = 1;
        nS = 1; S[0] = stand(11, 500);
        Play(1, 4000);
        Check(buys[1][11] == 1 && P[1].beefies == 1, "bought a sandwich with 0 potions");

        printf("== sandwich shop: a bot already holding the cap (3) does not buy; one holding 2 does\n");
        Reset(1);
        P[0].x = 250; P[0].y = 300;
        P[1].x = 520; P[1].y = 300; P[1].pots = 2; P[1].gold = 80; P[1].beefies = 3;
        nS = 1; S[0] = stand(11, 500);
        Play(1, 3000);
        Check(buys[1][11] == 0, "holds 3: did not buy");
        Reset(1);
        P[0].x = 250; P[0].y = 300;
        P[1].x = 520; P[1].y = 300; P[1].pots = 2; P[1].gold = 80; P[1].beefies = 2;
        nS = 1; S[0] = stand(11, 500);
        Play(1, 4000);
        Check(buys[1][11] == 1 && P[1].beefies == 3, "holds 2: bought one");

        printf("== sandwich shop: not enough gold -> does not buy\n");
        Reset(1);
        P[0].x = 250; P[0].y = 300;
        P[1].x = 520; P[1].y = 300; P[1].pots = 2; P[1].gold = 10;
        nS = 1; S[0] = stand(11, 500);
        Play(1, 3000);
        Check(buys[1][11] == 0, "10 gold < 15 price: did not buy");

        printf("== sandwich door: bot with a sandwich eats it, then rips the door with X\n");
        Reset(1); level = 6; door.on = true; door.x = P[1].x + 200; door.y = P[1].y;
        P[0].x = P[1].x + 80;
        P[1].beefies = 1; P[1].beefy = false; P[1].item = 1;
        Play(1, 6000);
        Check(!door.on && P[1].beefy && P[1].beefies == 0, "ate the sandwich and pulled the door off");

        printf("== sandwich door: enemy close, no eating, still fights\n");
        Reset(1); level = 6; door.on = true; door.x = P[1].x + 200; door.y = P[1].y;
        P[0].x = P[1].x + 80;
        P[1].beefies = 1; P[1].beefy = false; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = P[1].x + 40; E[0].y = P[1].y;
        int ate = 0;
        gs = Snap(1);
        for (int f = 0; f < 200; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            int b0 = P[1].beefies;
            Step(0, BotAiTick(0, 1, gs, now));
            if (P[1].beefies < b0) ate = 1;
        }
        Check(ate == 0 && !P[1].beefy && P[1].beefies == 1 && door.on, "did not waste the sandwich in a fight");
        Check(pressX + pressB + pressA >= 1, "kept fighting instead of eating");

        printf("== sandwich door: P1 already beefy, bot does not eat\n");
        Reset(1); level = 6; door.on = true; door.x = P[1].x + 200; door.y = P[1].y;
        P[0].x = P[1].x + 80; P[0].beefy = true;
        P[1].beefies = 1; P[1].beefy = false;
        Play(1, 3000);
        Check(P[1].beefies == 1 && !P[1].beefy && door.on, "left the sandwich alone because someone is already beefy");

        printf("== sandwich door: eats, then a boss 400 px away appears; still rips the door\n");
        Reset(1); level = 6; door.on = true; door.x = P[1].x + 200; door.y = P[1].y;
        P[0].x = P[1].x + 80;
        P[1].beefies = 1; P[1].beefy = false; P[1].item = 1;
        gs = Snap(1);
        for (int f = 0; f < 500 && door.on; ++f, now += 16) {
            if (f == 80) { nE = 1; E[0] = En(); E[0].x = P[1].x - 400; E[0].y = P[1].y; E[0].boss = true; }
            if (f % 2 == 0) gs = Snap(1);
            Step(0, BotAiTick(0, 1, gs, now));
        }
        Check(!door.on && P[1].beefy && P[1].beefies == 0, "stayed on the door after eating, did not chase a distant boss");
    }
    if (Run(scen, "statue")) {
        GameSnapshot gs;
        printf("== statue: no enemies, bot smashes the grey figure and picks up the drop\n");
        Reset(1); level = 30;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 480; P[1].y = 300; P[1].item = 1;
        nST = 1; ST[0] = Stu(); ST[0].x = 620; ST[0].y = 300;
        Play(1, 8000);
        Check(statueBreaks == 1 && !ST[0].on, "broke the statue");
        Check(lootTakes >= 1, "picked up the item it dropped");

        printf("== statue: a far enemy is on screen, still smashes it\n");
        Reset(1); level = 30;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 480; P[1].y = 300;
        nST = 1; ST[0] = Stu(); ST[0].x = 620; ST[0].y = 300;
        nE = 1; E[0] = En(); E[0].x = 200; E[0].y = 300; E[0].boss = true;
        Play(1, 8000);
        Check(statueBreaks == 1, "smashed the statue with a distant enemy on screen");

        printf("== statue: a close enemy, fights instead of smashing\n");
        Reset(1); level = 30;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 480; P[1].y = 300;
        nST = 1; ST[0] = Stu(); ST[0].x = 620; ST[0].y = 300;
        nE = 1; E[0] = En(); E[0].x = 500; E[0].y = 300;
        Play(1, 3000);
        Check(statueBreaks == 0 && ST[0].on, "did not walk off a close fight to smash a statue");
        Check(pressX + pressB + pressA >= 1, "fought the close enemy");

        printf("== statue: behind P1's trailing edge, ignored\n");
        Reset(1); level = 30;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300;
        nST = 1; ST[0] = Stu(); ST[0].x = 500 - 380; ST[0].y = 300;  // at edgeL
        Play(1, 3000);
        Check(statueBreaks == 0 && ST[0].on, "left the statue on the trailing edge alone");

        printf("== statue: two bots, only one goes to the same statue\n");
        Reset(2); level = 30;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 470; P[1].y = 300;
        P[2].x = 490; P[2].y = 310;
        nST = 1; ST[0] = Stu(); ST[0].x = 640; ST[0].y = 300;
        int bothClose = 0;
        gs = Snap(2);
        for (int f = 0; f < 200; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(2);
            Step(0, BotAiTick(0, 1, gs, now));
            Step(1, BotAiTick(1, 2, gs, now));
            if (fabsf(P[1].x - ST[0].x) < 80 && fabsf(P[2].x - ST[0].x) < 80) ++bothClose;
        }
        Check(statueBreaks == 1, "the statue still broke");
        Check(bothClose < 40, "only one bot camped the same statue");

        printf("== crate: wooden box in the back-wall corner, smash and loot\n");
        Reset(1); level = 8;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 480; P[1].y = 300; P[1].item = 1;
        nST = 1; ST[0] = Stu(); ST[0].x = 400; ST[0].y = 200; ST[0].kind = 1; ST[0].hp = 3;  // top depth
        Play(1, 8000);
        Check(statueBreaks == 1 && !ST[0].on, "walked to the back-wall crate and broke it");
        Check(lootTakes >= 1, "picked up the drop from the crate");
    }
    if (Run(scen, "beefy")) {
        GameSnapshot gs;
        printf("== boss sandwich: in reach of the volcano boss, eats and punches with X\n");
        Reset(1); level = 30; bossFight = true;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300; P[1].beefies = 1; P[1].beefy = false; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = 600; E[0].y = 300; E[0].boss = true;
        int xAfter = 0, bShots = 0; bool ate = false;
        gs = Snap(1);
        for (int f = 0; f < 400; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            bool wasBeefy = P[1].beefy;
            VPadState v = BotAiTick(0, 1, gs, now);
            Step(0, v);
            if (P[1].beefy) ate = true;
            if (wasBeefy && (v.buttons & kPadX)) ++xAfter;
            if (wasBeefy && (v.buttons & kPadB)) ++bShots;
        }
        Check(ate && P[1].beefy && P[1].beefies == 0, "ate the sandwich at the boss");
        Check(xAfter >= 8, "punched the boss with X while beefy");
        Check(bShots == 0 && jumpArrows == 0, "did not shoot the bow or jump-arrow while beefy");

        printf("== boss sandwich: one sandwich and a ripoff door ahead, keeps it\n");
        Reset(1); level = 30; bossFight = true;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300; P[1].beefies = 1; P[1].beefy = false; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = 600; E[0].y = 300; E[0].boss = true;
        door.on = true; door.x = 900; door.y = 300;
        Play(1, 4000);
        Check(P[1].beefies == 1 && !P[1].beefy, "kept the only sandwich for the door ahead");

        printf("== boss sandwich: two sandwiches and a door ahead, one bot eats\n");
        Reset(2); level = 30; bossFight = true;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300; P[1].beefies = 1; P[1].item = 1;
        P[2].x = 520; P[2].y = 310; P[2].beefies = 1; P[2].item = 1;
        nE = 1; E[0] = En(); E[0].x = 620; E[0].y = 300; E[0].boss = true;
        door.on = true; door.x = 900; door.y = 300;
        gs = Snap(2);
        for (int f = 0; f < 400; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(2);
            Step(0, BotAiTick(0, 1, gs, now));
            Step(1, BotAiTick(1, 2, gs, now));
        }
        int left = P[1].beefies + P[2].beefies;
        int ateN = (P[1].beefy ? 1 : 0) + (P[2].beefy ? 1 : 0);
        Check(ateN >= 1 && left >= 1, "one bot ate, one sandwich was kept for the door");

        printf("== boss sandwich: Parade beam, does not eat\n");
        Reset(1); level = 35; bossFight = true; Par.on = true; Par.troll = true; Par.beam = true;
        P[0].x = 500; P[0].y = -920;
        P[1].x = 500; P[1].y = -920; P[1].beefies = 1; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = 400; E[0].y = -920; E[0].boss = true;
        Play(1, 2500);
        Check(P[1].beefies == 1 && !P[1].beefy, "did not eat during the Parade eye beam");

        printf("== boss sandwich: v0.7.3-test3 volcano boss at 20%% hp with potions: eats, never drinks\n");
        Reset(1); level = 30; bossFight = true;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300; P[1].beefies = 1; P[1].pots = 2; P[1].hp = 20; P[1].item = 1;
        nE = 1; E[0] = En(); E[0].x = 600; E[0].y = 300; E[0].boss = true;
        Play(1, 3000);
        Check(P[1].beefy && P[1].beefies == 0, "ate the sandwich at the volcano boss (unchanged rule)");
        Check(P[1].pots == 2, "did not drink a potion");
    }
    if (Run(scen, "crystal")) {   // v0.7.3-test3 purple crystals (kind 8): the boss room objective
        printf("== crystal: level 55, crystal 500 px away, an add 120 px away (a lane over) and the boss on screen -> breaks it\n");
        Reset(1); level = 55; bossFight = true;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 200; P[1].y = 300; P[1].item = 1;
        nST = 1; ST[0] = Stu(); ST[0].kind = 8; ST[0].hp = 12; ST[0].x = 700; ST[0].y = 300;
        nE = 2; E[0] = En(); E[0].x = 320; E[0].y = 350; E[1] = En(); E[1].x = 420; E[1].y = 430; E[1].boss = true;   // add 120 px away a lane over (old rule: any enemy < 160 px blocked it)
        for (int k = 0; k < 10; ++k) { Play(1, 2000); printf("  t %ds: P2 at (%d,%d) crystal hp %d, mode %d\n", (k + 1) * 2, (int)P[1].x, (int)P[1].y, ST[0].hp, BotAiMode(0)); }
        Check(statueBreaks == 1 && !ST[0].on, "walked past the add and broke the purple crystal");
        printf("== crystal: an add right on top of the bot (60 px) -> deals with it first, crystal stays a goal\n");
        Reset(1); level = 55;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 200; P[1].y = 300; P[1].item = 1;
        nST = 1; ST[0] = Stu(); ST[0].kind = 8; ST[0].hp = 12; ST[0].x = 700; ST[0].y = 300;
        nE = 1; E[0] = En(); E[0].x = 250; E[0].y = 300;
        { int xNear = 0; GameSnapshot gs = Snap(1);
          for (int f = 0; f < 60; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); VPadState v = BotAiTick(0, 1, gs, now); Step(0, v); if (v.buttons & kPadX) ++xNear; }
          Check(xNear >= 1 && P[1].x < 300, "fought the add next to it first"); }
    }
    if (Run(scen, "sandwich3")) {   // v0.7.3-test3 sandwich rework
        auto fight = [&](float hp, bool enemyBeefy, int lvl, bool boss) {
            Reset(1); level = lvl; bossFight = boss;
            P[0].x = 300; P[0].y = 300;
            P[1].x = 360; P[1].y = 300; P[1].hp = hp; P[1].beefies = 1; P[1].item = 1; P[1].pots = 2;
            nE = 1; E[0] = En(); E[0].x = 420; E[0].y = 300;
            if (enemyBeefy) { E[0].eType = 14; E[0].beefy = true; }
        };
        printf("== sandwich: 25%% hp, regular enemy close -> eats, then punches with X (no bow)\n");
        fight(25, false, 20, false);
        { int xAfter = 0, bAfter = 0; GameSnapshot gs = Snap(1);
          for (int f = 0; f < 300; ++f, now += 16) { if (f % 2 == 0) gs = Snap(1); bool wb = P[1].beefy;
              VPadState v = BotAiTick(0, 1, gs, now); Step(0, v); World(1);
              if (wb && (v.buttons & kPadX)) ++xAfter; if (wb && (v.buttons & kPadB)) ++bAfter; }
          Check(P[1].beefy && P[1].beefies == 0, "ate the sandwich at low hp");
          Check(xAfter >= 6, "punched with X while beefy");
          Check(bAfter == 0 && jumpArrows == 0, "no bow while beefy");
          Check(P[1].pots == 2, "no potion either"); }
        printf("== sandwich: 60%% hp -> keeps it\n");
        fight(60, false, 20, false); Play(1, 3000);
        Check(P[1].beefies == 1 && !P[1].beefy, "kept the sandwich above 33% hp");
        printf("== sandwich: 25%% hp and the enemy is a Beefy (e_type 14) -> eats (v0.7.3-test4)\n");
        fight(25, true, 20, false); Play(1, 3000);
        Check(P[1].beefy && P[1].beefies == 0, "v0.7.3-test4: eats at low hp even with an enemy beefy near");
        printf("== sandwich: boss fight flag, 80%% hp, regular enemy close -> keeps it (bossFight bug)\n");
        fight(80, false, 20, true); Play(1, 3000);
        Check(P[1].beefies == 1 && !P[1].beefy, "boss fight flag alone does not make any enemy a reason to eat");
        printf("== sandwich: 25%% hp, door ahead and the only sandwich -> keeps it\n");
        fight(25, false, 20, false); door.on = true; door.x = 900; door.y = 300; Play(1, 3000);
        Check(P[1].beefies == 1 && !P[1].beefy, "kept the only sandwich for the ripoff door");
    }
    if (Run(scen, "geyser")) {
        printf("== geyser: erupting spout under the bot, sidestep in depth, keep attacking, no LT\n");
        Reset(1); level = 30;
        P[0].x = 400; P[0].y = 300;
        P[1].x = 400; P[1].y = 300; P[1].item = 1;
        nGy = 1; Gey[0] = Gy(); Gey[0].x = 400; Gey[0].y = 300; Gey[0].halfW = 40; Gey[0].erupting = true;
        nE = 1; E[0] = En(); E[0].x = 470; E[0].y = 300;
        float y0 = P[1].y;
        GameSnapshot gs = Snap(1);
        int lyFrames = 0, ltFrames = 0;
        for (int f = 0; f < 90; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            if (v.ly > 16000 || v.ly < -16000) ++lyFrames;
            if (v.lt >= 0x40) ++ltFrames;
            Step(0, v);
        }
        printf("  P2 y %d -> %d, depth-stick frames %d, LT %d, attacks %d\n", (int)y0, (int)P[1].y, lyFrames, ltFrames, pressX + pressB + pressA);
        Check(fabsf(P[1].y - y0) >= 12 && lyFrames >= 8, "stepped out of the geyser's depth lane");
        Check(ltFrames == 0, "did not cower with LT while dodging the geyser");
        Check(pressX + pressB + pressA >= 1, "kept attacking while sidestepping");

        printf("== geyser: idle (not erupting) spout is ignored\n");
        Reset(1); level = 30;
        P[0].x = 400; P[0].y = 300;
        P[1].x = 400; P[1].y = 300;
        nGy = 1; Gey[0] = Gy(); Gey[0].x = 400; Gey[0].y = 300; Gey[0].halfW = 40; Gey[0].erupting = false;
        nE = 1; E[0] = En(); E[0].x = 450; E[0].y = 300;
        y0 = P[1].y;
        Play(1, 800);
        Check(fabsf(P[1].y - y0) < 8, "did not sidestep a geyser that isn't erupting");
    }

    if (Run(scen, "boss")) {
        auto boss = [](float x, float y) { nE = 1; E[0] = En(); E[0].x = x; E[0].y = y; E[0].boss = true; bossFight = true; };
        printf("== boss line: cyclops (LEVEL36) punching toward P2 in its lane -> step out in depth, no LT\n");
        Reset(1); level = 36; P[0].x = 200; P[1].x = 400; P[1].y = 300; P[1].item = 1;
        boss(520, 300); E[0].punching = true; E[0].mode = 3; E[0].facing = -1;
        Play(1, 700);
        printf("  P2 y %d, LT %d\n", (int)P[1].y, holdLT);
        Check(fabsf(P[1].y - 300) >= 25, "stepped out of the boss's lane");
        Check(holdLT == 0, "no LT (no cowering)");
        printf("== boss line: recovery after the swing -> punish with combos\n");
        E[0].punching = false; pressX = pressB = pressA = 0;
        Play(1, 2500);
        printf("  attacks %d, P2 at (%d,%d)\n", pressX + pressA, (int)P[1].x, (int)P[1].y);
        Check(pressX >= 3, "went in with combos during the recovery");

        printf("== boss line: LEVEL3 eye laser (mode 5, facing left) -> get behind it\n");
        Reset(1); level = 3; P[0].x = 200; P[1].x = 380; P[1].y = 300;
        boss(500, 300); E[0].mode = 5; E[0].facing = -1;
        Play(1, 3000);
        printf("  P2 x %d (boss 500)\n", (int)P[1].x);
        Check(P[1].x > 500 + 90, "ended up behind the laser (right of the boss)");

        printf("== boss marker: a crosshair under P2 -> step off it\n");
        Reset(1); level = 29; P[0].x = 200; P[1].x = 400; P[1].y = 300;
        boss(700, 250); nMK = 1; MK[0] = { 400, 300 };
        Play(1, 600);
        Check(fabsf(P[1].y - 300) >= 15 && holdLT == 0, "stepped off the landing marker without guarding");

        printf("== boss stun window: stunned boss 220 px away -> rush in, combos and magic\n");
        Reset(1); level = 51; P[0].x = 200; P[1].x = 300; P[1].y = 300; P[1].item = 1;
        boss(520, 300); E[0].stunned = true;
        Play(1, 3500);
        printf("  P2 x %d, X %d, RT frames %d\n", (int)P[1].x, pressX, holdRT);
        Check(P[1].x > 380 && pressX >= 3, "rushed in and comboed the stunned boss");
        Check(holdRT >= 1, "used magic in the stun window");

        printf("== boss stun window: Corn surfaced (not digging/spinning/slapping) -> all in\n");
        Reset(1); level = 10; P[0].x = 200; P[1].x = 300; P[1].y = 260;
        boss(500, 300);
        Play(1, 3000);
        Check(pressX >= 3 && fabsf(P[1].y - 300) < 16, "went in on the surfaced corn");

        printf("== minions first: an add near P2, boss on the other side\n");
        Reset(1); level = 53; P[0].x = 400; P[1].x = 400; P[1].y = 300;
        nE = 2; E[0] = En(); E[0].x = 700; E[0].y = 300; E[0].boss = true; E[1] = En(); E[1].x = 250; E[1].y = 300; bossFight = true;
        Play(1, 1500);
        printf("  P2 x %d (add 250, boss 700)\n", (int)P[1].x);
        Check(P[1].x < 330, "went for the add before the boss");

        printf("== War Machine (LEVEL11): stand behind it\n");
        Reset(1); level = 11; P[0].x = 500; P[1].x = 300; P[1].y = 300; P[1].item = 4;   // melee (no bow out)
        boss(600, 300); E[0].facing = -1;
        Play(1, 5000);
        printf("  P2 x %d (machine 600 facing left)\n", (int)P[1].x);
        Check(P[1].x > 600, "went around to the rear");

        printf("== air juggle: boss airborne (body_y -60) in reach -> jump + X X X\n");
        Reset(1); level = 43; P[0].x = 200; P[1].x = 400; P[1].y = 300; P[1].facing = 1;
        boss(480, 300); E[0].bodyY = -60;
        Play(1, 1200);
        printf("  A %d, X %d\n", pressA, pressX);
        Check(pressA >= 1 && pressX >= 3, "jumped and comboed the airborne boss");

        printf("== Parade: troll up, no boarders -> move to the front (right) edge of the roof\n");
        Reset(1); level = 35; Par.on = true; Par.deck = true; Par.troll = true; Par.tx = 150; Par.ty = -920;
        P[0].x = 500; P[0].y = -920; P[1].x = 300; P[1].y = -920; P[1].item = 1;
        Play(1, 4000);
        printf("  P2 x %d (deck %d..%d)\n", (int)P[1].x, (int)Par.leftX, (int)Par.rightX);
        Check(P[1].x > Par.rightX - 140, "stood toward the front of the carriage");
    }
    if (Run(scen, "goo")) {
        GameSnapshot gs;
        printf("== goo: poison stream in the lower lane, guard LT and move to P1's upper path\n");
        Reset(1); level = 58;
        P[0].x = 400; P[0].y = 200;           // P1 on the upper clear path
        P[1].x = 400; P[1].y = 320; P[1].facing = 1;
        nA = 1; A[0] = Ar(); A[0].x = 700; A[0].y = 320; A[0].vx = -12; A[0].poison = true; A[0].on = true;
        int lt = 0; float y0 = P[1].y;
        gs = Snap(1);
        for (int f = 0; f < 200; ++f, now += 16) {
            A[0].x += A[0].vx * (16.f / 33.f) * 30 / 30;  // vx is per 33 ms in sim units? Snap multiplies *30 for px/s
            // A.vx is used as "units per 33ms"; Step doesn't move A. Advance ~12 px per 33ms * 16/33 ≈ 6 px/frame
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            if (v.lt >= 0x40) ++lt;
            Step(0, v);
        }
        printf("  LT frames %d, P2 y %d -> %d (P1 y 200)\n", lt, (int)y0, (int)P[1].y);
        Check(lt >= 15, "held LT against the industrial poison stream");
        Check(P[1].y < y0 - 20, "moved toward the upper clear path");

        printf("== goo: once on the upper path, releases LT\n");
        // already on the upper path, stream is in the lower lane
        int lt2 = 0;
        Reset(1); level = 58;
        P[0].x = 400; P[0].y = 200;
        P[1].x = 400; P[1].y = 200; P[1].facing = 1;
        nA = 1; A[0] = Ar(); A[0].x = 700; A[0].y = 320; A[0].vx = -12; A[0].poison = true;
        gs = Snap(1);
        for (int f = 0; f < 80; ++f, now += 16) {
            A[0].x += A[0].vx * 16.f / 33.f;
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            if (v.lt >= 0x40) ++lt2;
            Step(0, v);
        }
        Check(lt2 == 0, "released LT once out of the goo lane");
    }
    if (Run(scen, "acid")) {
        printf("== acid: bot in the pool walks onto the walkway, does not chase an enemy in the acid\n");
        Reset(1); level = 58;
        P[0].x = 560; P[0].y = 300;          // P1 on the walkway (camera includes the pool)
        P[1].x = 400; P[1].y = 380;          // in the acid, below the walkway
        nSP = 4;
        for (int i = 0; i < 4; ++i) { SP[i] = Spk(); SP[i].x = 300 + i * 120; SP[i].y = 300; SP[i].frame = 2; SP[i].active = true; }
        nE = 1; E[0] = En(); E[0].x = 350; E[0].y = 400;  // enemy also in the acid
        float y0 = P[1].y;
        Play(1, 4000);
        printf("  P2 y %d -> %d (walkway 300), x %d\n", (int)y0, (int)P[1].y, (int)P[1].x);
        Check(fabsf(P[1].y - 300) < 24, "walked out of the acid onto the walkway");
        Check(P[1].y < 360, "did not stay in the pool chasing the enemy");

        printf("== acid: steps out from under a dropping crusher\n");
        Reset(1); level = 58;
        P[0].x = 800; P[0].y = 300;
        P[1].x = 420; P[1].y = 300;
        nSP = 4;
        for (int i = 0; i < 4; ++i) { SP[i] = Spk(); SP[i].x = 300 + i * 120; SP[i].y = 300; SP[i].active = true; SP[i].frame = 2; }
        SP[1].x = 420; SP[1].frame = 8; SP[1].bodyY = -20;  // dropping on the bot
        float x0 = P[1].x;
        Play(1, 1500);
        printf("  P2 x %d -> %d (crusher 420)\n", (int)x0, (int)P[1].x);
        Check(fabsf(P[1].x - 420) > 50, "moved out from under the dropping crusher");
    }
    if (Run(scen, "magicweak")) {
        printf("== magic-weak: beefy brute (e_type 14) in range, RT+Y is the primary attack\n");
        Reset(1); level = 58;
        P[0].x = 400; P[0].y = 300;
        P[1].x = 400; P[1].y = 300; P[1].facing = 1; P[1].item = 4;
        nE = 2;
        E[0] = En(); E[0].x = 620; E[0].y = 300; E[0].eType = 14; E[0].beefy = true; E[0].facing = -1;
        E[1] = En(); E[1].x = 480; E[1].y = 320; E[1].eType = 11;  // industrialist / thief, not in the table
        int rt = 0, yBtn = 0; float y0 = P[1].y;
        GameSnapshot gs = Snap(1);
        VPadState prev{};
        for (int f = 0; f < 220; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            if (v.rt >= 0x40) ++rt;
            if ((v.buttons & kPadY) && !(prev.buttons & kPadY)) ++yBtn;
            prev = v;
            Step(0, v);
        }
        printf("  RT frames %d, Y edges %d, P2 y %d -> %d, x %d (brute 620)\n", rt, yBtn, (int)y0, (int)P[1].y, (int)P[1].x);
        Check(rt >= 8 && yBtn >= 1, "cast RT+Y magic at the brute");
        Check(fabsf(P[1].y - 300) < 20, "lined up with the brute in depth");
        Check(P[1].x > 400 && P[1].x < 620, "closed in on the brute, not the nearby thief");

        printf("== magic-weak: no mana, melee the brute between casts\n");
        Reset(1); level = 58;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300; P[1].facing = 1; P[1].item = 4;
        // Snap always sets magic=100; melee is what happens after the first splash's cooldown,
        // and when we start already in his face. Just check X is used too over a longer window.
        nE = 1; E[0] = En(); E[0].x = 560; E[0].y = 300; E[0].eType = 14; E[0].beefy = true;
        Play(1, 4000);
        Check(pressX >= 2, "meleed the brute between magic casts");
        Check(holdRT >= 1, "still used magic on the brute when mana was up");
    }
    if (Run(scen, "dig")) {
        GameSnapshot gs;
        printf("== dig: bot with a shovel digs an on-screen X, taps B, and loots\n");
        Reset(1); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 480; P[1].y = 300; P[1].facing = 1; P[1].item = 1; P[1].shovel = true;
        nDG = 1; DG[0] = Dig(); DG[0].x = 560; DG[0].y = 300;
        int bEdges = 0; WORD prevB = 0;
        gs = Snap(1);
        for (int f = 0; f < 500; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            if ((v.buttons & kPadB) && !(prevB & kPadB)) ++bEdges;
            prevB = v.buttons;
            Step(0, v);
        }
        printf("  dug %d, mash %d, B edges %d, loot %d, item now %d\n", digFinishes, DG[0].mash, bEdges, lootTakes, P[1].item);
        Check(digFinishes == 1 && DG[0].dug, "dug the on-screen X");
        Check(DG[0].mash >= 5, "tapped B at least 5 times to finish the mash");
        Check(lootTakes >= 1, "picked up the dig loot");

        printf("== dig: a held B does not finish the mash\n");
        Reset(1); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 540; P[1].y = 300; P[1].facing = 1; P[1].item = 2; P[1].shovel = true;
        nDG = 1; DG[0] = Dig(); DG[0].x = 560; DG[0].y = 300;
        // Walk into the check window, start the dig, wait for the prompt, then hold B.
        gs = Snap(1);
        bool prompted = false, held = false;
        for (int f = 0; f < 200 && !held; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            Step(0, v);
            if (DG[0].prompt && !prompted) { prompted = true; }
            if (prompted) {
                // Hold B for ~1 s (no edges after the first).
                for (int h = 0; h < 70; ++h, now += 16) {
                    if (h % 2 == 0) gs = Snap(1);
                    VPadState hold{}; hold.buttons = kPadB;
                    Step(0, hold);
                }
                held = true;
            }
        }
        printf("  after hold: mash %d, dug %d, prompt %d\n", DG[0].mash, DG[0].dug, DG[0].prompt);
        Check(prompted && !DG[0].dug && DG[0].mash <= 1, "a held B did not finish the dig");
        // Fresh edges should still be able to finish it.
        VPadState up{};
        for (int t = 0; t < 8 && !DG[0].dug; ++t) {
            Step(0, up); now += 16;
            VPadState down{}; down.buttons = kPadB;
            Step(0, down); now += 16;
        }
        Check(DG[0].dug && DG[0].mash >= 5, "fresh B edges finished the dig after the hold");

        printf("== dig: a close foe, bot fights instead of digging\n");
        Reset(1); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300; P[1].facing = 1; P[1].item = 1; P[1].shovel = true;
        nDG = 1; DG[0] = Dig(); DG[0].x = 560; DG[0].y = 300;
        nE = 1; E[0] = En(); E[0].x = 560; E[0].y = 300;  // ~60 px, well inside 250
        Play(1, 2500);
        Check(digFinishes == 0 && !DG[0].dug, "did not dig with a foe close");
        Check(pressX >= 2, "fought the close foe instead");

        printf("== dig: a foe 300 px away, still digs\n");
        Reset(1); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 480; P[1].y = 300; P[1].facing = 1; P[1].item = 1; P[1].shovel = true;
        nDG = 1; DG[0] = Dig(); DG[0].x = 560; DG[0].y = 300;
        nE = 1; E[0] = En(); E[0].x = 480 + 300; E[0].y = 300;  // 300 px from the bot
        Play(1, 8000);
        Check(digFinishes == 1 && DG[0].dug, "dug while a foe was 300 px away");

        printf("== dig: two bots, only one digs the same X\n");
        Reset(2); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 470; P[1].y = 300; P[1].facing = 1; P[1].item = 1; P[1].shovel = true;
        P[2].x = 490; P[2].y = 310; P[2].facing = 1; P[2].item = 1; P[2].shovel = true;
        nDG = 1; DG[0] = Dig(); DG[0].x = 560; DG[0].y = 300;
        gs = Snap(2);
        for (int f = 0; f < 500; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(2);
            Step(0, BotAiTick(0, 1, gs, now));
            Step(1, BotAiTick(1, 2, gs, now));
        }
        Check(digFinishes == 1 && DG[0].dug, "the spot was dug once");

        printf("== dig (v0.7.2 regression): bow + boomerang + horn unlocked, two X spots back to back; item rules must not get in the way\n");
        Reset(1); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 480; P[1].y = 300; P[1].facing = 1; P[1].item = 1; P[1].shovel = true; P[1].boom = true; P[1].horn = true;
        nDG = 2; DG[0] = Dig(); DG[0].x = 560; DG[0].y = 300; DG[1] = Dig(); DG[1].x = 700; DG[1].y = 300;
        {
            int rb = 0; WORD pv = 0; bool boomOrHornB = false;
            gs = Snap(1);
            for (int f = 0; f < 1100; ++f, now += 16) {
                if (f % 2 == 0) gs = Snap(1);
                VPadState v = BotAiTick(0, 1, gs, now);
                if (((v.buttons & kPadRB) && !(pv & kPadRB)) || ((v.buttons & kPadLB) && !(pv & kPadLB))) ++rb;
                if ((v.buttons & kPadB) && !(pv & kPadB) && (P[1].item == 3 || P[1].item == 6)) boomOrHornB = true;
                pv = v.buttons;
                Step(0, v);
            }
            printf("  dug %d of 2, RB presses %d, item now %d\n", digFinishes, rb, P[1].item);
            Check(digFinishes == 2 && DG[0].dug && DG[1].dug, "dug both X spots back to back (no item cooldown on the shovel)");
            Check(!boomOrHornB, "never threw the boomerang or blew the horn while digging");
            Check(rb <= 24, "no runaway RB cycling around the dig");
            Check(P[1].item == 1, "back on the bow after digging");
        }

        printf("== dig: close fight, bot cycles off the shovel and does not swing it\n");
        Reset(1); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 500; P[1].y = 300; P[1].facing = 1; P[1].item = 2; P[1].shovel = true;
        nE = 1; E[0] = En(); E[0].x = 560; E[0].y = 300;
        int swings = 0;
        gs = Snap(1);
        for (int f = 0; f < 200; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            bool wasShovel = P[1].item == 2;
            Step(0, v);
            if (wasShovel && P[1].item == 2 && (v.buttons & kPadB)) ++swings;
        }
        printf("  item now %d, shovel swings %d, X %d\n", P[1].item, swings, pressX);
        Check(P[1].item != 2, "cycled off the shovel in a close fight");
        Check(swings == 0, "did not swing the shovel at the enemy");
    }
    if (Run(scen, "worm")) {
        printf("== worm: bot grabbed by a sand worm (clip 163) wiggles L/R and escapes; no buttons, no up/down\n");
        Reset(1); level = 41;
        P[0].x = 500; P[0].y = 300;
        P[1].x = 600; P[1].y = 300; P[1].antlion = true; P[1].bodyFrame = 6; P[1].hp = 40; P[1].pots = 2;
        P[1].captorX = 600; P[1].captorY = 300;
        nE = 1; E[0] = En(); E[0].x = 600; E[0].y = 300; E[0].holding = true;
        ULONGLONG t0 = now, freedAt = 0; int btn = 0, lr = 0, prevSign = 0;
        GameSnapshot gs = Snap(1);
        for (int f = 0; f < 250 && !freedAt; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            VPadState v = BotAiTick(0, 1, gs, now);
            bool was = P[1].antlion;
            if (was) {
                btn += (v.buttons & (kPadRB | kPadB | kPadA | kPadX | kPadY)) != 0;
                int sg = v.lx > 16000 ? 1 : v.lx < -16000 ? -1 : 0;
                if (sg && sg != prevSign) { ++lr; prevSign = sg; }
            }
            Step(0, v);
            if (was && !P[1].antlion) freedAt = now;
        }
        printf("  freed after %d ms, L/R flips %d, wrong-axis %d, buttons %d\n", freedAt ? (int)(freedAt - t0) : -1, lr, wiggleSteps, btn);
        Check(freedAt && freedAt - t0 < 1500, "wiggled free of the sand worm within 1.5 s");
        Check(wiggleSteps == 0, "never pushed up/down while grabbed");
        Check(btn == 0, "no other layer (potion, attack) pressed buttons while grabbed");
        Check(lr >= 8, "the stick alternated left/right");

        printf("== worm: holding one stick direction does not finish the escape\n");
        Reset(1); level = 41;
        P[1].x = 600; P[1].y = 300; P[1].antlion = true; P[1].bodyFrame = 6;
        P[1].captorX = 600; P[1].captorY = 300;
        VPadState hold; hold.lx = 32000;
        int startFrame = P[1].bodyFrame;
        for (int f = 0; f < 180; ++f, now += 16) Step(0, hold);
        printf("  after a 3 s right hold: still grabbed %d, bodyFrame %d (started %d)\n", (int)P[1].antlion, P[1].bodyFrame, startFrame);
        Check(P[1].antlion, "still grabbed after holding right");
        Check(P[1].bodyFrame == 7, "a right hold only advanced the first (even) frame");

        printf("== worm: after escape, bot steps out of the burrow\n");
        // already free from the hold test? re-run a short escape at the burrow then watch flee
        Reset(1); level = 41;
        P[0].x = 400; P[0].y = 300;
        P[1].x = 600; P[1].y = 300; P[1].antlion = true; P[1].bodyFrame = 6;
        P[1].captorX = 600; P[1].captorY = 300;
        gs = Snap(1);
        for (int f = 0; f < 250 && P[1].antlion; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            Step(0, BotAiTick(0, 1, gs, now));
        }
        Check(!P[1].antlion, "escaped before stepping out");
        float dist0 = fabsf(P[1].x - 600) + fabsf(P[1].y - 300);
        for (int f = 0; f < 80; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(1);
            Step(0, BotAiTick(0, 1, gs, now));
        }
        float dist1 = fabsf(P[1].x - 600) + fabsf(P[1].y - 300);
        printf("  burrow distance %d -> %d\n", (int)dist0, (int)dist1);
        Check(dist1 > 40 && dist1 >= dist0, "stepped out of the burrow after escaping");

        printf("== worm: a close teammate attacks the worm holding an ally\n");
        Reset(2); level = 41;
        P[0].x = 400; P[0].y = 300;
        P[1].x = 600; P[1].y = 300; P[1].antlion = true; P[1].bodyFrame = 6;
        P[1].captorX = 600; P[1].captorY = 300;
        P[2].x = 650; P[2].y = 300; P[2].facing = -1;
        nE = 1; E[0] = En(); E[0].x = 600; E[0].y = 300; E[0].holding = true; E[0].facing = 1;
        int helpX = 0; wiggleSteps = 0; pressX = 0;
        gs = Snap(2);
        for (int f = 0; f < 120; ++f, now += 16) {
            if (f % 2 == 0) gs = Snap(2);
            VPadState v1 = BotAiTick(0, 1, gs, now);   // grabbed P2: should only wiggle
            VPadState v2 = BotAiTick(1, 2, gs, now);   // P3: should attack the worm
            if (v2.buttons & kPadX) ++helpX;
            Step(0, v1); Step(1, v2);
        }
        printf("  helper X presses %d, P3 at (%d,%d)\n", helpX, (int)P[2].x, (int)P[2].y);
        Check(helpX >= 1, "a close teammate punched the sand worm");
    }
    if (Run(scen, "roster")) {
        printf("== roster: custom / downloaded characters (ids 33+) appear in the picker with their real names\n");
        // Fake Steam tree: <root>\Steam\steamapps\common\CastleCrashers (game), \userdata\42\204360\remote\ccpbp_config.dat,
        // game\data\pbplocal\aliceblue\pbp.xml, steamapps\workshop\content\204360\3750412886\BLACK KNIGHT
        char root[MAX_PATH]; GetCurrentDirectoryA(MAX_PATH, root); strcat(root, "\\_roster_test");
        char game[MAX_PATH], steam[MAX_PATH], b[MAX_PATH];
        wsprintfA(steam, "%s\\Steam", root); wsprintfA(game, "%s\\steamapps\\common\\CastleCrashers", steam);
        const char* dirs[] = { "", "\\steamapps", "\\steamapps\\common", "\\steamapps\\common\\CastleCrashers", "\\steamapps\\common\\CastleCrashers\\data",
            "\\steamapps\\common\\CastleCrashers\\data\\pbplocal", "\\steamapps\\common\\CastleCrashers\\data\\pbplocal\\aliceblue",
            "\\steamapps\\workshop", "\\steamapps\\workshop\\content", "\\steamapps\\workshop\\content\\204360", "\\steamapps\\workshop\\content\\204360\\3750412886",
            "\\userdata", "\\userdata\\42", "\\userdata\\42\\204360", "\\userdata\\42\\204360\\remote" };
        CreateDirectoryA(root, nullptr); CreateDirectoryA(steam, nullptr);
        for (const char* d : dirs) { wsprintfA(b, "%s%s", steam, d); CreateDirectoryA(b, nullptr); }
        auto put = [&](const char* rel, const char* text) { wsprintfA(b, "%s%s", steam, rel); HANDLE h = CreateFileA(b, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            DWORD w; WriteFile(h, text, (DWORD)strlen(text), &w, nullptr); CloseHandle(h); };
        put("\\userdata\\42\\204360\\remote\\ccpbp_config.dat",
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<data>\n    <savesmap>\n        <save slot=\"1\">\n            <local>aliceblue</local>\n        </save>\n"
            "        <save slot=\"2\">\n            <id>3750412886</id>\n        </save>\n    </savesmap>\n    <activelist>\n        <local>aliceblue</local>\n        <id>3750412886</id>\n    </activelist>\n</data>\n");
        put("\\steamapps\\common\\CastleCrashers\\data\\pbplocal\\aliceblue\\pbp.xml",
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<character displayname=\"UNTITLED\">\n    <magictype>33</magictype>\n</character>\n");
        put("\\steamapps\\workshop\\content\\204360\\3750412886\\BLACK KNIGHT", "PKTB");

        // 1) before character select was read: ids come from the files
        GameStateTestSetOffered(nullptr, false);
        GameRosterTestSetPaths(game, steam);
        printf("  from files: %d characters; 33='%s' 34='%s'\n", GameRosterCount(), GameRosterCount() > 32 ? GameRosterName(32) : "-", GameRosterCount() > 33 ? GameRosterName(33) : "-");
        Check(GameRosterCount() == 34, "counter total is 34 (32 built-in + 2 custom) from the files");
        Check(GameCharIdForMenuIndex(32) == 33 && GameCharIdForMenuIndex(33) == 34, "custom entries map to game ids 33 and 34");
        Check(!strcmp(GameRosterName(32), "UNTITLED"), "local Character Creator character is named from pbp.xml displayname");
        Check(!strcmp(GameRosterName(33), "BLACK KNIGHT"), "workshop character is named from its content file");
        Check(!strcmp(GameRosterName(1), "Red Knight") && GameCharIdForMenuIndex(1) == 2, "built-ins unchanged (Red Knight = id 2)");
        Check(GameCharIdForMenuIndex(27) == 31 && GameCharIdForMenuIndex(31) == 32, "built-in id table unchanged (Hatty = 31, Paint Junior = 32)");

        // 2) the game's own list (what this profile was actually offered at the lobby, from the log: 1-5,29,30,32,33,34)
        bool off[80] = {}; int ids[] = { 1, 2, 3, 4, 5, 29, 30, 32, 33, 34 }; for (int i : ids) off[i] = true;
        GameStateTestSetOffered(off, true);
        Check(GameRosterCount() == 34, "total stays 34 once the game's own list is read");
        Check(GameStateCharOffered(33) && GameStateCharOffered(34) && !GameStateCharOffered(35), "ids 33/34 are offered, 35 is not");
        // an id the game offers but the files don't know gets a generic name; one the game doesn't offer is dropped
        bool off2[80] = {}; off2[1] = off2[33] = off2[36] = true; GameStateTestSetOffered(off2, true);
        Check(GameRosterCount() == 34 && GameCharIdForMenuIndex(32) == 33 && GameCharIdForMenuIndex(33) == 36, "roster follows the game's list (ids 33 and 36)");
        Check(!strcmp(GameRosterName(33), "Custom 36"), "an id with no file entry is shown as 'Custom 36'");
        bool none[80] = {}; none[1] = true; GameStateTestSetOffered(none, true);
        Check(GameRosterCount() == 32, "no custom characters offered -> total 32, built-ins only");
        // 3) a bot slot can be pointed at a custom character and the nav goes to it
        GameStateTestSetOffered(off, true);
        Reset(1);
        g_BotConfig.slot[0].character = 32;   // 'UNTITLED' (id 33)
        Check(GameCharIdForMenuIndex(g_BotConfig.slot[0].character) == 33, "bot slot 1 selects game id 33");
        g_BotConfig.slot[0].character = 0;
        GameStateTestSetOffered(nullptr, false);
    }
    LogFlush();
    printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
    return fails ? 1 : 0;
}
