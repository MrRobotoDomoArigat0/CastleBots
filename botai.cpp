// Castle Bots - in-level AI. Runs every frame per bot on the game thread from a 10 Hz snapshot.
// Buttons (XInput): A jump, X light attack / pick up weapon / buy, Y heavy attack / revive / throw,
// B item (bow, potion, bombs), RT magic (RT+B magic projectile, RT+Y magic splash), LT block, RB next item.
// Game facts (MAIN.swf):
//  * weapon pickup = stand within |dx|<50,|dy|<20 on the ground and hold light attack (f_GetPickup, needs level >=
//    weapon_level); food/gold/bow (item 11) are picked up by touch.
//  * revive = HEAVY attack (Y: fp_Fierce -> f_PunchSet2 -> f_StompRange "cpr") within |dx|<60,|dy|<20 of a downed
//    teammate (!alive, health<=0, hud active), on the ground. X never revives. An enemy standing within |dx|<30 gets
//    thrown instead (grab && !beefy, not knocked down): that is also how throws work (Y + stick).
//  * "burried" (boss smash): player clip frames 30..37 each advance only while one stick direction is held
//    (R,L,R,L,R,L,R,L); frame 41 clears burried/nohit.
//  * melee hits an enemy when the swing box overlaps x + zone._x*(_xscale/100) +- w, and the attacker's y passes
//    the enemy's fp_CheckYSpace (humanoid +-30, large bosses: zone.y +- zone.h).
//  * magic costs 25; on screen = 0 < x + game_x < scaled_screen_width; players stop at main.left/right +- 40*scale_mod.
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "botai.h"
#include "botconfig.h"
#include "log.h"
#include "botini.h"

namespace castlebots {

namespace {

enum Mode { kIdle, kFollow, kFight, kWeapon, kBreak, kRevive, kRegroup, kFood, kGold, kRack, kGate, kDummy, kBow, kShop };
const char* kModeNames[] = { "idle", "follow", "fight", "weapon", "breakable", "revive", "regroup", "food", "gold", "weapon wall",
                             "gate", "dummy", "bow pickup", "shop" };

struct Step { WORD buttons; BYTE lt, rt; SHORT lx, ly; DWORD ms; };
struct Black { float x, y; ULONGLONG until; };
struct DummyMem { float x = 0, y = 0; ULONGLONG until = 0; int visits = 0; int seq = -1; };
enum { kQMax = 20 };
enum QKind { kQNone, kQRevive, kQOther };

struct Ai {
    Step q[kQMax]; int qn = 0, qi = 0; ULONGLONG stepEnd = 0; int qKind = kQNone;
    int mode = kIdle; ULONGLONG modeSince = 0;
    float tgtX = 0, tgtY = 0; int tgtKind = 0;   // what we're after
    float brkX = 0, brkY = 0; ULONGLONG brkSince = 0, brkLootUntil = 0; // breakable target, and a short loot window after a statue
    ULONGLONG foodLogAt = 0; int foodWhy = -1;
    bool rackTried[87] = {};            // weapon-wall ids this bot took, rejected or failed (no re-swapping)
    ULONGLONG rackSettle = 0;
    int rackPick = 0; bool rackDone = false, rackNoneLogged = false;   // this visit's chosen weapon; done = took one this visit
    int rackId = 0, rackTries = 0; ULONGLONG rackPressAt = 0, rackSince = 0; int rackWeaponBefore = 0;
    ULONGLONG nextBlock = 0, nextJumpAtk = 0, logAt = 0, modeLogAt = 0;
    float progX = 0, progY = 0; ULONGLONG progAt = 0; int stuckJumps = 0;
    bool panHold = false;   // v0.6.1: P1 outside the screen edges (camera pan)
    ULONGLONG chestEngUntil = 0;   // v0.6.1: swinging at the boss chest from its side
    int pickTries = 0;
    Black bl[8]; int blNext = 0;
    unsigned rng = 1;
    ULONGLONG lastSeen = 0;
    bool fallbackLogged = false; ULONGLONG shopLogAt = 0, comboLogAt = 0, crystalLogAt = 0;
    // v0.6.0
    ULONGLONG nextCast = 0, magicRollAt = 0;            // per-bot magic cooldown / chance roll
    bool pinned = false, pinGuess = false; ULONGLONG pinSince = 0, pinGuessUntil = 0, jumpCheckAt = 0; float jumpCheckX = 0, jumpCheckY = 0; int failedJumps = 0;
    ULONGLONG downLogAt = 0, zeroLogAt = 0;
    int reviveTarget = -1; ULONGLONG reviveTapLogAt = 0;
    float lastHp = -1; ULONGLONG hurtAt = 0, nextGuard = 0, guardLogAt = 0;
    ULONGLONG nextPotion = 0, nextCycle = 0; int cycleTries = 0; ULONGLONG cycleResetAt = 0;
    ULONGLONG nextArrow = 0, nextThrow = 0, throwUntil = 0, nextJumpArrow = 0;
    float trkX = 0; ULONGLONG trkAt = 0; float trkVx = 0; ULONGLONG dodgeLogAt = 0;
    ULONGLONG tableCommitUntil = 0, nextTableJump = 0; int tableDir = 0;
    float blkX = 0, blkY = 0; ULONGLONG blkAt = 0; int blkSx = 0, blkSy = 0; ULONGLONG edgeBackUntil = 0, edgeLogAt = 0, minionLogAt = 0;
    int followSlot = -1; ULONGLONG betterSince = 0;
    DummyMem dm[8]; int dummyHitsWant = 0, dummyHits = 0; float dumX = 0, dumY = 0;
    int gateSeq = 0; ULONGLONG gateLogAt = 0;
    ULONGLONG sandWhyAt = 0; int shopNum = 0; bool shopDone[kGsMaxStores + 1] = {}; int shopTries = 0; ULONGLONG shopPressAt = 0, shopArriveAt = 0; int shopGoldBefore = 0;
    bool buying = false; int shopSeq = -1;
    ULONGLONG airSpinLogAt = 0, throwLogAt = 0, arrowLogAt = 0, bowLogAt = 0;
    bool magicFavLogged = false;   // v0.6.2
    ULONGLONG potReserveLogAt = 0; // v0.7.0
    AirCombo combo; ULONGLONG comboNext = 0, airComboLogAt = 0; float comboFoeX = 0, comboFoeY = 0;   // v0.7.3-test3
    bool comboPlayer = false; DWORD comboFoeId = 0, juggleIds[16] = {}; int juggleIdN = 0; ULONGLONG juggleLogAt = 0, juggleEndLogAt = 0; bool juggleLogged = false;   // v0.8.0-test1
    unsigned jrefuse[8] = {}; ULONGLONG jrefuseAt = 0, jrefuseSameAt = 0; int jrefuseKey = -1; int jrefEType = 0, jrefCls = 0; float jrefHp = 0, jrefW = 0, jrefDx = 0, jrefDy = 0; bool jrefNoFight = false;   // v0.8.1: why juggles were refused (rate-limited summary)
    ULONGLONG beefyLogAt = 0; ULONGLONG crystalGoalAt = 0;   // v0.7.3-test3: last tick this bot was going for a purple crystal
};
Ai g_ai[kBotSlotCount];

unsigned Rand(Ai& a) { a.rng = a.rng * 1103515245u + 12345u; return (a.rng >> 16) & 0x7fff; }
bool Chance(Ai& a, int pct) { return (int)(Rand(a) % 100) < pct; }
// v0.7.0 ini magic_usage (0..100, 50 = default): scales a casting chance; 0 = never.
static int IniPct(int pct) { int v = pct * g_Ini.magicUsage / 50; return v > 100 ? 100 : v; }
static int IniPct(bool) { return g_Ini.magicUsage >= 50 ? 100 : g_Ini.magicUsage * 2; }

void Queue(Ai& a, const Step* s, int n, ULONGLONG now, int kind = kQOther) {
    if (n > kQMax) n = kQMax;
    for (int i = 0; i < n; ++i) a.q[i] = s[i];
    a.qn = n; a.qi = 0; a.stepEnd = now + s[0].ms; a.qKind = kind;
}
bool Running(Ai& a, ULONGLONG now, VPadState& out) {
    while (a.qi < a.qn && now >= a.stepEnd) { if (++a.qi < a.qn) a.stepEnd = now + a.q[a.qi].ms; }
    if (a.qi >= a.qn) { a.qn = 0; a.qKind = kQNone; return false; }
    const Step& s = a.q[a.qi];
    out.buttons = s.buttons; out.lt = s.lt; out.rt = s.rt; out.lx = s.lx; out.ly = s.ly;
    return true;
}

bool Blacklisted(Ai& a, float x, float y, ULONGLONG now) {
    for (auto& b : a.bl) if (b.until > now && fabsf(b.x - x) < 40 && fabsf(b.y - y) < 25) return true;
    return false;
}
void Blacklist(Ai& a, float x, float y, ULONGLONG now, DWORD ms) {
    a.bl[a.blNext] = { x, y, now + ms }; a.blNext = (a.blNext + 1) & 7;
}

// grass/breakables/dummies: every bot may go, but each target is claimed by one bot at a time
bool g_claimOn[kBotSlotCount]; float g_claimX[kBotSlotCount], g_claimY[kBotSlotCount], g_claimD[kBotSlotCount];
int g_racker = -1;                 // the one bot shopping at the blacksmith weapon wall
ULONGLONG g_activeAt[kBotSlotCount];
ULONGLONG g_lastCastAt = 0;        // any bot's last magic cast (stagger: bots don't all cast at once)
int g_myIdx[kBotSlotCount] = { -1, -1, -1 };   // player index (0..3) each bot drives, from its last tick
int g_shopClaim[kBotSlotCount];    // storeN a bot is buying at (0 = none)
int g_bowClaim[kBotSlotCount] = { -1, -1, -1 };
struct WepClaim { int i = -1, seq = -1; float x = 0, y = 0; ULONGLONG at = 0; };
static WepClaim g_wepClaim[kBotSlotCount];   // v0.7.0 map weapon a bot is going for   // pickup index claimed for a bow
ULONGLONG g_nowMs = 0;
float g_leadX = 0; bool g_leadKnown = false;   // P1's x this tick (DoorInterior for a door in the middle of a room)

int NetStats(int weapon) {
    int str = 0, def = 0, mag = 0, agi = 0, lvl = 1;
    return WeaponStats(weapon, str, def, mag, agi, lvl) ? str + def + mag + agi : 0;
}

float Score(int weapon, int& lvlOut) {
    int str = 0, def = 0, mag = 0, agi = 0, lvl = 1;
    if (!WeaponStats(weapon, str, def, mag, agi, lvl)) { lvlOut = 1; return 0; }
    lvlOut = lvl;
    return str * 4.f + def + mag + agi;   // strength first; the others break ties
}

const char* Dir(float d) { return d > 0 ? "right" : "left"; }

// Which player clip (0..3) is this bot's? Exact: player port (from hudN.port) == gamePad+1.
// Fallback when ports are unknown: humans joined first, so the active bots (in slot order) take the
// last N present players (p2,p3,p4 with one human). isBot[] marks every bot-owned player.
int MapPlayers(const GameSnapshot& gs, int slot, int gamePad, bool isBot[4], bool& viaFallback) {
    viaFallback = false;
    int bots[kBotSlotCount], nBots = 0, rank = -1;
    bool botPort[5] = {};
    for (int k = 0; k < kBotSlotCount; ++k) {
        int gp = g_BotConfig.status[k].gamePad;
        if ((g_BotConfig.slot[k].enabled || g_BotConfig.status[k].connected) && gp >= 0 && gp < 4) {
            botPort[gp + 1] = true;
            if (k == slot) rank = nBots;
            bots[nBots++] = k;
        }
    }
    (void)bots;
    int mine = -1; bool anyPort = false;
    for (int i = 0; i < 4; ++i) {
        const GsPlayer& p = gs.players[i];
        if (!p.present) continue;
        if (p.port >= 1 && p.port <= 4) { anyPort = true; if (botPort[p.port]) isBot[i] = true; }
        if (gamePad >= 0 && p.port == gamePad + 1) mine = i;
    }
    if (mine >= 0 || anyPort) return mine;
    // no ports at all: join order
    int present[4], n = 0;
    for (int i = 0; i < 4; ++i) if (gs.players[i].present) present[n++] = i;
    int humans = n - nBots; if (humans < 0) humans = 0;
    for (int j = humans; j < n; ++j) isBot[present[j]] = true;
    if (rank < 0 || humans + rank >= n) return -1;
    viaFallback = true;
    return present[humans + rank];
}

// MAIN f_GetPickup: food heals for item_type 2..7 and 15..28 (7, 20, 21 = half a health bar);
// gold/gems are 8, 9, 13; 11 = the bow. All are collected by walking over them (|dx|<50, |dy|<20, on the ground).
bool IsFood(int k) { return (k >= 2 && k <= 7) || (k >= 15 && k <= 28); }
bool IsGold(int k) { return k == 8 || k == 9 || k == 13; }
float HpRatio(const GsPlayer& p) { return p.healthMax > 0 ? p.health / p.healthMax : 1.f; }

bool NearStore(const GameSnapshot& gs, const GsPlayer& me) {
    for (int i = 0; i < gs.storeCount; ++i) {
        const GsStore& s = gs.stores[i];
        if (me.x > s.x - 40 && me.x < s.x + s.w + 40 && me.y > s.y - 40 && me.y < s.y + 70) return true;
    }
    return false;
}

// LEVEL f_Store / f_MaxItemsOwned: shop items. 9 potion (max 5), 8 bombs, 11 sandwiches, 5/14/18/19/26/27 animal orbs,
// and these weapon ids (store.item = weapon id; unlock index weapon_offset + id).
bool ShopWeapon(int item) {
    static const int w[] = { 2, 4, 7, 32, 40, 41, 44, 49, 64, 65, 66 };
    for (int v : w) if (v == item) return true;
    return false;
}

// Table segments (BSP n_type 1000/1001): does the walk from (x0,y0) to (x1,y1) cross one?
bool SegCross(float ax, float ay, float bx, float by, const GsSeg& s) {
    float d1x = bx - ax, d1y = by - ay, d2x = s.x2 - s.x1, d2y = s.y2 - s.y1;
    float den = d1x * d2y - d1y * d2x;
    if (fabsf(den) < 1e-4f) return false;
    float t = ((s.x1 - ax) * d2y - (s.y1 - ay) * d2x) / den;
    float u = ((s.x1 - ax) * d1y - (s.y1 - ay) * d1x) / den;
    return t >= 0 && t <= 1 && u >= 0 && u <= 1;
}
bool TableAhead(const GameSnapshot& gs, float x0, float y0, float x1, float y1) {
    for (int i = 0; i < gs.segCount; ++i) if (SegCross(x0, y0, x1, y1, gs.segs[i])) return true;
    return false;
}

// Hit geometry for a melee target (enemy, prop, gate, dummy). cx/hw: where the swing must overlap; yLo/yHi:
// the depth band the attacker must stand in; for slanted objects the x centre moves with depth.
struct Aim { float cx, hw, yLo, yHi, angle, zoneY; bool band; };
Aim AimAt(const GsThing& e, bool object) {
    Aim m; m.cx = e.hitW > 0 ? e.hitX : e.x; m.hw = e.hitW > 0 ? e.hitW : 20; m.angle = e.angle; m.zoneY = e.zoneY;
    if (fabsf(m.cx - e.x) > 600) m.cx = e.x;
    if ((object || e.objCheck) && e.zoneH > 0) { m.yLo = e.zoneY - e.zoneH; m.yHi = e.zoneY + e.zoneH; m.band = true; }
    else { m.yLo = e.y - 12; m.yHi = e.y + 12; m.band = false; }
    if (m.yHi - m.yLo < 10) { float c = (m.yLo + m.yHi) / 2; m.yLo = c - 6; m.yHi = c + 6; }
    return m;
}
float AimX(const Aim& m, float atY) { return m.angle ? m.cx - (m.zoneY - atY) * m.angle * 0.5f : m.cx; }
float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
// a depth to stand at inside a hit box's band: 10 px in from its edges (the walk deadband is 6 px), or its middle
float BandY(const Aim& m, float v) { return m.yHi - m.yLo > 24 ? Clampf(v, m.yLo + 10, m.yHi - 10) : (m.yLo + m.yHi) / 2; }

VPadState BotAiTickInner(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now);

// ---------------------------------------------------------------- v0.8.1 juggle refusal log
// Counts why a bot in reach of an enemy did not start an air juggle (boss flag, unjuggleable class, cooldown, in the air, facing, range, roll)
// and writes one summary line per bot at most every 30 s. Only lines with a boss / class / roll refusal, or a long stretch of the others,
// are written; the same top reason on the same enemy type is not repeated within 2 minutes.
void JuggleNoteRefusal(Ai& a, const GsThing& foe, int cls, int why, float dx, float dy) {
    if (why <= 1 || why == 6 || !a.jrefEType) { a.jrefEType = foe.eType; a.jrefCls = cls; a.jrefHp = foe.healthMax; a.jrefW = foe.hitW; a.jrefDx = dx; a.jrefDy = dy; a.jrefNoFight = foe.nofight; }
}
void JuggleRefusalLog(Ai& a, int pn, ULONGLONG now) {
    if (a.jrefuseAt == 0) a.jrefuseAt = now;
    if (now - a.jrefuseAt < 30000) return;
    unsigned total = 0; int top = 0;
    for (int i = 0; i < 7; ++i) { total += a.jrefuse[i]; if (a.jrefuse[i] > a.jrefuse[top]) top = i; }
    const unsigned key = a.jrefuse[0] + a.jrefuse[1] + a.jrefuse[6];
    const bool worth = key > 0 || total >= 200;
    const int sig = top * 1000 + a.jrefEType;
    if (worth && !(sig == a.jrefuseKey && now - a.jrefuseSameAt < 120000)) {
        a.jrefuseKey = sig; a.jrefuseSameAt = now;
        Log("bots: P%d juggle refused (last 30 s: boss %u, class %u, cooldown %u, airborne %u, facing %u, range %u, roll %u); last enemy eType=%d health_max=%g hitW=%g nofight=%d class=%s offset %d,%d",
            pn, a.jrefuse[0], a.jrefuse[1], a.jrefuse[2], a.jrefuse[3], a.jrefuse[4], a.jrefuse[5], a.jrefuse[6],
            a.jrefEType, (double)a.jrefHp, (double)a.jrefW, a.jrefNoFight ? 1 : 0, WeightClassName(a.jrefCls), (int)a.jrefDx, (int)a.jrefDy);
    }
    memset(a.jrefuse, 0, sizeof(a.jrefuse)); a.jrefuseAt = now; a.jrefEType = 0;
}


} // namespace

bool BotAiClaim(int slot, float& x, float& y) { if (slot < 0 || slot >= kBotSlotCount || !g_claimOn[slot]) return false; x = g_claimX[slot]; y = g_claimY[slot]; return true; }
void BotAiInterrupt(int slot) { if (slot >= 0 && slot < kBotSlotCount) { g_ai[slot].qn = 0; g_ai[slot].combo.on = false; g_ai[slot].rackPressAt = 0; g_ai[slot].shopPressAt = 0; } }
void BotAiResetOv(int slot);
void BotAiReset(int slot) { if (slot >= 0 && slot < kBotSlotCount) { BotAiResetOv(slot); g_ai[slot] = Ai(); g_claimOn[slot] = false; g_shopClaim[slot] = 0; g_bowClaim[slot] = -1; } }
int  BotAiMode(int slot) { return (slot >= 0 && slot < kBotSlotCount) ? g_ai[slot].mode : -1; }

// Never buy by accident: stores sell on light attack (X) while standing at the counter, so X becomes Y there,
// except while a bot is deliberately buying (v0.6.0 shop rules: own gold >= price, potion only at low hp,
// weapon only if stronger).
// ---------------------------------------------------------------- doors (v0.5.6, v0.6.0)
// Any player clip (bots included: they are "human" players to the scripts) that moves while standing on a
// doorway floor (BSP ground 400) or inside an exit zone sends the whole party to another room. So bots:
//  * hold still right after a room is entered until the human has walked off (the hold clock stops while paused);
//  * never step into a door zone unless the human is at that door (walking through); the door we came in
//    through doesn't count as "the human is at it" until a few seconds after the hold ends;
//  * stand on the room side of the human when a door is near.
namespace {
struct DoorAi { int seq = -1; ULONGLONG entryAt = 0; bool anchored = false, released = true; float ax = 0, ay = 0;
                ULONGLONG zoneLogAt = 0; int zoneLogDoor = -1; ULONGLONG lastTick = 0; ULONGLONG pausedMs = 0; };
DoorAi g_door[kBotSlotCount];
bool g_noEntryGrace = false;   // tests only
int g_entryDoor = 0;           // portal number we came in through
ULONGLONG g_entryLockUntil = 0;  // until then, the entry door never counts as "P1 at the door"

// +1/-1: which x side of the door the room is on (0 = unknown)
int DoorInterior(const GameSnapshot& gs, const GsDoor& d) {
    if (d.kind == 1 && d.num == gs.spawnPortal && gs.startKnown && fabsf(gs.startX - d.x) > 5) return gs.startX > d.x ? 1 : -1;
    // v0.6.3: doors/exits on BOTH sides (a door in the middle of the room, e.g. level 21 door 3 at x 1701 with door 1 at
    // 281 and door 4 at 4220): "the side the other door is on" was a guess that put the whole walkway P1 took inside
    // the zone and froze the bots. Then the room is the side P1 is on (or just the small box if P1 isn't clear of it).
    int left = 0, right = 0;
    for (int i = 0; i < gs.doorCount; ++i) { const GsDoor& o = gs.doors[i];
        if (&o != &d && fabsf(o.x - d.x) > 150) { if (o.x > d.x) ++right; else ++left; } }
    if (left && right) {
        if (g_leadKnown && fabsf(g_leadX - d.x) > 40) return g_leadX > d.x ? 1 : -1;
        return 0;
    }
    if (left || right) return right ? 1 : -1;
    if (gs.startKnown && fabsf(gs.startX - d.x) > 5) return gs.startX > d.x ? 1 : -1;
    return 0;
}
bool InDoorZone(const GameSnapshot& gs, const GsDoor& d, float x, float y, float grow = 0) {
    if (!d.open) return false;
    float dx = x - d.x, dy = y - d.y;
    if (d.kind == 2) return fabsf(dx) <= d.w + 25 + grow && fabsf(dy) <= d.h + 20 + grow;
    int in = DoorInterior(gs, d);
    if (in == 0) return fabsf(dx) < 60 + grow && fabsf(dy) < 60 + grow;
    return dx * in < 10 + grow && fabsf(dx) < 300 && fabsf(dy) < 90 + grow;   // the door and everything beyond it
}
// Is the human at/going through door d? Then bots may follow through it.
bool LeaderAtDoor(const GameSnapshot& gs, const GsDoor& d, const GsPlayer* lead) {
    if (d.kind == 1 && d.num == g_entryDoor && g_nowMs < g_entryLockUntil) return false;   // just came in through it
    return lead && (InDoorZone(gs, d, lead->x, lead->y, 40) || (lead->ground == 400 && fabsf(lead->x - d.x) < 150 && fabsf(lead->y - d.y) < 120));
}
// Nearest door within 'range' of (x,y), or null.
const GsDoor* NearDoor(const GameSnapshot& gs, float x, float y, float range) {
    const GsDoor* best = nullptr; float bd = range;
    for (int i = 0; i < gs.doorCount; ++i) {
        const GsDoor& d = gs.doors[i]; if (!d.open) continue;
        float dd = fabsf(d.x - x) + 0.5f * fabsf(d.y - y);
        if (dd < bd) { bd = dd; best = &d; }
    }
    return best;
}
void DoorLog(DoorAi& D, int pn, int door, ULONGLONG now, const char* fmt, int a1, int a2) {
    if (door == D.zoneLogDoor && now - D.zoneLogAt < 3000) return;
    D.zoneLogDoor = door; D.zoneLogAt = now;
    char msg[200]; snprintf(msg, sizeof(msg), fmt, a1, a2);
    LogDiag("ai: door zone: P%d %s", pn, msg);
}
bool InAnyDoorZone(const GameSnapshot& gs, float x, float y, const GsPlayer* lead) {
    for (int i = 0; i < gs.doorCount; ++i) if (InDoorZone(gs, gs.doors[i], x, y) && !LeaderAtDoor(gs, gs.doors[i], lead)) return true;
    return false;
}
// Cancel any stick/jump direction that would carry the bot into a door zone the human isn't at.
void DoorGuard(int slot, const GameSnapshot& gs, const GsPlayer* me, const GsPlayer* lead, VPadState& out, ULONGLONG now) {
    DoorAi& D = g_door[slot]; const int pn = slot + 2;
    if (me->ground == 400) {                                  // standing on a doorway floor: any step changes rooms
        const GsDoor* d = NearDoor(gs, me->x, me->y, 400);
        if (!(d && LeaderAtDoor(gs, *d, lead))) {
            if (out.lx || out.ly || (out.buttons & kPadA)) DoorLog(D, pn, d ? d->num : 0, now, "is standing in doorway %d and P1 isn't there; holding still", d ? d->num : 0, 0);
            out = VPadState(); return;
        }
    }
    if (!out.lx && !out.ly) return;
    float sx = out.lx > 8000 ? 1.f : out.lx < -8000 ? -1.f : 0.f;
    float sy = out.ly > 8000 ? -1.f : out.ly < -8000 ? 1.f : 0.f;    // stick up = smaller y
    for (int i = 0; i < gs.doorCount; ++i) {
        const GsDoor& d = gs.doors[i];
        if (!d.open || LeaderAtDoor(gs, d, lead)) continue;
        bool inNow = InDoorZone(gs, d, me->x, me->y);
        float nx = me->x + sx * 30, ny = me->y + sy * 15;
        if (!InDoorZone(gs, d, nx, ny)) continue;
        if (inNow) {                                          // already in the margin: only allow steps out (into the room)
            int in = DoorInterior(gs, d);
            if (in != 0 && sx * in > 0) continue;
        }
        bool xOk = !InDoorZone(gs, d, me->x + sx * 30, me->y), yOk = !InDoorZone(gs, d, me->x, me->y + sy * 15);
        if (!xOk) out.lx = 0;
        if (!yOk || (!xOk && InDoorZone(gs, d, me->x, me->y + sy * 15))) out.ly = 0;
        if (out.lx == 0 && out.ly == 0) { out.buttons &= (WORD)~kPadA; }   // no jumping into it either
        DoorLog(D, pn, d.num, now, d.kind == 1 ? "won't walk into door %d (P1 isn't there)" : "won't walk into exit zone %d (P1 isn't there)", d.num, 0);
    }
}
} // namespace

void BotAiTestNoEntryGrace(bool on) { g_noEntryGrace = on; }

static VPadState BotAiTickBody(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now) {
    g_nowMs = now;
    {   // room-entry grace: hold still until the human has walked away from where everyone appeared
        DoorAi& D = g_door[slot];
        bool isBot[4] = {}; bool fb;
        int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
        const GsPlayer* lead = nullptr;
        for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { lead = &gs.players[i]; break; }
        g_leadKnown = lead != nullptr; if (lead) g_leadX = lead->x;
        if (g_noEntryGrace || gs.vsFight) D.seq = gs.entrySeq, D.released = true;   // v0.7.3: no hold in a player-vs-player fight (arena: fight from the start)
        // The bots aren't ticked while the game is paused (bots.cpp): don't let a pause eat the hold time.
        if (D.lastTick && now - D.lastTick > 250 && !D.released) {
            ULONGLONG gap = now - D.lastTick;
            D.entryAt += gap; D.pausedMs += gap;
            LogDiag("ai: door zone: P%d entry hold paused for %d ms (game paused); the hold clock was stopped", slot + 2, (int)gap);
        }
        D.lastTick = now;
        if (gs.inLevel && gs.entrySeq != D.seq) {
            D.seq = gs.entrySeq; D.entryAt = now; D.anchored = false; D.released = false; D.pausedMs = 0;
            g_ai[slot].qn = 0;
            g_entryDoor = gs.spawnPortal; g_entryLockUntil = ~0ull;
            LogDiag("ai: door zone: P%d entered a new room (door %d); holding still until P1 walks in", slot + 2, gs.spawnPortal);
        }
        if (!D.released && mi >= 0) {
            if (!D.anchored && now - D.entryAt >= 1500 && lead) { D.anchored = true; D.ax = lead->x; D.ay = lead->y; }
            bool moved = D.anchored && lead && fabsf(lead->x - D.ax) + fabsf(lead->y - D.ay) > 60;
            bool foeClose = false;
            for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
                if (fabsf(e.x - gs.players[mi].x) < 90 && fabsf(e.y - gs.players[mi].y) < 30 && e.health > 0) foeClose = true; }
            if (moved || now - D.entryAt > 15000 || (foeClose && now - D.entryAt >= 1500)) {
                D.released = true;
                g_entryLockUntil = now + 4000;     // the entry door stays off-limits a little longer
                LogDiag("ai: door zone: P%d moving again (%s)", slot + 2, moved ? "P1 walked away from the door" : foeClose ? "an enemy is close" : "15 s passed");
            } else return VPadState();
        }
    }
    VPadState out = BotAiTickInner(slot, gamePad, gs, now);
    const bool pinned = g_ai[slot].pinned;
    if (gs.doorCount > 0 && !pinned) {
        bool isBot[4] = {}; bool fb;
        int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
        const GsPlayer* lead = nullptr;
        for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { lead = &gs.players[i]; break; }
        if (mi >= 0) DoorGuard(slot, gs, &gs.players[mi], lead, out, now);
    }
    if (gs.storeCount > 0 && (out.buttons & kPadX) && !g_ai[slot].buying) {
        bool isBot[4] = {}; bool fb;
        int i = MapPlayers(gs, slot, gamePad, isBot, fb);
        if (i >= 0 && NearStore(gs, gs.players[i])) {
            out.buttons = (WORD)((out.buttons & ~kPadX) | kPadY);
            Ai& a = g_ai[slot];
            if (now - a.shopLogAt > 5000) { a.shopLogAt = now; LogDiag("ai: P%d is at a shop counter; not pressing X (not buying)", slot + 2); }
        }
    }
    return out;
}


// ---------------------------------------------------------------- princess brawl (_root.vs_fight, end of a boss level)
// While it's on, every player fights every other (friendly fire); a KO is final (the death clip stops, no revive).
// Each bot gets one other alive player as its "enemy" (spread: a player already taken by another bot costs +200),
// and the normal fight AI runs on a copy of the snapshot whose only enemy is that player (no pickups, props,
// shops, revives). The last one standing walks to the princess; touching her is the kiss (f_KissClosestPlayer:
// |dx| < 40, |dy| < 10, on the ground).
int g_vsTarget[kBotSlotCount] = { -1, -1, -1 };
static GameSnapshot g_vsGs[kBotSlotCount];
struct VsState { bool ffaLogged = false; ULONGLONG noOppAt = 0; bool on = false; ULONGLONG pickAt = 0, logAt = 0; int target = -1; bool kissLogged = false, deadLogged = false; };
static VsState g_vs[kBotSlotCount];

static VPadState BotAiTickLayer(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now);

static SHORT AStick(float d, float dead) { if (fabsf(d) <= dead) return 0; float v = fabsf(d) > 40 ? 32000.f : 9000.f + fabsf(d) * 575.f; if (v > 32000) v = 32000; return (SHORT)(d > 0 ? v : -v); }
// v0.7.3-test2: item ring is 1..11, unlocked slots only. L2/LB goes to the previous item, R2/RB to the next
// (MAIN f_CheckItemButtons). The boomerang is item 3. The bots never choose it; when they cycle to the bow, the horn,
// the shovel, a potion or a bomb they take the direction that does not stop on it, if one exists. If they land on it
// anyway they cycle off immediately and do not throw.
static bool ItemUnlocked(const GsPlayer& me, int id) {
    if (id == 1) return me.bow;
    if (id == 2) return me.shovel || (me.equipped == 2);          // arena treasure can hand one out
    if (id == 3) return me.boomerang;
    if (id == 6) return me.horn;
    if (id == 8) return me.bombs > 0 || me.equipped == 8;
    if (id == 9) return me.potions > 0 || me.equipped == 9;
    if (id == 11) return me.beefies > 0 || me.equipped == 11;
    return me.equipped == id;   // a currently selected unknown item (compass etc.) must still be steppable-off
}
static int ItemNext(const GsPlayer& me, int cur, int dir) {
    int id = cur > 0 ? cur : 1;
    for (int n = 0; n < 12; ++n) {
        id += dir; if (id < 1) id = 11; if (id > 11) id = 1;
        if (ItemUnlocked(me, id) || id == cur) return id;
    }
    return cur;
}
static int ItemPathLen(const GsPlayer& me, int from, int to, int dir, bool& hitsBoom, bool& wraps) {
    hitsBoom = false; wraps = false;
    if (from == to) return 0;
    int id = from > 0 ? from : 1, prev = id;
    for (int n = 1; n <= 12; ++n) {
        id = ItemNext(me, id, dir);
        if ((dir > 0 && id < prev) || (dir < 0 && id > prev)) wraps = true;
        if (id == 3) hitsBoom = true;
        if (id == to) return n;
        if (id == from) break;
        prev = id;
    }
    return 99;
}
unsigned short ItemCycleButton(const GsPlayer& me, int want) {
    int from = me.equipped > 0 ? me.equipped : 1;
    if (want <= 0 || from == want) return 0;
    bool hitR = false, hitL = false, wrapR = false, wrapL = false;
    int nR = ItemPathLen(me, from, want, +1, hitR, wrapR), nL = ItemPathLen(me, from, want, -1, hitL, wrapL);
    if (hitR && !hitL && nL < 99) return kPadLB;
    if (hitL && !hitR && nR < 99) return kPadRB;
    if (nL < nR) return kPadLB;
    if (nR < nL) return nR < 99 ? kPadRB : 0;
    // equal length: prefer the path that does not wrap around the ring
    if (wrapR && !wrapL && nL < 99) return kPadLB;
    return nR < 99 ? kPadRB : (nL < 99 ? kPadLB : 0);
}
static unsigned short CycleBtn(const GsPlayer& me, int want) { unsigned short b = ItemCycleButton(me, want); return b ? b : kPadRB; }
static const char* CycleName(unsigned short b) { return b == kPadLB ? "LB" : "RB"; }

// ---------------------------------------------------------------- v0.7.0 arena special modes
// p_game.specialmode: 1 quickdraw (bow, weapon 99, equipped 1; flaming arrow pickups item_type 100), 2 treasure
// (shovel, dig the X marks), 3 beefy (non-beefy: X/Y/B = "reach" eats a chicken in front (< 70 px, |dy| < 20) or grabs
// a non-beefy opponent; beefy: normal punches / grabs).
struct ArenaOv { ULONGLONG tapAt = 0, logAt = 0; int tap = 0;
                 int target = -1; ULONGLONG pickAt = 0, targetLogAt = 0, stuckSince = 0, strafeAt = 0, jumpAt = 0; float lx = -1e9f, ly = -1e9f; ULONGLONG movedAt = 0; int strafeDir = 1; int lastLogTarget = -2;
                 // v0.7.3-test7 beefy arena chicken chase
                 int chNum = -1; ULONGLONG dumpAt = 0, outsideSince = 0, chPickAt = 0, chSkip[24] = {}, chMoveAt = 0, chHitSince = 0, oppSkip[4] = {}, chLogAt = 0; float chLx = -1e9f, chLy = -1e9f; };
static ArenaOv g_arena[kBotSlotCount];
static GameSnapshot g_arenaGs[kBotSlotCount];
// v0.7.2: effective arena mode. p_game.specialmode (or _root.arena_mode) when readable; otherwise the weapon the arena
// handed out (f_ArenaStart: 99 bow = quickdraw, 100 shovel = treasure, 101 = beefy), else melee (0).
int ArenaModeOf(const GameSnapshot& gs) {
    if (!gs.arenaBattle) return -1;
    if (gs.arenaMode >= 0) return gs.arenaMode;
    for (int i = 0; i < 4; ++i) { const GsPlayer& p = gs.players[i]; if (!p.present) continue;
        if (p.weapon == 99) return 1; if (p.weapon == 100) return 2; if (p.weapon == 101) return 3; }
    return 0;
}
// v0.7.3: team rules. The game only uses team colours in the main-menu Arena (GetGameMode() == 3: f_SetDefaultPlayerInfo gives player_num+1,
// AMENU Y changes it). In a map arena (levels 24/46..49 entered from the world map) every player gets flag 1, f_TeamCheck is true and every
// hit lands: it is a free-for-all. So "same flag" only means "ally" when the flags of the players differ.
static bool ArenaLevel(int lv) { return lv == 24 || (lv >= 46 && lv <= 49); }
static bool ArenaFreeForAll(const GameSnapshot& gs) {
    int n = 0, f = 0;
    for (int i = 0; i < 4; ++i) { const GsPlayer& p = gs.players[i]; if (!p.present) continue;
        if (!n) f = p.flag; else if (p.flag != f) return false; ++n; }
    return n >= 2;
}
bool ArenaSameTeam(const GameSnapshot& gs, int a, int b) {
    if (!gs.arenaBattle || a < 0 || b < 0 || a > 3 || b > 3) return false;
    const GsPlayer& x = gs.players[a]; const GsPlayer& y = gs.players[b];
    return x.flag && x.flag == y.flag && !ArenaFreeForAll(gs);
}
// player-vs-player rules on: the princess brawl (vs_fight), or a melee arena battle (specialmode 0) even if vs_fight isn't read yet
bool VsRulesOn(const GameSnapshot& gs) {
    if (gs.vsFight) return true;
    return gs.inLevel && gs.arenaBattle && ArenaLevel(gs.level) && ArenaModeOf(gs) == 0;
}
static const char* ArenaModeName(int m) { return m == 0 ? "melee" : m == 1 ? "quickdraw" : m == 2 ? "treasure" : m == 3 ? "beefy" : "unknown"; }
static bool ArenaSpecial(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    const int amode = ArenaModeOf(gs);
    if (amode < 1 || amode > 3) return false;
    bool isBot[4] = {}; bool fb;
    int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
    if (mi < 0) {
        static ULONGLONG s_noMe[kBotSlotCount] = {};
        if (now - s_noMe[slot] > 5000) { s_noMe[slot] = now; Log("bots: P%d arena %s: can't find its own player (game pad %d); not fighting", slot + 2, ArenaModeName(amode), gamePad); }
        return false;
    }
    const GsPlayer& me = gs.players[mi];
    if (!me.alive || me.health <= 0) { out = VPadState(); return true; }
    ArenaOv& o = g_arena[slot]; const int pn = slot + 2;
    auto tap = [&](WORD b, ULONGLONG down, ULONGLONG period) {
        if (!o.tapAt) o.tapAt = now;
        if (now - o.tapAt < down) out.buttons |= b;
        else if (now - o.tapAt >= period) o.tapAt = now;
    };
    if (amode == 2) return false;   // treasure: handled by the dig logic of the layer (vs flag cleared by caller)
    // opponents / teammates by flag; keep the same target for a while (no flip-flopping), spread the bots over the opponents
    const GsPlayer* opp = nullptr; float od = 1e9f; int oppIdx = -1;
    {
        bool keep = o.target >= 0 && o.target < 4 && o.target != mi && gs.players[o.target].present && gs.players[o.target].alive
                    && gs.players[o.target].health > 0 && !ArenaSameTeam(gs, mi, o.target) && now - o.pickAt < 2500 && now >= o.oppSkip[o.target];
        if (!keep) {
            float bd = 1e9f; int best = -1;
            for (int i = 0; i < 4; ++i) {
                const GsPlayer& p = gs.players[i];
                if (i == mi || !p.present || !p.alive || p.health <= 0) continue;
                if (ArenaSameTeam(gs, mi, i)) continue;
                if (now < o.oppSkip[i]) continue;           // v0.7.3-test7: one we just failed to reach
                int taken = 0;
                for (int k = 0; k < kBotSlotCount; ++k) if (k != slot && g_arena[k].target == i && now - g_activeAt[k] < 1500) ++taken;
                float d = fabsf(p.x - me.x) + 2 * fabsf(p.y - me.y) + 150.f * taken;
                if (d < bd) { bd = d; best = i; }
            }
            o.target = best; o.pickAt = now;
        }
        if (o.target >= 0) { oppIdx = o.target; opp = &gs.players[o.target]; od = fabsf(opp->x - me.x) + 2 * fabsf(opp->y - me.y); }
    }
    g_activeAt[slot] = now;
    if (o.target != o.lastLogTarget && now - o.targetLogAt > 1500) {   // essential: what mode and target the bot chose
        o.targetLogAt = now; o.lastLogTarget = o.target;
        if (opp) Log("bots: P%d arena %s (specialmode %d, vs_fight %d): target P%d (%s) at (%d,%d), me at (%d,%d) flag %d vs %d",
            slot + 2, ArenaModeName(amode), gs.arenaMode, gs.vsFight ? 1 : 0, opp->num, isBot[oppIdx] ? "bot" : "human", (int)opp->x, (int)opp->y, (int)me.x, (int)me.y, me.flag, opp->flag);
        else Log("bots: P%d arena %s (specialmode %d): no opponent alive (me flag %d)", slot + 2, ArenaModeName(amode), gs.arenaMode, me.flag);
    }
    out = VPadState();
    if (amode == 1) {   // quickdraw: close in on the opponent, face them, line up in depth and keep shooting; never idle
        const GsThing* arrowPk = nullptr; float pd = 1e9f;
        for (int i = 0; i < gs.pickupCount; ++i) { const GsThing& p = gs.pickups[i];
            if (p.kind != 100) continue;
            float d = fabsf(p.x - me.x) + 2 * fabsf(p.y - me.y);
            if (d < pd) { pd = d; arrowPk = &p; } }
        // where is the middle of the fight? (average of everybody, used when nobody to aim at and for un-sticking)
        float cx = me.x, cy = me.y; int cn = 1;
        for (int i = 0; i < 4; ++i) { const GsPlayer& p = gs.players[i]; if (i == mi || !p.present || !p.alive) continue; cx += p.x; cy += p.y; ++cn; }
        cx /= cn; cy /= cn;
        float tx = opp ? opp->x : cx, ty = opp ? opp->y : cy;
        bool grabArrow = arrowPk && (!opp || pd < 260);
        if (grabArrow) { tx = arrowPk->x; ty = arrowPk->y; }
        // incoming arrows in our lane: step out in depth
        bool dodge = false;
        for (int i = 0; i < gs.projCount; ++i) { const auto& pr = gs.projs[i];
            float dx = me.x - pr.x;
            if (pr.vx * dx > 0 && fabsf(dx) < 260 && fabsf(pr.y - me.y) < 22) dodge = true; }
        // Arrow reach: f_Shoot -> speed_x = arrow_speed_x (21 + 1.15*agility px/frame), speed_y -5, gravity 1: the arrow
        // lands after ~19 frames, so it flies ~19*speed_x px (420 at agility 1). Shoot from inside 90% of that, stand off at 65%.
        float asp = me.arrowSpeed >= 10 && me.arrowSpeed < 200 ? me.arrowSpeed : 22.f;
        float range = asp * 19.f; if (range > 620.f) range = 620.f;
        const float kShootRange = range * 0.9f, kStandoff = range * 0.65f;
        float dxo = opp ? opp->x - me.x : 0;
        int want = opp ? (dxo >= 0 ? 1 : -1) : (cx >= me.x ? 1 : -1);
        // anything solid between us and the target on its lane (pillar/statue/gate in the breakables list)?
        const GsThing* block = nullptr;
        if (opp) {
            float lo0 = fminf(me.x, opp->x), hi0 = fmaxf(me.x, opp->x);
            for (int i = 0; i < gs.breakableCount && i < kGsMaxBreakables; ++i) { const GsThing& b = gs.breakables[i];
                if (b.kind != 1 && b.kind != 3 && b.kind != 7) continue;
                float hw = b.w > 0 ? b.w : 24.f;
                if (b.x < lo0 - hw * 0.5f || b.x > hi0 + hw * 0.5f) continue;   // (its half width counts: standing beside it is still behind it)
                if (fabsf(b.y - opp->y) < 34.f + hw * 0.3f || fabsf(b.y - me.y) < 34.f + hw * 0.3f) { block = &b; break; } }
        }
        // horizontal: close in until inside the standoff distance; back off when nose to nose; otherwise hold (but strafe)
        if (grabArrow) { if (fabsf(tx - me.x) > 6) out.lx = AStick(tx - me.x, 4); }
        else if (!opp) { if (fabsf(cx - me.x) > 60) out.lx = AStick(cx - me.x, 30); }
        else if (fabsf(dxo) > kStandoff) out.lx = (SHORT)(want * 30000);
        else if (fabsf(dxo) < 110) out.lx = (SHORT)(-want * 22000);
        else if (me.facing && me.facing != want) out.lx = (SHORT)(want * 9000);       // a nudge turns us to face them
        if (block && opp) out.lx = (SHORT)(want * 22000);   // a pillar is between us: go past it (can't shoot through it)
        // never sit at the screen edge: step in when we're within 90 px of it
        if (gs.edgeR > gs.edgeL + 300) {
            if (me.x < gs.edgeL + 90) out.lx = 22000; else if (me.x > gs.edgeR - 90) out.lx = -22000;
        }
        // depth: line up with the target's lane; when lined up keep strafing a little so we're never a still target
        float dy = ty - me.y;
        float dodgeDir = 0;
        for (int i = 0; i < gs.projCount; ++i) { const auto& pr = gs.projs[i];
            if (pr.owner == me.num) continue;   // our own arrow
            float dxp = me.x - pr.x;
            if (pr.vx * dxp > 0 && fabsf(dxp) < 300 && fabsf(pr.y - me.y) < 24) dodgeDir = pr.y >= me.y ? -1.f : 1.f; }
        bool dodging = dodgeDir != 0;
        if (dodging) out.ly = (SHORT)(26000 * (dodgeDir < 0 ? 1 : -1));   // stick up = smaller y: pr.y>=me.y -> go up
        else if (block && opp) {   // go round the obstacle: keep out of its lane (>= 50 px) and keep walking past it
            float by = block->y;
            if (fabsf(me.y - by) < 50.f) out.ly = (SHORT)((me.y >= by) ? -22000 : 22000);
        }
        else if (fabsf(dy) > 8) out.ly = AStick(-dy, 4);
        else if (now - o.strafeAt > 900) { o.strafeAt = now; o.strafeDir = -o.strafeDir; }
        if (!out.ly && fabsf(dy) <= 8 && now - o.strafeAt < 350) out.ly = (SHORT)(11000 * o.strafeDir);
        // stuck? (wanted to move but didn't): hop (A) toward the target and push toward the middle
        bool wantMove = out.lx || out.ly;
        if (fabsf(me.x - o.lx) > 3 || fabsf(me.y - o.ly) > 3 || !wantMove) { o.lx = me.x; o.ly = me.y; o.movedAt = now; o.stuckSince = 0; }
        else if (now - o.movedAt > 1200) {
            if (!o.stuckSince) { o.stuckSince = now; Log("bots: P%d arena quickdraw: stuck at (%d,%d); jumping toward the middle", slot + 2, (int)me.x, (int)me.y); }
            if (!opp || fabsf(dxo) > 60) out.lx = AStick((opp ? opp->x : cx) - me.x, 5);
            if (now - o.jumpAt > 900) { o.jumpAt = now; }
            if (now - o.jumpAt < 120) out.buttons |= kPadA;
        }
        // shoot only when the arrow can land: facing them, within reach, on their lane (+-20 depth), nothing in between
        bool inLane = opp && fabsf(opp->y - me.y) <= 20;
        bool inReach = opp && fabsf(dxo) <= kShootRange;
        bool fire = opp && me.facing == want && inLane && inReach && !block;
        if (fire) tap(kPadB, 80, 420);
        if (opp && now - o.logAt > 4000) {
            o.logAt = now;
            Log("bots: P%d arena quickdraw: range %d px (arrow %d px/frame), target P%d dx %d dy %d -> %s%s", slot + 2, (int)range, (int)asp, opp->num, (int)dxo, (int)dy,
                fire ? "firing" : !inReach ? "closing in (out of range)" : !inLane ? "lining up on its lane" : block ? "going round an obstacle" : "turning to face",
                dodging ? ", sidestepping an arrow" : "");
        }
        if (now - o.logAt > 5000) { o.logAt = now; LogDiag("ai: P%d arena quickdraw%s%s dx %d dy %d", pn, dodge ? " dodging an arrow" : "", arrowPk ? ", flaming arrow on the field" : "", (int)dxo, (int)dy); }
        return true;
    }
    // beefy
    if (!me.beefy) {
        // v0.7.3-test7: chickens first, but only chickens that can really be reached. A chicken is skipped when it is hidden, outside the
        // walls (a respawn point just off the edge made all three bots walk into the right wall and punch air), claimed by another
        // bot (spread: +300 cost), or when this bot has not got closer for 1.3 s (skipped for 5 s). No valid chicken -> the opponent
        // (same stuck rule: dropped for 4 s) -> the normal fight.
        // v0.7.3-test9: the screen edges are only trusted while every player really stands inside them (players can't leave the safe
        // screen). A stale or mis-scaled edge pair used to reject every real chicken and clamp every walk target to the same spot.
        bool edgesOk = gs.edgesKnown;
        if (edgesOk) for (int i = 0; i < 4; ++i) { const GsPlayer& q = gs.players[i];
            if (q.present && q.alive && (q.x < gs.edgeL - 80 || q.x > gs.edgeR + 80)) edgesOk = false; }
        const float lo = edgesOk ? gs.edgeL + 12 : -1e9f, hi = edgesOk ? gs.edgeR - 12 : 1e9f;
        const auto* ch = (decltype(&gs.chickens[0]))nullptr; float cd = 1e9f; const char* why[6] = {};
        bool sawOutside = false; bool relax = o.outsideSince && now - o.outsideSince > 5000;   // chickens outside the walls for 5 s straight: the walls may be wrong
        for (int pass = 0; pass < 2 && !ch; ++pass) {        // pass 0: inside the (trusted) walls; pass 1 (only when relaxed): anywhere the game says it is
            if (pass == 1 && !relax) break;
            for (int i = 0; i < gs.chickenCount && i < 6; ++i) { const auto& c = gs.chickens[i];
                if (!c.active) { why[i] = "not active"; continue; }
                if (!c.shown) { why[i] = "hidden"; continue; }
                if (pass == 0 && edgesOk && (c.x < gs.edgeL - 30 || c.x > gs.edgeR + 30)) { why[i] = "outside the walls"; sawOutside = true; continue; }
                if (c.num >= 0 && c.num < 24 && now < o.chSkip[c.num]) { why[i] = "skipped (no progress)"; continue; }
                why[i] = nullptr;
                float d = fabsf(c.x - me.x) + 2 * fabsf(c.y - me.y);
                for (int k = 0; k < kBotSlotCount; ++k) if (k != slot && g_arena[k].chNum == c.num && now - g_activeAt[k] < 800) d += 300.f;
                if (c.num == o.chNum) d -= 80.f;                  // a little stickiness
                if (d < cd) { cd = d; ch = &c; } }
        }
        if (ch) o.outsideSince = 0; else if (sawOutside) { if (!o.outsideSince) o.outsideSince = now; } else o.outsideSince = 0;
        // essential, every 4 s per bot: what the bot sees (raw chicken fields) and what it picked, so the next log answers "why not"
        if (now - o.dumpAt > 4000) { o.dumpAt = now;
            char b[640]; int n = 0; b[0] = 0;
            for (int i = 0; i < gs.chickenCount && i < 6 && n < 520; ++i) { const auto& c = gs.chickens[i];
                n += _snprintf(b + n, sizeof(b) - n, " [c%d act=%d vis=%d x=%d y=%d _x=%d _y=%d%s%s]", c.num, c.actFlag ? 1 : 0, (int)c.vis, (int)c.x, (int)c.y,
                               c.px < 1e8f ? (int)c.px : -99999, c.py < 1e8f ? (int)c.py : -99999, why[i] ? " rejected: " : (ch == &c ? " PICKED" : ""), why[i] ? why[i] : ""); }
            Log("bots: P%d arena beefy dump: me (%d,%d) beefy %d; total_chickens %d, probed %d, listed %d;%s | edges %s L %d R %d (gameX %d, screenW %d) | target %s%d%s",
                pn, (int)me.x, (int)me.y, me.beefy ? 1 : 0, gs.chickenTotal, gs.chickenProbed, gs.chickenCount, gs.chickenCount ? b : " none",
                gs.edgesKnown ? (edgesOk ? "known+ok" : "known but players outside them: ignored") : "unknown", (int)gs.edgeL, (int)gs.edgeR, (int)gs.gameX, (int)gs.screenW,
                ch ? "chicken " : "player ", ch ? ch->num : o.target + 1, ch ? "" : " (no chicken)");
            for (int i = 0; i < 4; ++i) { const GsPlayer& q = gs.players[i]; if (!q.present) continue;
                Log("bots:   dump player P%d at (%d,%d) alive %d beefy %d flag %d%s", i + 1, (int)q.x, (int)q.y, q.alive ? 1 : 0, q.beefy ? 1 : 0, q.flag, i == mi ? " (this bot)" : ""); }
        }
        o.chNum = ch ? ch->num : -1;
        // progress watch (chicken or opponent): wanted to move but did not get anywhere for 1.3 s
        auto watch = [&](bool wantMove, float tx2, float ty2, int chNum, int oppI) {
            (void)tx2; (void)ty2;
            if (fabsf(me.x - o.chLx) > 4 || fabsf(me.y - o.chLy) > 4 || !wantMove) { o.chLx = me.x; o.chLy = me.y; o.chMoveAt = now; return false; }
            if (now - o.chMoveAt > 1300) {
                o.chMoveAt = now;
                if (chNum >= 0 && chNum < 24) o.chSkip[chNum] = now + 5000;
                if (oppI >= 0) { o.oppSkip[oppI] = now + 4000; o.target = -1; }
                Log("bots: P%d arena beefy: no progress at (%d,%d) toward %s; skipping it for a while", pn, (int)me.x, (int)me.y, chNum >= 0 ? "a chicken" : "the opponent");
                return true;
            }
            return false; };
        if (ch) {
            // stand so the chicken is 10..60 px in front (clamped to the walls so we never push into the edge)
            int want = ch->x >= me.x ? 1 : -1;
            float tx = ch->x - want * 35.f; if (!relax) { if (tx < lo) tx = lo; if (tx > hi) tx = hi; }
            out.lx = AStick(tx - me.x, 5);
            out.ly = AStick(-(ch->y - me.y), 3);
            float dxf = (ch->x - me.x) * want;
            bool inReach = dxf > -10 && dxf < 70 && fabsf(ch->y - me.y) < 18;
            if (inReach && (!me.facing || me.facing == want)) tap(kPadX, 80, 450);
            if (inReach) { if (!o.chHitSince) o.chHitSince = now; else if (now - o.chHitSince > 3500) { if (ch->num >= 0 && ch->num < 24) o.chSkip[ch->num] = now + 4000; o.chHitSince = 0; Log("bots: P%d arena beefy: swung at a chicken for 3.5 s without eating it; trying another", pn); } }
            else o.chHitSince = 0;
            watch((out.lx || out.ly) && !inReach, tx, ch->y, ch->num, -1);
            if (now - o.chLogAt > 5000) { o.chLogAt = now; Log("bots: P%d arena beefy: going for chicken %d at (%d,%d), me at (%d,%d)", pn, ch->num, (int)ch->x, (int)ch->y, (int)me.x, (int)me.y); }
            return true;
        }
        o.chHitSince = 0;
        if (opp) {   // no valid chicken: reach-grab an opponent
            float dx = opp->x - me.x;
            float ox = opp->x; if (ox < lo) ox = lo; if (ox > hi) ox = hi;
            out.lx = AStick((ox - me.x) - (dx > 0 ? 30.f : -30.f), 5);
            out.ly = AStick(-(opp->y - me.y), 3);
            if (fabsf(dx) < 60 && fabsf(opp->y - me.y) < 10) tap(kPadX, 80, 450);
            watch((out.lx || out.ly) && fabsf(dx) > 60, ox, opp->y, -1, oppIdx);
            if (now - o.chLogAt > 6000) { o.chLogAt = now; Log("bots: P%d arena beefy: no chicken it can reach; going for P%d", pn, opp->num); }
        }
        return true;
    }
    return false;   // beefy form: normal fight vs the other team
}

// v0.7.2 grapple mash. Two beefy players within 85 px / 10 depth grapple (f_BeefyGrapple): both go to PLAYER frame 154,
// whose enterFrame runs f_GrappleMash for human players: every fresh press of X/Y/A/B adds 1 to grapple_score (f_AnyButtonPressed
// needs an edge each frame), and the higher score throws the other one. So tap X fast (about 15 Hz) the whole time.
struct GrappleOv { bool on = false; ULONGLONG since = 0, logAt = 0; int taps = 0; bool wasDown = false; };
static GrappleOv g_grapple[kBotSlotCount];
bool GrappleMashTick(int slot, const GsPlayer& me, ULONGLONG now, VPadState& out) {
    GrappleOv& g = g_grapple[slot];
    if (!me.alive || !me.grappling) {
        if (g.on) { g.on = false; Log("bots: P%d grapple over after %d ms (%d X taps)", slot + 2, (int)(now - g.since), g.taps); }
        return false;
    }
    if (!g.on) { g.on = true; g.since = now; g.taps = 0; g.wasDown = false; g.logAt = now;
        Log("bots: P%d is grappling; mashing X (15 Hz)", slot + 2); }
    out = VPadState();
    bool down = ((now - g.since) / 33) % 2 == 0;     // 33 ms down, 33 ms up = 15 presses a second, each a fresh edge
    if (down) out.buttons |= kPadX;
    if (down && !g.wasDown) ++g.taps;
    g.wasDown = down;
    return true;
}
bool GrappleMashTestTick(int slot, const GsPlayer& me, ULONGLONG now, VPadState& out) { return GrappleMashTick(slot, me, now, out); }


// ---- v0.7.2d: Arena Treasure Hunt jackpot. A dig that rolls "supertreasure" (1 in 4 in arena treasure) plays FX DefineSprite_1911,
// which calls f_GoldDrop 23 times at random spots in p_game.goldspace: coins (item_type 8) and gems (item_type 9, gem_type 1..12;
// 13 = whale gem). Walking within 50 px x / 20 px y of an item picks it up (f_PickupItem / the pickup loop at MAIN 24486), worth
// 5 gold for item 8 and 5 + gem_type for a gem (12 and 13 = 1). In specialmode 2 f_GetGold also damages every other player by
// that much, so more gold = more damage. A single dig drops one item; 4 or more on screen = a jackpot. The bots then drop the
// shovel work, chase the closest item (higher value wins at similar distance, one bot per item) and go back to digging
// when the screen is clear or after kLootTimeoutMs.
static const int kLootStart = 4;
static const ULONGLONG kLootTimeoutMs = 20000, kLootGiveUpMs = 12000;
int LootValue(const GsThing& p) {
    if (p.kind == 8) return 5;
    if (p.kind == 13) return 1;
    if (p.kind == 9) return p.gem >= 12 ? 1 : 5 + (p.gem > 0 ? p.gem : 1);
    return 0;
}
struct LootState { bool on = false; ULONGLONG since = 0, giveUpUntil = 0, logAt = 0; int startN = 0; bool hasT = false; float tx = 0, ty = 0; };
struct LootClaim { bool on = false; float x = 0, y = 0; ULONGLONG at = 0; };
static LootState g_loot[kBotSlotCount];
static LootClaim g_lootClaim[kBotSlotCount];
static SHORT LootStick(float d, float dead) { if (fabsf(d) <= dead) return 0; float v = fabsf(d) > 40 ? 32000.f : 9000.f + fabsf(d) * 575.f; if (v > 32000) v = 32000; return (SHORT)(d > 0 ? v : -v); }
static bool TreasureLoot(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    LootState& L = g_loot[slot];
    bool ib[4] = {}; bool fb;
    int gi = MapPlayers(gs, slot, gamePad, ib, fb);
    auto stop = [&]() { L.on = false; L.hasT = false; g_lootClaim[slot].on = false; };
    if (gi < 0 || !gs.players[gi].alive) { if (L.on) stop(); return false; }
    const GsPlayer& me = gs.players[gi];
    int n = 0;
    for (int i = 0; i < gs.pickupCount; ++i) if (IsGold(gs.pickups[i].kind) && gs.pickups[i].onScreen) ++n;
    if (n == 0) L.giveUpUntil = 0;
    bool busy = me.blobbed || me.antlion || me.batHead || me.buried || me.onCatapult || me.ripping || me.digMash || me.digging || me.horsePtr;
    if (!L.on) {
        if (n < kLootStart || busy || now < L.giveUpUntil) return false;
        L.on = true; L.since = now; L.startN = n; L.hasT = false;
        if (now - L.logAt > 2000) { L.logAt = now; Log("bots: P%d treasure hunt: jackpot, %d loot items on screen -> chasing the loot", slot + 2, n); }
    }
    if (n == 0) {
        { L.logAt = now; Log("bots: P%d treasure hunt: no loot left (%d seen) -> back to digging", slot + 2, L.startN); }
        stop(); return false;
    }
    if (now - L.since > kLootTimeoutMs) {
        L.logAt = now; Log("bots: P%d treasure hunt: loot chase timed out with %d item(s) left -> back to digging", slot + 2, n);
        stop(); L.giveUpUntil = now + kLootGiveUpMs; return false;
    }
    if (busy) return false;
    int best = -1; float bestCost = 1e9f;
    for (int i = 0; i < gs.pickupCount; ++i) {
        const GsThing& p = gs.pickups[i];
        if (!IsGold(p.kind) || !p.onScreen) continue;
        float d = fabsf(p.x - me.x) + 2.f * fabsf(p.y - me.y);
        bool taken = false;
        for (int k = 0; k < kBotSlotCount && !taken; ++k) {
            if (k == slot || !g_lootClaim[k].on || now - g_lootClaim[k].at > 800) continue;
            if (fabsf(g_lootClaim[k].x - p.x) > 6 || fabsf(g_lootClaim[k].y - p.y) > 6) continue;
                if (k < slot) taken = true;   // the lower slot wins a tie; a later slot's claim never blocks us (it re-plans next tick)
        }
        if (taken) continue;
        float cost = d - 5.f * LootValue(p);
        if (L.hasT && fabsf(p.x - L.tx) < 6 && fabsf(p.y - L.ty) < 6) cost -= 60.f;   // stick with the current target
        if (cost < bestCost) { bestCost = cost; best = i; }
    }
    if (best < 0) { g_lootClaim[slot].on = false; return false; }   // everything left is another bot's: dig meanwhile
    const GsThing& t = gs.pickups[best];
    L.hasT = true; L.tx = t.x; L.ty = t.y;
    g_lootClaim[slot].on = true; g_lootClaim[slot].x = t.x; g_lootClaim[slot].y = t.y; g_lootClaim[slot].at = now;
    out = VPadState();
    out.lx = LootStick(t.x - me.x, 6);
    out.ly = LootStick(-(t.y - me.y), 3);
    return true;
}
bool TreasureLootTestTick(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) { return TreasureLoot(slot, gamePad, gs, now, out); }

// ---------------------------------------------------------------- v0.7.3-test3 training room archery
// Home castle training room (LEVEL2 / LEVEL59): p_game.bullseye1..3. Once per visit each bot shoots one arrow into
// its own target: bots in player order get top, middle, bottom (sorted by hit zone height). The arrow flies at the
// shooter's ground y with its body ~30 px up; it sticks when its ground y is inside zone.y +- zone.h and its height
// inside hitzone.y +- hitzone.h (f_ProjectileHitWallH / f_ArrowHitBullseye).
float ArcheryLaneY(const GsBullseye& b) {
    float lo = b.zoneY - b.zoneH, hi = b.zoneY + b.zoneH;              // where the arrow's ground y may be
    float lo2 = b.hitY - b.hitH + 30, hi2 = b.hitY + b.hitH + 30;      // y - 30 inside the hit zone
    float a = lo > lo2 ? lo : lo2, c = hi < hi2 ? hi : hi2;
    if (a <= c) return (a + c) / 2;
    float m = b.hitY + 30;
    return m < lo ? lo : m > hi ? hi : m;
}
// Height (player body_y, negative = up) the arrow needs when the target sits above what a standing shot reaches
// (LEVEL2 raises bullseye3's body and hitzone by 80 px): 0 = shoot standing. f_ShootArrow freezes a jumping
// player in the air (f_SetFloat) and the arrow leaves at punch_pt + body._y.
float ArcheryJumpBodyY(const GsBullseye& b, float groundY) {
    float arrow = groundY - 30;
    if (arrow >= b.hitY - b.hitH && arrow <= b.hitY + b.hitH) return 0;
    float need = b.hitY - arrow;          // < 0: the target is higher
    return need < 0 ? need : 0;
}
int ArcheryTargetFor(const GameSnapshot& gs, int mi, const bool* isBot) {
    if (mi < 0 || mi > 3 || gs.bullseyeCount <= 0) return -1;
    int rank = 0;
    for (int i = 0; i < mi; ++i) if (isBot[i] && gs.players[i].present) ++rank;
    if (rank >= gs.bullseyeCount) return -1;
    int order[3] = { 0, 1, 2 };   // sort by hit zone height (top = smallest y)
    for (int i = 0; i < gs.bullseyeCount; ++i)
        for (int j = i + 1; j < gs.bullseyeCount; ++j)
            if (gs.bullseyes[order[j]].hitY < gs.bullseyes[order[i]].hitY) { int t = order[i]; order[i] = order[j]; order[j] = t; }
    return order[rank];
}
namespace {
struct ArchState { int seq = -1, level = -1; bool done = false, fired = false, jump = false; int stage = 0, tries = 0; ULONGLONG start = 0, at = 0; };
ArchState g_arch[kBotSlotCount];
}
static bool TrainingArchery(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    ArchState& A = g_arch[slot];
    if (!gs.inLevel || (gs.level != 2 && gs.level != 59) || gs.bullseyeCount <= 0 || gs.vsFight || gs.arenaBattle) return false;
    if (A.seq != gs.entrySeq || A.level != gs.level) { A = ArchState(); A.seq = gs.entrySeq; A.level = gs.level; A.start = now; }
    if (A.done) return false;
    const int pn = slot + 2;
    bool isBot[4] = {}; bool fb;
    int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
    if (mi < 0) return false;
    const GsPlayer& me = gs.players[mi];
    if (!me.alive || me.health <= 0 || !me.bow || me.horsePtr || me.buried) { A.done = true; return false; }
    if (gs.enemiesOnScreen > 0) return false;                       // business first; try again when it's clear
    if (now - A.start < 1500) return false;                          // let the room entry settle
    if (now - A.start > 21500) { A.done = true; LogDiag("ai: P%d training room archery: gave up (couldn't line up)", pn); return false; }
    int ti = ArcheryTargetFor(gs, mi, isBot);
    if (ti < 0) { A.done = true; return false; }
    const GsBullseye& B = gs.bullseyes[ti];
    int pos = 0; for (int i = 0; i < gs.bullseyeCount; ++i) if (gs.bullseyes[i].hitY < B.hitY) ++pos;
    const char* which = gs.bullseyeCount == 1 ? "" : pos == 0 ? "top " : (pos == gs.bullseyeCount - 1 ? "bottom " : "middle ");
    float sx = B.hitL - 150, sy = ArcheryLaneY(B);
    if (gs.edgesKnown) { if (sx < gs.edgeL + 30) sx = gs.edgeL + 30; if (sx > gs.edgeR - 30) sx = gs.edgeR - 30; }
    if (sx > B.hitL - 40) sx = B.hitL - 40;
    g_ai[slot].qn = 0; g_ai[slot].combo.on = false;
    out = VPadState();
    if (A.stage == 0) {                                              // walk to the stand
        float dx = sx - me.x, dy = sy - me.y;
        if (fabsf(dx) <= 8 && fabsf(dy) <= 3 && !me.jumping) { A.stage = 1; A.at = now; return true; }
        out.lx = LootStick(dx, 6); out.ly = LootStick(-dy, 2);
        return true;
    }
    if (A.stage == 1) {                                              // bow in hand
        if (me.equipped == 1) { A.stage = 2; A.at = now; return true; }
        if (A.tries >= 6) { A.done = true; LogDiag("ai: P%d training room archery: can't select the bow", pn); return false; }
        if (now - A.at < 160) out.buttons = CycleBtn(me, 1);
        else if (now - A.at > 600) { A.at = now; ++A.tries; }
        return true;
    }
    if (A.stage == 2) {                                              // face the target (right)
        if (me.facing == 1 || now - A.at > 500) { A.stage = 3; A.at = now; return true; }
        out.lx = 20000;
        return true;
    }
    if (A.stage == 3) {                                              // one arrow (a jump shot for a raised target)
        const float jb = ArcheryJumpBodyY(B, me.y);
        if (jb < -6 && !A.fired) {
            if (now - A.at < 110) { out.buttons = kPadA; return true; }
            const bool high = me.bodyY <= jb + B.hitH * 0.5f;
            if (high || (now - A.at > 700)) { A.fired = true; A.at = now; out.buttons = kPadB; A.jump = true; return true; }
            return true;
        }
        if (!A.fired) { A.fired = true; A.at = now; }
        if (now - A.at < 90) { out.buttons = kPadB; return true; }
        if (now - A.at < 500) return true;
        A.done = true;
        Log("bots: P%d shot an arrow at the %starget in the training room%s", pn, which, A.jump ? " (jump shot)" : "");
        return false;
    }
    return false;
}

VPadState BotAiTick(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now) {
    VsState& V = g_vs[slot];
    const int pn = slot + 2;
    if (gs.inLevel) {   // v0.7.2: a grapple (arena beefy, or a beefy fighting a beefy enemy) is decided by button mashing
        bool ib[4] = {}; bool fb2;
        int gi = MapPlayers(gs, slot, gamePad, ib, fb2);
        VPadState gm;
        if (gi >= 0 && GrappleMashTick(slot, gs.players[gi], now, gm)) return gm;
    }
    if (gs.inLevel && gs.arenaBattle && ArenaModeOf(gs) >= 1 && ArenaModeOf(gs) <= 3) {
        VPadState ao;
        if (ArenaSpecial(slot, gamePad, gs, now, ao)) return ao;
        if (ArenaModeOf(gs) == 2) {   // treasure: the dig logic lives in the layer, which skips vs fights
            { VPadState lo; if (TreasureLoot(slot, gamePad, gs, now, lo)) return lo; }   // v0.7.2d jackpot: chase the loot first
            GameSnapshot& T = g_arenaGs[slot]; T = gs; T.vsFight = false;
            return BotAiTickLayer(slot, gamePad, T, now);
        }
    }
    const bool vsOn = VsRulesOn(gs);
    if (!vsOn) {
        if (V.on) { V = VsState(); g_vsTarget[slot] = -1; g_ai[slot].qn = 0; LogDiag("ai: P%d princess brawl over; back to teammate rules", pn); }
        { VPadState ar; if (TrainingArchery(slot, gamePad, gs, now, ar)) return ar; }   // v0.7.3-test3
        return BotAiTickLayer(slot, gamePad, gs, now);
    }
    if (!V.on) { V.on = true; g_ai[slot].qn = 0; LogDiag("ai: P%d princess brawl: fighting the other players", pn); }
    if (!V.ffaLogged && gs.arenaBattle) {
        V.ffaLogged = true;
        Log("bots: P%d arena %s (level %d, vs_fight %d): fighting the other players%s", pn, ArenaModeName(ArenaModeOf(gs)), gs.level, gs.vsFight ? 1 : 0,
            ArenaFreeForAll(gs) ? " - everyone has the same team colour, so it's every player for themselves" : " (team colours decide who is an ally)");
    }
    bool isBot[4] = {}; bool fb;
    int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
    g_nowMs = now; g_activeAt[slot] = now; g_myIdx[slot] = mi;
    if (mi < 0) return VPadState();
    const GsPlayer& me = gs.players[mi];
    if (!me.alive || me.health <= 0) {                     // knocked out: out of the brawl (no revives in vs)
        g_vsTarget[slot] = -1; g_ai[slot].qn = 0;
        if (!V.deadLogged) { V.deadLogged = true; LogDiag("ai: P%d is out of the brawl (KO; no revives in the brawl)", pn); }
        return VPadState();
    }
    int alive = 0;
    for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && gs.players[i].health > 0) ++alive;
    if (alive == 1) {                                     // won: walk into the princess (touch = kiss)
        g_vsTarget[slot] = -1; g_ai[slot].qn = 0;
        VPadState out;
        if (!gs.princessKnown) {
            if (now - V.logAt > 4000) { V.logAt = now; LogDiag("ai: P%d won the brawl but the princess isn't found yet; waiting", pn); }
            return out;
        }
        float tx = gs.princessX + (me.x < gs.princessX ? -22.f : 22.f), dx = tx - me.x, dy = gs.princessY - me.y;
        if (dx > 6) out.lx = 32000; else if (dx < -6) out.lx = -32000;
        if (dy > 4) out.ly = -32000; else if (dy < -4) out.ly = 32000;   // stick up = smaller y
        if (!V.kissLogged) { V.kissLogged = true; LogDiag("ai: P%d WON the brawl; walking to the princess at (%d,%d)", pn, (int)gs.princessX, (int)gs.princessY); }
        return out;
    }
    // pick (or keep) a target: another alive player, spread across the bots
    bool keep = V.target >= 0 && V.target != mi && gs.players[V.target].present && gs.players[V.target].alive && gs.players[V.target].health > 0 && now - V.pickAt < 2500;
    if (!keep) {
        int best = -1; float bd = 1e9f;
        for (int i = 0; i < 4; ++i) {
            const GsPlayer& p = gs.players[i];
            if (i == mi || !p.present || !p.alive || p.health <= 0) continue;
            if (ArenaSameTeam(gs, mi, i)) continue;   // v0.7.0 arena: same team colour (f_TeamCheck) - not in a map arena (v0.7.3)
            int taken = 0;
            for (int k = 0; k < kBotSlotCount; ++k) if (k != slot && g_vsTarget[k] == i && now - g_activeAt[k] < 1500) ++taken;
            float d = fabsf(p.x - me.x) + 2 * fabsf(p.y - me.y) + 200.f * taken;
            if (i == V.target) d -= 60.f;                   // a little stickiness
            if (d < bd) { bd = d; best = i; }
        }
        if (best != V.target && best >= 0) { if (gs.arenaBattle) Log("bots: P%d arena %s (specialmode %d): target P%d (%s)", pn, ArenaModeName(ArenaModeOf(gs)), gs.arenaMode, gs.players[best].num, isBot[best] ? "bot" : "human"); else LogDiag("ai: P%d brawl target: P%d (%s)", pn, gs.players[best].num, isBot[best] ? "bot" : "human"); }
        if (best < 0 && alive > 1 && now - V.noOppAt > 5000) { V.noOppAt = now; Log("bots: P%d arena: %d players alive but none is an opponent (team colours: me %d)", pn, alive, me.flag); }
        V.target = best; V.pickAt = now;
    }
    g_vsTarget[slot] = V.target;
    GameSnapshot& G = g_vsGs[slot];
    G = gs; G.vsFight = true;   // (a melee arena battle runs the brawl rules even before _root.vs_fight is set)
    G.enemyCount = 0; G.enemiesOnScreen = 0; G.breakableCount = 0; G.breakablesOnScreen = 0; G.pickupCount = 0; G.storeCount = 0;
    G.rack.present = false; G.rack.n = 0;
    for (int i = 0; i < 4; ++i) if (!G.players[i].alive) G.players[i].hudActive = false;   // no revives in the brawl
    if (V.target >= 0) {
        const GsPlayer& p = gs.players[V.target];
        GsThing& e = G.enemies[G.enemyCount++];
        e.x = p.x; e.y = p.y; e.bodyY = p.bodyY; e.health = p.health; e.healthMax = p.healthMax; e.facing = p.facing;
        e.onScreen = true; e.grab = true; e.punching = p.punching; e.hitX = p.x; e.hitW = 0;
        e.player = true; e.weight = 0; e.weightPlus = 1; e.tossable = 1; e.id = 0x100u + (DWORD)V.target;   // v0.8.0-test1: juggle them (medium)
        ++G.enemiesOnScreen;
    }
    return BotAiTickBody(slot, gamePad, G, now);
}

namespace {
// ---------------------------------------------------------------- revive claims (one bot per body, P1 included)
int g_reviverOf[4] = { -1, -1, -1, -1 };   // per player index: the bot slot reviving them
DWORD g_revTick = 0;
bool BotAvailable(const GameSnapshot& gs, int k, ULONGLONG now) {
    if (k < 0 || k >= kBotSlotCount || !g_BotConfig.slot[k].enabled) return false;
    int i = g_myIdx[k]; if (i < 0 || i > 3) return false;
    if (g_activeAt[k] && now - g_activeAt[k] > 1500) return false;
    const GsPlayer& p = gs.players[i];
    return p.present && p.alive && p.health > 0 && !p.buried;
}
bool IsDown(const GsPlayer& p) { return p.present && !p.alive && p.health <= 0 && p.hudActive; }
void AssignRevivers(const GameSnapshot& gs, float scrL, float scrR, ULONGLONG now) {
    if (gs.tick == g_revTick) return;
    g_revTick = gs.tick;
    bool used[kBotSlotCount] = {};
    for (int i = 0; i < 4; ++i) {
        const GsPlayer& p = gs.players[i];
        bool want = IsDown(p) && p.x > scrL - 40 && p.x < scrR + 40;
        int k = g_reviverOf[i];
        if (!want) { g_reviverOf[i] = -1; continue; }
        if (k >= 0 && (!BotAvailable(gs, k, now) || used[k] || g_myIdx[k] == i)) k = -1;
        g_reviverOf[i] = k;
        if (k >= 0) used[k] = true;
    }
    for (int i = 0; i < 4; ++i) {
        if (g_reviverOf[i] >= 0) continue;
        const GsPlayer& p = gs.players[i];
        if (!(IsDown(p) && p.x > scrL - 40 && p.x < scrR + 40)) continue;
        int best = -1; float bd = 1e9f;
        for (int k = 0; k < kBotSlotCount; ++k) {
            if (used[k] || !BotAvailable(gs, k, now) || g_myIdx[k] == i) continue;
            const GsPlayer& b = gs.players[g_myIdx[k]];
            float d = fabsf(b.x - p.x) + 2 * fabsf(b.y - p.y);
            if (d < bd) { bd = d; best = k; }
        }
        if (best >= 0) { g_reviverOf[i] = best; used[best] = true; }
    }
}

// ---------------------------------------------------------------- follow slots (facing-independent, claimed)
const float kSlotOff[8][2] = { { -90, 0 }, { 90, 0 }, { -70, -35 }, { 70, -35 }, { -70, 35 }, { 70, 35 }, { -150, 0 }, { 150, 0 } };
struct FollowSlots { float ax = 0, ay = 0; bool on = false; int seq = -1; int owner[8] = { -1, -1, -1, -1, -1, -1, -1, -1 }; ULONGLONG ownAt[8] = {}; };
FollowSlots g_fs;
void ReleaseSlot(int slot, Ai& a) {
    if (a.followSlot >= 0 && g_fs.owner[a.followSlot] == slot) g_fs.owner[a.followSlot] = -1;
    a.followSlot = -1;
}

// ---------------------------------------------------------------- the brain
// v0.7.0: when a weapon on the map first shows up in the pickups list (per room entry).
struct MapWepSeen { int seq = -1; int type = 0; float x = 0, y = 0; ULONGLONG at = 0; bool used = false; };
static MapWepSeen g_mapWep[48];
static bool MapWeaponReady(int seq, int type, float x, float y, ULONGLONG now) {
    int free = -1, oldest = 0;
    for (int i = 0; i < 48; ++i) {
        MapWepSeen& m = g_mapWep[i];
        if (m.used && m.seq == seq && m.type == type && fabsf(m.x - x) < 6 && fabsf(m.y - y) < 6) {
            m.x = x; m.y = y;
            return now - m.at >= (ULONGLONG)(g_Ini.mapWeaponWait * 1000.f);
        }
        if (!m.used && free < 0) free = i;
        if (m.at < g_mapWep[oldest].at) oldest = i;
    }
    MapWepSeen& m = g_mapWep[free >= 0 ? free : oldest];
    m.used = true; m.seq = seq; m.type = type; m.x = x; m.y = y; m.at = now;
    return g_Ini.mapWeaponWait <= 0;
}

VPadState BotAiTickInner(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now) {
    VPadState out;
    Ai& a = g_ai[slot];
    if (a.rng == 1) a.rng = 0x9e3779b9u * (slot + 1) ^ (unsigned)now;
    const int pn = slot + 2;
    g_activeAt[slot] = now;

    // ---- who's who (player clips have no port; gamestate fills it from hudN.port)
    bool viaFallback = false;
    bool isBot[4] = {};
    int myIdx = MapPlayers(gs, slot, gamePad, isBot, viaFallback);
    g_myIdx[slot] = myIdx;
    const GsPlayer* me = myIdx >= 0 ? &gs.players[myIdx] : nullptr;
    const GsPlayer* lead = nullptr;
    for (int i = 0; i < 4; ++i)
        if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { lead = &gs.players[i]; break; }
    const GsPlayer* human = nullptr;          // P1 even when down (for distances to shops/dummies/bow)
    for (int i = 0; i < 4; ++i) if (gs.players[i].present && !isBot[i]) { human = &gs.players[i]; break; }
    if (viaFallback && me && !a.fallbackLogged) {
        a.fallbackLogged = true;
        Log("ai: P%d: no player has port %d; using player %d by join order (ports read: %d %d %d %d)", pn, gamePad + 1,
            me->num, gs.players[0].port, gs.players[1].port, gs.players[2].port, gs.players[3].port);
    }
    if (!me) {
        if (now - a.logAt > 5000) {
            a.logAt = now;
            Log("ai: P%d: its player isn't in this level (port %d) | players present %d%d%d%d ports %d %d %d %d | hud ports %d %d %d %d",
                pn, gamePad + 1, gs.players[0].present, gs.players[1].present, gs.players[2].present, gs.players[3].present,
                gs.players[0].port, gs.players[1].port, gs.players[2].port, gs.players[3].port,
                gs.hud[0].port, gs.hud[1].port, gs.hud[2].port, gs.hud[3].port);
        }
        return out;
    }
    // real screen edges (players stop at main.left/right +- 40*scale_mod); goals stay 20 px inside them
    float scrL = gs.edgesKnown ? gs.edgeL + 20 : -gs.gameX + 50, scrR = gs.edgesKnown ? gs.edgeR - 20 : -gs.gameX + gs.screenW - 50;
    if (scrR - scrL < 100) { float c = (scrL + scrR) / 2; scrL = c - 50; scrR = c + 50; }
    auto onScr = [&](float x) { float sx = x + gs.gameX; return sx > 0 && sx < gs.screenW; };
    auto reach = [&](float x) { return x >= scrL - 15 && x <= scrR + 15; };
    AssignRevivers(gs, scrL, scrR, now);

    if (!me->alive) {
        a.qn = 0; a.combo.on = false; a.pinned = false; ReleaseSlot(slot, a);
        if (now - a.downLogAt > 5000) {
            a.downLogAt = now;
            int k = g_reviverOf[myIdx];
            if (k >= 0) Log("ai: P%d is down (hp %d); P%d is coming to revive it", pn, (int)me->health, k + 2);
            else Log("ai: P%d is down (hp %d); waiting for a revive", pn, (int)me->health);
        }
        return out;
    }

    // ---- pinned by a boss smash ("burried"): alternate full right / full left every ~70 ms until free
    {
        bool buried = me->buried || (a.pinGuess && now < a.pinGuessUntil);
        if (a.pinGuess && now >= a.pinGuessUntil) a.pinGuess = false;
        if (buried) {
            if (!a.pinned) {
                a.pinned = true; a.pinSince = now; a.qn = 0; a.combo.on = false;
                Log("ai: P%d is pinned (%s); wiggling the stick right/left to break free", pn, me->buried ? "burried by a smash" : "can't move or jump; guessing a pin");
            }
            a.progAt = now; a.progX = me->x; a.progY = me->y; a.stuckJumps = 0; a.blkAt = now;
            out.lx = (((now - a.pinSince) / 70) % 2 == 0) ? 32000 : -32000;
            return out;
        }
        if (a.pinned) {
            a.pinned = false;
            Log("ai: P%d mashed free after %d ms", pn, (int)(now - a.pinSince));
            a.progAt = now; a.progX = me->x; a.progY = me->y; a.failedJumps = 0;
        }
    }
    if (me->health <= 0) {                     // 0 hp but not down yet (dying/knocked out): do nothing
        a.qn = 0; a.combo.on = false;
        if (now - a.zeroLogAt > 4000) { a.zeroLogAt = now; LogDiag("ai: P%d has 0 hp but isn't down yet; doing nothing", pn); }
        return out;
    }
    // damage taken
    if (a.lastHp >= 0 && me->health < a.lastHp - 0.5f) a.hurtAt = now;
    a.lastHp = me->health;

    // revive claim for this bot
    int reviveIdx = -1;
    for (int i = 0; i < 4; ++i) if (g_reviverOf[i] == slot) reviveIdx = i;
    const GsPlayer* down = reviveIdx >= 0 ? &gs.players[reviveIdx] : nullptr;
    if (a.reviveTarget >= 0 && a.reviveTarget != reviveIdx) {
        const GsPlayer& t = gs.players[a.reviveTarget];
        if (t.alive) Log("ai: P%d is back up (P%d was reviving it)", t.num, pn);
        a.reviveTarget = -1;
    }
    if (down && (a.qn || a.combo.on) && a.qKind != kQRevive) { a.qn = 0; a.combo.on = false; }     // drop a combo: reviving comes first

    if (Running(a, now, out)) return out;

    // a jump that never left the ground twice in a row (and no movement): probably pinned without the flag
    if (a.jumpCheckAt && now >= a.jumpCheckAt) {
        a.jumpCheckAt = 0;
        bool still = fabsf(me->x - a.jumpCheckX) + fabsf(me->y - a.jumpCheckY) < 3;
        bool threat = false;                    // a pin needs a smash: only guess with an enemy or the boss close by
        for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
            if (e.health > 0 && (e.boss || (fabsf(e.x - me->x) < 220 && fabsf(e.y - me->y) < 90))) threat = true; }
        if (still && me->bodyY > -5 && !me->jumping && threat) {
            if (++a.failedJumps >= 2) { a.pinGuess = true; a.pinGuessUntil = now + 2000; a.failedJumps = 0; return out; }
        } else a.failedJumps = 0;
    }

    // ---- enemies: nearest reachable on-screen enemy, plus counts
    const GsThing* foe = nullptr; float foeD = 1e9f; int near120 = 0;
    for (int i = 0; i < gs.enemyCount; ++i) {
        const GsThing& e = gs.enemies[i];
        if (!e.onScreen || e.health <= 0) continue;
        float dx = e.x - me->x, dy = e.y - me->y;
        float d = dx * dx + 4 * dy * dy;
        if (dx * dx + dy * dy < 120 * 120) ++near120;
        if (lead && fabsf(e.x - lead->x) > 550.f * (g_Ini.aggression <= 0 ? 0.2f : g_Ini.aggression / 50.f) * (me->beefy ? 1.6f : 1.f)) continue;   // v0.7.3-test3: beefy bots range further   // don't chase far from the humans (ini aggression)
        if (Blacklisted(a, e.x, e.y, now)) continue;
        Aim m = AimAt(e, false);
        if (m.cx - m.hw - 80 > scrR + 10 || m.cx + m.hw + 80 < scrL - 10) continue;   // can't get there (past the screen edge)
        if (e.boss) { float bdx = fabsf(m.cx - me->x) - m.hw; if (bdx < 0) bdx = 0; float dy2 = m.band ? 0 : dy; d = bdx * bdx + 4 * dy2 * dy2; }
        if (d < foeD) { foeD = d; foe = &e; }
    }
    // v0.6.7 minions first (Painter, Troll Mother, Pipistrello's bats, Necromancer's skeletons): in a boss fight,
    // an add close to this bot is the target before the boss.
    if (foe && foe->boss && (gs.bossFight || gs.parade)) {
        const GsThing* add = nullptr; float ad = 1e9f;
        for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
            if (!e.onScreen || e.health <= 0 || e.boss || Blacklisted(a, e.x, e.y, now)) continue;
            float dx = e.x - me->x, dy = e.y - me->y;
            // v0.7.0 Necromancer (level 56): his revived waves kept the bots busy on adds (the "barely attacks him"
            // report; he has no bubble). Only an add right next to this bot (< 90 px) comes before him there.
            if (gs.level == 56) { if (fabsf(dx) > 90 || fabsf(dy) > 40) continue; }
            else if (fabsf(dx) > 240 || fabsf(dy) > 70) continue;
            float d = dx * dx + 4 * dy * dy;
            if (d < ad) { ad = d; add = &e; } }
        if (add) {
            if (now - a.minionLogAt > 4000) { a.minionLogAt = now; LogDiag("ai: P%d clears an add at (%d,%d) before the boss", pn, (int)add->x, (int)add->y); }
            foe = add; foeD = ad;
        }
    }
    // v0.7.3-test3: an air juggle combo in progress keeps the pad until it ends (target re-found near its last spot)
    if (a.combo.on) {
        const GsThing* cf = nullptr; float cd = 1e9f;
        for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
            if (e.health <= 0 || !e.onScreen) continue;
            if (a.comboFoeId && e.id == a.comboFoeId) { cf = &e; break; }   // v0.8.0-test1: same clip
            float d = fabsf(e.x - a.comboFoeX) + 2 * fabsf(e.y - a.comboFoeY);
            if (d < 90 && d < cd) { cd = d; cf = &e; } }
        if (cf) { a.comboFoeX = cf->x; a.comboFoeY = cf->y; }
        const bool ok = cf && !down && !me->beefy && !me->buried && !me->blobbed && !me->antlion && !me->horsePtr && !me->frozen
            && !gs.paradeBeam && g_Ini.airCombos;   // v0.8.0-test1: arena / player fights allowed
        const bool air = me->jumping || me->bodyY < -6;
        if (AirComboStep(a.combo, air, me->punching, cf ? cf->x - me->x : 999.f, cf ? cf->y - me->y : 999.f, ok, now, out,
                         cf ? cf->bodyY : 0.f, me->bodyY)) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            return out;
        }
        a.comboNext = now + (a.comboPlayer ? 500 : 800) + Rand(a) % 700;   // v0.8.0-test2: was 1500 + rand 1000
        out = VPadState();
        // v0.8.0-test1: juggle end line, paired with a logged start line (else at most every 3 s)
        if (a.juggleLogged || now - a.juggleEndLogAt > 3000) {
            a.juggleEndLogAt = now;
            Log("bots: juggle end P%d: reason=%s hits/strings=%d/%d airtime_ms=%llu (%s, %d re-jumps)", pn,
                !cf && a.combo.endReason && !strcmp(a.combo.endReason, "lost") ? "gone" : a.combo.endReason && *a.combo.endReason ? a.combo.endReason : "lost", a.combo.presses, a.combo.strings,
                (unsigned long long)a.combo.airMs, WeightClassName(a.combo.cls), a.combo.rejumps);
        }
        a.juggleLogged = false; a.comboFoeId = 0;
        if (now - a.airComboLogAt > 6000) { a.airComboLogAt = now; LogDiag("ai: P%d %s combo done (%d presses, %d re-jumps)", pn, WeightClassName(a.combo.cls), a.combo.presses, a.combo.rejumps); }
    }
    // ---- better weapon (v0.7.0: map weapons must have lain there map_weapon_wait_seconds (default 2) so the
    // player can grab them first; only stronger than the bot's own; weapon_pickup=0 turns it off)
    const GsThing* wep = nullptr; float wepScore = 0;
    if (g_Ini.weaponPickup) {
        int curLvl; float cur = Score(me->weapon, curLvl);
        for (int i = 0; i < gs.pickupCount; ++i) {
            const GsThing& p = gs.pickups[i];
            if ((p.kind != 14 && p.kind != 10) || !p.weaponType || !p.onScreen || !reach(p.x)) continue;
            if (fabsf(p.x - me->x) > 400 || Blacklisted(a, p.x, p.y, now) || InAnyDoorZone(gs, p.x, p.y, lead)) continue;
            int lvl; float sc = Score(p.weaponType, lvl);
            if (me->level < lvl || sc <= cur || sc <= wepScore) continue;
            if (!MapWeaponReady(gs.entrySeq, p.weaponType, p.x, p.y, now)) continue;
            wep = &p; wepScore = sc;
        }
    }
    // ---- bow pickup (item 11): only for a bot without the bow, one bot per pickup, yield to a closer P1 without one
    const GsThing* bowPk = nullptr; int bowPkIdx = -1;
    g_bowClaim[slot] = -1;
    if (!me->bow) {
        bool foeNear = false;
        for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i]; if (e.onScreen && e.health > 0 && fabsf(e.x - me->x) < 250 && fabsf(e.y - me->y) < 80) foeNear = true; }
        float bd = 1e9f;
        for (int i = 0; !foeNear && i < gs.pickupCount; ++i) {
            const GsThing& p = gs.pickups[i];
            if (p.kind != 11 || !p.onScreen || !reach(p.x) || Blacklisted(a, p.x, p.y, now) || InAnyDoorZone(gs, p.x, p.y, lead)) continue;
            float d = fabsf(p.x - me->x) + 2 * fabsf(p.y - me->y);
            if (human && !human->bow && human->alive && fabsf(p.x - human->x) + 2 * fabsf(p.y - human->y) < d) continue;   // P1 is closer and needs it
            bool mine = true;
            for (int k = 0; k < 4; ++k) {
                const GsPlayer& q = gs.players[k];
                if (!q.present || !q.alive || !isBot[k] || &q == me || q.bow) continue;
                float dq = fabsf(p.x - q.x) + 2 * fabsf(p.y - q.y);
                if (dq < d || (dq == d && q.num < me->num)) mine = false;
            }
            if (mine && d < bd) { bd = d; bowPk = &p; bowPkIdx = i; }
        }
        if (bowPk) g_bowClaim[slot] = bowPkIdx;
        // v0.7.0 unclaimed map weapons: if another active bot is already going for this weapon, skip it
        if (wep) {
            for (int k = 0; k < kBotSlotCount; ++k) {
                if (k == slot || g_wepClaim[k].i < 0 || now - g_wepClaim[k].at > 1000) continue;
                if (g_wepClaim[k].seq == gs.entrySeq && fabsf(g_wepClaim[k].x - wep->x) < 6 && fabsf(g_wepClaim[k].y - wep->y) < 6 && k < slot) { wep = nullptr; break; }
            }
        }
        if (wep) { g_wepClaim[slot].i = 1; g_wepClaim[slot].seq = gs.entrySeq; g_wepClaim[slot].x = wep->x; g_wepClaim[slot].y = wep->y; g_wepClaim[slot].at = now; }
        else g_wepClaim[slot].i = -1;
    }
    // ---- breakables: props (barrels, round tables, chairs) and grass, one bot per target, only with no enemies on screen.
    // Each bot takes the nearest target no other bot has claimed. A bot much closer (by 60+) than the
    // claimer takes it over; the farther bot then re-picks on its next tick.
    const GsThing* brk = nullptr; float brkD = 1e9f, brkRawD = 0; int brkSteal = -1;
    const GsThing* gate = nullptr; const GsThing* dummy = nullptr;
    if (gs.enemiesOnScreen == 0) {
        float gd = 1e9f, dd = 1e9f;
        for (int i = 0; i < gs.breakableCount; ++i) {
            const GsThing& b = gs.breakables[i];
            if (!b.onScreen || b.health <= 0) continue;
            float bx = b.kind == 2 ? b.x : b.hitX;
            if (b.kind == 3 || b.kind == 5 || b.kind == 6) {     // gates and chests (boss chest, v0.6.2 small chests): everyone may hit them; spread out
                if (lead && fabsf(bx - lead->x) > 450) continue;
                if (b.kind == 6 && (!reach(bx) || InAnyDoorZone(gs, bx, b.y, lead))) continue;
                float d = fabsf(bx - me->x) - (b.kind == 5 ? 10000.f : (b.kind == 6 ? 5000.f : 0.f));   // the boss chest first, then small chests
                if (d < gd) { gd = d; gate = &b; }
                continue;
            }
            if (!reach(bx) || Blacklisted(a, bx, b.y, now) || InAnyDoorZone(gs, bx, b.y, lead)) continue;
            int owner = -1;
            for (int o = 0; o < kBotSlotCount; ++o)
                if (o != slot && g_claimOn[o] && now - g_activeAt[o] < 1000 && fabsf(g_claimX[o] - b.x) < 12 && fabsf(g_claimY[o] - b.y) < 12) owner = o;
            float d = fabsf(bx - me->x) + 2 * fabsf(b.y - me->y);
            if (b.kind == 4) {                                   // dummies: P1 within ~300 px, not on cooldown, unclaimed
                if (!human || fabsf(b.x - human->x) > 300 || owner >= 0) continue;
                bool cool = false;
                for (auto& m : a.dm) if (m.seq == gs.entrySeq && fabsf(m.x - b.x) < 20 && fabsf(m.y - b.y) < 20 && (m.until > now || m.visits >= 2)) cool = true;
                if (cool) continue;
                float rank = d - ((g_claimOn[slot] && fabsf(g_claimX[slot] - b.x) < 12 && fabsf(g_claimY[slot] - b.y) < 12) ? 40.f : 0.f);
                if (rank < dd) { dd = rank; dummy = &b; }
                continue;
            }
            if (lead && fabsf(b.x - lead->x) > 400) continue;                 // stay on the humans' screen
            if (owner >= 0 && !(d + 60.f < g_claimD[owner])) continue;     // someone else's
            float rank = d;
            if (g_claimOn[slot] && fabsf(g_claimX[slot] - b.x) < 12 && fabsf(g_claimY[slot] - b.y) < 12) rank -= 40.f;   // stick to ours
            if (rank < brkD) { brkD = rank; brkRawD = d; brk = &b; brkSteal = owner; }
        }
    }
    // statues / tombstones (kind 7) and wooden crates/barrels (kind 1, f_SetBarrel / f_HitBarrel,
    // plank shrapnel + an item). When no enemy is close, a bot within 300 px (and far enough in
    // depth to reach a back-wall corner), not behind P1's trailing edge, walks over, faces it and
    // taps X; one bot per target. After it breaks, linger for the drop.
    if (!brk) {
        bool foeClose = false, foeVeryClose = false;
        for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
            if (e.health > 0 && e.onScreen && fabsf(e.x - me->x) < 160 && fabsf(e.y - me->y) < 70) foeClose = true;
            if (e.health > 0 && e.onScreen && !e.boss && fabsf(e.x - me->x) < 90 && fabsf(e.y - me->y) < 40) foeVeryClose = true; }
        // v0.7.3-test3: purple crystals (kind 8) are the boss room's objective: go for them across the screen and
        // with enemies around, unless a (non-boss) enemy is right on top of the bot.
        if (!foeClose || !foeVeryClose) {
            for (int i = 0; i < gs.breakableCount; ++i) {
                const GsThing& b = gs.breakables[i];
                if ((b.kind != 7 && b.kind != 1 && b.kind != 8) || b.health <= 0) continue;   // v0.7.0 kind 8 = purple crystal
                if (foeClose && b.kind != 8) continue;
                float bx = b.hitW > 0 ? b.hitX : b.x;
                const bool crystal = b.kind == 8;
                if (fabsf(bx - me->x) > (crystal ? 650 : 300) || fabsf(b.y - me->y) > (crystal ? 260 : 200)) continue;
                if (!crystal && !b.onScreen && fabsf(bx - me->x) > 200) continue;
                if (Blacklisted(a, b.x, b.y, now) || InAnyDoorZone(gs, bx, b.y, lead)) continue;
                if (gs.edgesKnown && lead) {
                    float mid = (gs.edgeL + gs.edgeR) * 0.5f;
                    bool trailLeft = lead->x >= mid;
                    if (trailLeft && b.x <= gs.edgeL + 24) continue;
                    if (!trailLeft && b.x >= gs.edgeR - 24) continue;
                }
                int owner = -1;
                for (int o = 0; o < kBotSlotCount; ++o)
                    if (o != slot && g_claimOn[o] && now - g_activeAt[o] < 1000 && fabsf(g_claimX[o] - b.x) < 12 && fabsf(g_claimY[o] - b.y) < 12) owner = o;
                float d = fabsf(bx - me->x) + 2 * fabsf(b.y - me->y);
                if (owner >= 0 && !(d + 60.f < g_claimD[owner])) continue;
                float rank = d;
                if (g_claimOn[slot] && fabsf(g_claimX[slot] - b.x) < 12 && fabsf(g_claimY[slot] - b.y) < 12) rank -= 40.f;
                if (crystal) rank -= 150.f;   // v0.7.3-test3
                if (rank < brkD) { brkD = rank; brkRawD = d; brk = &b; brkSteal = owner; }
            }
        }
    }
    // ---- food: only for the neediest bot under 50% hp, and never while a human is under 60%
    bool humanLow = false; const GsPlayer* lowHuman = nullptr;
    for (int i = 0; i < 4; ++i) {
        const GsPlayer& p = gs.players[i];
        if (p.present && p.alive && !isBot[i] && HpRatio(p) < 0.60f) { humanLow = true; lowHuman = &p; }
    }
    const GsThing* food = nullptr; int foodWhy = 0;   // 0 none, 1 going, 2 human needs it, 3 another bot needs it more
    {
        const GsThing* nearest = nullptr; float nd = 1e9f;
        for (int i = 0; i < gs.pickupCount; ++i) {
            const GsThing& p = gs.pickups[i];
            if (!IsFood(p.kind) || !p.onScreen || !reach(p.x) || Blacklisted(a, p.x, p.y, now) || InAnyDoorZone(gs, p.x, p.y, lead)) continue;
            if (lead && fabsf(p.x - lead->x) > 400) continue;
            // don't run past P1 to something on the other side (that puts us on the trailing edge when P1 turns)
            if (lead && (p.x - lead->x) * (me->x - lead->x) < 0 && fabsf(p.x - lead->x) > 80) continue;
            float d = fabsf(p.x - me->x) + 2 * fabsf(p.y - me->y);
            if (d < nd) { nd = d; nearest = &p; }
        }
        if (nearest && HpRatio(*me) < 0.50f) {
            if (humanLow) foodWhy = 2;
            else {
                bool neediest = true;                    // lowest hp ratio among bots; ties -> lower player number
                for (int i = 0; i < 4; ++i) {
                    const GsPlayer& p = gs.players[i];
                    if (!p.present || !p.alive || !isBot[i] || &p == me) continue;
                    float r = HpRatio(p), m = HpRatio(*me);
                    if (r < m || (r == m && p.num < me->num)) neediest = false;
                }
                if (neediest) { food = nearest; foodWhy = 1; } else foodWhy = 3;
            }
        }
        if (foodWhy != a.foodWhy && nearest && foodWhy >= 1 && now - a.foodLogAt > 1500) {
            a.foodLogAt = now;
            if (foodWhy == 1) LogDiag("ai: P%d hp %d%% -> going for food (type %d) at (%d,%d)", pn, (int)(HpRatio(*me) * 100), nearest->kind, (int)nearest->x, (int)nearest->y);
            else if (foodWhy == 2) LogDiag("ai: P%d hp %d%% but P%d (human) is at %d%%; leaving the food for them", pn, (int)(HpRatio(*me) * 100), lowHuman->num, (int)(HpRatio(*lowHuman) * 100));
            else LogDiag("ai: P%d hp %d%%; another bot needs the food more", pn, (int)(HpRatio(*me) * 100));
        }
        a.foodWhy = foodWhy;
    }
    // ---- gold/gems: when idle, only the bot nearest to the coin goes
    const GsThing* gold = nullptr;
    {
        float gd = 1e9f;
        for (int i = 0; i < gs.pickupCount; ++i) {
            const GsThing& p = gs.pickups[i];
            if (!IsGold(p.kind) || !p.onScreen || !reach(p.x) || Blacklisted(a, p.x, p.y, now) || InAnyDoorZone(gs, p.x, p.y, lead)) continue;
            if (lead && fabsf(p.x - lead->x) > 400) continue;
            if (lead && (p.x - lead->x) * (me->x - lead->x) < 0 && fabsf(p.x - lead->x) > 80) continue;
            float d = fabsf(p.x - me->x) + 2 * fabsf(p.y - me->y);
            bool nearestBot = true;
            for (int k = 0; k < 4; ++k) {
                const GsPlayer& q = gs.players[k];
                if (!q.present || !q.alive || !isBot[k] || &q == me) continue;
                float dq = fabsf(p.x - q.x) + 2 * fabsf(p.y - q.y);
                if (dq < d || (dq == d && q.num < me->num)) nearestBot = false;
            }
            if (nearestBot && d < gd) { gd = d; gold = &p; }
        }
        if (now < a.brkLootUntil) {
            for (int i = 0; i < gs.pickupCount; ++i) {
                const GsThing& p = gs.pickups[i];
                if (!p.onScreen || !reach(p.x)) continue;
                if (fabsf(p.x - a.brkX) > 80 || fabsf(p.y - a.brkY) > 50) continue;
                float d = fabsf(p.x - me->x) + 2 * fabsf(p.y - me->y);
                if (d < gd) { gd = d; gold = &p; }
            }
        }
    }

    // ---- blacksmith weapon wall: one bot at a time; each bot picks (weighted random) a weapon its level allows
    // that isn't a downgrade and that no other bot holds or has picked. One choice per bot per visit.
    const GsRackItem* rack = nullptr; float rackScore = 0;
    if (!gs.rack.present) { a.rackDone = false; a.rackPick = 0; a.rackNoneLogged = false; memset(a.rackTried, 0, sizeof(a.rackTried)); }
    if (a.rackPressAt && me->weapon != a.rackWeaponBefore) {   // the X took a weapon: that's this visit's choice
        if (me->weapon == a.rackId) LogDiag("ai: P%d took weapon %d from the wall (was %d)", pn, a.rackId, a.rackWeaponBefore);
        else LogDiag("ai: P%d took weapon %d from the wall (aimed at %d; was %d); keeping it", pn, me->weapon, a.rackId, a.rackWeaponBefore);
        if (me->weapon >= 0 && me->weapon <= 86) a.rackTried[me->weapon] = true;
        a.rackPressAt = 0; a.rackDone = true; a.rackPick = 0;
    }
    if (gs.rack.present && gs.enemiesOnScreen == 0 && !a.rackDone && g_Ini.weaponPickup) {
        int curLvl; const float cur = Score(me->weapon, curLvl); const int curNet = NetStats(me->weapon);
        bool taken[87] = {};                          // held by another bot, or another bot's pick
        for (int i = 0; i < 4; ++i)
            if (isBot[i] && &gs.players[i] != me && gs.players[i].present && gs.players[i].weapon >= 0 && gs.players[i].weapon <= 86) taken[gs.players[i].weapon] = true;
        for (int o = 0; o < kBotSlotCount; ++o)
            if (o != slot && g_ai[o].rackPick >= 2 && g_ai[o].rackPick <= 86 && now - g_activeAt[o] < 1000) taken[g_ai[o].rackPick] = true;
        // v0.7.0: the wall stays selectable for everyone, so no wait. Each bot takes a DIFFERENT weapon from the
        // other bots and, if possible, from the human players. Better-or-equal weapons first; if none, the best
        // distinct one the level allows (fixes maxed-stat bots never taking a weapon from the frog).
        bool humanWep[87] = {};
        for (int i = 0; i < 4; ++i)
            if (!isBot[i] && gs.players[i].present && gs.players[i].weapon >= 2 && gs.players[i].weapon <= 86) humanWep[gs.players[i].weapon] = true;
        auto base = [&](const GsRackItem& it, int& lvl, float& sc) {
            if (it.locked || it.id < 2 || it.id > 86 || a.rackTried[it.id] || it.id == me->weapon || taken[it.id]) return false;
            sc = Score(it.id, lvl);
            return lvl > 0 && me->level >= lvl;
        };
        bool dupHeld = false;   // another bot already holds this bot's weapon
        for (int i = 0; i < 4; ++i)
            if (isBot[i] && &gs.players[i] != me && gs.players[i].present && gs.players[i].weapon == me->weapon && me->weapon >= 2) dupHeld = true;
        int relaxed = dupHeld ? -1 : 0;   // -1 unknown, 0 strict (no downgrade), 1 any distinct, 2 any distinct incl. the humans' weapons
                                          // downgrades only to stop two bots holding the same weapon
        auto eligible = [&](const GsRackItem& it, int& lvl, float& sc) {
            if (!base(it, lvl, sc)) return false;
            if (relaxed < 0) {
                relaxed = 2;
                for (int pass = 0; pass < 3 && relaxed == 2; ++pass) {
                    for (int i = 0; i < gs.rack.n; ++i) { int l2; float s2; const GsRackItem& c = gs.rack.items[i];
                        if (!base(c, l2, s2)) continue;
                        if (pass == 0 && s2 >= cur && NetStats(c.id) >= curNet && !humanWep[c.id]) { relaxed = 0; break; }
                        if (pass == 1 && !humanWep[c.id]) { relaxed = 1; break; }
                    }
                }
            }
            if (relaxed == 0) return sc >= cur && NetStats(it.id) >= curNet && !humanWep[it.id];
            if (relaxed == 1) return !humanWep[it.id];
            return true;
        };
        bool mayGo = g_racker < 0 || g_racker >= kBotSlotCount || g_racker == slot || now - g_activeAt[g_racker] > 1000;
        if (mayGo) {
            if (a.rackPick) {                         // keep this visit's pick while it stays valid
                for (int i = 0; i < gs.rack.n; ++i) { int lvl; float sc;
                    if (gs.rack.items[i].id == a.rackPick && eligible(gs.rack.items[i], lvl, sc)) { rack = &gs.rack.items[i]; rackScore = sc; } }
                if (!rack) a.rackPick = 0;
            }
            if (!rack) {
                char list[512]; int len = 0, nCand = 0; int weights[kGsMaxRack]; int idx[kGsMaxRack]; int total = 0;
                for (int i = 0; i < gs.rack.n; ++i) { int lvl; float sc;
                    if (!eligible(gs.rack.items[i], lvl, sc)) continue;
                    float dw = sc - cur; if (dw > 8) dw = 8; if (dw < -3) dw = -3;   // v0.7.0: never negative (relaxed picks can be downgrades)
                    int w = 4 + (int)dw;                                          // better weapons a bit likelier
                    idx[nCand] = i; weights[nCand] = w; total += w; ++nCand;
                    if (len < (int)sizeof(list) - 24) len += snprintf(list + len, sizeof(list) - len, " %d(lvl %d, score %.0f)", gs.rack.items[i].id, lvl, sc);
                }
                if (nCand) {
                    int r = (int)(Rand(a) % (unsigned)total), k = 0;
                    while (r >= weights[k]) r -= weights[k++];
                    rack = &gs.rack.items[idx[k]]; int lvl; rackScore = Score(rack->id, lvl);
                    a.rackPick = rack->id; a.rackNoneLogged = false;
                    LogDiag("ai: P%d weapon wall: holding %d (score %.0f, lvl %d) | %d choices:%s | picked %d", pn, me->weapon, cur, me->level, nCand, list, rack->id);
                } else if (!a.rackNoneLogged) {
                    a.rackNoneLogged = true;
                    LogDiag("ai: P%d weapon wall: keeping weapon %d (no other weapon for lvl %d that isn't a downgrade or taken by another bot)", pn, me->weapon, me->level);
                }
            }
        }
        if (rack) g_racker = slot;
        else if (g_racker == slot) g_racker = -1;
    } else if (g_racker == slot) { g_racker = -1; a.rackPick = 0; }

    // ---- shops: buy with X only with the bot's own gold >= price; potions to 2 (to 5 when hurt), bombs to 3, a weapon only
    // if it's stronger and the bot's level allows it. One bot per counter, never while P1 is at or near it.
    const GsStore* shop = nullptr;
    if (a.shopSeq != gs.entrySeq) { a.shopSeq = gs.entrySeq; memset(a.shopDone, 0, sizeof(a.shopDone)); }
    if (gs.storeCount > 0 && gs.enemiesOnScreen == 0) {
        int curLvl; const float cur = Score(me->weapon, curLvl);
        float bd = 1e9f;
        for (int i = 0; i < gs.storeCount; ++i) {
            const GsStore& s = gs.stores[i];
            // v0.7.3-test5: why a bot isn't buying the sandwich is logged (essential log, once per 10 s per bot while P1 is in the shop)
            auto SandWhy = [&](const char* why) {
                if (s.item != 11 || now - a.sandWhyAt < 10000) return;
                if (!human || !human->present || fabsf(human->x - (s.x + s.w / 2)) > 650) return;
                a.sandWhyAt = now;
                Log("bots: P%d isn't buying the sandwich at shop %d (price %d, own gold %d, potions %d, hp %d%%): %s", pn, s.num, s.gold, me->gold, me->potions, (int)(HpRatio(*me) * 100), why);
            };
            if (s.num > 0 && s.num <= kGsMaxStores && a.shopDone[s.num] && s.item == 11) SandWhy("already tried this shop on this visit");
            if (s.item == 11 && s.gold <= 0) SandWhy("price unreadable (0)");
            else if (s.item == 11 && me->gold < s.gold) SandWhy("not enough gold");
            if (s.num <= 0 || s.num > kGsMaxStores || a.shopDone[s.num] || s.gold <= 0 || me->gold < s.gold) continue;
            if (s.locked && s.locked != me->num) { SandWhy("someone else is at the counter"); continue; }                         // someone else is at the counter
            float cx = s.x + s.w / 2, cy = s.y + 15;
            if (!reach(cx)) { SandWhy("can't reach the counter"); continue; }
            if (human && human->present && fabsf(human->x - cx) < s.w / 2 + 100 && fabsf(human->y - cy) < 90) { SandWhy("P1 is standing at the counter"); continue; }   // never block P1
            bool taken = false;
            for (int o = 0; o < kBotSlotCount; ++o) if (o != slot && g_shopClaim[o] == s.num && now - g_activeAt[o] < 1000) taken = true;
            if (taken) { SandWhy("another bot is already going to this counter"); continue; }
            bool want = false;
            // v0.6.3: keep 2 potions on hand (more only when hurt, max 5) and up to 3 bombs (game max 9); only while P1 is
            // in the shop area (so the bots leave with P1)
            if (!human || !human->present || fabsf(human->x - cx) > 650) continue;
            if (s.item == 9) {   // v0.7.0: buy up to ini max_potions (default 5) when affordable...
                int cap = g_Ini.maxPotions;
                want = me->potions < cap;
                if (want) {      // ...but keep enough gold for a sandwich if a sandwich (beefy ripoff) door is ahead
                    bool doorAhead = false;
                    for (int k = 0; k < gs.ripoffCount; ++k) if (gs.ripoffs[k].ready) doorAhead = true;
                    bool held = false;
                    for (int k = 0; k < 4; ++k) if (gs.players[k].present && gs.players[k].beefies > 0) held = true;
                    int sandPrice = 0;
                    for (int k = 0; k < gs.storeCount; ++k) if (gs.stores[k].item == 11 && gs.stores[k].gold > 0) sandPrice = gs.stores[k].gold;
                    if (doorAhead && !held && sandPrice > 0 && me->gold - s.gold < sandPrice) {
                        want = false;
                        if (now - a.potReserveLogAt > 8000) { a.potReserveLogAt = now; LogDiag("ai: P%d keeps %d gold for a sandwich (sandwich door ahead)", pn, sandPrice); }
                    }
                }
            }
            else if (s.item == 8) want = me->bombs < 3;
            else if (s.item == 11) {   // sandwich (store.item 11, player.beefies; B + equippeditem 11 -> f_GoBeefy)
                // v0.7.3-test5: same rule as bombs: a bot buys one whenever the shop offers it and it holds fewer than the cap (own gold >=
                // price is checked above; one purchase per shop per visit, like bombs). The old rule (one for the whole party, only
                // when nobody held one, only the lowest-numbered bot with potions >= 2) never fired once sandwiches were being saved.
                const int kSandwichCap = 3;
                want = me->beefies < kSandwichCap;
                if (!want) { char w[64]; wsprintfA(w, "already holds %d (cap %d)", me->beefies, kSandwichCap); SandWhy(w); }
            }
            else if (ShopWeapon(s.item)) { int lvl; float sc = Score(s.item, lvl); want = lvl > 0 && me->level >= lvl && sc > cur && NetStats(s.item) >= NetStats(me->weapon); }
            if (!want) continue;
            float d = fabsf(cx - me->x) + 2 * fabsf(cy - me->y);
            if (d < bd) { bd = d; shop = &s; }
        }
    }
    g_shopClaim[slot] = shop ? shop->num : 0;

    // ---- decide
    int mode;
    float tx = me->x, ty = me->y;
    bool dodging = false;
    bool leashBroken = lead && (fabsf(lead->x - me->x) > 450 || !onScr(me->x));
    if (down) { mode = kRevive; tx = down->x + (me->x < down->x ? -22.f : 22.f); ty = down->y; }
    else if (leashBroken && !(foe && foeD < 90.f * 90.f)) { mode = kRegroup; tx = lead->x; ty = lead->y; }
    else if (food) { mode = kFood; tx = food->x; ty = food->y; }
    else if (brk && (brk->kind == 7 || brk->kind == 1 || brk->kind == 8)
             && !(foe && fabsf(foe->x - me->x) < (brk->kind == 8 && !foe->boss ? 90 : 160) && fabsf(foe->y - me->y) < (brk->kind == 8 ? 40 : 70))
             && !(brk->kind == 8 && foe && foe->boss && fabsf(foe->x - me->x) < 60 && fabsf(foe->y - me->y) < 30)) {
        mode = kBreak;
        if (brk->kind == 8) a.crystalGoalAt = now;
        { Aim m = AimAt(*brk, true);
          // Stand on the open side (toward P1 / screen centre) so a back-wall corner crate isn't
          // approached from inside the wall, and walk all the way to its depth (top edge).
          float side = me->x < m.cx ? -1.f : 1.f;
          if (lead) side = lead->x >= m.cx ? 1.f : -1.f;
          else if (gs.edgesKnown) side = (gs.edgeL + gs.edgeR) * 0.5f >= m.cx ? 1.f : -1.f;
          tx = m.cx + side * (m.hw + 35.f); ty = brk->y; }
        if (fabsf(brk->x - a.brkX) > 15 || fabsf(brk->y - a.brkY) > 15) { a.brkX = brk->x; a.brkY = brk->y; a.brkSince = now;
            if (kBreak == a.mode) LogDiag("ai: P%d -> next %s at (%d,%d)", pn, brk->kind == 1 ? "crate" : brk->kind == 8 ? "purple crystal" : "statue", (int)brk->x, (int)brk->y);
            if (brk->kind == 8 && now - a.crystalLogAt > 6000) { a.crystalLogAt = now; Log("ai: P%d goes to break the purple crystal at (%d,%d)", pn, (int)brk->x, (int)brk->y); } }
    }
    else if (gold && now < a.brkLootUntil && !(foe && fabsf(foe->x - me->x) < 160 && fabsf(foe->y - me->y) < 70)) {
        mode = kGold; tx = gold->x; ty = gold->y;
    }
    else if (foe) {
        mode = kFight;
        Aim m = AimAt(*foe, false);
        float side = me->x < m.cx ? -1.f : 1.f;
        // big bosses: track speed; stand on the side it faces (the head/front) unless it's charging that way
        if (foe->boss) {
            if (a.trkAt && now > a.trkAt + 80) { float vx = (foe->x - a.trkX) * 1000.f / (float)(now - a.trkAt); a.trkVx = a.trkVx * 0.5f + vx * 0.5f; a.trkX = foe->x; a.trkAt = now; }
            else if (!a.trkAt || now - a.trkAt > 1500) { a.trkX = foe->x; a.trkAt = now; a.trkVx = 0; }
            bool charging = fabsf(a.trkVx) > 150.f;
            if (!charging && foe->facing) side = (float)foe->facing;
            // v0.6.7 War Machine (LEVEL11): its cannons and front face forward; stand behind it and hit the rear
            if (!charging && foe->facing && gs.level == 11) side = (float)-foe->facing;
            bool ahead = charging && (me->x - foe->x) * a.trkVx > 0 && fabsf(me->x - foe->x) < 380.f;
            bool inLane = me->y > m.yLo - 25 && me->y < m.yHi + 25;
            if (ahead && inLane) {                       // get out of its path in depth
                dodging = true;
                float mid = (m.yLo + m.yHi) / 2;
                tx = me->x; ty = me->y < mid ? m.yLo - 45 : m.yHi + 45;
                if (now - a.dodgeLogAt > 2000) { a.dodgeLogAt = now; LogDiag("ai: P%d dodging the boss's charge (moving %s at %d px/s)", pn, Dir(a.trkVx), (int)fabsf(a.trkVx)); }
            }
        } else a.trkAt = 0;
        if (!dodging) {
            float off = m.hw + 38.f; if (off < 55.f) off = 55.f;
            if (a.throwUntil > now && !foe->boss) off = 18.f;              // stepping in close for a throw
            tx = m.cx + side * off;
            if (tx < scrL || tx > scrR) { side = -side; tx = m.cx + side * off; }   // that side is past the edge: use the other
            ty = m.band ? BandY(m, me->y) : foe->y;
        }
    }
    else if (wep) { mode = kWeapon; tx = wep->x; ty = wep->y; }
    else if (bowPk) { mode = kBow; tx = bowPk->x; ty = bowPk->y; }
    else if (rack) { mode = kRack; tx = rack->x; ty = gs.rack.counterY - 30.f; }
    else if (shop) { mode = kShop; tx = shop->x + shop->w / 2; ty = shop->y + 15; }
    else if (gate) {
        mode = kGate;
        Aim m = AimAt(*gate, true);
        int rank = 0, n = 0;                             // spread the bots along the gate's depth
        for (int k = 0; k < kBotSlotCount; ++k) if (g_BotConfig.slot[k].enabled) { if (k == slot) rank = n; ++n; }
        if (n < 1) n = 1;
        float yk = m.band ? m.yLo + (rank + 0.5f) * (m.yHi - m.yLo) / n : gate->y + (rank - (n - 1) / 2.f) * 12.f;
        float gx = AimX(m, yk);
        float side = lead ? (lead->x < gx ? -1.f : 1.f) : (me->x < gx ? -1.f : 1.f);
        if (gate->kind == 5 || gate->kind == 6) side = (rank % 2) ? 1.f : -1.f;   // chests: bots on both sides
        tx = gx + side * (m.hw + 38.f); ty = yk;
    }
    else if (brk) {
        mode = kBreak;
        if (brk->kind == 2) { tx = brk->x + (me->x < brk->x ? -30.f : 30.f); ty = brk->y; }   // grass: the swing must overlap x-w..x+w, |dy| < 20
        else { Aim m = AimAt(*brk, true); float side = me->x < m.cx ? -1.f : 1.f; tx = m.cx + side * (m.hw + 35.f);
               ty = m.band ? BandY(m, brk->y) : brk->y; }
        if (fabsf(brk->x - a.brkX) > 15 || fabsf(brk->y - a.brkY) > 15) { a.brkX = brk->x; a.brkY = brk->y; a.brkSince = now;
            if (kBreak == a.mode) LogDiag("ai: P%d -> next %s at (%d,%d)", pn, brk->kind == 2 ? "grass" : "breakable", (int)brk->x, (int)brk->y); }
    }
    else if (gold) { mode = kGold; tx = gold->x; ty = gold->y; }
    else if (dummy) {
        mode = kDummy;
        Aim m = AimAt(*dummy, true); float side = me->x < m.cx ? -1.f : 1.f;
        tx = m.cx + side * (m.hw + 38.f); ty = m.band ? BandY(m, dummy->y) : dummy->y;
    }
    else if (lead) {
        mode = kFollow;
        // follow spots around P1, independent of which way P1 faces; each bot claims the nearest free one
        if (!g_fs.on || g_fs.seq != gs.entrySeq || fabsf(lead->x - g_fs.ax) > 40 || fabsf(lead->y - g_fs.ay) > 40) {
            g_fs.on = true; g_fs.seq = gs.entrySeq; g_fs.ax = lead->x; g_fs.ay = lead->y;
        }
        const GsDoor* nd = NearDoor(gs, lead->x, lead->y, 350);
        int in = nd ? DoorInterior(gs, *nd) : 0;
        bool doorSide = nd && !LeaderAtDoor(gs, *nd, lead) && in != 0;
        bool valid[8]; float sx[8], sy[8];
        for (int k = 0; k < 8; ++k) {
            sx[k] = g_fs.ax + kSlotOff[k][0]; sy[k] = g_fs.ay + kSlotOff[k][1];
            valid[k] = sx[k] >= scrL && sx[k] <= scrR && !InAnyDoorZone(gs, sx[k], sy[k], lead) && (!doorSide || (sx[k] - lead->x) * in > 20);
            if (valid[k] && TableAhead(gs, lead->x, lead->y, sx[k], sy[k]) && lead->ground != 1000) valid[k] = false;   // across a table from P1
        }
        auto freeFor = [&](int k) { int o = g_fs.owner[k]; return o < 0 || o == slot || now - g_fs.ownAt[k] > 600; };
        int best = -1; float bd = 1e9f;
        for (int k = 0; k < 8; ++k) {
            if (!valid[k] || !freeFor(k)) continue;
            float d = fabsf(sx[k] - me->x) + 2 * fabsf(sy[k] - me->y) + (k >= 6 ? 70.f : 0.f);   // the far spots last
            if (d < bd) { bd = d; best = k; }
        }
        int cur = a.followSlot;
        bool curOk = cur >= 0 && valid[cur] && freeFor(cur);
        int pick = cur;
        if (!curOk) pick = best;
        else if (best >= 0 && best != cur) {
            float dc = fabsf(sx[cur] - me->x) + 2 * fabsf(sy[cur] - me->y);
            if (bd + 60.f < dc) { if (!a.betterSince) a.betterSince = now; if (now - a.betterSince >= 500) pick = best; }
            else a.betterSince = 0;
        } else a.betterSince = 0;
        if (pick != cur) {
            if (cur >= 0 && g_fs.owner[cur] == slot) g_fs.owner[cur] = -1;
            a.followSlot = pick; a.betterSince = 0;
            if (pick >= 0) LogDiag("ai: P%d takes follow slot %d (%d,%d)", pn, pick, (int)sx[pick], (int)sy[pick]);
        }
        if (a.followSlot >= 0) { g_fs.owner[a.followSlot] = slot; g_fs.ownAt[a.followSlot] = now; tx = sx[a.followSlot]; ty = sy[a.followSlot]; }
        else { tx = me->x; ty = me->y; }               // nowhere valid: stay put
    } else mode = kIdle;
    if (mode != kFollow) ReleaseSlot(slot, a);
    a.reviveTarget = mode == kRevive ? reviveIdx : -1;

    // ---- grass/breakable/dummy claim bookkeeping (one bot per target)
    const GsThing* claimT = mode == kBreak ? brk : (mode == kDummy ? dummy : nullptr);
    if (claimT) {
        const char* what = claimT->kind == 2 ? "grass" : (claimT->kind == 4 ? "dummy" : (claimT->kind == 7 ? "statue" : (claimT->kind == 1 ? "crate" : "breakable")));
        bool same = g_claimOn[slot] && fabsf(g_claimX[slot] - claimT->x) < 12 && fabsf(g_claimY[slot] - claimT->y) < 12;
        if (mode == kBreak && brkSteal >= 0 && g_claimOn[brkSteal]) {
            LogDiag("ai: P%d takes over the %s at (%d,%d) from P%d (%d px vs %d px away)", pn, what,
                (int)claimT->x, (int)claimT->y, brkSteal + 2, (int)brkRawD, (int)g_claimD[brkSteal]);
            g_claimOn[brkSteal] = false;
        } else if (!same) LogDiag("ai: P%d claims the %s at (%d,%d)", pn, what, (int)claimT->x, (int)claimT->y);
        g_claimOn[slot] = true; g_claimX[slot] = claimT->x; g_claimY[slot] = claimT->y;
        g_claimD[slot] = mode == kBreak ? brkRawD : fabsf(claimT->x - me->x);
    } else if (g_claimOn[slot]) {
        bool gone = true;
        for (int i = 0; i < gs.breakableCount; ++i) { const GsThing& b = gs.breakables[i];
            if (b.health > 0 && fabsf(g_claimX[slot] - b.x) < 12 && fabsf(g_claimY[slot] - b.y) < 12) { gone = false; break; } }
        LogDiag("ai: P%d releases the claim at (%d,%d) (%s)", pn, (int)g_claimX[slot], (int)g_claimY[slot], gone ? "cut/broken or gone" : kModeNames[mode]);
        g_claimOn[slot] = false;
    }
    if (mode != kShop) { a.buying = false; a.shopPressAt = 0; }
    if (!dodging) { if (tx < scrL) tx = scrL; if (tx > scrR) tx = scrR; }
    a.tgtX = tx; a.tgtY = ty; a.tgtKind = foe ? (foe->boss || foe->beefy ? 2 : 1) : 0;   // v0.6.2: read by the sprint layer

    if (mode != a.mode) {
        if (mode == kBreak) { a.brkSince = now; if (brk && (brk->kind == 7 || brk->kind == 1)) a.brkLootUntil = now + 2500; }
        if (mode == kDummy) { a.dumX = dummy->x; a.dumY = dummy->y; a.dummyHits = 0; a.dummyHitsWant = 3 + (int)(Rand(a) % 4); }
        if (mode == kShop) { a.shopNum = shop->num; a.shopTries = 0; a.shopArriveAt = 0; a.shopPressAt = 0; }
        a.mode = mode; a.modeSince = now; a.stuckJumps = 0; a.progAt = now; a.progX = me->x; a.progY = me->y; a.pickTries = 0;
        if (now - a.modeLogAt > 400) {
            a.modeLogAt = now;
            if (mode == kFight) LogDiag("ai: P%d -> fight enemy at (%d,%d) hp %d, %d px away%s (hit box x %d +-%d%s)", pn, (int)foe->x, (int)foe->y, (int)foe->health,
                                    (int)sqrtf(foeD), foe->boss ? " [boss]" : "", (int)AimAt(*foe, false).cx, (int)AimAt(*foe, false).hw, AimAt(*foe, false).band ? ", depth band" : "");
            else if (mode == kWeapon) LogDiag("ai: P%d -> weapon %d at (%d,%d) (score %.0f beats current %d)", pn, wep->weaponType, (int)wep->x, (int)wep->y, wepScore, me->weapon);
            else if (mode == kBreak) LogDiag("ai: P%d -> %s at (%d,%d)", pn, brk->kind == 2 ? "grass" : (brk->kind == 7 ? "statue" : (brk->kind == 1 ? "crate" : "breakable")), (int)brk->x, (int)brk->y);
            else if (mode == kRack) LogDiag("ai: P%d -> weapon wall: weapon %d (score %.0f, current weapon %d, lvl %d)", pn, rack->id, rackScore, me->weapon, me->level);
            else if (mode == kGold) LogDiag("ai: P%d -> gold (type %d) at (%d,%d)", pn, gold->kind, (int)gold->x, (int)gold->y);
            else if (mode == kRevive) LogDiag("ai: P%d -> revive P%d at (%d,%d) (nearest free bot; one bot per body)", pn, down->num, (int)down->x, (int)down->y);
            else if (mode == kGate && gate->kind == 5) LogDiag("ai: P%d -> boss chest at (%d,%d) hp %d", pn, (int)gate->x, (int)gate->y, (int)gate->health);
            else if (mode == kGate && gate->kind == 6) LogDiag("ai: P%d -> small chest at (%d,%d) hp %d", pn, (int)gate->x, (int)gate->y, (int)gate->health);
            else if (mode == kGate) LogDiag("ai: P%d -> gate at (%d,%d) hp %d", pn, (int)gate->x, (int)gate->y, (int)gate->health);
            else if (mode == kDummy) LogDiag("ai: P%d goes to hit the dummy at (%d,%d) (%d hits, then rejoins)", pn, (int)dummy->x, (int)dummy->y, a.dummyHitsWant);
            else if (mode == kBow) LogDiag("ai: P%d -> bow pickup at (%d,%d) (no bow yet; claimed)", pn, (int)bowPk->x, (int)bowPk->y);
            else if (mode == kShop) LogDiag("ai: P%d -> shop %d: item %d for %d gold (has %d gold, hp %d%%, weapon %d)", pn, shop->num, shop->item, shop->gold, me->gold, (int)(HpRatio(*me) * 100), me->weapon);
            else LogDiag("ai: P%d -> %s", pn, kModeNames[mode]);
        }
    }
    if (now - a.logAt > 2000) {
        a.logAt = now;
        LogDiag("ai: P%d %s | me (%d,%d) h %d hp %d/%d mp %d/%d lvl %d weapon %d gold %d item %d | leader %s (%d,%d) | enemies %d on screen, nearest %d px | breakables %d on screen (grass %d/%d) | goal (%d,%d) | edges %d..%d%s",
            pn, kModeNames[mode], (int)me->x, (int)me->y, (int)me->bodyY, (int)me->health, (int)me->healthMax, (int)me->magic,
            (int)me->magicMax, me->level, me->weapon, me->gold, me->equipped, lead ? "found" : "none", lead ? (int)lead->x : 0, lead ? (int)lead->y : 0,
            gs.enemiesOnScreen, foe ? (int)sqrtf(foeD) : -1, gs.breakablesOnScreen, gs.grassOnScreen, gs.grassCount, (int)tx, (int)ty,
            (int)scrL, (int)scrR, g_claimOn[slot] ? " | claim" : "");
    }

    const float dx = tx - me->x, dy = ty - me->y;
    const SHORT sx = dx > 0 ? 32000 : -32000;
    auto tap = [&](const Step* s, int n, int kind = kQOther) { Queue(a, s, n, now, kind); Running(a, now, out); return out; };
    auto turnTo = [&](int want) -> bool { return me->facing != 0 && me->facing != want; };
    const bool magicReady = me->magic >= 25 && now >= a.nextCast && now - g_lastCastAt >= 800;
    // v0.6.2 (22.g): cast more only when this bot's magic hits harder than its weapon (magic_pow > punch_pow_low);
    // otherwise (or when either is unknown) the v0.6.0 magic rules stay exactly as they were.
    const bool magicFav = me->magicPow > 0 && me->punchPow > 0 && me->magicPow > me->punchPow;
    if (magicFav != a.magicFavLogged) { a.magicFavLogged = magicFav;
        LogDiag("ai: P%d magic %s (magic power %d vs weapon hit %d)", pn, magicFav ? "beats its weapon: casting more often" : "doesn't beat its weapon: normal casting", me->magicPow, me->punchPow); }
    auto noteCast = [&](DWORD lo, DWORD hi) { if (magicFav) { lo = lo * 6 / 10; hi = hi * 6 / 10; } g_lastCastAt = now; a.nextCast = now + lo + Rand(a) % (hi - lo + 1); };

    // ---- act at the goal
    if (mode == kRevive) {
        float rx = down->x - me->x, ry = down->y - me->y;
        if (fabsf(rx) < 40 && fabsf(ry) < 12 && me->bodyY > -3 && !me->jumping) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            if (now - a.reviveTapLogAt > 2000) { a.reviveTapLogAt = now; Log("ai: P%d reviving P%d (tapping Y over the body)", pn, down->num); }
            Step s[] = { { kPadY, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 120 } };
            return tap(s, 2, kQRevive);
        }
    } else if (mode == kFight && !dodging) {
        Aim m = AimAt(*foe, false);
        float ex = m.cx - me->x;
        bool inBand = m.band ? (me->y >= m.yLo && me->y <= m.yHi) : fabsf(foe->y - me->y) < 16;
        bool inReach = fabsf(ex) <= m.hw + 60 && inBand;
        int want = fabsf(ex) < 4 ? (foe->x > me->x ? 1 : -1) : (ex > 0 ? 1 : -1);
        bool facingOk = me->facing == want || me->facing == 0;
        int cone = 0, lined = 0;
        for (int i = 0; i < gs.enemyCount; ++i) {
            const GsThing& e = gs.enemies[i];
            if (!e.onScreen || e.health <= 0) continue;
            float qx = e.x - me->x, qy = e.y - me->y;
            if (qx * want >= 0 && qx * want < 220 && fabsf(qy) < 30) ++cone;
            if (qx * want > 0 && qx * want < 450 && fabsf(qy) < 18) ++lined;
        }
        int cluster = cone > near120 ? cone : near120;
        if (now > a.cycleResetAt) { a.cycleTries = 0; a.cycleResetAt = now + 20000; }
        if (inReach) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            if (turnTo(want)) { Step s[] = { { 0, 0, 0, (SHORT)(want * 32000), 0, 70 } }; return tap(s, 1); }
            // v0.7.3-test3 beefy (sandwich): stay on the enemy and spam X punches - no magic, throws, bow or jump attacks
            if (me->beefy) {
                if (now - a.beefyLogAt > 5000) { a.beefyLogAt = now; LogDiag("ai: P%d is beefy: punching (X) at close range", pn); }
                Step s[] = { { kPadX, 0, 0, 0, 0, 70 }, { 0, 0, 0, 0, 0, 90 }, { kPadX, 0, 0, 0, 0, 70 }, { 0, 0, 0, 0, 0, 90 },
                             { kPadX, 0, 0, 0, 0, 70 }, { 0, 0, 0, 0, 0, 120 } };
                return tap(s, 6);
            }
            // v0.7.3-test3 air juggle combos (ini air_combos = 1): by the enemy's weight class; not vs bosses
            // v0.8.0-test1: also in the arena and against players (the user); bosses and Stove Face stay excluded
            // v0.8.0-test3: the human starts light / arena juggles from further out (jumps in from ~90 px, depth up to ~30 px, steering
            // in the air), so those may start a little wider; the other classes keep the close start
            const int clsPre = (g_Ini.airCombos && !foe->boss) ? EnemyWeightClass(*foe) : kWtUnjuggleable;
            const bool wideStart = clsPre == kWtLight || foe->player;
            if (g_Ini.airCombos && now >= a.comboNext && !foe->boss
                && me->bodyY > -3 && !me->jumping && facingOk && fabsf(foe->y - me->y) < (wideStart ? 30.f : 20.f) && fabsf(ex) < m.hw + (wideStart ? 70.f : 45.f)) {
                int cls = clsPre;
                // v0.8.0-test1: arena mobs (weight 1-3 by arena level) are light-medium: the light juggle, kept lower
                const bool arenaLow = gs.arenaBattle && !foe->player && cls == kWtMedium && foe->weight >= 1 && foe->weight <= 3 && foe->weightPlus < 1;
                if (arenaLow) cls = kWtLight;
                if (cls != kWtUnjuggleable && Chance(a, foe->player ? 85 : 72)) {   // v0.8.0-test2: was 55 (the 0.8.0-test1 log showed ~4 juggles a minute)
                    // v0.8.0-test1: heavy opens with the A A top spin once it's unlocked (or from level 2)
                    AirComboStart(a.combo, cls, want, now, me->airSpin == 1 || me->level >= 2, arenaLow, foe->player);
                    if (a.combo.on) {
                        a.qn = 0; a.comboFoeX = foe->x; a.comboFoeY = foe->y; a.comboFoeId = foe->id; a.comboPlayer = foe->player;
                        // v0.8.0-test1 weight log: once per enemy instance (and at most every 1.5 s per bot)
                        a.juggleLogged = false;
                        bool seen = false;
                        for (int k = 0; k < 16; ++k) if (foe->id && a.juggleIds[k] == foe->id) seen = true;
                        if (foe->player) seen = now - a.juggleLogAt < 8000;   // a player has one id: log it every 8 s instead
                        if (!seen && now - a.juggleLogAt > 1500) {
                            a.juggleLogAt = now; a.juggleLogged = true;
                            a.juggleIds[a.juggleIdN++ & 15] = foe->id;
                            Log("bots: juggle P%d eType=%d weight=%g weightplus=%g beefy=%d class=%s%s level=%d char=%d%s", pn, foe->eType,
                                (double)foe->weight, (double)foe->weightPlus, foe->beefy ? 1 : 0, WeightClassName(cls), arenaLow ? "(arena-low)" : "",
                                (int)me->level, me->charId, foe->player ? " target=player" : "");
                        }
                        if (now - a.comboLogAt > 4000) { a.comboLogAt = now; LogDiag("ai: P%d %s air combo on enemy type %d (weight %d)", pn, WeightClassName(cls), foe->eType, (int)foe->weight); }
                        if (AirComboStep(a.combo, false, me->punching, foe->x - me->x, foe->y - me->y, true, now, out, foe->bodyY, me->bodyY)) return out;
                    }
                } else { a.comboNext = now + 400; ++a.jrefuse[6]; JuggleNoteRefusal(a, *foe, cls, 6, ex, foe->y - me->y); }
            } else if (g_Ini.airCombos) {
                // v0.8.1: why a juggle didn't start (counted here, summarised by JuggleRefusalLog at most every 30 s)
                int why = foe->boss ? 0 : (clsPre == kWtUnjuggleable ? 1 : (now < a.comboNext ? 2 : ((me->bodyY <= -3 || me->jumping) ? 3 : (!facingOk ? 4 : 5))));
                ++a.jrefuse[why];
                JuggleNoteRefusal(a, *foe, clsPre, why, ex, foe->y - me->y);
            }
            JuggleRefusalLog(a, pn, now);
            // magic: more often, cluster-aware, per-bot cooldown, staggered across bots
            if (magicReady && now >= a.magicRollAt) {
                a.magicRollAt = now + 1000;
                bool go = false; DWORD lo = 0, hi = 0;
                if (cluster >= 3 && Chance(a, IniPct(true))) { go = true; lo = 3000; hi = 3600; }
                else if (cluster == 2 && Chance(a, IniPct(magicFav ? 60 : 35))) { go = true; lo = 4000; hi = 6000; }
                else if (cluster <= 1 && me->magicMax > 0 && me->magic >= me->magicMax * (magicFav ? 0.35f : 0.5f) && Chance(a, IniPct(magicFav ? 25 : 8))) { go = true; lo = 8000; hi = 10000; }
                if (go) {
                    noteCast(lo, hi);
                    LogDiag("ai: P%d magic splash (%d enemies bunched, mp %d; next cast in %d s)", pn, cluster, (int)me->magic, (int)((a.nextCast - now) / 1000));
                    Step s[] = { { 0, 0, 255, 0, 0, 120 }, { kPadY, 0, 255, 0, 0, 150 }, { 0, 0, 0, 0, 0, 400 } };
                    return tap(s, 3);
                }
            }
            // throws: occasionally, on a standing grabbable non-boss enemy right next to us
            if (!foe->boss && foe->grab && !foe->beefy && now >= a.nextThrow && a.throwUntil <= now) {
                if (Chance(a, 25)) { a.throwUntil = now + 1500; a.nextThrow = now + 5000 + Rand(a) % 3000; }
                else a.nextThrow = now + 1500;
            }
            if (a.throwUntil > now) {
                float fx = foe->x - me->x;
                if (fabsf(fx) < 28 && fabsf(foe->y - me->y) < 16 && !foe->onground && me->bodyY > -3) {
                    a.throwUntil = 0;
                    int dir;
                    if (gs.parade && gs.paradeTroll) dir = gs.paradeTrollX >= me->x ? 1 : -1;
                    else dir = Chance(a, 50) ? (fx > 0 ? 1 : -1) : (fx > 0 ? -1 : 1);
                    LogDiag("ai: P%d throws the enemy at (%d,%d) %s", pn, (int)foe->x, (int)foe->y, dir * fx > 0 ? "forward" : "backward");
                    Step s[] = { { kPadY, 0, 0, (SHORT)(dir * 32000), 0, 110 }, { 0, 0, 0, (SHORT)(dir * 32000), 0, 300 }, { 0, 0, 0, 0, 0, 300 } };
                    return tap(s, 3);
                }
                if (fabsf(fx) < 120) goto walk;                       // keep stepping in for the grab
            }
            if (me->airSpin != 0 && now >= a.nextJumpAtk && Chance(a, 12)) {   // A,A air spin
                a.nextJumpAtk = now + 3000;
                if (now - a.airSpinLogAt > 5000) { a.airSpinLogAt = now; LogDiag("ai: P%d air spin (A, A)", pn); }
                Step s[] = { { kPadA, 0, 0, 0, 0, 110 }, { 0, 0, 0, 0, 0, 250 }, { kPadA, 0, 0, 0, 0, 100 }, { 0, 0, 0, 0, 0, 500 } };
                return tap(s, 4);
            }
            if (foe->bodyY < -40 || (now >= a.nextJumpAtk && Chance(a, 20))) {   // airborne enemy, or mix it up
                a.nextJumpAtk = now + 2500;
                Step s[] = { { kPadA, 0, 0, 0, 0, 110 }, { 0, 0, 0, 0, 0, 140 }, { kPadX, 0, 0, 0, 0, 90 }, { 0, 0, 0, 0, 0, 120 },
                             { kPadX, 0, 0, 0, 0, 90 }, { 0, 0, 0, 0, 0, 300 } };
                return tap(s, 6);
            }
            if (me->level >= 8 && Chance(a, 35)) {
                if (now - a.comboLogAt > 4000) { a.comboLogAt = now; LogDiag("ai: P%d uppercut juggle (lvl %d)", pn, me->level); }
                Step s[] = { { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 100 }, { kPadY, 0, 0, 0, 0, 90 }, { 0, 0, 0, 0, 0, 180 },
                             { kPadA, 0, 0, 0, 0, 110 }, { 0, 0, 0, 0, 0, 120 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 100 },
                             { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 350 } };
                return tap(s, 10);
            } else if (Chance(a, 15)) {
                Step s[] = { { kPadY, 0, 0, 0, 0, 90 }, { 0, 0, 0, 0, 0, 380 } };
                return tap(s, 2);
            }
            Step s[] = { { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 110 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 110 },
                         { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 380 } };
            return tap(s, 6);
        }
        // out of reach but lined up: arrows (bow), or a magic projectile
        float fx = foe->x - me->x;
        bool rowOk = m.band ? inBand : fabsf(foe->y - me->y) < 14;
        if (rowOk && fabsf(fx) > 130 && fabsf(fx) < 450 && facingOk) {
            if (me->bow && now >= a.nextArrow && !me->beefy) {
                if (me->equipped == 1) {
                    a.nextArrow = now + 1000 + Rand(a) % 500;
                    if (now - a.arrowLogAt > 3000) { a.arrowLogAt = now; LogDiag("ai: P%d shoots arrows (B) at enemy %d px %s", pn, (int)fabsf(fx), Dir(fx)); }
                    Step s[] = { { kPadB, 0, 0, 0, 0, 90 }, { 0, 0, 0, 0, 0, 200 } };
                    return tap(s, 2);
                } else if (now >= a.nextCycle && a.cycleTries < 6) {
                    a.nextCycle = now + 600; ++a.cycleTries;
                    WORD ib = CycleBtn(*me, 1);
                    LogDiag("ai: P%d switching item with %s to the bow (item now %d)", pn, CycleName(ib), me->equipped);
                    Step s[] = { { ib, 0, 0, 0, 0, 90 }, { 0, 0, 0, 0, 0, 120 } };
                    return tap(s, 2);
                }
            }
            if (magicReady && now >= a.magicRollAt) {
                a.magicRollAt = now + 1000;
                bool go = false; DWORD lo = 0, hi = 0;
                if (lined >= 2 && Chance(a, IniPct(true))) { go = true; lo = 4000; hi = 6000; }
                else if (me->magicMax > 0 && me->magic >= me->magicMax * (magicFav ? 0.35f : 0.5f) && Chance(a, IniPct(magicFav ? 45 : 25))) { go = true; lo = 8000; hi = 10000; }
                if (go) {
                    noteCast(lo, hi);
                    LogDiag("ai: P%d magic projectile at enemy %d px %s (%d lined up, mp %d; next cast in %d s)", pn, (int)fabsf(fx), Dir(fx), lined, (int)me->magic, (int)((a.nextCast - now) / 1000));
                    Step s[] = { { 0, 0, 255, 0, 0, 120 }, { kPadB, 0, 255, 0, 0, 130 }, { 0, 0, 0, 0, 0, 250 } };
                    return tap(s, 3);
                }
            }
        }
        // closing in: sometimes a running jump attack
        if (fabsf(ex) > m.hw + 80 && fabsf(ex) < m.hw + 130 && inBand && !me->beefy && now >= a.nextJumpAtk && Chance(a, 8)) {
            a.nextJumpAtk = now + 3000;
            SHORT d = (SHORT)(want * 32000);
            Step s[] = { { kPadA, 0, 0, d, 0, 110 }, { 0, 0, 0, d, 0, 150 }, { kPadX, 0, 0, d, 0, 90 }, { 0, 0, 0, 0, 0, 250 } };
            return tap(s, 4);
        }
    } else if (mode == kWeapon) {
        if (fabsf(dx) < 25 && fabsf(dy) < 12) {
            if (++a.pickTries > 3) {
                LogDiag("ai: P%d couldn't pick up weapon %d; ignoring it", pn, wep->weaponType);
                Blacklist(a, wep->x, wep->y, now, 30000);
                return out;
            }
            LogDiag("ai: P%d picking up weapon %d (try %d)", pn, wep->weaponType, a.pickTries);
            Step s[] = { { kPadX, 0, 0, 0, 0, 350 }, { 0, 0, 0, 0, 0, 300 } };
            return tap(s, 2);
        }
    } else if (mode == kBow) {
        if (now - a.modeSince > 6000 && fabsf(dx) < 40 && fabsf(dy) < 25) {
            LogDiag("ai: P%d couldn't get the bow at (%d,%d); ignoring it", pn, (int)bowPk->x, (int)bowPk->y);
            Blacklist(a, bowPk->x, bowPk->y, now, 20000); a.modeSince = now;
        }
    } else if (mode == kRack) {
        if (a.rackId != rack->id) { a.rackId = rack->id; a.rackTries = 0; a.rackPressAt = 0; a.rackSince = now; }
        if (a.rackPressAt && now - a.rackPressAt > 700) {          // did the X take it?
            a.rackPressAt = 0;
            if (me->weapon != a.rackWeaponBefore) {
                LogDiag("ai: P%d took weapon %d from the wall (aimed at %d; was %d)", pn, me->weapon, rack->id, a.rackWeaponBefore);
                if (me->weapon >= 0 && me->weapon <= 86) a.rackTried[me->weapon] = true;
                a.rackDone = true; a.rackPick = 0;
            } else if (++a.rackTries >= 2) {
                LogDiag("ai: P%d couldn't take weapon %d from the wall (still %d); skipping it", pn, rack->id, me->weapon);
                a.rackTried[rack->id] = true; a.rackPick = 0;
            }
            return out;
        }
        if (now - a.rackSince > 12000) {
            LogDiag("ai: P%d gave up reaching weapon %d on the wall", pn, rack->id);
            a.rackTried[rack->id] = true; a.rackPick = 0; return out;
        }
        float gap = 60.f;
        for (int i = 0; i < gs.rack.n; ++i) if (gs.rack.items[i].id != rack->id) { float g = fabsf(gs.rack.items[i].x - rack->x); if (g < gap) gap = g; }
        float tol = gap / 2.f - 3.f; if (tol > 10.f) tol = 10.f; if (tol < 3.f) tol = 3.f;
        const bool behind = me->y < gs.rack.counterY - 5 && fabsf(dy) < 30;
        if (!a.rackPressAt && behind && fabsf(dx) < 20) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            if (!a.rackSettle) a.rackSettle = now;
            if (now - a.rackSettle < 250) return out;
            if (fabsf(dx) >= tol) {
                a.rackSettle = 0;
                Step s[] = { { 0, 0, 0, (SHORT)(dx > 0 ? 32000 : -32000), 0, 40 }, { 0, 0, 0, 0, 0, 10 } };
                return tap(s, 2);
            }
            a.rackSettle = 0;
            a.rackPressAt = now; a.rackWeaponBefore = me->weapon;
            LogDiag("ai: P%d pressing X at weapon %d on the wall (try %d)", pn, rack->id, a.rackTries + 1);
            Step s[] = { { kPadX, 0, 0, 0, 0, 120 }, { 0, 0, 0, 0, 0, 600 } };
            return tap(s, 2);
        }
        if (a.rackPressAt) return out;
    } else if (mode == kShop) {
        const GsStore& s0 = *shop;
        bool atCounter = me->x > s0.x + 4 && me->x < s0.x + s0.w - 4 && me->y > s0.y + 2 && me->y < s0.y + 28;
        if (a.shopPressAt) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            if (now - a.shopPressAt < 900) return out;
            a.shopPressAt = 0; a.buying = false;
            if (me->gold < a.shopGoldBefore) {
                LogDiag("ai: P%d bought item %d at shop %d for %d gold (gold %d -> %d)", pn, s0.item, s0.num, s0.gold, a.shopGoldBefore, me->gold);
                a.shopDone[s0.num] = true;
            } else if (++a.shopTries >= 2) {
                LogDiag("ai: P%d couldn't buy item %d at shop %d (gold still %d); giving up on it", pn, s0.item, s0.num, me->gold);
                a.shopDone[s0.num] = true;
            }
            return out;
        }
        if (atCounter) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            if (!a.shopArriveAt) a.shopArriveAt = now;
            if (s0.mode == 3 && s0.locked == me->num) {
                a.shopPressAt = now; a.shopGoldBefore = me->gold; a.buying = true;
                LogDiag("ai: P%d buying item %d at shop %d (X; %d gold, price %d)", pn, s0.item, s0.num, me->gold, s0.gold);
                Step s[] = { { kPadX, 0, 0, 0, 0, 120 }, { 0, 0, 0, 0, 0, 300 } };
                return tap(s, 2);
            }
            if (now - a.shopArriveAt > 2500) {
                LogDiag("ai: P%d shop %d never opened for it (mode %d, locked by %d); skipping", pn, s0.num, s0.mode, s0.locked);
                a.shopDone[s0.num] = true;
            }
            return out;
        }
    } else if (mode == kGate) {
        Aim m = AimAt(*gate, true);
        float gx = AimX(m, me->y) - me->x;
        bool inBand = m.band ? (me->y >= m.yLo && me->y <= m.yHi) : fabsf(gate->y - me->y) < 16;
        bool sideOk = true;
        if (gate->kind == 5 || gate->kind == 6) {                // chests: odd-ranked bots from the right, others from the left
            int rank = 0; for (int k = 0; k < slot; ++k) if (g_BotConfig.slot[k].enabled) ++rank;
            float want = (rank % 2) ? 1.f : -1.f;
            bool engaged = now < a.chestEngUntil;               // already swinging from there: a turn tap moves ~20 px, keep going
            sideOk = -gx * want > (engaged ? 0.f : 30.f);        // gx = chest - me: on the wanted side, 30+ px past its centre to start
        }
        if (fabsf(gx) <= m.hw + 55 && inBand && sideOk) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            if (gate->kind == 5 || gate->kind == 6) a.chestEngUntil = now + 1500;
            int want = gx > 0 ? 1 : -1;
            if (turnTo(want)) { Step s[] = { { 0, 0, 0, (SHORT)(want * 32000), 0, 70 } }; return tap(s, 1); }
            const bool chest = gate->kind == 5 || gate->kind == 6;
            int pat = (int)(Rand(a) % (chest ? 3 : 4));          // the boss chest: X combos and jump + Y/X spam only
            if (pat == 3 && !magicReady) pat = 2;
            static const char* kPat[] = { "jump + Y spam", "jump + X spam", "X combo", "magic splash" };
            if (now - a.gateLogAt > 3000) { a.gateLogAt = now; LogDiag("ai: P%d attacks the %s at (%d,%d) hp %d (%s)", pn, gate->kind == 5 ? "BOSS CHEST" : (chest ? "small chest" : "gate"), (int)gate->x, (int)gate->y, (int)gate->health, kPat[pat]); }
            Step s[kQMax]; int n = 0;
            if (pat == 0 || pat == 1) {
                WORD b = pat == 0 ? kPadY : kPadX; int reps = pat == 0 ? 6 : 8;
                s[n++] = { kPadA, 0, 0, 0, 0, 110 }; s[n++] = { 0, 0, 0, 0, 0, 90 };
                for (int r = 0; r < reps; ++r) { s[n++] = { b, 0, 0, 0, 0, 60 }; s[n++] = { 0, 0, 0, 0, 0, 70 }; }
            } else if (pat == 2) {
                for (int r = 0; r < 3; ++r) { s[n++] = { kPadX, 0, 0, 0, 0, 80 }; s[n++] = { 0, 0, 0, 0, 0, 110 }; }
            } else {
                noteCast(4000, 6000);
                s[n++] = { 0, 0, 255, 0, 0, 120 }; s[n++] = { kPadY, 0, 255, 0, 0, 150 };
            }
            s[n++] = { 0, 0, 0, 0, 0, 300 };
            return tap(s, n);
        }
    } else if (mode == kDummy) {
        bool done = a.dummyHits >= a.dummyHitsWant, farP1 = human && fabsf(human->x - dummy->x) > 350;
        if (done || farP1) {
            DummyMem* mm = nullptr;
            for (auto& q : a.dm) if (q.seq == gs.entrySeq && fabsf(q.x - dummy->x) < 20 && fabsf(q.y - dummy->y) < 20) mm = &q;
            if (!mm) { mm = &a.dm[0]; for (auto& q : a.dm) if (q.seq != gs.entrySeq || q.until < mm->until) mm = &q; *mm = DummyMem(); mm->seq = gs.entrySeq; mm->x = dummy->x; mm->y = dummy->y; }
            mm->until = now + 20000; ++mm->visits;
            LogDiag("ai: P%d done with the dummy at (%d,%d) after %d hits%s; rejoining", pn, (int)dummy->x, (int)dummy->y, a.dummyHits, farP1 ? " (P1 moved on)" : "");
            g_claimOn[slot] = false; a.dummyHits = 0;
            return out;
        }
        Aim m = AimAt(*dummy, true);
        float gx = AimX(m, me->y) - me->x;
        bool inBand = m.band ? (me->y >= m.yLo && me->y <= m.yHi) : fabsf(dummy->y - me->y) < 16;
        if (fabsf(gx) <= m.hw + 55 && inBand) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            int want = gx > 0 ? 1 : -1;
            if (turnTo(want)) { Step s[] = { { 0, 0, 0, (SHORT)(want * 32000), 0, 70 } }; return tap(s, 1); }
            a.dummyHits += 2;
            Step s[] = { { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 120 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 300 } };
            return tap(s, 4);
        }
    } else if (mode == kBreak) {
        if (brk && (brk->kind == 7 || brk->kind == 1)) a.brkLootUntil = now + 2500;
        bool grass = brk->kind == 2;
        float bx, by = brk->y - me->y; bool inRange;
        if (grass) { bx = brk->x - me->x; inRange = fabsf(bx) <= 45.f + brk->w && fabsf(by) < 14.f; }
        else { Aim m = AimAt(*brk, true); bx = AimX(m, me->y) - me->x;
               bool inBand = m.band ? (me->y >= m.yLo - 4 && me->y <= m.yHi + 24) : fabsf(by) < 30.f;
               inRange = fabsf(bx) <= m.hw + 55 && inBand; }
        if (inRange) {
            a.progAt = now; a.progX = me->x; a.progY = me->y;
            int want = bx > 0 ? 1 : -1;
            if (turnTo(want)) { Step s[] = { { 0, 0, 0, (SHORT)(want * 32000), 0, 70 } }; return tap(s, 1); }
            if (now - a.brkSince > (grass ? 6000u : brk->kind == 8 ? 40000u : 12000u)) {
                LogDiag("ai: P%d giving up on a %s at (%d,%d)", pn, grass ? "grass tuft" : "breakable", (int)brk->x, (int)brk->y);
                Blacklist(a, brk->x, brk->y, now, 20000); return out; }
            Step s[] = { { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 120 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 250 } };
            return tap(s, 4);
        }
    }

    if ((mode == kFood || mode == kGold) && now - a.modeSince > 6000 && fabsf(dx) < 40 && fabsf(dy) < 25) {
        LogDiag("ai: P%d couldn't collect the %s at (%d,%d); ignoring it", pn, kModeNames[mode], (int)tx, (int)ty);
        Blacklist(a, tx, ty, now, 15000); a.modeSince = now;
    }
walk:
    // ---- move toward the goal
    {
    bool arrived = mode == kFollow || mode == kIdle ? (fabsf(dx) < 20 && fabsf(dy) < 12) : (fabsf(dx) < 12 && fabsf(dy) < 8);
    if (mode == kIdle || arrived) { a.progAt = now; a.progX = me->x; a.progY = me->y; a.blkSx = 0; return out; }
    // camera pan / cutscene: P1 is outside the screen edges the game clamps us to; walking would only pin us
    // against an edge (and look like being stuck). Hold still until the camera catches up.
    if (!gs.parade && gs.edgesKnown && lead && (lead->x < gs.edgeL - 10 || lead->x > gs.edgeR + 10)) {
        a.progAt = now; a.progX = me->x; a.progY = me->y; a.blkSx = 0; a.stuckJumps = 0; a.jumpCheckAt = 0; a.failedJumps = 0;
        if (!a.panHold) { a.panHold = true; LogDiag("ai: P%d: P1 is outside the screen edges (%d..%d, P1 at %d; camera pan?); holding still", pn, (int)gs.edgeL, (int)gs.edgeR, (int)lead->x); }
        return out;
    }
    if (a.panHold) { a.panHold = false; LogDiag("ai: P%d: P1 is back inside the screen edges; moving again", pn); }
    if (fabsf(dx) > 10) out.lx = sx;
    if (dy > 6) out.ly = -32000; else if (dy < -6) out.ly = 32000;     // stick up = toward the back (smaller y)
    if (a.tableCommitUntil > now && a.tableDir && out.lx && (out.lx > 0 ? 1 : -1) != a.tableDir && fabsf(dx) > 30)
        out.lx = (SHORT)(a.tableDir * 32000);                           // committed to going this way round a table
    if (a.edgeBackUntil > now && lead) out.lx = lead->x > me->x ? 32000 : -32000;
    if (humanLow && mode != kFood)                                       // don't walk over food a human needs
        for (int i = 0; i < gs.pickupCount; ++i) {
            const GsThing& p = gs.pickups[i];
            if (!IsFood(p.kind)) continue;
            float fx = p.x - me->x, fy = p.y - me->y;
            if (fabsf(fx) < 75 && fabsf(fy) < 30 && (fx * dx > 0 || fabsf(fx) < 50)) {
                out.ly = fy > 0 ? 32000 : -32000;
                if (fabsf(fx) < 50 && fabsf(fy) < 24) out.lx = (SHORT)(fx > 0 ? -32000 : 32000);
                break;
            }
        }
    const SHORT jx = out.lx, jy = out.ly;
    // tables: jump early when the next step crosses a table edge (BSP 1000/1001), commit to that way for 1.5 s
    if (gs.segCount && me->bodyY > -20 && !me->jumping && me->ground != 1000 && fabsf(dx) + fabsf(dy) > 25 && now >= a.nextTableJump) {
        float lx = me->x + (jx ? (jx > 0 ? 40.f : -40.f) : 0.f), ly = me->y + (jy ? (jy > 0 ? -20.f : 20.f) : 0.f);
        if (TableAhead(gs, me->x, me->y, lx, ly)) {
            a.nextTableJump = now + 900; a.tableCommitUntil = now + 1500; a.tableDir = jx > 0 ? 1 : (jx < 0 ? -1 : 0);
            bool spin = me->airSpin != 0 && Chance(a, 50);
            LogDiag("ai: P%d table ahead going %s; jumping early%s", pn, jx ? Dir(jx) : (jy > 0 ? "up" : "down"), spin ? " (air spin)" : "");
            if (spin) { Step s[] = { { kPadA, 0, 0, jx, jy, 110 }, { 0, 0, 0, jx, jy, 250 }, { kPadA, 0, 0, jx, jy, 100 }, { 0, 0, 0, jx, jy, 400 } }; return tap(s, 4); }
            Step s[] = { { kPadA, 0, 0, jx, jy, 250 }, { 0, 0, 0, jx, jy, 300 } };
            return tap(s, 2);
        }
    }
    // blocked: holding a direction with no progress for 150 ms -> jump (or, at the screen edge, step back toward P1)
    {
        int cs = jx > 0 ? 1 : (jx < 0 ? -1 : 0);
        if (cs != a.blkSx || fabsf(dx) < 25) { a.blkSx = cs; a.blkAt = now; a.blkX = me->x; }
        else if (cs && now - a.blkAt >= 150) {
            if (fabsf(me->x - a.blkX) < 3 && me->bodyY > -5 && now >= a.nextTableJump) {
                bool atEdge = cs < 0 ? me->x < scrL + 5 : me->x > scrR - 5;
                a.blkAt = now; a.blkX = me->x;
                if (atEdge && lead) {
                    a.edgeBackUntil = now + 600;
                    if (now - a.edgeLogAt > 3000) { a.edgeLogAt = now; LogDiag("ai: P%d at the screen edge going %s; stepping back toward P1", pn, Dir((float)cs)); }
                } else if (gs.segCount) {
                    a.nextTableJump = now + 900; a.tableCommitUntil = now + 1500; a.tableDir = cs;
                    LogDiag("ai: P%d blocked going %s; jumping", pn, Dir((float)cs));
                    Step s[] = { { kPadA, 0, 0, jx, jy, 250 }, { 0, 0, 0, jx, jy, 300 } };
                    return tap(s, 2);
                }
            } else if (fabsf(me->x - a.blkX) >= 3) { a.blkAt = now; a.blkX = me->x; }
        }
    }

    // ---- stuck? (no progress while trying to move)
    float moved = fabsf(me->x - a.progX) + fabsf(me->y - a.progY);
    if (moved > 10) { a.progAt = now; a.progX = me->x; a.progY = me->y; a.stuckJumps = 0; }
    else if (now - a.progAt > 1200) {
        a.progAt = now;
        if (++a.stuckJumps > 3) {
            Log("ai: P%d stuck going %s to (%d,%d) in mode %s; dropping that goal for a while", pn, Dir(dx), (int)tx, (int)ty, kModeNames[mode]);
            Blacklist(a, tx, ty, now, 8000);
            a.stuckJumps = 0;
            if (mode == kFight && foe) Blacklist(a, foe->x, foe->y, now, 6000);
        } else {
            Log("ai: P%d seems stuck; jumping %s", pn, Dir(dx));
            a.jumpCheckAt = now + 500; a.jumpCheckX = me->x; a.jumpCheckY = me->y;
            Step s[] = { { kPadA, 0, 0, out.lx, out.ly, 150 }, { 0, 0, 0, out.lx, out.ly, 350 } };
            return tap(s, 2);
        }
    }
    }
    return out;
}
} // namespace

// ---------------------------------------------------------------- v0.6.2 layer
// Runs on top of BotAiTickBody's finished output; the v0.6.1 brain is untouched. It only:
//  * deer chase (AutoRun, level 22): owns A (= the deer's jump): jumps incoming logs and when P1 jumps, steers into
//    the depth gap of logs that have one, keeps the bot up with P1 / away from the troll;
//  * mounted: removes A (A dismounts), turns some fight X presses into Y (mount attack), B arrows with the bow
//    equipped, and dismounts (A) after 20-40 s, when stuck, at a gate/door/shop/weapon wall, or to revive;
//  * on foot with nothing to do: walks to a free mount / animal orb and jumps on / touches it;
//  * sprint: holds the stick steady on long catch-ups, and opens on bosses/beefy foes with sprint X/Y (level 4+).
namespace {
// Bombs land at the thrower's feet (f_Shoot: speed_x=0, speed_y=-20, gravity=3, start body_y-50), so they
// miss anyone clearly in the air. Bees set enemy.flying and hover near body_y=-100 (f_BeeWalk can land);
// bats/birds may not set .flying, so a high body_y is the fallback. A short hop is only around -20.
static bool EnemyIsFlyer(const GsThing& e) {
    if (e.health <= 0) return false;
    if (e.flying && e.bodyY < -15) return true;
    if (e.bodyY < -50) return true;
    return false;
}
// A target the ground blast can actually hit: on/near the ground, or a stunned flying boss whose hitbox still reaches it.
static bool BombCanReach(const GsThing& e) {
    if (e.health <= 0 || !e.onScreen) return false;
    if (e.bodyY > -40) return true;
    if (e.boss && e.stun > 0 && e.bodyY > -80) return true;
    return false;
}

// v0.7.2 boomerang gate. The boomerang flies along the ground plane, so it can't touch a flier or anything above the thrower:
// skip enemies that fly, are airborne (bodyY < -12) or stand above the bot's own height by more than a small tolerance.
static bool BoomTargetOkI(const GsThing& e, const GsPlayer& me) {
    if (e.health <= 0 || !e.onScreen) return false;
    if (e.flying) return false;
    if (e.bodyY < -12.f) return false;                    // airborne (bodyY < 0 = above its ground)
    if (e.bodyY < me.bodyY - 12.f) return false;          // higher than the thrower
    return true;
}
// Any flier / airborne enemy near the bot makes the whole boomerang a bad idea (it would be thrown into the air or wasted).
static bool BoomAirNearI(const GameSnapshot& gs, const GsPlayer& me) {
    for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
        if (e.health <= 0 || !e.onScreen) continue;
        if ((e.flying || e.bodyY < -12.f) && fabsf(e.x - me.x) < 520) return true; }
    return false;
}
#define kItemHoldMs ((ULONGLONG)(g_Ini.itemWait * 1000.f))   // castlebots.ini item_wait_seconds (default 3)   // after an optional combat item (boomerang/bomb): no other optional switch for this long.
                                              // Needed uses (shovel at dig spots, horn at the mud / temple door, potions) ignore it.
extern "C" bool cb_DigBusy(int slot);   // shovel dig in progress (walk, cycle, dig, cycle back)

struct Ov {
    // deer chase
    ULONGLONG aDownAt = 0, aUpAt = 0, aLastPress = 0, mirrorAt = 0, chaseLogAt = 0; bool leadJumpPrev = false, chaseOn = false;
    float lgGap[3] = {}; DWORD lgTick[3] = {}; float lgV[3] = { -900, -900, -900 }; bool lgOk[3] = {};
    // riding
    DWORD rideP = 0, staleP = 0; ULONGLONG rideSince = 0, rideUntil = 0, noSeekUntil = 0, dismountAt = 0; int dismountWhy = 0, dismountTries = 0;
    float stX = 0, stY = 0; ULONGLONG stAt = 0; bool xPrev = false, xSwap = false; ULONGLONG nextArrow = 0;
    // seeking a mount / orb
    int seek = 0; float skX = 0, skY = 0; DWORD skPtr = 0; ULONGLONG skSince = 0, skPressAt = 0; int skTries = 0;
    struct B { float x, y; ULONGLONG until; } bl[6] = {}; int blN = 0; ULONGLONG avoidLogAt = 0;
    // sprint
    int sprDir = 0; ULONGLONG sprSince = 0, sprOffSince = 0, boostAt = 0, nextBoost = 0, nextOpener = 0, sprLogAt = 0;
    unsigned rng = 0x2545F491u;
    // v0.6.3 post layer: bat escape, potions, river rafts and rocks
    ULONGLONG batAt = 0, batLogAt = 0;
    ULONGLONG hornNext = 0, boomNext = 0;   // v0.7.0
    ULONGLONG itemNext = 0, itemLogAt = 0, bowFixAt = 0, bowHoldUntil = 0; int bowTries = 0; ULONGLONG bowTapAt = 0;   // v0.7.2 item-switch cooldown / back to the bow
    int pot = 0, potPrev = 0, potPresses = 0, potCount = 0, potItem = 9; ULONGLONG bombNext = 0; ULONGLONG potAt = 0, potNext = 0, potLogAt = 0;
    int catPrevMode = -1, catState = -1; ULONGLONG bearUntil = 0, catSeen = 0, catLogAt = 0, chargeLogAt = 0;
    DWORD raftP = 0; ULONGLONG raftSince = 0, raftPressAt = 0, raftNoSeek = 0; int raftTries = 0; ULONGLONG rockLogAt = 0, rockJumpAt = 0;
    int chDir = 0, chDy = 0;   // v0.6.3 deer chase stick latches
    // v0.6.3 unstick: walk P1's own path when the direct line to P1 doesn't get closer (ledges, cliff faces)
    float bestD = 0; ULONGLONG bestAt = 0, stickAt = 0, trailUntil = 0, ptAt = 0, unstickCool = 0, probeAt = 0; int trailI = -1, probe = -1; float ptBest = 0;
    int unstickN = 0; int seq = -1; bool climb = false; int climbDir = -1; ULONGLONG climbCool = 0; float climbTopY = 0;
    DWORD seekLogP = 0; ULONGLONG seekLogAt = 0;
};
Ov g_ov[kBotSlotCount];
DWORD g_raftClaim[kBotSlotCount]; ULONGLONG g_raftClaimAt[kBotSlotCount];   // v0.6.3 river rafts
DWORD g_mountClaim[kBotSlotCount]; ULONGLONG g_mountClaimAt[kBotSlotCount];
// v0.6.3: P1's recent ground positions this room (every >= 30 px), oldest first
struct TrailPt { float x, y; };
enum { kTrailMax = 96 };
TrailPt g_trail[kTrailMax]; int g_trailN = 0, g_trailSeq = -1; DWORD g_trailTick = 0;
void TrailRecord(const GameSnapshot& gs, const GsPlayer* lead) {
    if (gs.entrySeq != g_trailSeq) { g_trailSeq = gs.entrySeq; g_trailN = 0; }
    if (!lead || gs.tick == g_trailTick) return;
    g_trailTick = gs.tick;
    if (lead->bodyY < -5 || lead->ground == 400) return;       // in the air / on a doorway floor: not a walking point
    if (g_trailN && fabsf(g_trail[g_trailN - 1].x - lead->x) + fabsf(g_trail[g_trailN - 1].y - lead->y) < 30) return;
    if (g_trailN == kTrailMax) { memmove(g_trail, g_trail + 1, sizeof(TrailPt) * (kTrailMax - 1)); --g_trailN; }
    g_trail[g_trailN++] = { lead->x, lead->y };
}
bool g_dashSeen = false;   // the game's player.dashing has been read true at least once (so it's a real field)
unsigned ORand(Ov& o) { o.rng = o.rng * 1103515245u + 12345u; return (o.rng >> 16) & 0x7fff; }
bool OvBlack(Ov& o, float x, float y, ULONGLONG now) { for (auto& b : o.bl) if (b.until > now && fabsf(b.x - x) < 40 && fabsf(b.y - y) < 25) return true; return false; }
void OvBlackAdd(Ov& o, float x, float y, ULONGLONG now, DWORD ms) { o.bl[o.blN] = { x, y, now + ms }; o.blN = (o.blN + 1) % 6; }
SHORT StickTo(float d, float dead) { if (fabsf(d) <= dead) return 0; float v = fabsf(d) > 40 ? 32000.f : 9000.f + fabsf(d) * 575.f; if (v > 32000) v = 32000; return (SHORT)(d > 0 ? v : -v); }

// x of a log's slanted hit edge at depth py (f_DiagonalCollision); band = whether py is inside the hitzone's depth
float LogEdge(const GsLog& L, float py, bool& band) {
    if (!L.hz) { band = true; return L.x; }
    float top = L.y + L.hzY - L.hzH / 2;
    band = py >= top - 8 && py <= top + L.hzH + 8;
    return L.x + L.hzX - L.hzW / 2 + L.hzW * Clampf((py - top) / L.hzH, 0.f, 1.f);
}
}  // namespace

// v0.6.5: LEVEL28 launch phase. Prefer the players' catapult (non-npc, green arrow). Also treat "someone already
// went over the wall" as the launch phase: P1 at (5598,-212) with the bots still at y ~-700 is the 2026-11-28 case.
// Returns the catapult index or -1. StayOffMounts: the whole of LEVEL28 (user fallback: no horses on this stage).
static bool SomeoneLaunched(const GameSnapshot& gs, float x, float y) {
    for (int i = 0; i < 4; ++i) { const GsPlayer& p = gs.players[i];
        if (!p.present || !p.alive) continue;
        if (p.catapulted || p.onCatapult) return true;
        if (p.x > x + 250 && p.y > y + 150) return true; }
    return false;
}
static int CatapultZone(const GameSnapshot& gs, float x, float y) {
    bool launched = SomeoneLaunched(gs, x, y);
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < gs.catapultCount; ++i) { const auto& c = gs.catapults[i];
        if (c.npc) continue;
        bool phase = launched || c.ready || (c.frame >= 4 && c.frame <= 6) || c.frame == 0;
        if (!phase || x >= c.x + 250) continue;
        float d = fabsf(c.x - x) + fabsf(c.y - y);
        if (d < bd && (d < 2000 || launched)) { bd = d; best = i; } }
    return best;
}
static bool StayOffMounts(const GameSnapshot& gs, float x, float y) {
    return gs.level == 28 || CatapultZone(gs, x, y) >= 0;
}
static VPadState BotAiTickLayerCore(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now) {
    VPadState out = BotAiTickBody(slot, gamePad, gs, now);
    Ov& o = g_ov[slot]; Ai& a = g_ai[slot]; const int pn = slot + 2;
    if (!gs.inLevel) { o.seek = 0; o.sprDir = 0; return out; }
    bool isBot[4] = {}; bool fb;
    int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
    if (mi < 0) return out;
    const GsPlayer& me = gs.players[mi];
    const GsPlayer* lead = nullptr;
    for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { lead = &gs.players[i]; break; }
    for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].dashing) g_dashSeen = true;
    if (o.rng == 0x2545F491u) o.rng ^= (unsigned)(slot * 7919 + 1) * 2654435761u;
    if (!me.alive) { o.seek = 0; o.sprDir = 0; return out; }
    const DWORD age = (DWORD)now - gs.tick < 400 ? (DWORD)now - gs.tick : 0;

    // ======== deer chase (22.h): riding is forced, A = the deer's jump
    const bool chase = gs.autoRun || (gs.level == 22 && me.horsePtr && (gs.logs[0].present || gs.logs[1].present || gs.logs[2].present));
    if (chase != o.chaseOn) { o.chaseOn = chase; LogDiag("ai: P%d deer chase %s", pn, chase ? "ON: A = deer jump (bot jumps the logs and with P1)" : "over"); }
    if (chase) {
        out.buttons &= (WORD)~kPadA;                          // the brain's stuck/table jumps would be deer jumps here
        float py = me.y;
        bool want = false; const char* why = nullptr; int whyLog = -1;
        float steerY = 0; bool steer = false;
        for (int i = 0; i < 3; ++i) {
            const GsLog& L = gs.logs[i];
            if (!L.present) { o.lgOk[i] = false; continue; }
            bool band; float edge = LogEdge(L, py, band);
            float gap = edge - me.x;                          // > 0: the log's hit edge is still ahead (right) of us
            if (o.lgOk[i] && gs.tick != o.lgTick[i]) {
                DWORD dt = gs.tick - o.lgTick[i];
                float v = (gap - o.lgGap[i]) * 1000.f / (float)(dt ? dt : 1);
                if (dt > 0 && dt < 400 && v < -150 && v > -4000) o.lgV[i] = o.lgV[i] * 0.5f + v * 0.5f;   // a reset (jump right) is ignored
            }
            if (gs.tick != o.lgTick[i]) { o.lgGap[i] = gap; o.lgTick[i] = gs.tick; o.lgOk[i] = true; }
            float v = o.lgV[i];
            float g = gap + v * age / 1000.f;                // extrapolated to this frame
            if (L.gap) {                                     // a log with a hole: jumping doesn't help, be inside top..bottom
                float t = L.y + L.topY, b = L.y + L.bottomY; if (t > b) { float s = t; t = b; b = s; }
                if (g > -60 && g < 700 && b - t > 8) { steer = true; float m = (t + b) / 2; if (py < t + 6 || py > b - 6) steerY = m; else steerY = py; }
                continue;
            }
            if (!band) continue;
            float ttc = v < 0 ? g / -v * 1000.f : 1e9f;
            if ((g >= 0 && ttc <= 180) || (g > -40 && g < 0)) { want = true; why = "a log"; whyLog = i; }
        }
        // mirror P1: when P1 jumps, jump 0-150 ms later
        bool lj = lead && lead->jumping;
        if (lj && !o.leadJumpPrev) o.mirrorAt = now + ORand(o) % 151;
        o.leadJumpPrev = lj;
        if (o.mirrorAt && now >= o.mirrorAt) { o.mirrorAt = 0; if (!want) { want = true; why = "P1 jumped"; } }
        bool holding = o.aDownAt && now < o.aDownAt + 110;
        if (want && !holding && !me.jumping && me.horsePtr && now - o.aLastPress >= 550 && now - o.aUpAt >= 30) {
            o.aDownAt = now; o.aLastPress = now; holding = true;
            if (now - o.chaseLogAt > 800) { o.chaseLogAt = now;
                bool bnd; if (whyLog >= 0) LogDiag("ai: P%d deer jump (log%d %d px ahead, %d px/s)", pn, whyLog + 1, (int)(LogEdge(gs.logs[whyLog], py, bnd) - me.x), (int)o.lgV[whyLog]);
                else LogDiag("ai: P%d deer jump (%s)", pn, why); }
        }
        if (holding) out.buttons |= kPadA; else if (o.aDownAt) { o.aDownAt = 0; o.aUpAt = now; }
        if (steer) out.ly = fabsf(py - steerY) > 3 ? (SHORT)(py > steerY ? 32000 : -32000) : 0;   // full or nothing: no half-stick jitter          // stick up (ly > 0) = smaller y
        // keep up with P1 and stay clear of the troll (f_MonsterMash: x < monster.x - 75 hurts)
        // v0.6.3: the layer owns the stick's x here. v0.6.2 pushed right below P1.x-30 while the follow brain pushed left
        // toward its slot at P1.x-50..80, so the bots flipped left/right every few frames at P1.x-30 (the wiggle).
        // Now: one target (P1.x - 20 - 15*slot, never within 90 px of the troll's hurt line), a 40 px deadband, and once
        // moving it keeps going until within 12 px (hysteresis); the brain's x is ignored.
        float wantX = lead ? lead->x - 20 - 15 * slot : me.x;
        if (gs.monsterKnown && wantX < gs.monsterX - 75 + 90) wantX = gs.monsterX - 75 + 90;
        float err = wantX - me.x;
        if (o.chDir == 0) { if (err > 40) o.chDir = 1; else if (err < -40) o.chDir = -1; }
        else if (err * o.chDir < 12) o.chDir = 0;
        if (gs.monsterKnown && me.x < gs.monsterX - 75 + 40) o.chDir = 1;   // too close to the troll: always away
        out.lx = (SHORT)(o.chDir * 32000);
        if (!steer) {                                          // depth: same deadband idea (the brain's slot y)
            float ey = a.tgtY - me.y;
            if (o.chDy == 0) { if (ey > 14) o.chDy = 1; else if (ey < -14) o.chDy = -1; }
            else if (ey * o.chDy < 4) o.chDy = 0;
            out.ly = (SHORT)(-o.chDy * 32000);                 // stick up (ly > 0) = smaller y
        }
        return out;
    }
    o.leadJumpPrev = lead && lead->jumping; o.mirrorAt = 0; o.aDownAt = 0;

    // ======== mounted (22.f)
    if (o.staleP && me.horsePtr != o.staleP) o.staleP = 0;
    if (me.horsePtr && me.horsePtr != o.staleP && !me.horseChase) {   // (v0.6.3: river rafts have chasejump: not a mount)
        if (o.rideP != me.horsePtr) {
            o.rideP = me.horsePtr; o.rideSince = now; o.rideUntil = now + 20000 + ORand(o) % 20001; o.seek = 0; o.dismountAt = 0; o.dismountTries = 0;
            o.stX = me.x; o.stY = me.y; o.stAt = now;
            LogDiag("ai: P%d is riding (mount type %d); will get off in %d s or at a gate/door", pn, me.horseType, (int)((o.rideUntil - now) / 1000));
        }
        o.sprDir = 0;
        bool ownA = o.dismountAt && now < o.dismountAt + (o.dismountTries > 1 ? 160 : 120);
        out.buttons &= (WORD)~kPadA;                          // A = get off
        // X -> Y (the mount's attack) on some presses
        bool x = (out.buttons & kPadX) != 0;
        if (x && !o.xPrev) o.xSwap = a.mode == kFight && (ORand(o) % 100) < 30;
        o.xPrev = x;
        if (x && o.xSwap) out.buttons = (WORD)((out.buttons & ~kPadX) | kPadY);
        // B arrows from the saddle (bow equipped only: B is the item button)
        if (a.mode == kFight && !out.buttons && me.equipped == 1 && now >= o.nextArrow && !me.beefy) {
            for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
                if (!e.onScreen || e.health <= 0 || fabsf(e.y - me.y) > 16) continue;
                float d = (e.x - me.x) * (me.facing ? me.facing : 1);
                if (d > 120 && d < 600) { out.buttons |= kPadB; o.nextArrow = now + 2000 + ORand(o) % 1500; LogDiag("ai: P%d shoots an arrow from the saddle", pn); break; } }
        }
        // stuck check
        bool stick = abs(out.lx) > 8000 || abs(out.ly) > 8000;
        if (fabsf(me.x - o.stX) + fabsf(me.y - o.stY) >= 4 || !stick) { o.stX = me.x; o.stY = me.y; o.stAt = now; }
        int why = 0;
        if (now >= o.rideUntil) why = 1;
        else if (now - o.stAt > 1500) why = 2;
        else if (a.mode == kGate || a.mode == kRack || a.mode == kShop || a.mode == kWeapon) why = 3;
        else if (NearDoor(gs, me.x, me.y, 200)) why = 4;
        else { for (int i = 0; i < 4; ++i) if (g_reviverOf[i] == slot) why = 5; if (a.mode == kRevive) why = 5; }
        if (!why && StayOffMounts(gs, me.x, me.y)) why = 6;         // v0.6.5: LEVEL28, or a catapult is in launch phase
        if (why && !ownA && now - o.dismountAt > 900 && !me.jumping) {
            static const char* kWhy[] = { "", "ride time is up", "stuck", "has a gate/shop/weapon to deal with", "a door is near", "has to revive", "this stage: stay off mounts (a catapult can't launch a rider)" };
            if (++o.dismountTries > 3) {      // A did nothing 3 times: player.horse must be stale (not cleared); stop acting mounted
                o.staleP = me.horsePtr; o.rideP = 0;
                LogDiag("ai: P%d still reads as riding after 3 get-off presses: ignoring player.horse until it changes", pn);
                return out;
            }
            o.dismountAt = now; ownA = true; o.dismountWhy = why;
            LogDiag("ai: P%d gets off the mount (%s)", pn, kWhy[why]);
        }
        if (ownA) {   // first try one A; later tries A, A (a single press didn't always get a rider off in the v0.6.2 run)
            ULONGLONG e = now - o.dismountAt;
            out.buttons = (o.dismountTries <= 1 || e < 60 || e >= 100) ? kPadA : 0;
            if (o.dismountTries > 1 && e >= 160) out.buttons = 0;
        }
        return out;
    }
    if (o.rideP) { o.rideP = 0; o.noSeekUntil = now + 30000 + ORand(o) % 30001; LogDiag("ai: P%d is off the mount (no new mount for %d s)", pn, (int)((o.noSeekUntil - now) / 1000)); }
    o.xPrev = false;

    const bool calm = a.qn == 0 && !a.combo.on && (a.mode == kFollow || a.mode == kIdle || a.mode == kGold) && g_door[slot].released;
    bool humanNoPet = false;
    for (int i = 0; i < 4; ++i) if (gs.players[i].present && !isBot[i] && !gs.players[i].hasPet) humanNoPet = true;

    // ======== seeking a mount / an orb
    if (o.seek) {
        bool still = calm && !StayOffMounts(gs, me.x, me.y);
        if (o.seek == 1) {
            const GsMount* m = nullptr;
            for (int i = 0; i < gs.mountCount; ++i) if (gs.mounts[i].ptr == o.skPtr) m = &gs.mounts[i];
            if (!m || m->ridden) still = false; else { o.skX = m->x; o.skY = m->y; }
            for (int i = 0; i < 4 && m; ++i) { const GsPlayer& h = gs.players[i];
                if (h.present && !isBot[i] && h.alive && fabsf(h.x - m->x) < 120 && fabsf(h.y - m->y) < 60) still = false; }   // P1 went for it
        } else {
            bool f = false; for (int i = 0; i < gs.animalCount; ++i) if (fabsf(gs.animals[i].x - o.skX) < 30 && fabsf(gs.animals[i].y - o.skY) < 20) { f = true; o.skX = gs.animals[i].x; o.skY = gs.animals[i].y; }
            if (!f || me.hasPet || humanNoPet) still = false;
        }
        if (now - o.skSince > 8000 || o.skTries >= 3) { OvBlackAdd(o, o.skX, o.skY, now, 30000); LogDiag("ai: P%d gives up on the %s", pn, o.seek == 1 ? "mount" : "animal orb"); still = false; }
        if (!still) { o.seek = 0; g_mountClaim[slot] = 0; }
        else {
            if (o.seek == 1) { g_mountClaim[slot] = o.skPtr; g_mountClaimAt[slot] = now; }
            float dx = o.skX - me.x, dy = o.skY - me.y;
            VPadState w;
            bool there = fabsf(dx) < 18 && fabsf(dy) < 6;
            if (!there) { w.lx = StickTo(dx, 4); w.ly = StickTo(-dy, 2); }
            else if (o.seek == 1 && !me.jumping && now - o.skPressAt > 1000) { o.skPressAt = now; ++o.skTries; }
            if (o.seek == 1 && o.skPressAt && now - o.skPressAt < 140) w.buttons = kPadA;   // jump onto it (f_HorseWaitCheck)
            if (o.seek == 2 && there && now - o.skSince > 6000) o.skTries = 3;
            return w;
        }
    }
    if (calm && !o.seek && !StayOffMounts(gs, me.x, me.y)) {
        // a free mount nobody (human or bot) is on or going for
        if (now >= o.noSeekUntil) {
            const GsMount* best = nullptr; float bd = 300;
            for (int i = 0; i < gs.mountCount; ++i) { const GsMount& m = gs.mounts[i];
                if (m.ridden || !m.onScreen || OvBlack(o, m.x, m.y, now) || InAnyDoorZone(gs, m.x, m.y, lead)) continue;
                bool taken = false;
                for (int k = 0; k < kBotSlotCount; ++k) if (k != slot && g_mountClaim[k] == m.ptr && now - g_mountClaimAt[k] < 1000) taken = true;
                for (int k = 0; k < 4; ++k) { const GsPlayer& p = gs.players[k]; if (!p.present || !p.alive) continue;
                    if (p.horsePtr == m.ptr) taken = true;
                    if (!isBot[k]) { float hd = fabsf(p.x - m.x) + fabsf(p.y - m.y);
                        bool toward = p.facing != 0 && (m.x - p.x) * p.facing > 0;
                        if (hd < 120 || (hd < 250 && toward)) taken = true; } }
                if (taken) continue;
                float d = fabsf(m.x - me.x) + 2 * fabsf(m.y - me.y);
                if (d < bd) { bd = d; best = &m; } }
            if (best) { o.seek = 1; o.skPtr = best->ptr; o.skX = best->x; o.skY = best->y; o.skSince = now; o.skPressAt = 0; o.skTries = 0;
                g_mountClaim[slot] = best->ptr; g_mountClaimAt[slot] = now;
                if (best->ptr != o.seekLogP || now - o.seekLogAt > 8000) { o.seekLogP = best->ptr; o.seekLogAt = now;
                    LogDiag("ai: P%d goes for the free mount (type %d) at (%d,%d)", pn, best->type, (int)best->x, (int)best->y); } }
        }
        // an animal orb: only if every human already has one and this bot doesn't, and it's the nearest pet-less bot
        if (!o.seek && !me.hasPet && !humanNoPet) {
            for (int i = 0; i < gs.animalCount; ++i) { const GsAnimal& an = gs.animals[i];
                if (!an.onScreen || OvBlack(o, an.x, an.y, now) || InAnyDoorZone(gs, an.x, an.y, lead)) continue;
                if (fabsf(an.x - me.x) > 350) continue;
                if (!an.unlock && me.animalUnlocksKnown && an.type > 0 && an.type < 32 && !(me.animalUnlocks & (1u << an.type))) continue;   // it'd get angry
                float myD = fabsf(an.x - me.x) + 2 * fabsf(an.y - me.y); bool nearest = true;
                for (int k = 0; k < 4; ++k) { const GsPlayer& p = gs.players[k];
                    if (k != mi && isBot[k] && p.present && p.alive && !p.hasPet && fabsf(an.x - p.x) + 2 * fabsf(an.y - p.y) < myD) nearest = false; }
                if (!nearest) continue;
                o.seek = 2; o.skX = an.x; o.skY = an.y; o.skSince = now; o.skTries = 0;
                LogDiag("ai: P%d goes for the animal orb (type %d) at (%d,%d)", pn, an.type, (int)an.x, (int)an.y); break; }
        }
    }
    // ======== v0.6.3 unstick: the straight walk to P1 isn't getting closer (a ledge / cliff face in the way)
    TrailRecord(gs, lead);
    if (o.seq != gs.entrySeq) { o.seq = gs.entrySeq; o.trailI = -1; o.probe = -1; o.trailUntil = 0; o.bestD = 0; o.bestAt = now; o.unstickN = 0; o.climb = false; o.climbCool = 0; }
    {
        const bool walkMode = a.mode == kFollow || a.mode == kRegroup || a.mode == kGold || a.mode == kFood || a.mode == kIdle;
        const float d = lead ? fabsf(lead->x - me.x) + fabsf(lead->y - me.y) : 0;
        const bool active = o.trailI >= 0 || o.probe >= 0;
        if (out.lx || out.ly) o.stickAt = now;
        // climb / descent (vine strip + cliff top, the rainy cliff in level 20): P1 went straight up or down a narrow strip, or
        // stepped off a ledge and dropped. The follow slot sits 60-110 px to the side / in another depth lane, so the bot
        // walks into the rock beside the vine, or along the top in a lane that ends in a wall. Copy P1's exact path at once.
        if (lead && walkMode && !o.climb && !a.pinned && !me.buried && g_door[slot].released && !(a.qn && a.qKind == kQRevive)
            && now >= o.climbCool && fabsf(lead->y - me.y) > 110 && fabsf(lead->x - me.x) < 400 && g_trailN >= 3) {
            const int dir = lead->y < me.y ? -1 : 1;                     // -1 up, +1 down
            int best = -1; float bd = 170;
            for (int i = 0; i < g_trailN; ++i) { const TrailPt& t = g_trail[i];
                if (InAnyDoorZone(gs, t.x, t.y, lead)) continue;
                float td = fabsf(t.x - me.x) + 2 * fabsf(t.y - me.y);
                if (td < bd) { bd = td; best = i; } }
            if (best >= 0) {
                int ext = best;                                           // highest (up) / lowest (down) point after it
                for (int j = best + 1; j < g_trailN; ++j) if ((g_trail[j].y - g_trail[ext].y) * dir > 0) ext = j;
                const float rise = (g_trail[ext].y - g_trail[best].y) * dir;
                // sideways travel until the path got (nearly) there; a drop (one step 90+ px down) counts as steep
                float spanX = 0; bool drop = false;
                for (int j = best; j <= ext; ++j) {
                    spanX = fmaxf(spanX, fabsf(g_trail[j].x - g_trail[best].x));
                    if (j > best && dir > 0 && g_trail[j].y - g_trail[j - 1].y > 90) { drop = true; break; }
                    if ((g_trail[ext].y - g_trail[j].y) * dir < 30) break; }
                if ((rise >= (dir < 0 ? 100 : 140) && spanX < rise * 0.8f) || (drop && rise >= 100)) {
                    o.climb = true; o.climbDir = dir; o.climbTopY = g_trail[ext].y; o.trailI = best; o.probe = -1; o.ptBest = 1e9f; o.ptAt = now; o.trailUntil = now + 15000;
                    LogDiag("ai: P%d P1 went %d px %s%s: following P1's exact path from (%d,%d)", pn, (int)rise, dir < 0 ? "up a narrow strip" : "down",
                        drop ? " (dropped off a ledge)" : "", (int)g_trail[best].x, (int)g_trail[best].y);
                }
            }
        }
        if (o.climb && (!lead || !walkMode || a.pinned || me.buried || o.trailI < 0 || now > o.trailUntil
                        || (me.y - o.climbTopY) * o.climbDir >= -15 || fabsf(lead->y - me.y) < 50)) {
            LogDiag("ai: P%d %s %s", pn, o.climbDir < 0 ? "climb" : "descent", !lead || !walkMode ? "interrupted" : now > o.trailUntil ? "timed out" : "done (level with P1)");
            o.climb = false; o.trailI = -1; o.bestD = d; o.bestAt = now; o.climbCool = now + 2500;
        }
        if (o.climb) {
            if (o.trailI >= g_trailN) o.trailI = g_trailN - 1;
            const TrailPt& t = g_trail[o.trailI];
            // the point after a drop: P1 fell there from the previous point (the ledge)
            const bool landing = o.trailI > 0 && t.y - g_trail[o.trailI - 1].y > 90;
            float dx = t.x - me.x, dy = t.y - me.y, pd = fabsf(dx) + fabsf(dy);
            if (pd < o.ptBest - 4) { o.ptBest = pd; o.ptAt = now; }
            const bool reached = landing ? (me.y > g_trail[o.trailI - 1].y + 60) : (fabsf(dx) < 10 && fabsf(dy) < 12);
            if (reached || now - o.ptAt > (landing ? 3000u : 1500u)) {
                if (landing && reached) LogDiag("ai: P%d dropped off the ledge after P1", pn);
                o.trailI += (reached || landing) ? 1 : 2; o.ptBest = 1e9f; o.ptAt = now;
                if (o.trailI >= g_trailN) o.trailI = g_trailN - 1;
            }
            const TrailPt& u = g_trail[o.trailI];
            VPadState w;
            if (o.trailI > 0 && u.y - g_trail[o.trailI - 1].y > 90 && me.y < g_trail[o.trailI - 1].y + 60) {
                // a drop: get onto the ledge lane P1 used, then keep walking the way P1 went off it (plus down) to step off
                const TrailPt& e = g_trail[o.trailI - 1];
                const float ex = e.x - me.x, ey = e.y - me.y;
                float travel = u.x - e.x; if (fabsf(travel) < 5 && o.trailI > 1) travel = e.x - g_trail[o.trailI - 2].x;
                const float tdir = travel > 0 ? 1.f : travel < 0 ? -1.f : 0.f;
                if (fabsf(ey) > 12) { w.lx = StickTo(ex, 6); w.ly = StickTo(-ey, 3); }           // first the ledge lane
                else { w.lx = (SHORT)(tdir * 26000); w.ly = -20000; }                         // then off it
            } else {
                const float ux = u.x - me.x, uy = u.y - me.y;
                w.lx = fabsf(ux) > 4 ? (SHORT)(ux > 0 ? 32000 * fminf(1.f, 0.35f + fabsf(ux) / 40.f) : -32000 * fminf(1.f, 0.35f + fabsf(ux) / 40.f)) : 0;
                // off the strip's x by more than 14 px on a steep bit: line up first, then up / down
                const bool steep = fabsf(uy) > fabsf(ux) * 1.5f;
                w.ly = (steep && fabsf(ux) > 14) ? 0 : StickTo(-uy, 3);
            }
            if (now - o.ptAt > 900) w.buttons = out.buttons & kPadA;          // no progress: let the brain's jump help
            if (now - o.ptAt <= 900) { a.progAt = now; a.progX = me.x; a.progY = me.y; }   // moving along: keep the brain's stuck guesses quiet
            if (gs.doorCount > 0) DoorGuard(slot, gs, &me, lead, w, now);
            return w;
        }
        if (!lead || !walkMode || (a.qn && a.qKind == kQRevive) || d < 150 || a.pinned || me.buried || !g_door[slot].released) {
            if (active) LogDiag("ai: P%d unstick done (%s)", pn, !lead ? "no P1" : d < 150 ? "caught up with P1" : !walkMode ? kModeNames[a.mode] : "busy");
            o.trailI = -1; o.probe = -1; o.bestD = d; o.bestAt = now;
            if (d < 150) o.unstickN = 0;
        } else {
            if (d < o.bestD - 25 || o.bestD == 0) { o.bestD = d; o.bestAt = now; }
            if (!active && d > 220 && now - o.bestAt > 3000 && now - o.stickAt < 500 && now >= o.unstickCool) {
                // the nearest point P1 walked through (depth counts double: same-level points first), not in a closed door zone
                int best = -1; float bd = 400;
                const float toward = lead->x - me.x;
                for (int i = 0; i < g_trailN; ++i) { const TrailPt& t = g_trail[i];
                    if (InAnyDoorZone(gs, t.x, t.y, lead)) continue;
                    if (toward * (t.x - me.x) < -20) continue;   // behind us, away from P1 (don't walk back along an old dip)
                    float td = fabsf(t.x - me.x) + 2 * fabsf(t.y - me.y);
                    if (td < bd) { bd = td; best = i; } }
                if (best < 0) {                                 // no forward point close by: any point that's closer to P1
                    bd = 1e9f;
                    for (int i = 0; i < g_trailN; ++i) { const TrailPt& t = g_trail[i];
                        if (InAnyDoorZone(gs, t.x, t.y, lead)) continue;
                        if (fabsf(t.x - lead->x) >= fabsf(me.x - lead->x) - 10) continue;
                        float td = fabsf(t.x - me.x) + 2 * fabsf(t.y - me.y);
                        if (td < bd) { bd = td; best = i; } } }
                o.trailUntil = now + 15000; o.ptAt = now; ++o.unstickN;
                if (best >= 0 && o.unstickN <= 2) { o.trailI = best; o.ptBest = 1e9f;
                    Log("ai: P%d is stuck %d px from P1 (no closer in 3 s); walking P1's path from (%d,%d) (%d of %d points)", pn, (int)d, (int)g_trail[best].x, (int)g_trail[best].y, g_trailN - best, g_trailN); }
                else { o.probe = 0; o.probeAt = now;
                    Log("ai: P%d is stuck %d px from P1 (no closer in 3 s)%s; trying other directions", pn, (int)d, best < 0 ? " and P1's path isn't near" : " again"); }
            }
            if (o.trailI >= 0 || o.probe >= 0) {
                if (now > o.trailUntil || d < o.bestD - 120) {        // gave up, or it's working: back to the normal walk
                    const bool through = now <= o.trailUntil;
                    LogDiag("ai: P%d unstick %s", pn, through ? "got through (closer to P1 again)" : "timed out");
                    o.trailI = -1; o.probe = -1; o.bestD = d; o.bestAt = now; o.unstickCool = now + (through ? 4000 : 2000);
                    if (through) o.unstickN = 0;
                } else {
                    VPadState w; w.buttons = out.buttons & kPadA;     // keep the brain's stuck jumps
                    const float ld = lead->x > me.x ? 1.f : -1.f;
                    if (o.trailI >= 0) {
                        if (o.trailI >= g_trailN) o.trailI = g_trailN - 1;
                        const TrailPt& t = g_trail[o.trailI];
                        float dx = t.x - me.x, dy = t.y - me.y, pd = fabsf(dx) + fabsf(dy);
                        if (pd < o.ptBest - 4) { o.ptBest = pd; o.ptAt = now; }
                        if ((fabsf(dx) < 18 && fabsf(dy) < 9) || now - o.ptAt > 1500) {   // reached it (or can't): next point
                            o.trailI += (fabsf(dx) < 18 && fabsf(dy) < 9) ? 1 : 2; o.ptBest = 1e9f; o.ptAt = now;
                            while (o.trailI < g_trailN && (g_trail[o.trailI].x - me.x) * (lead->x - me.x) < -20) ++o.trailI;  // skip points that go away from P1
                            if (o.trailI >= g_trailN) { LogDiag("ai: P%d walked to the end of P1's path", pn); o.trailI = -1; o.bestD = d; o.bestAt = now; o.unstickCool = now + 3000; return out; }
                        }
                        const TrailPt& u = g_trail[o.trailI];
                        w.lx = StickTo(u.x - me.x, 4); w.ly = StickTo(-(u.y - me.y), 3);
                    } else {
                        // no path to copy: two-leg tries - up 1.2 s then toward P1 1.5 s; down then toward; away then toward
                        static const float kVx[3] = { 0, 0, -1 }, kVy[3] = { -1, 1, 0 };
                        const int leg = o.probe & 1, tr = (o.probe >> 1) % 3;
                        if (now - o.probeAt > (leg ? 1500u : 1200u)) { o.probe = (o.probe + 1) % 6; o.probeAt = now; }
                        const int leg2 = o.probe & 1, tr2 = (o.probe >> 1) % 3; (void)leg; (void)tr;
                        if (leg2 == 0) { w.lx = (SHORT)(kVx[tr2] * ld * 32000); w.ly = (SHORT)(-kVy[tr2] * 32000); }
                        else { w.lx = (SHORT)(ld * 32000); w.ly = StickTo(-(lead->y - me.y), 20); }
                    }
                    if (gs.doorCount > 0) DoorGuard(slot, gs, &me, lead, w, now);
                    return w;
                }
            }
        }
    }
    // leave orbs for a human without a pet: never be the closest player within its pick-up box
    if (humanNoPet && a.qn == 0 && !a.combo.on) {
        for (int i = 0; i < gs.animalCount; ++i) { const GsAnimal& an = gs.animals[i];
            if (fabsf(an.x - me.x) < 100 && fabsf(an.y - me.y) < 40) {      // a margin around its |dx|<50,|dy|<20 pick-up box
                if (fabsf(an.y - me.y) < 34) out.ly = me.y <= an.y ? 20000 : -20000;
                if (out.lx && (an.x - me.x) * out.lx > 0) out.lx = 0;
                if (now - o.avoidLogAt > 4000) { o.avoidLogAt = now; LogDiag("ai: P%d steps around the animal orb (P1 doesn't have one)", pn); }
                break; } }
    }

    // ======== sprint (22.e)
    const bool runMode = a.mode == kFollow || a.mode == kRegroup || a.mode == kFight || a.mode == kGold || a.mode == kFood || a.mode == kWeapon;
    float toGo = a.tgtX - me.x;
    int bodyDir = out.lx > 8000 ? 1 : (out.lx < -8000 ? -1 : 0);
    bool blocked = a.qn != 0 || out.buttons || !runMode || a.edgeBackUntil > now || a.panHold || gs.vsFight || NearDoor(gs, me.x, me.y, 260) || a.pinned || me.buried;
    if (o.sprDir) {
        bool reversed = bodyDir == -o.sprDir || bodyDir == 0;
        if (reversed) { if (!o.sprOffSince) o.sprOffSince = now; } else o.sprOffSince = 0;
        if (blocked || fabsf(toGo) < 120 || toGo * o.sprDir < 0 || (o.sprOffSince && now - o.sprOffSince > 250)) { o.sprDir = 0; o.boostAt = 0; }
    } else if (!blocked && bodyDir && fabsf(toGo) > 300 && toGo * bodyDir > 0) {
        o.sprDir = bodyDir; o.sprSince = now; o.sprOffSince = 0; o.boostAt = 0;
        if (now - o.sprLogAt > 5000) { o.sprLogAt = now; LogDiag("ai: P%d sprints %s (%d px to go, stick held steady)", pn, Dir((float)bodyDir), (int)fabsf(toGo)); }
    }
    if (o.sprDir) {
        out.lx = (SHORT)(o.sprDir * 32000);
        if (fabsf(a.tgtY - me.y) < 12) out.ly = 0;           // no depth wobble on the way
        // still walking after 1.2 s: the PC dash (tap, then hold) - only once the game's dashing flag is known to read
        if (g_dashSeen && !me.dashing && now - o.sprSince > 1200 && !o.boostAt && now >= o.nextBoost) { o.boostAt = now; o.nextBoost = now + 3000; }
        if (o.boostAt) { ULONGLONG e = now - o.boostAt; if (e < 50 || (e >= 110 && e < 160)) out.lx = 0; else if (e >= 160) o.boostAt = 0; }
    }
    // sprint attack opener on a boss / beefy enemy (level 4+): sprint X (lunge) or sprint Y (dive)
    if (me.level >= 4 && me.dashing && a.qn == 0 && !a.combo.on && !out.buttons && (a.mode == kFight || o.sprDir) && now >= o.nextOpener) {
        int d = out.lx > 8000 ? 1 : (out.lx < -8000 ? -1 : 0);
        for (int i = 0; d && i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
            if (!e.onScreen || e.health <= 0 || !(e.boss || e.beefy) || fabsf(e.y - me.y) > 16) continue;
            float hw = e.hitW > 0 ? e.hitW : 20, cx = e.hitW > 0 ? e.hitX : e.x;
            float gap = (cx - me.x) * d;
            if (gap < hw + 30 || gap > hw + 140) continue;
            bool y = ORand(o) & 1;
            Step st[2] = { { (WORD)(y ? kPadY : kPadX), 0, 0, (SHORT)(d * 32000), 0, 90 }, { 0, 0, 0, 0, 0, 350 } };
            Queue(a, st, 2, now);
            o.nextOpener = now + 6000; o.sprDir = 0;
            out.buttons = st[0].buttons; out.lx = st[0].lx; out.ly = 0;
            LogDiag("ai: P%d opens on the %s with a sprint %s (%s)", pn, e.boss ? "boss" : "beefy enemy", y ? "Y (dive)" : "X (lunge)", Dir((float)d));
            break; }
    }
    return out;
}

// v0.7.3-test3/4 sandwich decision. 0 = keep it, 1 = low hp beefy fight, 2 = LEVEL30 volcano boss (v0.7.0 rule).
// *reserveOut = a ripoff door is ahead of the lead (one sandwich is kept: the highest-number holder keeps it).
int BotSandwichWanted(const GameSnapshot& gs, int mi, const GsPlayer* lead, bool* reserveOut) {
    if (mi < 0 || mi > 3) return 0;
    const GsPlayer& me = gs.players[mi];
    if (me.beefy || me.beefies <= 0) return 0;
    bool reserve = false; int keeper = -1;
    for (int i = 0; i < gs.ripoffCount; ++i) {
        const auto& R = gs.ripoffs[i];
        if (!(R.ready || R.active)) continue;
        float refx = lead ? lead->x : me.x;
        if (R.x > refx - 80) reserve = true;
    }
    if (reserve)
        for (int i = 0; i < 4; ++i)
            if (gs.players[i].present && gs.players[i].beefies > 0)
                if (keeper < 0 || gs.players[i].num > gs.players[keeper].num) keeper = i;
    if (reserveOut) *reserveOut = reserve;
    if (keeper == mi) return 0;
    if (gs.level == 30) {   // volcano: unchanged v0.7.0 rule
        for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
            if (e.health <= 0 || !e.onScreen) continue;
            if (!(e.boss || gs.bossFight)) continue;
            if (fabsf(e.x - me.x) < 200 && fabsf(e.y - me.y) < 90) return 2; }
        return 0;
    }
    if (HpRatio(me) >= 0.33f) return 0;
    bool threat = false;
    for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
        if (e.health <= 0 || !e.onScreen) continue;
        const float dx = fabsf(e.x - me.x), dy = fabsf(e.y - me.y);
        // v0.7.3-test4: eating near or against an enemy Beefy / brute is allowed (the user); low hp is the only trigger.
        if (dx < 400 && dy < 150) threat = true;
    }
    return threat ? 1 : 0;
}

// ---------------------------------------------------------------- v0.7.3-test3 air juggle combos
// Toss data (MAIN): f_SpawnEnemy tossable = true, weight 0 (regular knights, thieves, barbarians...); weightplus 1
// for the fire demon / snakey / stove face / cultist spawns (fall faster); f_MakeEnemyBeefy weight 4; evil knight 6;
// big troll / barbarian boss weight 15 and tossable = false. Bosses, fliers and object-checked giants are left alone.
int EnemyWeightClass(const GsThing& e) {
    if (e.boss || e.flying || e.objCheck || e.tossable == 0 || e.eType == 18 || e.weight >= 10) return kWtUnjuggleable;
    if (e.player) return kWtMedium;                                       // v0.8.0-test1: players toss with weightplus 1
    if (e.beefy || e.eType == 14 || e.weight == 4) return kWtBeefy;
    if (e.weight >= 5 || e.eType == 21) return kWtHeavy;
    if (e.weight < 0) return kWtMedium;                                   // not readable: conservative default
    if (e.weightPlus >= 1 || e.eType == 15 || e.eType == 25 || e.eType == 29) return kWtMedium;
    if (e.weight == 0) return kWtLight;
    return kWtMedium;
}
const char* WeightClassName(int cls) {
    static const char* n[] = { "none", "light", "medium", "heavy", "beefy", "unjuggleable" };
    return cls >= 0 && cls <= 5 ? n[cls] : "?";
}
// v0.8.0-test3: the user's play-tested juggles (barbarians + arena): presses held ~63 ms; X>X 132 ms, X>Y 172, Y>Y 140, Y>X 203
// (medians over ~140 air presses); arena vs a player: X>X 125, X>A 164, X>Y 156, Y>Y 172.
unsigned AirFastGapMs(char prev, char next, bool pvp) {
    if (prev == 'X' && next == 'X') return pvp ? 125 : 130;
    if (prev == 'X' && next == 'Y') return pvp ? 156 : 170;
    if (prev == 'Y' && next == 'Y') return pvp ? 172 : 140;
    if (prev == 'Y' && next == 'X') return 200;
    if (prev == 'X' && next == 'A') return 160;
    if (prev == 'A' && next == 'X') return 150;
    return 150;
}
void AirComboStart(AirCombo& c, int cls, int dir, unsigned long long now, bool spinOk, bool low, bool pvp) {
    c = AirCombo();
    c.on = true; c.cls = cls; c.dir = dir >= 0 ? 1 : -1; c.start = now; c.pressAt = 0; c.lastTick = now;
    switch (cls) {
        // v0.8.0-test3 light, as play-tested: jump toward it, first X at the top of the jump (~400 ms, ~100 px up), then X X X Y Y
        // fast and repeated - the air hits keep the attacker up for seconds; toward on X, stick free on Y; turn with the target
        case kWtLight:  c.stage = 1; c.air = "XXXYY"; c.rejumpMax = low ? 2 : 4; c.low = low;
                        c.fast = true; c.waitPunch = false; c.apexMs = 380; c.apexBody = -95.f; c.capMs = 6000; break;
        // medium: jump in, X Y Y in the air at ~3 presses/s (faster backflips / slams the enemy), a few rounds;
        // X Y X A once if the enemy is dropping low.
        // A player (arena): the arena string from play-testing instead - fast X X X X, then A X A X (air spins) once the spin is unlocked
        case kWtMedium:
            if (pvp) { c.stage = 1; c.pvp = true; c.fast = true; c.waitPunch = false; c.air = spinOk ? "XXXXAXAXY" : "XXXXYY";
                       c.rejumpMax = 2; c.apexMs = 230; c.apexBody = -90.f; c.capMs = 5000; break; }
            c.stage = 1; c.air = "XYY"; c.stringsMax = 4; c.minGapX = c.minGapY = 330; c.rejumpMax = 2; break;   // (no medium enemy in the play-tests: timing kept)
        // v0.8.0-test1 heavy: A A spin (or a plain jump before the spin is unlocked), stay low, Y Y X X fast just before landing
        case kWtHeavy:  c.stage = 1; c.air = "YYXX"; c.stringsMax = 2; c.minGapX = c.minGapY = 170; c.waitPunch = false; c.spin = spinOk; break;
        case kWtBeefy:  c.ground = "XXXY"; c.gCyclesMax = 1; c.thenAir = true; c.rejumpMax = 1; c.air = "XXYY"; break;   // launcher, then air
        default: c.on = false; break;
    }
}
// Pacing (player clip, 30 fps): ground/air X punches clear `punching` after 6-7 frames (~200 ms), Y uppercut /
// slam after ~9 frames (~300 ms). Each press is held 70 ms; the next waits for the class's minimum interval and (light,
// medium, beefy) for `punching` to clear (400 ms fallback, in case the flag sticks). Heavy presses go on time.
bool AirComboStep(AirCombo& c, bool airborne, bool punching, float foeDx, float foeDy, bool foeOk, unsigned long long now, VPadState& out,
                  float foeBodyY, float myBodyY) {
    if (!c.on) return false;
    auto end = [&](const char* why) { c.on = false; c.endReason = why; return false; };
    // ---- target in the air (v0.8.0-test1): airborne time, landing, dropping
    // v0.8.0-test3: not stepped for a while (level change, pause, menu): it's over (the test2 log had one run 15 s into the next level)
    if (c.lastTick && now > c.lastTick + 600) { c.lastTick = now; return end("stale"); }
    const bool foeAir = foeOk && foeBodyY < -8.f;
    if (c.prevFoeAir && c.lastTick && now > c.lastTick) c.airMs += now - c.lastTick;
    c.lastTick = now; c.prevFoeAir = foeAir;
    if (foeAir) { c.foeAirSeen = true; c.foeGroundSince = 0; }
    else if (c.foeAirSeen && !c.foeGroundSince) c.foeGroundSince = now;
    const bool foeLanded = c.foeAirSeen && c.foeGroundSince && now - c.foeGroundSince >= 120;
    const bool foeDropping = foeAir && foeBodyY > c.foePrevBody + 0.5f;
    c.foePrevBody = foeBodyY;
    const bool myFalling = airborne && myBodyY > c.myPrevBody + 0.5f;
    c.myPrevBody = myBodyY;
    if (!foeOk) return end("lost");
    if (now - c.start > c.capMs) return end("timeout");
    if (c.pressed && now - c.pressAt >= (c.fast ? 63u : 70u)) c.pressed = false;
    auto ready = [&]() {
        if (c.pressed) return false;
        if (!c.pressAt) return true;
        unsigned long long el = now - c.pressAt, minI = c.btn == kPadY ? c.minGapY : c.minGapX;
        return el >= minI && (!c.waitPunch || !punching || el >= 400);
    };
    auto press = [&](unsigned short b) { c.btn = b; c.pressed = true; c.pressAt = now; ++c.presses; c.lastCh = b == kPadY ? 'Y' : b == kPadA ? 'A' : 'X'; };
    // v0.8.0-test3: turn with the target (it crosses over under a juggle) and follow its depth in the air
    const bool steer = c.fast;   // light + arena-player juggles; medium / heavy keep the 0.8.0-test2 stick
    if (steer && fabsf(foeDx) > 10.f && c.stage != 0) c.dir = foeDx > 0 ? 1 : -1;
    const SHORT toward = (SHORT)(c.dir * (c.low ? 16000 : 32000));
    const SHORT depth = (steer && fabsf(foeDy) > 8.f) ? (SHORT)(foeDy > 0 ? -32000 : 32000) : (SHORT)0;   // stick up = smaller y
    out = VPadState();
    if (c.stage == 0) {
        if (fabsf(foeDx) > 110 || fabsf(foeDy) > 30) return end("lost");
        if (c.gIdx >= (int)strlen(c.ground)) {
            if (c.pressed) { out.buttons = c.btn; return true; }
            if (++c.gCycles < c.gCyclesMax) c.gIdx = 0;
            else if (c.thenAir) { c.stage = 1; c.pressAt = now; }
            else return end("done");
        }
        if (c.stage == 0 && c.gIdx < (int)strlen(c.ground) && ready()) press(c.ground[c.gIdx++] == 'Y' ? kPadY : kPadX);
        if (c.pressed) out.buttons = c.btn;
        return true;
    }
    const bool heavy = c.cls == kWtHeavy;
    if (c.stage == 1) {                                   // jump toward the enemy (A held 100 ms); heavy stays low (no push)
        out.lx = heavy ? 0 : toward; out.ly = depth;
        if (c.pressed) { out.buttons = c.btn; return true; }
        if (c.btn == kPadA && c.jumpAt && now - c.jumpAt < 100) { out.buttons = kPadA; return true; }
        if (c.pressAt && now - c.pressAt < 60) return true;  // short release before the jump
        c.btn = kPadA; c.jumpAt = now; c.wasAir = false;   // aIdx carries on: the string repeats across re-jumps
        c.jumpA = true; c.apexPending = c.apexMs > 0;
        c.stage = heavy ? (c.spin ? 3 : 4) : 2;
        out.buttons = kPadA;
        return true;
    }
    if (c.stage == 3) {                                   // heavy: second A = the spin (A, ~250 ms, A)
        if (now - c.jumpAt < 100) { out.buttons = kPadA; return true; }
        if (!c.spun) { if (now - c.jumpAt < 250) return true; c.spun = true; c.pressAt = now; c.btn = kPadA; }
        if (now - c.pressAt < 100) { out.buttons = kPadA; return true; }
        c.stage = 4; c.btn = 0; c.pressAt = 0;
        return true;
    }
    if (c.stage == 4) {                                   // heavy: wait until we are low (falling, under ~35 px) or landed
        if (now - c.jumpAt < 100) { out.buttons = kPadA; return true; }
        if (airborne) c.wasAir = true;
        const bool low = (airborne && myFalling && myBodyY > -35.f) || (!airborne && (c.wasAir || now - c.jumpAt > 900)) || now - c.jumpAt > 1100;
        if (!low) return true;
        c.stage = 2; c.btn = 0; c.pressAt = 0;
    }
    // stage 2: the air string
    if (c.jumpA && now - c.jumpAt < 100) { out.lx = heavy ? 0 : toward; out.ly = depth; out.buttons = kPadA; return true; }
    if (airborne) c.wasAir = true;
    const bool lightish = c.cls == kWtLight || c.cls == kWtBeefy || c.pvp;
    // the enemy came down: light re-launches (below), medium / heavy end
    if (foeLanded && !lightish && !c.salvage) { if (c.pressed) { out.buttons = c.btn; return true; } return end("landed"); }
    const bool landed = !heavy && !airborne && (c.wasAir || now - c.jumpAt > 900);
    if (landed && !c.salvage) {
        if (c.pressed) { out.buttons = c.btn; return true; }
        const bool foeDown = c.foeAirSeen && !foeAir;
        const bool mayRejump = lightish || (c.cls == kWtMedium && foeAir && !(c.stringsMax && c.strings >= c.stringsMax));
        // v0.8.0-test2: while the target is still in the air, follow it a bit further (the X hits push it away) before giving up
        const bool wide = foeAir && !c.low;
        if (mayRejump && c.rejumps < c.rejumpMax && fabsf(foeDx) < (wide ? 150.f : 100.f) && fabsf(foeDy) < (wide ? 40.f : 30.f)) {
            ++c.rejumps; c.stage = 1; c.pressAt = now; c.btn = 0;
            c.foeAirSeen = false; c.foeGroundSince = 0;     // a fresh launch
            return true;
        }
        return end(foeDown ? "landed" : "done");
    }
    if (c.jumpA) { c.jumpA = false; c.btn = 0; c.pressAt = 0; c.lastCh = 0; }
    // v0.8.0-test3: the first hit waits for the top of the jump (the human: ~420 ms after A, ~100 px up)
    if (c.apexPending && ((now - c.jumpAt >= c.apexMs) || (airborne && myBodyY <= c.apexBody) || (myFalling && now - c.jumpAt > 200))) c.apexPending = false;
    // medium: the enemy is dropping low -> X Y X A once, then stop
    if (c.cls == kWtMedium && !c.pvp && !c.salvage && c.presses >= 3 && foeDropping && foeBodyY > -30.f) { c.salvage = true; c.salvIdx = 0; }
    // light: the enemy is down -> stop swinging until we land and re-jump; v0.8.0-test3 fast: keep hitting it from the air while it's
    // right under us (the human re-lifts grounded enemies that way), and don't swing at an enemy out of reach (steer toward it)
    bool hold = lightish && foeLanded && !(c.fast && fabsf(foeDx) < 70.f && fabsf(foeDy) < 25.f);
    if (c.fast && fabsf(foeDx) > 110.f) hold = true;
    if (c.apexPending) hold = true;
    bool go = false;
    if (!hold) {
        if (c.fast && !c.salvage) {
            int L = (int)strlen(c.air); char nx = c.air[c.aIdx % L];
            go = !c.pressed && (!c.pressAt || !c.lastCh || now - c.pressAt >= AirFastGapMs(c.lastCh, nx, c.pvp));
        } else go = ready();
    }
    if (go) {
        if (c.salvage) {
            static const char kSalv[] = "XYXA";
            if (c.salvIdx < 4) { char ch = kSalv[c.salvIdx++]; press(ch == 'Y' ? kPadY : ch == 'A' ? kPadA : kPadX); }
            else return end(foeLanded ? "landed" : "done");
        } else {
            if (c.stringsMax && c.strings >= c.stringsMax) return end("done");
            int L = (int)strlen(c.air); char ch = c.air[c.aIdx % L];
            press(ch == 'Y' ? kPadY : ch == 'A' ? kPadA : kPadX);
            if (++c.aIdx % L == 0) ++c.strings;
        }
    }
    // direction: toward the enemy on X presses; float in place (no stick) during a Y press and its follow-through; heavy stays put
    const bool yPhase = c.btn == kPadY && c.pressAt && now - c.pressAt < (c.fast ? 170u : c.minGapY);
    out.lx = (heavy || yPhase) ? 0 : toward;
    out.ly = heavy ? 0 : depth;
    if (c.pressed) out.buttons = c.btn;
    return true;
}

// ---------------------------------------------------------------- v0.6.3 post layer
// Runs on the finished output of the v0.6.2 layer. Only acts in these cases:
//  * bat on the head (player clip frame 189 "bathead"; escape = button press edges, f_AnyButtonPressed): tap X 50/50 ms;
//  * potions: hp < 40 %, potions > 0, on the ground (even mid-fight: drop the queued combo, same as bombs): RB until the
//    equipped item is the potion (9), B, then RB back to the item it had (the bow) - 8 s cooldown;
//  * river (level 23): walks to a free floating raft (log1..4) and jumps on it (f_LogWaitCheck); rocks (rock1..4,
//    moving left 12 px/frame) in the bot's lane ahead: steer out of the lane, jump if it's about to hit.
static VPadState BotAiTickLayer063(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now) {
    VPadState out = BotAiTickLayerCore(slot, gamePad, gs, now);
    Ov& o = g_ov[slot]; Ai& a = g_ai[slot]; const int pn = slot + 2;
    if (!gs.inLevel || gs.vsFight) { o.pot = 0; return out; }
    bool isBot[4] = {}; bool fb;
    int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
    if (mi < 0) return out;
    const GsPlayer& me = gs.players[mi];
    const GsPlayer* lead = nullptr;
    for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { lead = &gs.players[i]; break; }
    if (!me.alive) { o.pot = 0; return out; }
    // ---- bat chewing on the bot's head
    if (me.batHead) {
        if (!o.batAt) { o.batAt = now; LogDiag("ai: P%d has a bat on its head: tapping X to shake it off", pn); }
        VPadState w; w.lx = out.lx; w.ly = out.ly;
        if (((now - o.batAt) / 50) % 2 == 0) w.buttons = kPadX;
        return w;
    }
    if (o.batAt) { LogDiag("ai: P%d is free of the bat (%d ms)", pn, (int)(now - o.batAt)); o.batAt = 0; }
    // ---- potions: v0.7.3-test3 the bots no longer drink potions themselves (the game uses one automatically when a
    // player with a potion dies). Buying stays (shop rules unchanged).
    {
        // bombs (item 8, f_ProjectileButton: B throws one up; it lands next to the thrower and blows up, damage
        // 2 x max(punch_pow_high, magic_pow)): same RB / B / RB-back cycle, at a bunch of enemies or a boss/beefy close by
        if (!o.pot && me.bombs > 0 && now >= o.bombNext && now >= o.itemNext && a.mode == kFight && !(out.buttons & ~(kPadX | kPadY)) && out.rt < 0x40 && out.lt < 0x40 && !me.jumping && me.bodyY > -5
            && !me.buried && !a.pinned && gs.storeCount == 0 && !gs.autoRun && !gs.vsFight) {
            int nClose = 0; bool big = false;
            for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
                if (!BombCanReach(e)) continue;          // skip fliers / airborne; a flying boss only if grounded or stunned in reach
                if (fabsf(e.x - me.x) < 130 && fabsf(e.y - me.y) < 35) { ++nClose; if (e.boss || e.beefy) big = true; } }
            if (nClose >= 3 || (big && nClose >= 1)) {
                a.qn = 0; a.combo.on = false;   // drop the queued X/Y combo; the RB/B/RB cycle takes the pad
                o.pot = 1; o.potItem = 8; o.potPrev = me.bow ? 1 : me.equipped; o.potPresses = 0; o.potAt = now; o.potCount = me.bombs;
                LogDiag("ai: P%d bomb time: %d enemies close%s (%d bomb%s): %s", pn, nClose, big ? " incl. a boss/beefy" : "", me.bombs, me.bombs == 1 ? "" : "s",
                    me.equipped == 8 ? "bomb already selected" : "switching to the bomb with RB");
            }
        }
        // v0.7.3-test3 sandwiches (BotSandwichWanted): saved like a reserve and eaten at low own hp (< 33 %) with
        // regular enemies close and no enemy beefy near; then the bot fights beefy (close in, X punches, no bow).
        // The LEVEL30 volcano boss keeps the v0.7.0 rule (eat when the boss is in reach: the mini-volcanoes only take
        // damage from a beefy attacker). One sandwich is kept for a ripoff door ahead of P1. Never during the Parade
        // beam, a drink/item cycle, a revive, climbing, riding, or while stuck.
        if (!o.pot && !me.beefy && me.beefies > 0 && !me.jumping && me.bodyY > -5
            && !me.buried && !me.blobbed && !me.antlion && !me.horsePtr && !me.onCatapult && !o.climb && !a.pinned
            && !(a.qn && a.qKind == kQRevive) && a.reviveTarget < 0
            && gs.storeCount == 0 && !gs.autoRun && !gs.paradeBeam) {
            bool reserve = false;
            int why = BotSandwichWanted(gs, mi, lead, &reserve);
            if (why) {
                a.qn = 0; a.combo.on = false;
                o.pot = 1; o.potItem = 11; o.potPrev = me.equipped; o.potPresses = 0; o.potAt = now; o.potCount = me.beefies;
                if (why == 2) LogDiag("ai: P%d eats a sandwich to fight the boss beefy%s", pn, reserve ? " (keeping another for a door)" : "");
                else Log("bots: P%d eats a sandwich at %d%% hp and fights beefy%s", pn, (int)(HpRatio(me) * 100), reserve ? " (keeping another for a door)" : "");
            }
        }
        // v0.7.0 horn (equippeditem 6): cycle to it (skipping the boomerang), B, cycle back to the bow.
        // v0.7.3-test2: the bots never select or throw the boomerang (equippeditem 3).
        const bool freeHands = !me.jumping && me.bodyY > -5 && !me.buried && !me.blobbed && !me.antlion && !me.frozen && !me.horsePtr
            && !me.onCatapult && !o.climb && !a.pinned && !(a.qn && a.qKind == kQRevive) && a.reviveTarget < 0
            && gs.storeCount == 0 && !gs.autoRun && !gs.paradeBeam && !me.beefy;
        // v0.7.2: the bow is the main item. If something else is selected and we're not mid-use, cycle back to it
        // (a few tries; if it won't come back, leave it alone for 30 s instead of cycling forever). v0.7.3-test2: pick LB or RB so the path does not stop on the boomerang; the shovel is left alone (digging).
        if (!o.pot && freeHands && me.bow && me.equipped != 1 && me.equipped != 2 && !cb_DigBusy(slot) && !gs.arenaBattle && !gs.vsFight && now >= o.bowHoldUntil) {
            if (o.bowTries >= 6) { o.bowHoldUntil = now + 30000; o.bowTries = 0; if (now - o.itemLogAt > 5000) { o.itemLogAt = now; Log("bots: P%d item switch: can't get back to the bow (item %d); leaving it for 30 s", pn, me.equipped); } }
            else if (now >= o.bowFixAt) {
                o.bowFixAt = now + 700; ++o.bowTries; o.bowTapAt = now;
                if (now - o.itemLogAt > 5000) { o.itemLogAt = now; Log("bots: P%d item switch: item %d is selected, going back to the bow with %s", pn, me.equipped, CycleName(CycleBtn(me, 1))); }
            }
            if (now - o.bowTapAt < 80 && o.bowTapAt) { VPadState w2 = out; w2.buttons |= CycleBtn(me, 1); return w2; }
        } else if (me.equipped == 1) { o.bowTries = 0; }
        if (!o.pot && freeHands) {
            int useItem = 0; const char* why = "";
            if (me.horn && now >= o.hornNext) {   // scripted progress use: not throttled by itemNext
                // spots: LEVEL20 Hawkster hut / LEVEL31 top of Snow World (stand in p_game.mud), LEVEL45 Flooded Temple
                // (p_game.bossdoor1 closed; the horn on frame 37 opens it from anywhere in the level)
                bool inMud = gs.mudKnown && fabsf(me.x - gs.mudX) < (gs.mudW > 0 ? gs.mudW / 2 : 60) - 4 && fabsf(me.y - gs.mudY) < (gs.mudH > 0 ? gs.mudH / 2 : 40) - 2;
                if ((gs.level == 20 || (gs.level == 31 && gs.hawksterFound != 1)) && inMud) { useItem = 6; why = "at the Hawkster mud"; }
                else if (gs.level == 45 && gs.bossDoorKnown && gs.bossDoorClosed) { useItem = 6; why = "to open the Flooded Temple door"; }
                // (no combat use: PLAYER horn frame 14 sets force_y on the player blowing it, i.e. it launches the
                // blower upward, not enemies)
            }
            if (useItem) {
                a.qn = 0; a.combo.on = false;
                o.pot = 1; o.potItem = useItem; o.potPrev = me.bow ? 1 : me.equipped; o.potPresses = 0; o.potAt = now; o.potCount = 0;
                LogDiag("ai: P%d %s %s", pn, useItem == 6 ? "horn" : "boomerang", why);
                if (now - o.itemLogAt > 5000) { o.itemLogAt = now; Log("bots: P%d item switch: %s %s (item %d -> %d); holding for %d s afterwards, then back to the bow", pn, useItem == 6 ? "horn" : "boomerang", why, me.equipped, useItem, (int)(kItemHoldMs / 1000)); }
            }
        }
        if (o.pot) {
            a.nextPotion = now + 3000; a.nextCycle = now + 3000;     // keep the core from cycling items while we drink
            if (me.beefy && o.potItem == 11 && o.pot >= 2) { o.pot = 0; }  // sandwich already taken; punch, don't RB-back
            VPadState w; w.lx = out.lx; w.ly = out.ly;             // keep moving / dodging, our buttons only
            ULONGLONG e = now - o.potAt;
            auto press = [&](WORD b) { o.potAt = now; e = 0; ++o.potPresses; (void)b; };
            if (o.pot == 1) {                                     // RB until the potion is the selected item
                if (me.equipped == o.potItem && e >= 250) { o.pot = 2; o.potAt = now; e = 0; }
                else if (o.potPresses >= 8) { LogDiag("ai: P%d couldn't find the %s with RB (item %d); giving up", pn, o.potItem == 8 ? "bomb" : o.potItem == 6 ? "horn" : o.potItem == 3 ? "boomerang" : "potion", me.equipped); o.pot = 4; o.potPresses = 0; o.potAt = now; }
                else if (e >= 350) press(CycleBtn(me, o.potItem));
                if (o.pot == 1 && now - o.potAt < 80 && o.potPresses) w.buttons = CycleBtn(me, o.potItem);
            } else if (o.pot == 2) {                              // drink
                if (e < 100) w.buttons = kPadB;
                else if (e >= 600) {
                    if (o.potItem == 8) LogDiag("ai: P%d %s (%d -> %d bombs)", pn, me.bombs < o.potCount ? "threw a bomb" : "pressed B (no bomb thrown?)", o.potCount, me.bombs);
                    else if (o.potItem == 11) LogDiag("ai: P%d %s (%d -> %d sandwiches)", pn, me.beefies < o.potCount ? "ate a sandwich" : "pressed B (no sandwich used?)", o.potCount, me.beefies);
                    else if (o.potItem == 6) LogDiag("ai: P%d blew the horn", pn);
                    else if (o.potItem == 3) LogDiag("ai: P%d threw the boomerang", pn);
                    else LogDiag("ai: P%d %s (%d -> %d potions)", pn, me.potions < o.potCount ? "drank a potion" : "pressed B (no potion used?)", o.potCount, me.potions);
                    o.pot = 4; o.potPresses = 0; o.potAt = now;
                }
            } else if (o.pot == 4) {                              // RB back to the previous item (the bow)
                bool back = o.potPrev == 0 || o.potPrev == o.potItem || me.equipped == o.potPrev;
                auto done = [&]() { o.pot = 0;
                    if (o.potItem == 8) { o.bombNext = now + 20000; o.itemNext = now + kItemHoldMs; }
                    else if (o.potItem == 6) { o.hornNext = now + 12000; }   // scripted use: no combat-item hold
                    else if (o.potItem == 3) { o.boomNext = now + 40000; o.itemNext = now + kItemHoldMs; }   // the boomerang: rarely
                    else if (o.potItem != 11) o.potNext = now + 8000;   // potions are for emergencies: 8 s between drinks
                    if (o.potItem != 9 && o.potItem != 11 && now - o.itemLogAt > 3000) { o.itemLogAt = now; Log("bots: P%d item switch: back on item %d%s after a special use (next special use in %d s)", pn, me.equipped, me.equipped == 1 ? " (the bow)" : "", (int)(kItemHoldMs / 1000)); } };
                if (back && now - o.potAt >= 250) {
                    if (o.potPrev && o.potPrev != o.potItem) LogDiag("ai: P%d back to item %d%s", pn, me.equipped, me.equipped == 1 ? " (the bow)" : "");
                    done();
                } else if (o.potPresses >= 8) { LogDiag("ai: P%d couldn't get back to item %d (item %d)", pn, o.potPrev, me.equipped); done(); }
                else if (!back && now - o.potAt >= 350) press(CycleBtn(me, o.potPrev ? o.potPrev : 1));
                if (o.pot == 4 && now - o.potAt < 80 && o.potPresses) w.buttons = CycleBtn(me, o.potPrev ? o.potPrev : 1);
            }
            if (o.pot) return w;
        }
    }
    if (!gs.river) return out;
    // ---- Catfish (see gamestate.h): hairballs first, dodge the charge, keep moving through the bear slap,
    //      unload while he's stunned (cannon), else guard (LT) in the boat's lane so the cannonball lines up with him
    if (gs.catKnown) {
        // mode 4 -> 2 -> 1 (the 2 lasts one frame, so 4 -> 1 too) = punch2_1, the bear slap; 6 -> 1 = punch2_2, the charge
        if ((o.catPrevMode == 2 || o.catPrevMode == 4) && gs.catMode == 1 && gs.catStun <= 0) { o.bearUntil = now + 3500; LogDiag("ai: P%d catfish bear slap: keep moving, no guard", pn); }
        if (gs.catMode != 1 || gs.catStun > 0) { if (gs.catMode != 1 && gs.catMode != 2) o.bearUntil = 0; }
        o.catPrevMode = gs.catMode; o.catSeen = now;
        auto state = [&](int st, const char* what) { if (o.catState != st) { o.catState = st; LogDiag("ai: P%d catfish: %s", pn, what); } };
        // while this layer steers (guard stops walking), keep the brain's stuck / pin guesses from firing
        auto calm = [&]() { a.progAt = now; a.progX = me.x; a.progY = me.y; a.stuckJumps = 0; a.failedJumps = 0; a.pinGuess = false; a.blkAt = now; };
        const float dyCat = me.y - gs.catY;
        // 1) a hairball: break it (top priority - the boat crew can only fire the cannon if it doesn't reach the boat)
        if (gs.hairOn) {
            float hx = gs.hairX - 3.f * 30.f * 0.15f, hy = gs.hairY;   // lead it a little (x-3/frame toward the boat)
            float tx = hx - 50, dx = tx - me.x, dy = hy - me.y;           // stand just left of it, facing right (toward it)
            bool charging = gs.catMoveDir != 0 && fabsf(dyCat) < 30;
            if (!charging) {
                state(1, "hairball! going to break it");
                VPadState h;
                if (fabsf(dx) > 22 || fabsf(dy) > 8) { h.lx = StickTo(dx, 6); h.ly = StickTo(-dy, 3); }
                if (me.facing != 1 && fabsf(dy) <= 8 && fabsf(dx) <= 40) h.lx = 20000;   // turn toward it
                if (fabsf(gs.hairX - me.x) < 85 && fabsf(dy) < 14 && (gs.hairX - me.x) * me.facing > 0 && ((now / 90) % 2 == 0)) h.buttons = kPadX;
                calm(); return h;
            }
        }
        // 2) the charge (hp < 50 %): he rams along his lane at 20 px/frame; get > 20 px out of it
        if (gs.catMoveDir != 0 && fabsf(dyCat) < 34 && (me.x - gs.catX) * gs.catMoveDir > -150 && fabsf(me.x - gs.catX) < 900 && me.bodyY > -250) {
            state(2, "charging at us: stepping out of his lane");
            VPadState c; c.lx = 0; c.ly = dyCat >= 0 ? -32000 : 32000;    // ly < 0 = down (bigger y)
            calm(); return c;
        }
        if (gs.catMoveDir != 0 && fabsf(dyCat) < 75 && (me.x - gs.catX) * gs.catMoveDir > -150 && fabsf(me.x - gs.catX) < 900) {
            calm(); return VPadState();                                    // out of his lane: hold here until he's past
        }
        // 3) the bear slap: guard doesn't block it; keep moving, don't attack
        if (o.bearUntil > now && gs.catStun <= 0) {
            state(3, "bear slap: moving, not guarding");
            VPadState b;
            b.ly = ((now / 450) % 2) ? 32000 : -32000;
            float tx = gs.catX - 380; b.lx = StickTo(tx - me.x, 30);
            calm(); return b;
        }
        // 4) stunned: let the fight brain unload on him (combos, magic by the magic-vs-weapon rule); back off as he wakes
        if (gs.catStun > 18) { state(4, "stunned: attacking"); return out; }
        if (gs.catStun > 0) {
            state(5, "waking up: backing off");
            VPadState b; b.lx = StickTo(gs.catX - 330 - me.x, 20); b.ly = StickTo(-(gs.boatY - me.y), 6);
            if (fabsf(gs.catX - me.x) < 300) b.lt = 255;
            calm(); return b;
        }
        // 5) phase 1/2 default: the boat's lane in front of the boat; guard his jabs (hits outside a stun do 25 %)
        bool raftNear = false;                                               // a free raft close by: board it first (raft code below)
        if (!(me.horsePtr && me.horseChase) && now >= o.raftNoSeek && a.qn == 0 && !a.combo.on && !(gs.catMode == 4 && fabsf(dyCat) < 45 && gs.catX - me.x < 340))
            for (int i = 0; i < gs.raftCount; ++i) if (!gs.rafts[i].ridden && gs.rafts[i].onScreen && fabsf(gs.rafts[i].x - me.x) + fabsf(gs.rafts[i].y - me.y) < 220) raftNear = true;
        if (!raftNear) {
            const float laneY = gs.boatY + (slot - 1) * 7.f;
            // the hairball spawns at boss.x - 250 = (his prey).x - 50 and breaks on the boat at boat.x + 200 (x-3/frame), so
            // standing ~400+ px past the boat leaves ~1.5 s to break it
            float tx = gs.boatX + 420 + 25 * slot;
            if (tx > gs.catX - 230) tx = gs.catX - 230;                      // never inside his jab reach
            if (gs.edgesKnown && tx < gs.edgeL + 30) tx = gs.edgeL + 30;
            float dx = tx - me.x, dy = laneY - me.y;
            VPadState g;
            if (fabsf(dx) > 25 || fabsf(dy) > 6) { g.lx = StickTo(dx, 12); g.ly = StickTo(-dy, 3); }
            else if (me.facing != 1) g.lx = 20000;                           // face him
            const bool jabZone = fabsf(dyCat) < 45 && gs.catX - me.x < 340 && gs.catX - me.x > -60;
            // guard once in place (guarding stops walking), or right away while a punch is coming out (busy)
            if (jabZone && ((gs.catMode == 4 && fabsf(dy) <= 10 && fabsf(dx) <= 60) || gs.catBusy)) { g.lt = 255; g.lx = 0; g.ly = 0; }
            state(gs.catMode >= 5 || gs.catHp < gs.catHpMax * 0.5f ? 7 : 6, gs.catMode >= 5 || gs.catHp < gs.catHpMax * 0.5f
                ? "phase 2: waiting in front of the boat to sidestep his charge" : "guarding in the boat's lane, waiting for a hairball");
            if (now - o.catLogAt > 8000) { o.catLogAt = now; LogDiag("ai: P%d catfish mode %d stun %d hp %d/%d; me (%d,%d) target (%d,%d)%s", pn, gs.catMode, gs.catStun,
                (int)gs.catHp, (int)gs.catHpMax, (int)me.x, (int)me.y, (int)tx, (int)laneY, g.lt ? " guarding" : ""); }
            calm(); return g;
        }
    } else if (o.catState >= 0 && now - o.catSeen > 3000) { LogDiag("ai: P%d catfish fight over", pn); o.catState = -1; o.catPrevMode = -1; }
    // ---- river: rafts
    const bool onRaft = me.horsePtr && me.horseChase;
    if (onRaft) { if (o.raftP != me.horsePtr) { o.raftP = me.horsePtr; o.raftSince = now; LogDiag("ai: P%d is on a raft", pn); } g_raftClaim[slot] = 0; }
    else if (o.raftP) { LogDiag("ai: P%d is off the raft (%d s on it)", pn, (int)((now - o.raftSince) / 1000)); o.raftP = 0; o.raftNoSeek = now + 3000; }
    bool foeNear = false;
    for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i]; if (e.health > 0 && fabsf(e.x - me.x) < 140 && fabsf(e.y - me.y) < 40) foeNear = true; }
    bool rockLane = false;
    for (int i = 0; i < gs.rockCount; ++i) { float dx = gs.rocks[i].x - me.x; if (dx > -20 && dx < 500 && fabsf(gs.rocks[i].y - me.y) < 26) rockLane = true; }
    if (!onRaft && !foeNear && !rockLane && a.qn == 0 && !a.combo.on && now >= o.raftNoSeek && g_door[slot].released && a.mode != kRevive) {
        int best = -1; float bd = gs.catKnown ? 220.f : 320.f;
        for (int i = 0; i < gs.raftCount; ++i) { const auto& R = gs.rafts[i];
            if (R.ridden || !R.onScreen) continue;
            bool taken = false;
            for (int k = 0; k < kBotSlotCount; ++k) if (k != slot && g_raftClaim[k] == R.ptr && now - g_raftClaimAt[k] < 1000) taken = true;
            if (lead && !lead->horsePtr && fabsf(lead->x - R.x) + fabsf(lead->y - R.y) < 120) taken = true;   // P1 is going for it
            if (taken) continue;
            float d = fabsf(R.x - me.x) + 2 * fabsf(R.y - me.y);
            if (d < bd) { bd = d; best = i; } }
        if (best >= 0) {
            const auto& R = gs.rafts[best];
            if (g_raftClaim[slot] != R.ptr) { g_raftClaim[slot] = R.ptr; o.raftTries = 0; o.raftPressAt = 0; o.raftSince = now;
                LogDiag("ai: P%d goes for the raft at (%d,%d)", pn, (int)R.x, (int)R.y); }
            g_raftClaimAt[slot] = now;
            if (now - o.raftSince > 9000 || o.raftTries >= 3) { LogDiag("ai: P%d gives up on that raft", pn); g_raftClaim[slot] = 0; o.raftNoSeek = now + 8000; return out; }
            const DWORD age = (DWORD)now - gs.tick < 400 ? (DWORD)now - gs.tick : 0;
            float rx = R.x - 4.f * 30.f * age / 1000.f;            // it drifts left ~4 px/frame while free
            float dx = rx - me.x, dy = R.y - me.y;
            rx -= Clampf(fabsf(dx) / 250.f, 0, 1) * 60.f;           // lead it a little
            dx = rx - me.x;
            VPadState w;
            if (fabsf(dx) < 30 && fabsf(dy) < 12) {
                if (!me.jumping && now - o.raftPressAt > 900) { o.raftPressAt = now; ++o.raftTries; }
            } else { w.lx = StickTo(dx, 4); w.ly = StickTo(-dy, 3); }
            if (o.raftPressAt && now - o.raftPressAt < 130) w.buttons = kPadA;      // jump on (needs rising, |dx|<50, |dy|<20)
            return w;
        }
        g_raftClaim[slot] = 0;
    }
    // ---- river: rocks (f_RockScroll: hits a player on the ground with rock.x-100 < x < rock.x, |dy| < 10)
    for (int i = 0; i < gs.rockCount; ++i) {
        const auto& K = gs.rocks[i];
        float dx = K.x - me.x, dy = me.y - K.y;
        if (dx < -10 || dx > 420 || fabsf(dy) > 22) continue;
        if (dx < 160 && fabsf(dy) < 12 && !me.jumping && now - o.rockJumpAt > 600) {   // too late to step aside: jump it
            o.rockJumpAt = now; LogDiag("ai: P%d jumps a rock %d px ahead", pn, (int)dx);
        }
        out.ly = dy >= 0 ? -32000 : 32000;                         // step out of its lane (ly > 0 = up = smaller y)
        if (now - o.rockLogAt > 3000) { o.rockLogAt = now; LogDiag("ai: P%d steps out of a rock's lane (%d px ahead, %d px off)", pn, (int)dx, (int)dy); }
        break;
    }
    if (o.rockJumpAt && now - o.rockJumpAt < 120) out.buttons |= kPadA;
    return out;
}

// ---------------------------------------------------------------- v0.6.4 post layer
// Runs on the finished output of the v0.6.3 layer. Only acts in these cases:
//  * engulfed by a cave slime (player clip frame 187 "blobbed" / 188 "beefy_blobbed", player.hostage = the slime): the
//    frame's sub-clip steps on alternating stick R,L,R,L,R,L,R,L (one step per game frame with the right key down), then
//    the slime lets go. Full right / full left every 50 ms, nothing else (overrides every other layer);
//  * an enemy projectile (gs.projs: arrows, daggers, magic bolts, fire, poison - blockable ones only) in the bot's lane
//    (|dy| < 14; it hits at |dy| < 10) coming at it and about to hit (0.45 s or less): face it, hold LT until it's gone
//    (f_ProjectileHit: blocking + facing it = blocked). At most 0.9 s per guard, then 0.6 s without (no turtling);
//    not while jumping, riding, climbing, reviving, using an item, in a shop or in the Catfish fight.
struct Ov4 { int catLog = 0; ULONGLONG catLogAt = 0, catFireAt = 0, ripLogAt = 0, ripTapAt = 0; ULONGLONG blobAt = 0, guardAt = 0, guardEnd = 0, guardCool = 0, guardLogAt = 0, turnAt = 0; int guardDir = 0, guards = 0; ULONGLONG parLogAt = 0, parBombAt = 0, parBeamAt = 0, parShotAt = 0, geyserAt = 0, gooAt = 0, acidAt = 0, parFrontAt = 0, bossLogAt = 0, bossAtkSeen = 0, punishUntil = 0, juggleNext = 0, bossCastNext = 0; int bossLog = 0; int parLog = 0; ULONGLONG digTapAt = 0, digLogAt = 0, digAt = 0, digLootUntil = 0; int digPrev = 0, digPhase = 0, digPresses = 0; ULONGLONG wormAt = 0, wormFleeUntil = 0, wormHelpAt = 0; float wormX = 0, wormY = 0; };
static Ov4 g_ov4[kBotSlotCount];
static bool g_digOn[kBotSlotCount]; static float g_digCX[kBotSlotCount], g_digCY[kBotSlotCount];
extern "C" bool cb_DigBusy(int slot) { return g_digOn[slot] || g_ov4[slot].digPhase != 0; }
static int g_catClaim[kBotSlotCount] = { -1, -1, -1 }, g_catClaim2[kBotSlotCount] = { -1, -1, -1 }; static ULONGLONG g_catClaimAt[kBotSlotCount];

// Enemy types that take magic much better than melee. Identified by enemy.e_type
// (for e_human spawns this is the helmet id). f_SpawnBrute sets helmet/e_type = 14
// and resists[DMG_MELEE] = 80 (other elements 50); LEVEL58 then calls f_MakeEnemyBeefy
// (beefy = true). The clip itself is the shared "e_human" sprite, so e_type is the
// discriminator. Add a row here when we find another type that's weak to magic.
struct MagicWeakType { const char* name; int eType; };
static const MagicWeakType kMagicWeak[] = {
    { "brute", 14 },
};
static const char* MagicWeakName(const GsThing& e) {
    if (e.health <= 0) return nullptr;
    for (const auto& t : kMagicWeak) if (e.eType == t.eType) return t.name;
    return nullptr;
}

static VPadState BotAiTickLayer(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now) {
    Ov4& q = g_ov4[slot]; Ov& o = g_ov[slot]; Ai& a = g_ai[slot]; const int pn = slot + 2;
    // Sand worm / antlion grab: wiggle first, before Core/063 can start a potion or attack.
    // PLAYER "antlion" (clip 163, DefineSprite_1671): frames 6/8/10/12 need stick right,
    // 7/9/11/13 need left (Key.isDown, not an edge). Follow bodyFrame when it's 6..13
    // (the yellow arrow flips with those frames); otherwise alternate every 50 ms starting right.
    if (gs.inLevel && !gs.vsFight && gamePad >= 0 && gamePad < 4) {
        const GsPlayer& g = gs.players[gamePad];
        if (g.present && g.alive && g.health > 0 && (g.antlion || g.frozen)) {
            const bool frz = !g.antlion;   // v0.7.0 ice freeze: same alternating stick R,L,R,... as the antlion
            if (!q.wormAt) {
                q.wormAt = now; q.guardAt = 0; q.digPhase = 0;
                if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                if (g.captor) { q.wormX = g.captorX; q.wormY = g.captorY; }
                else { q.wormX = g.x; q.wormY = g.y; }
                if (frz) Log("ai: P%d is frozen in ice; wiggling the stick right/left to break out", g.num ? g.num : pn);
                else Log("ai: P%d is grabbed by a sand worm (antlion); wiggling the stick right/left to get out", g.num ? g.num : pn);
            }
            a.progAt = now; a.progX = g.x; a.progY = g.y; a.stuckJumps = 0; a.failedJumps = 0; a.pinGuess = false; a.blkAt = now;
            bool wantRight = frz ? ((g.bodyFrame >= 8 && g.bodyFrame <= 16) ? (g.bodyFrame % 2 == 0) : (((now - q.wormAt) / 50) % 2 == 0))
                : (g.bodyFrame >= 6 && g.bodyFrame <= 13)
                ? (g.bodyFrame % 2 == 0)
                : (((now - q.wormAt) / 50) % 2 == 0);
            VPadState w; w.lx = wantRight ? 32000 : -32000;
            return w;
        }
    }
    VPadState out = BotAiTickLayer063(slot, gamePad, gs, now);
    if (!gs.inLevel || gs.vsFight) { q.blobAt = 0; q.guardAt = 0; q.wormAt = 0; q.wormFleeUntil = 0; return out; }
    bool isBot[4] = {}; bool fb;
    int mi = MapPlayers(gs, slot, gamePad, isBot, fb);
    if (mi < 0) return out;
    const GsPlayer& me = gs.players[mi];
    if (!me.alive || me.health <= 0) { q.blobAt = 0; q.guardAt = 0; q.wormAt = 0; q.wormFleeUntil = 0; return out; }
    // trailing-edge clamp: never run off the screen edge opposite P1 (gold behind the group, or unstick
    // walking back along P1's old path, put P2 on the left edge at 12:29:32 while the party was at the right).
    // Revive is a strong reason to keep going that way; blob/bat/catapult/buried handle themselves below.
    if (gs.edgesKnown && !(a.qn && a.qKind == kQRevive) && a.reviveTarget < 0
        && !me.blobbed && !me.antlion && !me.batHead && !me.buried && !me.onCatapult) {
        const GsPlayer* leadT = nullptr;
        for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { leadT = &gs.players[i]; break; }
        if (leadT) {
            // only the last ~24 px of the walkable edge (an 80 px pad was catching mounts / pickups
            // still clearly on screen, e.g. a horse 40 px inside edgeR). The 12:29 screenshot bot
            // was already left of edgeL, which this still catches.
            bool awayLeft  = leadT->x > me.x + 40 && me.x <= gs.edgeL + 24 && out.lx < 0;
            bool awayRight = leadT->x < me.x - 40 && me.x >= gs.edgeR - 24 && out.lx > 0;
            if (awayLeft || awayRight) {
                out.lx = (SHORT)(awayLeft ? 32000 : -32000);
                if (now - a.edgeLogAt > 2500) { a.edgeLogAt = now;
                    LogDiag("ai: P%d at the trailing edge; turning back toward P1", pn); }
            }
        }
    }
    // lava geysers: f_FireBurnHit is |dy|<10 and |dx|<halfW, 5 dmg + juggle + fire. Step in depth
    // out of the lane; keep attacking (no LT, don't clear the pad). Leave lx alone so the trailing-
    // edge clamp above still holds and we don't run off the group.
    if (!me.blobbed && !me.antlion && !me.batHead && !me.buried && !me.onCatapult) {
        int gi = -1; float best = 1e9f;
        for (int i = 0; i < gs.geyserCount; ++i) {
            const auto& G = gs.geysers[i];
            if (!G.erupting) continue;
            float dx = fabsf(me.x - G.x), dy = fabsf(me.y - G.y);
            if (dx > G.halfW + 24 || dy > 16) continue;
            float threat = dy + 0.15f * dx;
            if (threat < best) { best = threat; gi = i; }
        }
        if (gi >= 0) {
            const auto& G = gs.geysers[gi];
            out.ly = (me.y >= G.y) ? (SHORT)-32000 : (SHORT)32000;   // stick down = larger y
            if (now - q.geyserAt > 1500) { q.geyserAt = now;
                LogDiag("ai: P%d sidesteps a lava geyser at (%d,%d)", pn, (int)G.x, (int)G.y); }
        }
    }
    // ---- factory hazards (LEVEL58 industrial_poison streams + spike crushers / acid pool).
    // Goo: blobs fly horizontally (speed ±12, 40-90 dmg). If this bot is in a goo lane or one
    // is incoming, hold LT facing the source (user-approved exception to no-cower) and walk in
    // depth toward the upper clear path / P1's lane. Release LT once out. Continuous streams
    // keep the guard up (no 0.9 s cap). Revives in the goo still happen; LT is held between Ys.
    // Acid: off the walkway (the depth band of p_game.spike1..6) in their x-span is the pool.
    // Treat it as no-go: walk the shortest path onto the walkway (usually depth), don't chase
    // enemies, don't stuck-jump. Under a dropping crusher (|dx|<70, frame 3..50 or body coming
    // down), step along the walkway. Revive a teammate in the acid only if they're close enough
    // to the walkway to get out, then leave right away.
    if (!me.blobbed && !me.antlion && !me.batHead && !me.buried && !me.onCatapult && me.bodyY > -40) {
        const GsPlayer* leadF = nullptr;
        for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { leadF = &gs.players[i]; break; }
        auto inAcid = [&](float x, float y) -> bool {
            // Leave only once we're clearly on the walkway (not just at the 22 px lip).
            return gs.acidRoom && x >= gs.acidX0 && x <= gs.acidX1 && fabsf(y - gs.walkY) > 12;
        };
        bool acid = inAcid(me.x, me.y);
        int gooI = -1; float gooBest = 1e9f;
        for (int i = 0; i < gs.projCount; ++i) {
            const auto& P = gs.projs[i];
            if (!P.poison || P.vx == 0) continue;
            float dy = fabsf(me.y - P.y);
            if (dy > 28) continue;
            float dx = me.x - P.x;
            bool incoming = P.vx * dx > 0;          // moving toward the bot
            bool overlap = fabsf(dx) < (P.w > 0 ? P.w : 12) + 40;
            if (!(incoming || overlap || dy < 18)) continue;
            float t = incoming ? (fabsf(dx) / fabsf(P.vx)) : 0;
            if (t < gooBest) { gooBest = t; gooI = i; }
        }
        bool goo = gooI >= 0;
        // Still walking up to P1's clear path: keep treating this as goo so LT stays held
        // until we actually get there (the user asked to guard until the upper path).
        if (!goo && gs.poisonCount && leadF && fabsf(leadF->y - me.y) > 16) {
            float best = 1e9f;
            for (int i = 0; i < gs.projCount; ++i) {
                const auto& P = gs.projs[i];
                if (!P.poison) continue;
                float d = fabsf(me.x - P.x) + fabsf(me.y - P.y);
                if (d < best) { best = d; gooI = i; }
            }
            if (gooI >= 0) goo = true;
        }
        // dropping crusher overhead
        int crush = -1;
        if (gs.spikeCount) {
            for (int i = 0; i < gs.spikeCount; ++i) {
                const auto& S = gs.spikes[i];
                if (!S.active) continue;
                bool dropping = (S.frame >= 3 && S.frame <= 50) || S.bodyY > -80;
                if (!dropping) continue;
                if (fabsf(me.x - S.x) < 70 && fabsf(me.y - S.y) < 28) { crush = i; break; }
            }
        }
        bool reviving = (a.qn && a.qKind == kQRevive) || a.reviveTarget >= 0;
        if (acid && reviving) {
            // only finish a revive in the acid if the teammate is close to the walkway
            int ti = a.reviveTarget;
            if (ti >= 0 && ti < 4) {
                const GsPlayer& t = gs.players[ti];
                if (inAcid(t.x, t.y) && fabsf(t.y - gs.walkY) > 80) {
                    a.qn = 0; a.combo.on = false; a.reviveTarget = -1; reviving = false;
                    if (now - q.acidAt > 2000) { q.acidAt = now; LogDiag("ai: P%d skips a revive deep in the acid", pn); }
                }
            }
            if (reviving) {
                VPadState w = out;
                if (goo && !(w.buttons & kPadY)) w.lt = 255;
                w.ly = StickTo(-(gs.walkY - me.y), 3);
                a.progAt = now; a.progX = me.x; a.progY = me.y; a.stuckJumps = 0;
                return w;
            }
        }
        if (acid && !reviving) {
            VPadState w;
            float ty = gs.walkY - me.y;
            w.ly = (fabsf(ty) > 4) ? (SHORT)(ty < 0 ? 32000 : -32000) : 0;   // stick up = smaller y
            // also ease toward P1 along the walkway once we're close in depth
            if (leadF && fabsf(ty) < 18) w.lx = StickTo(leadF->x - me.x, 8);
            if (crush >= 0) {
                float away = me.x >= gs.spikes[crush].x ? 80.f : -80.f;
                w.lx = StickTo(away, 4);
            }
            if (goo) {
                const auto& P = gs.projs[gooI];
                int face = P.vx < 0 ? 1 : -1;       // coming from the right if vx < 0
                if (me.facing != face && me.facing != 0) { w.lx = (SHORT)(face * 20000); w.buttons = 0; }
                else w.lt = 255;
            }
            if (now - q.acidAt > 2000) { q.acidAt = now;
                LogDiag("ai: P%d leaves the acid toward the walkway (y %d -> %d)", pn, (int)me.y, (int)gs.walkY); }
            a.progAt = now; a.progX = me.x; a.progY = me.y; a.stuckJumps = 0; a.failedJumps = 0;
            a.qn = 0; a.combo.on = false;
            return w;
        }
        if (goo) {
            const auto& P = gs.projs[gooI];
            int face = P.vx < 0 ? 1 : -1;
            float safeY = me.y;
            if (leadF && fabsf(leadF->y - P.y) > 28) safeY = leadF->y;
            else safeY = (P.y >= me.y) ? me.y - 40 : me.y + 40;   // step out of the lane, prefer up if tied later
            if (leadF && fabsf(leadF->y - P.y) > 28) safeY = leadF->y;
            VPadState w = out;
            if (me.facing != face && me.facing != 0 && !reviving) w.lx = (SHORT)(face * 20000);
            w.ly = StickTo(-(safeY - me.y), 3);
            if (reviving) {
                // keep any Y press from the revive queue; hold LT between hits
                if (!(w.buttons & kPadY)) w.lt = 255;
            } else {
                w.lt = 255;
                // don't let a fight combo eat the guard
                if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
            }
            if (now - q.gooAt > 2000) { q.gooAt = now;
                LogDiag("ai: P%d guards (LT) against industrial poison and moves to the clear path (y %d)", pn, (int)safeY); }
            a.progAt = now; a.progX = me.x; a.progY = me.y; a.stuckJumps = 0;
            return w;
        }
        if (crush >= 0 && !reviving) {
            VPadState w;
            float away = me.x >= gs.spikes[crush].x ? 80.f : -80.f;
            w.lx = StickTo(away, 4);
            w.ly = StickTo(gs.walkY - me.y, 3);
            if (now - q.acidAt > 2000) { q.acidAt = now;
                LogDiag("ai: P%d steps out from under a dropping crusher at (%d,%d)", pn, (int)gs.spikes[crush].x, (int)gs.spikes[crush].y); }
            a.qn = 0; a.combo.on = false; a.progAt = now; a.progX = me.x; a.progY = me.y; a.stuckJumps = 0;
            return w;
        }
        // already on the walkway in an acid room: don't wander off it toward an enemy in the pool
        if (gs.acidRoom && me.x >= gs.acidX0 && me.x <= gs.acidX1 && fabsf(me.y - gs.walkY) <= 12 && !reviving) {
            if (out.ly) {
                float nextY = me.y + (out.ly < 0 ? 6.f : -6.f);   // ly < 0 is stick down = larger y? wait stick up (ly>0) = smaller y
                // out.ly > 0 => moving toward smaller y; out.ly < 0 => larger y
                nextY = me.y + (out.ly > 0 ? -8.f : (out.ly < 0 ? 8.f : 0));
                if (fabsf(nextY - gs.walkY) > 12) out.ly = 0;
            }
        }
    }
    auto calm = [&]() { a.progAt = now; a.progX = me.x; a.progY = me.y; a.stuckJumps = 0; a.failedJumps = 0; a.pinGuess = false; a.blkAt = now; };
    // ---- engulfed by a slime: wiggle left/right
    if (me.blobbed) {
        if (!q.blobAt) { q.blobAt = now; q.guardAt = 0; if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
            Log("ai: P%d is engulfed by a slime: wiggling the stick right/left to get out", pn); }
        calm();
        VPadState w; w.lx = (((now - q.blobAt) / 50) % 2 == 0) ? 32000 : -32000;
        return w;
    }
    if (q.blobAt) { Log("ai: P%d is out of the slime (%d ms)", pn, (int)(now - q.blobAt)); q.blobAt = 0; calm(); }
    // ---- just escaped the sand worm: step out of the burrow / pit (f_AntlionPit sucks
    //      toward the center; the head can re-grab at |dx|<50, |dy|<25 after shot_timer).
    if (q.wormAt && !me.antlion) {
        Log("ai: P%d is free of the sand worm (%d ms); stepping out of the burrow", pn, (int)(now - q.wormAt));
        q.wormFleeUntil = now + 1200; q.wormAt = 0; calm();
    }
    if (q.wormFleeUntil && now < q.wormFleeUntil && !me.antlion && !me.blobbed) {
        float dx = me.x - q.wormX, dy = me.y - q.wormY;
        if (fabsf(dx) < 90.f || fabsf(dy) < 50.f) {
            VPadState w;
            if (fabsf(dx) >= 6.f) w.lx = dx > 0 ? 32000 : -32000;
            else w.lx = 32000;
            if (fabsf(dy) >= 6.f) w.ly = dy > 0 ? (SHORT)-32000 : (SHORT)32000;  // ly>0 = smaller y
            a.qn = 0; a.combo.on = false; calm();
            return w;
        }
        q.wormFleeUntil = 0;
    }
    // ---- a teammate is in a sand worm: attack the holder if we're close
    if (!me.antlion && !me.blobbed && !me.batHead && !me.buried && !me.onCatapult && !o.pot && !me.ripping) {
        const GsThing* worm = nullptr; float best = 1e9f;
        for (int i = 0; i < 4; ++i) {
            const GsPlayer& al = gs.players[i];
            if (!al.present || !al.alive || !al.antlion) continue;
            for (int e = 0; e < gs.enemyCount; ++e) {
                const GsThing& t = gs.enemies[e];
                if (t.health <= 0 || !t.onScreen) continue;
                float d = fabsf(t.x - al.x) + fabsf(t.y - al.y);
                if (al.captor) {
                    float dc = fabsf(t.x - al.captorX) + fabsf(t.y - al.captorY);
                    if (dc < d) d = dc;
                }
                if (t.holding) d -= 200.f;
                if (d < best) { best = d; worm = &t; }
            }
        }
        if (worm) {
            float dx = worm->x - me.x, dy = worm->y - me.y;
            float adx = fabsf(dx), ady = fabsf(dy);
            if (adx < 400.f && ady < 200.f) {
                VPadState w;
                if (adx > 36.f) w.lx = dx > 0 ? 32000 : -32000;
                if (ady > 12.f) w.ly = dy > 0 ? (SHORT)-32000 : (SHORT)32000;
                if (adx <= 70.f && ady <= 30.f) {
                    int face = dx >= 0 ? 1 : -1;
                    if (me.facing && me.facing != face) w.lx = (SHORT)(face * 20000);
                    else w.buttons = kPadX;
                }
                if (now - q.wormHelpAt > 2000) { q.wormHelpAt = now;
                    LogDiag("ai: P%d attacks the sand worm holding a teammate at (%d,%d)", pn, (int)worm->x, (int)worm->y); }
                if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                calm();
                return w;
            }
        }
    }
    // ---- Parade (LEVEL35) carriage chase. Don't cower, don't wander off the deck, don't freeze
    //      when P1 falls off (the game launches a living player back). Boarders first; when the
    //      troll is charging, shoot him (bow / jump-arrow / RT+B) to interrupt (f_HitBoss). Short
    //      LT only for the eye beam, facing left. Sidestep conehead bombs (shadow landing).
    if (gs.parade && me.alive && me.health > 0 && !me.batHead && !me.buried && !o.pot && gs.storeCount == 0) {
        auto onDeck = [&]() -> bool {
            if (!gs.paradeDeck) return true;
            return me.y >= gs.paradeTopY - 20 && me.y <= gs.paradeBotY + 20;
        };
        auto clampDeck = [&](VPadState& w) {
            if (!gs.paradeDeck || !onDeck()) return;
            if (me.y <= gs.paradeTopY + 8 && w.ly > 0) w.ly = 0;          // stick up = smaller y
            if (me.y >= gs.paradeBotY - 8 && w.ly < 0) w.ly = 0;
            if (me.x <= gs.paradeLeftX + 12 && w.lx < 0) w.lx = 0;
            if (gs.paradeRightX > gs.paradeLeftX && me.x >= gs.paradeRightX - 12 && w.lx > 0) w.lx = 0;
        };
        // bombs: step in depth away from the landing shadow
        int bi = -1; float bd = 70;
        for (int i = 0; i < gs.bombLandCount; ++i) {
            float dx = gs.bombLands[i].x - me.x, dy = gs.bombLands[i].y - me.y;
            float d = fabsf(dx) + 2 * fabsf(dy);
            if (fabsf(dx) < 70 && fabsf(dy) < 40 && d < bd) { bd = d; bi = i; }
        }
        if (bi >= 0 && onDeck()) {
            float dy = me.y - gs.bombLands[bi].y;
            SHORT ly = dy >= 0 ? (SHORT)-32000 : (SHORT)32000;             // away in depth (stick down = larger y)
            if (gs.paradeDeck) {
                if (me.y + (ly > 0 ? -20 : 20) < gs.paradeTopY + 4) ly = -32000;
                if (me.y + (ly > 0 ? -20 : 20) > gs.paradeBotY - 4) ly = 32000;
            }
            VPadState w; w.ly = ly;
            clampDeck(w); calm();
            if (now - q.parBombAt > 1500) { q.parBombAt = now; LogDiag("ai: P%d sidesteps a bomb at (%d,%d)", pn, (int)gs.bombLands[bi].x, (int)gs.bombLands[bi].y); }
            if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
            return w;
        }
        // eye beam: face left, hold LT briefly (f_Projectile-style: _xscale < 0 + blocking)
        if (gs.paradeBeam && onDeck() && me.bodyY > -100) {
            VPadState w;
            if (me.facing >= 0) { w.lx = -20000; q.parBeamAt = now; clampDeck(w); calm(); return w; }
            w.lt = 255;
            if (!q.parBeamAt) q.parBeamAt = now;
            if (now - q.parBeamAt < 900) {
                if (now - q.parLogAt > 2000) { q.parLogAt = now; LogDiag("ai: P%d guards (LT, facing left) against the troll's eye beam", pn); }
                clampDeck(w); calm();
                if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                return w;
            }
        } else q.parBeamAt = 0;
        // stay on the deck: don't follow / revive someone who has fallen off (y well below the carriage)
        const GsPlayer* lead = nullptr;
        for (int i = 0; i < 4; ++i) if (gs.players[i].present && !isBot[i]) { lead = &gs.players[i]; break; }
        bool fallenLead = gs.paradeDeck && lead && (lead->y > gs.paradeBotY + 40);
        // close boarder on the deck
        const GsThing* board = nullptr; float boardD = 1e9f;
        for (int i = 0; i < gs.enemyCount; ++i) {
            const GsThing& e = gs.enemies[i];
            if (e.health <= 0 || !e.onScreen) continue;
            if (gs.paradeDeck && (e.y < gs.paradeTopY - 25 || e.y > gs.paradeBotY + 25)) continue;
            float d = fabsf(e.x - me.x) + 1.5f * fabsf(e.y - me.y);
            if (d < boardD) { boardD = d; board = &e; }
        }
        bool closeBoard = board && boardD < 180;
        bool shootTroll = gs.paradeTroll && (gs.paradeCharge || !closeBoard || boardD > 90);
        // charging (or troll up with no close boarder): ranged at the eye — bow, jump-arrow, or RT+B
        if (shootTroll && onDeck() && now >= q.parShotAt && !me.jumping && me.bodyY > -5
            && !(a.qn && a.qKind == kQRevive) && a.reviveTarget < 0) {
            float tx = gs.paradeTrollX - me.x, adx = fabsf(tx);
            int face = tx >= 0 ? 1 : -1;
            SHORT lx = (SHORT)(face * 22000);
            bool canBow = me.bow && me.equipped == 1 && adx > 80 && adx < 500;
            bool canMagic = me.magic >= 25 && adx > 80 && adx < 500;
            if (gs.paradeCharge && canBow && now >= a.nextJumpArrow && Chance(a, 40)) {
                q.parShotAt = now + 700; a.nextJumpArrow = now + 4000 + Rand(a) % 2000;
                LogDiag("ai: P%d jump-arrow at the troll's eye (charging, frame %d)", pn, gs.paradeLaser);
                a.qn = 0; a.combo.on = false;
                Step s[] = { { kPadA, 0, 0, lx, 0, 110 }, { 0, 0, 0, lx, 0, 180 }, { kPadB, 0, 0, lx, 0, 100 }, { 0, 0, 0, 0, 0, 400 } };
                Queue(a, s, 4, now); Running(a, now, out); clampDeck(out); calm(); return out;
            }
            if (canBow && (gs.paradeCharge || now >= a.nextArrow)) {
                q.parShotAt = now + 600; a.nextArrow = now + 900;
                if (now - q.parLogAt > 1500) { q.parLogAt = now; LogDiag("ai: P%d shoots the troll%s (%d px, hp %d)", pn, gs.paradeCharge ? " to interrupt the laser" : "", (int)adx, (int)gs.paradeTrollHp); }
                a.qn = 0; a.combo.on = false;
                Step s[] = { { 0, 0, 0, lx, 0, 80 }, { kPadB, 0, 0, lx, 0, 90 }, { 0, 0, 0, 0, 0, 180 } };
                Queue(a, s, 3, now); Running(a, now, out); clampDeck(out); calm(); return out;
            }
            if (canMagic && gs.paradeCharge && now >= a.nextCast) {
                q.parShotAt = now + 800; a.nextCast = now + 4000;
                LogDiag("ai: P%d magic projectile at the troll (charging, mp %d)", pn, (int)me.magic);
                a.qn = 0; a.combo.on = false;
                Step s[] = { { 0, 0, 255, lx, 0, 120 }, { kPadB, 0, 255, lx, 0, 130 }, { 0, 0, 0, 0, 0, 250 } };
                Queue(a, s, 3, now); Running(a, now, out); clampDeck(out); calm(); return out;
            }
            // troll in melee reach: hit him (f_HitBoss also interrupts)
            if (!gs.paradeDeck && adx < 110 && fabsf(gs.paradeTrollY - me.y) < 80) {
                q.parShotAt = now + 200;
                VPadState w; w.lx = lx; if ((now / 120) % 2 == 0) w.buttons = kPadX;
                clampDeck(w); calm(); return w;
            }
        }
        // walk toward a close boarder (core fight will punch / throw); keep us on the deck
        if (closeBoard && onDeck() && !(a.qn && a.qKind == kQRevive)) {
            float dx = board->x - me.x, dy = board->y - me.y;
            VPadState w = out;
            if (fabsf(dx) > 14) w.lx = (SHORT)(dx > 0 ? 30000 : -30000);
            if (fabsf(dy) > 8) w.ly = (SHORT)(dy < 0 ? 30000 : -30000);
            clampDeck(w); calm();
            if (now - q.parLogAt > 4000) { q.parLogAt = now; LogDiag("ai: P%d knocks a boarder off the carriage at (%d,%d)", pn, (int)board->x, (int)board->y); }
            // don't return: let the 063/core fight buttons (X/Y/throw) through, we only steer
            out.lx = w.lx; out.ly = w.ly;
            return out;
        }
        // no close boarder: stay on the deck while the troll is up (don't follow P1 off).
        // Once he's down the carriage crashes and everyone should walk into the cave with P1.
        if (onDeck() && gs.paradeDeck && gs.paradeTroll) {
            VPadState w = out;
            if (fallenLead) { w.lx = 0; w.ly = 0; }   // wait on the deck; a living P1 is launched back
            // v0.6.7 safe spot: the front (right) edge of the roof, out of the troll's fist reach; shoot back from there
            else if (gs.paradeRightX > gs.paradeLeftX + 100 && me.x < gs.paradeRightX - 60) {
                w.lx = 26000;
                if (now - q.parFrontAt > 5000) { q.parFrontAt = now; LogDiag("ai: P%d moves to the front of the carriage, out of the troll's reach", pn); }
            }
            clampDeck(w);
            out.lx = w.lx; out.ly = w.ly;
        }
    }
    // ---- v0.6.7 boss habits (from a solo all-bosses run): step out of line and punish, dodge landing markers,
    //      all-in during stun / recovery windows, air juggles. No LT here (no cowering).
    {
        bool bbusy = me.jumping || me.bodyY < -5 || me.horsePtr || me.buried || me.batHead || me.blobbed || me.antlion || a.pinned || o.climb
                  || o.pot || me.onCatapult || (a.qn && a.qKind == kQRevive) || a.reviveTarget >= 0 || gs.storeCount > 0
                  || gs.catKnown || gs.autoRun || gs.vsFight || gs.parade;
        for (int i = 0; i < 4 && !bbusy; ++i) if (g_reviverOf[i] == slot) bbusy = true;
        const GsThing* B = nullptr; float bd = 1e9f;
        if (!bbusy) for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
            if (!e.boss || e.health <= 0 || !e.onScreen) continue;
            float d = fabsf(e.x - me.x) + 2 * fabsf(e.y - me.y);
            if (d < bd) { bd = d; B = &e; } }
        auto blog = [&](int k, const char* fmt, int v1, int v2) {
            if (q.bossLog != k || now - q.bossLogAt > 2500) { q.bossLog = k; q.bossLogAt = now; LogDiag(fmt, pn, v1, v2); } };
        // (2) landing markers (crosshairs / lob shadows): step in depth away, keep the fight going
        if (!bbusy && (gs.bossFight || B)) {
            int bi = -1; float best = 1e9f;
            for (int i = 0; i < gs.bombLandCount; ++i) {
                float dx = gs.bombLands[i].x - me.x, dy = gs.bombLands[i].y - me.y;
                if (fabsf(dx) < 70 && fabsf(dy) < 40 && fabsf(dx) + 2 * fabsf(dy) < best) { best = fabsf(dx) + 2 * fabsf(dy); bi = i; } }
            if (bi >= 0) {
                VPadState w = out; w.lt = 0; w.lx = 0;
                w.ly = me.y >= gs.bombLands[bi].y ? (SHORT)-32000 : (SHORT)32000;   // stick down = larger y
                if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                blog(1, "ai: P%d steps off a landing marker at (%d,%d)", (int)gs.bombLands[bi].x, (int)gs.bombLands[bi].y);
                calm(); return w;
            }
        }
        // v0.7.3-test3: a bot on its way to a purple crystal keeps going (it still dodges markers and line attacks)
        const bool crystalGoal = a.mode == kBreak && a.crystalGoalAt && now - a.crystalGoalAt < 400;
        if (B && !bbusy) {
            const GsThing& b = *B;
            Aim m = AimAt(b, false);
            float dx = b.x - me.x, adx = fabsf(m.cx - me.x), dy = me.y - b.y;
            int lvl = gs.level;
            // straight-line / frontal attacks, grounded per boss:
            //  - punching (MAIN f_*Punch sets zone.punching), Corn slap/spin (f_PlayersToSide lane |dy| < 20)
            //  - LEVEL3 eye laser: mode 5..7 (turns to face left, eyes "laser", sweeps from the bottom) -> get behind it
            //  - LEVEL36 / LEVEL55 cyclopes: mode 5 = the charge across the screen (punch1_2)
            bool laser3 = lvl == 3 && b.mode >= 5 && b.mode <= 7;
            bool charge = (lvl == 36 || lvl == 55) && b.mode == 5;
            bool lineAtk = b.punching || b.slapping || b.spinning || laser3 || charge;
            bool vuln = b.stun > 0 || b.stunned
                     || (lvl == 10 && !b.digging && !b.spinning && !b.slapping && b.bodyY > -20)   // Corn surfaced and idle
                     || (lvl == 21 && b.mode == 4 && b.bodyY > -10);                            // Pipistrello landed
            if (lineAtk && !vuln) q.bossAtkSeen = now;
            else if (q.bossAtkSeen && now - q.bossAtkSeen < 400) { q.punishUntil = now + 1400; q.bossAtkSeen = 0; }
            bool punish = vuln || now < q.punishUntil;
            // (1) step out of line
            if (lineAtk && !vuln) {
                int face = b.facing ? b.facing : (dx < 0 ? 1 : -1);
                if (laser3) {                       // behind it (opposite the way it faces)
                    float tx = b.x - face * (m.hw + 70);
                    bool behind = (me.x - b.x) * face < -(m.hw + 30);
                    if (!behind) {
                        VPadState w; w.lx = StickTo(tx - me.x, 4); w.ly = 0;
                        if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                        blog(2, "ai: P%d gets behind the boss's eye laser (mode %d%.0d)", b.mode, 0);
                        calm(); return w;
                    }
                } else {
                    float lane = (m.band ? (m.yHi - m.yLo) / 2 : 0) + 30;
                    float my = m.band ? (m.yLo + m.yHi) / 2 : b.y;
                    bool front = (me.x - b.x) * face > -20 || charge;
                    bool reach = adx < m.hw + (charge ? 420 : 260);
                    if (front && reach && fabsf(me.y - my) < lane) {
                        VPadState w; w.lx = 0;
                        w.ly = me.y >= my ? (SHORT)-32000 : (SHORT)32000;
                        if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                        blog(3, "ai: P%d steps out of the boss's line (attack at %d px, mode %d)", (int)adx, b.mode);
                        calm(); return w;
                    }
                }
            }
            // (5) War Machine (LEVEL11): its cannons face forward; walk around (wide in depth) to the rear and hit that
            if (!crystalGoal && lvl == 11 && !punish && b.facing && (me.x - b.x) * b.facing > -(m.hw * 0.5f) && adx < 700) {
                float rearX = b.x - b.facing * (m.hw + 40);
                bool roomBehind = !gs.edgesKnown || (rearX > gs.edgeL + 10 && rearX < gs.edgeR - 10);
                if (roomBehind) {
                    float laneY = b.y + (me.y >= b.y ? 45.f : -45.f);
                    VPadState w; w.lx = StickTo(rearX - me.x, 6);
                    w.ly = (adx < m.hw + 60) ? StickTo(me.y - laneY, 4) : 0;
                    if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                    blog(5, "ai: P%d circles behind the war machine (%d px, %d)", (int)adx, 0);
                    calm(); return w;
                }
            }
            // (6) air juggle: the boss is airborne (juggled / hovering low) and in reach -> jump X X X
            if (!crystalGoal && g_Ini.airJuggles && !me.beefy && !me.jumping && now >= q.juggleNext && !b.nohit && b.bodyY < -25 && b.bodyY > -170
                && adx < m.hw + 45 && fabsf(dy) < 22) {
                q.juggleNext = now + 1600; a.qn = 0; a.combo.on = false;
                SHORT lx = (SHORT)((dx >= 0 ? 1 : -1) * 12000);
                LogDiag("ai: P%d air juggle on the boss (body_y %d)", pn, (int)b.bodyY);
                Step s[] = { { kPadA, 0, 0, lx, 0, 110 }, { 0, 0, 0, lx, 0, 130 },
                             { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 90 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 90 },
                             { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 90 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 200 } };
                Queue(a, s, 10, now); Running(a, now, out); calm(); return out;
            }
            // (3) stun / recovery window: all in
            if (punish && !crystalGoal) {
                float side = me.x < m.cx ? -1.f : 1.f;
                float tx = m.cx + side * (m.hw + 30), ty = m.band ? BandY(m, me.y) : b.y;
                bool inReach = fabsf(tx - me.x) < 22 && fabsf(ty - me.y) < 14;
                if (!inReach) {
                    // Don't keep a mid-range Core combo; walk into the side slot first so the
                    // RT+Y splash can actually land, then melee.
                    if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                    VPadState w; w.lx = (SHORT)(fabsf(tx - me.x) > 6 ? (tx > me.x ? 32000 : -32000) : 0); w.ly = StickTo(me.y - ty, 3);
                    calm(); return w;
                }
                if (inReach && me.magic >= 25 && now >= q.bossCastNext) {   // magic splash first (RT+Y), then combos
                    q.bossCastNext = now + 3000; a.nextCast = now + 3000; a.qn = 0; a.combo.on = false;
                    LogDiag("ai: P%d magic on the stunned / recovering boss (mp %d)", pn, (int)me.magic);
                    Step s[] = { { 0, 0, 255, 0, 0, 120 }, { kPadY, 0, 255, 0, 0, 150 }, { 0, 0, 0, 0, 0, 250 } };
                    Queue(a, s, 3, now); Running(a, now, out); calm(); return out;
                }
                if (a.qn || a.combo.on) { calm(); return out; }      // a combo is already running: let it finish
                blog(4, "ai: P%d all-in on the boss (stunned %d, %d px)", vuln ? 1 : 0, (int)adx);
                int want = m.cx > me.x ? 1 : -1;
                if (me.facing != want) { VPadState w; w.lx = (SHORT)(want * 20000); return w; }
                Step s[] = { { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 100 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 100 },
                             { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 100 }, { kPadY, 0, 0, 0, 0, 90 }, { 0, 0, 0, 0, 0, 200 } };
                Queue(a, s, 8, now); Running(a, now, out); calm(); return out;
            }
            // general: approach a boss off-axis (diagonal), then line up only when close
            if (!crystalGoal && a.mode == kFight && !punish && adx > m.hw + 120 && adx < 600 && fabsf(dy) < 20 && !m.band
                && out.lx != 0 && (out.lx > 0) == (m.cx > me.x) && a.qn == 0 && !a.combo.on) {
                out.ly = dy <= 0 ? (SHORT)20000 : (SHORT)-20000;
            }
        }
    }
    // ---- guard (LT) against an incoming enemy projectile
    bool busy = me.jumping || me.bodyY < -5 || me.horsePtr || me.buried || me.batHead || a.pinned || o.climb || o.pot
             || (a.qn && a.qKind == kQRevive) || a.reviveTarget >= 0 || gs.storeCount > 0 || gs.catKnown || gs.autoRun;
    for (int i = 0; i < 4 && !busy; ++i) if (g_reviverOf[i] == slot) busy = true;
    int dir = 0; float bestT = 9.f, bestDx = 0;
    if (!busy) for (int i = 0; i < gs.projCount; ++i) {
        const auto& P = gs.projs[i];
        float dx = me.x - P.x, dy = me.y - P.y;            // projectile -> bot
        if (fabsf(dy) >= 14 || P.vx == 0 || P.vx * dx <= 0) continue;   // other lane, or moving away / already past
        float gap = fabsf(dx) - (P.w > 0 ? P.w : 10) - 12;
        float t = (gap > 0 ? gap : 0) / fabsf(P.vx);
        if (t > 0.45f || t >= bestT) continue;
        bestT = t; bestDx = dx; dir = P.x > me.x ? 1 : -1;  // face toward where it comes from
    }
    if (q.guardAt) {                                     // guarding: keep it up while one is still coming (max 0.9 s)
        if (dir && now - q.guardAt < 900) q.guardEnd = now + 120;
        if (now >= q.guardEnd || busy || now - q.guardAt >= 900) {
            q.guardAt = 0; q.guardCool = now + 600; calm();
        }
        if (dir) q.guardDir = dir;
    } else if (dir && now >= q.guardCool) {
        q.guardAt = now; q.guardEnd = now + 120; q.guardDir = dir; ++q.guards;
        if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
        if (now - q.guardLogAt > 2500) { q.guardLogAt = now;
            LogDiag("ai: P%d guards (LT) against a projectile %d px %s (hits in %d ms)", pn, (int)fabsf(bestDx), dir > 0 ? "right" : "left", (int)(bestT * 1000)); }
    }
    if (!q.guardAt) {
        // ---- catapult (LEVEL28 launch phase): only the players' catapult (non-npc, green arrow) takes players, one at a
        //      time; the level waits until every alive player has been fired over. On foot (the core layer dismounts us
        //      in the zone and won't remount), nothing to fight: if it is in "wait", nobody else is on it or claimed it,
        //      walk onto its spot (|dx| < 30, |dy| < 10, on the ground); otherwise wait just behind it.
        g_catClaim[slot] = -1;
        int cz = CatapultZone(gs, me.x, me.y);
        // v0.6.5: don't let a leftover enemy (or unread frame) block this once anyone has been launched —
        // the level will not go on until every living player has gone over.
        if (cz >= 0 && !me.horsePtr && !me.beefy && !(a.qn && a.qKind == kQRevive)) {
            const auto& c = gs.catapults[cz];
            bool launched = SomeoneLaunched(gs, me.x, me.y);
            // v0.6.6: once this bot is IN the catapult (oncatapult, or standing on it in shoot_knight), the game
            // shows the power meter and waits for f_AnyButtonPressed (X/Y/A/B edge). We wait ~450 ms so the
            // meter can reach mid (frames 14-16 = max, percent = frame/15; toss_x is a fixed 15, toss_y uses percent),
            // then tap X for 80 ms, release, and retry if still sitting there. Stick stays neutral — a held or
            // mashed button is only one edge, and walking would try to leave the cinema pose.
            bool onIt = me.onCatapult || (fabsf(me.x - c.x) < 35 && fabsf(me.y - c.y) < 15 && (c.frame == 6 || me.onCatapult));
            if (onIt) {
                g_catClaim[slot] = cz; g_catClaim2[slot] = cz; g_catClaimAt[slot] = now;
                if (!q.catFireAt) { q.catFireAt = now; LogDiag("ai: P%d is on the catapult: will tap X to fire (any button sets the power)", pn); }
                VPadState w;
                ULONGLONG dt = now - q.catFireAt;
                if (dt >= 450 && ((dt - 450) % 500) < 80) {
                    w.buttons = kPadX;
                    if (q.catLog != 3 || now - q.catLogAt > 1500) { q.catLog = 3; q.catLogAt = now;
                        LogDiag("ai: P%d taps X to fire the catapult", pn); }
                }
                calm();
                return w;
            }
            q.catFireAt = 0;
            bool taken = false;
            for (int k = 0; k < kBotSlotCount; ++k) if (k != slot && g_catClaim2[k] == cz && now - g_catClaimAt[k] < 800) taken = true;
            for (int k = 0; k < 4; ++k) { const GsPlayer& p = gs.players[k];
                if (k == slot + 1 || !p.present || !p.alive || p.catapulted || p.x > c.x + 250) continue;
                if (p.onCatapult || (fabsf(p.x - c.x) < 45 && fabsf(p.y - c.y) < 25)) taken = true; }
            bool shooting = c.frame == 4 || c.frame == 6;
            bool go = !taken && !shooting && (c.ready || c.frame == 0 || c.frame == 5 || launched);
            float tx = go ? c.x : c.x - 90 - 40 * slot, ty = go ? c.y : c.y + 20;
            if (go) { g_catClaim[slot] = cz; g_catClaim2[slot] = cz; g_catClaimAt[slot] = now; }
            int st = go ? 1 : 2;
            if (q.catLog != st || now - q.catLogAt > 6000) { q.catLog = st; q.catLogAt = now;
                if (go) LogDiag("ai: P%d walks onto the catapult at (%d,%d) to get launched", pn, (int)c.x, (int)c.y);
                else LogDiag("ai: P%d waits by the catapult at (%d,%d) for its turn (frame %d%s)", pn, (int)c.x, (int)c.y, c.frame, taken ? ", someone else is on it" : ""); }
            float dx = tx - me.x, dy = ty - me.y;
            VPadState w;
            // full deflection even close in: the load window is only |dx| < 30, |dy| < 10, and a soft stick barely moves
            if (fabsf(dx) > (go ? 10.f : 30.f)) w.lx = (SHORT)(dx > 0 ? 30000 : -30000);
            if (fabsf(dy) > (go ? 4.f : 15.f)) w.ly = (SHORT)(dy < 0 ? 30000 : -30000);
            calm();
            return w;
        }
        q.catFireAt = 0;
        // ---- "ripoff" door: a beefy punch in the box starts the mash (f_PunchSet200: door busy, player
        //      "ripoff"). Then f_AnyButtonPressed needs a FRESH punch-edge (not a hold) to advance the clip;
        //      9 edges go from frame 1 to 10 and rip the door (s_BeefyDoorRip). ready goes false as soon as
        //      busy is set, so we stay on an active/busy door, not just a ready one. Eat only when already
        //      at the door. Other bots stay clear of the zone so they don't bump the mash.
        {
            bool busyQ = (a.qn && a.qKind == kQRevive) || a.reviveTarget >= 0 || gs.storeCount > 0;
            if (!busyQ && !me.horsePtr && !me.jumping && me.bodyY > -5) {
                bool someoneBeefy = false, teammateRipper = false;
                for (int i = 0; i < 4; ++i) {
                    if (!gs.players[i].present || !gs.players[i].alive || gs.players[i].health <= 0 || i == mi) continue;
                    if (gs.players[i].beefy || gs.players[i].ripping) someoneBeefy = true;
                    if (gs.players[i].beefy || gs.players[i].ripping || gs.players[i].beefies > 0) teammateRipper = true;
                }
                bool eating = o.pot && o.potItem == 11;
                bool mine = me.ripping || me.beefy || eating || (me.beefies > 0 && !someoneBeefy);
                int di = -1; float bd = 1e9f;
                for (int i = 0; i < gs.ripoffCount; ++i) { const auto& R = gs.ripoffs[i];
                    if (!(R.ready || R.active || R.busy) || fabsf(R.x - me.x) > 600 || fabsf(R.y - me.y) > 200) continue;
                    // A ripper stays on a busy door; only start a new one if it's ready (or we're already ripping).
                    // Don't walk off a mid-fight boss to rip a door that's still a ways off; the reserved
                    // sandwich is for later.
                    if (gs.bossFight && !me.ripping && !R.busy && fabsf(R.x - me.x) > 250) continue;
                    if (!mine) continue;
                    if (!(R.ready || me.ripping || R.busy)) continue;
                    if (R.busy && !me.ripping && !me.beefy) continue;
                    float d = fabsf(R.x - me.x) + 2 * fabsf(R.y - me.y);
                    if (d < bd) { bd = d; di = i; } }
                if (mine && di >= 0) {
                    bool melee = false;
                    for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
                        if (e.health <= 0 || !e.onScreen) continue;
                        if (fabsf(e.x - me.x) < 80 && fabsf(e.y - me.y) < 40) { melee = true; break; } }
                    bool committed = me.beefy || me.ripping || eating;
                    if (!melee || committed) {
                        const auto& R = gs.ripoffs[di];
                        int side = me.x < R.x ? -1 : 1;
                        float tx = R.x + side * Clampf(R.w * 0.5f, 4, 40), dx = tx - me.x, dy = R.y - me.y;
                        bool close = fabsf(R.x - me.x) < R.w + 20 && fabsf(R.y - me.y) < R.h + 16;
                        if (!me.beefy && !eating && me.beefies > 0 && close && !melee && !R.busy) {
                            a.qn = 0; a.combo.on = false;
                            o.pot = 1; o.potItem = 11; o.potPrev = me.equipped; o.potPresses = 0; o.potAt = now; o.potCount = me.beefies;
                            LogDiag("ai: P%d has a sandwich: eating it to rip the door at (%d,%d) off", pn, (int)R.x, (int)R.y);
                            eating = true;
                        } else if (now - q.ripLogAt > 6000) {
                            q.ripLogAt = now;
                            if (me.beefy || me.ripping) LogDiag("ai: P%d is beefy: mashing X to rip the door at (%d,%d) off", pn, (int)R.x, (int)R.y);
                            else LogDiag("ai: P%d walks to the door at (%d,%d) to eat a sandwich", pn, (int)R.x, (int)R.y);
                        }
                        VPadState w;
                        if (eating) w = out;          // keep the RB/B presses from the pot cycle
                        w.lx = StickTo(dx, 4); w.ly = StickTo(-dy, 2);
                        bool in = fabsf(R.x - me.x) < R.w - 2 && fabsf(dy) < R.h - 2;
                        if (me.beefy || me.ripping) {
                            o.pot = 0;               // drop the RB-back; punch in the 10 s window
                            if (!in) { q.ripTapAt = 0; }
                            else if (me.facing != -side) { w.lx = (SHORT)(-side * 20000); w.ly = 0; w.buttons = 0; q.ripTapAt = 0; }
                            else {
                                // Stand still and emit a fresh X edge: ~80 ms down, ~150 ms up.
                                // f_AnyButtonPressed only counts the down edge (zone.punched goes true, then
                                // must go false on a release). A held X does nothing after the first frame.
                                w.lx = 0; w.ly = 0;
                                if (!q.ripTapAt) q.ripTapAt = now;
                                ULONGLONG dt = now - q.ripTapAt;
                                if (dt < 80) w.buttons = kPadX;
                                else {
                                    w.buttons = 0;
                                    if (dt >= 230) q.ripTapAt = now;
                                }
                            }
                        }
                        calm();
                        return w;
                    }
                }
                // Other bots stay out of the mash zone (and out of a ready door a teammate is going for).
                if (!mine && teammateRipper) {
                    for (int i = 0; i < gs.ripoffCount; ++i) { const auto& R = gs.ripoffs[i];
                        if (!(R.ready || R.active || R.busy)) continue;
                        if (fabsf(R.x - me.x) < R.w + 70 && fabsf(R.y - me.y) < R.h + 40) {
                            float ax = me.x - R.x; if (fabsf(ax) < 8) ax = (gs.edgesKnown && (gs.edgeL+gs.edgeR)*0.5f < R.x) ? -40.f : 40.f;
                            float ay = me.y - R.y;
                            VPadState w; w.lx = StickTo(ax, 4); w.ly = StickTo(-ay, 2);
                            if (now - q.ripLogAt > 6000) { q.ripLogAt = now; LogDiag("ai: P%d stays clear of the beefy door at (%d,%d)", pn, (int)R.x, (int)R.y); }
                            calm();
                            return w;
                        }
                    }
                }
            }
        }
        // ---- magic-weak enemies (table kMagicWeak): when a brute (e_type 14) is within
        //      ~300 px and this bot has mana, RT+Y splash is the primary attack. Face him
        //      and match depth, then melee between casts. Don't interrupt a mash, a drink,
        //      a revive, or a factory escape (those already returned above).
        if (!me.blobbed && !me.antlion && !me.batHead && !me.buried && !me.onCatapult && !me.ripping
            && !o.pot && gs.storeCount == 0 && !(a.qn && a.qKind == kQRevive) && a.reviveTarget < 0) {
            const GsThing* weak = nullptr; float weakD = 1e9f; const char* weakName = nullptr;
            for (int i = 0; i < gs.enemyCount; ++i) {
                const GsThing& e = gs.enemies[i];
                const char* nm = MagicWeakName(e);
                if (!nm || !e.onScreen) continue;
                float d = fabsf(e.x - me.x) + 2.f * fabsf(e.y - me.y);
                if (fabsf(e.x - me.x) > 300 || fabsf(e.y - me.y) > 160) continue;
                if (d < weakD) { weakD = d; weak = &e; weakName = nm; }
            }
            if (weak) {
                Aim m = AimAt(*weak, false);
                float ex = m.cx - me.x, adx = fabsf(ex), dy = weak->y - me.y;
                int want = ex >= 0 ? 1 : -1;
                bool lined = fabsf(dy) < 16;
                bool inCast = adx < 200 && lined;
                bool magicReady = me.magic >= 25 && now >= a.nextCast && now - g_lastCastAt >= 800;
                if (me.facing != want && me.facing != 0) {
                    VPadState w; w.lx = (SHORT)(want * 20000); w.ly = lined ? 0 : StickTo(-dy, 3);
                    if (!(a.qn && a.qKind == kQRevive)) { a.qn = 0; a.combo.on = false; }
                    calm(); return w;
                }
                if (magicReady && inCast) {
                    g_lastCastAt = now; a.nextCast = now + 2200; a.qn = 0; a.combo.on = false;
                    LogDiag("ai: P%d magic on the %s (e_type %d, %d px, mp %d)", pn, weakName, weak->eType, (int)adx, (int)me.magic);
                    Step s[] = { { 0, 0, 255, 0, 0, 120 }, { kPadY, 0, 255, 0, 0, 150 }, { 0, 0, 0, 0, 0, 300 } };
                    Queue(a, s, 3, now); Running(a, now, out); calm(); return out;
                }
                // Approach / melee between casts: stay on this target, don't wander to a weaker add.
                if (a.qn) { calm(); return out; }
                if (inCast && adx < 90) {
                    Step s[] = { { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 110 }, { kPadX, 0, 0, 0, 0, 80 }, { 0, 0, 0, 0, 0, 200 } };
                    Queue(a, s, 4, now); Running(a, now, out); calm(); return out;
                }
                VPadState w;
                float tx = m.cx + (me.x < m.cx ? -1.f : 1.f) * (m.hw + 50);
                w.lx = StickTo(tx - me.x, 6);
                w.ly = StickTo(-dy, 3);
                calm(); return w;
            }
        }
        // ---- dig spots (shovel, equippeditem 2). Walk to an undug on-screen X when no foe
        //      is within ~250 px, stand so the mark is 10-30 px in front (f_ShovelCheck:
        //      |dy|<10, 0..40 px in the facing direction), cycle RB to the shovel, press B
        //      to enter "dig"/"dig2". When the red B prompt is up (body frames 34..38),
        //      stand still and tap B on fresh edges (~80 ms down / ~150 ms up); a hold does
        //      nothing (f_ShovelMash / f_AnyButtonPressed). 5 edges reach body frame 39,
        //      which sets dug and spawns the loot. Then pick it up and RB back. Never use
        //      the shovel as a combat weapon (slow two-hit swing). One bot per spot.
        {
            const GsPlayer* leadD = nullptr;
            for (int i = 0; i < 4; ++i) if (gs.players[i].present && gs.players[i].alive && !isBot[i]) { leadD = &gs.players[i]; break; }
            auto foeClose = [&](float reach) -> bool {
                for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
                    if (e.health <= 0 || !e.onScreen) continue;
                    if (fabsf(e.x - me.x) < reach && fabsf(e.y - me.y) < 120) return true; }
                return false;
            };
            bool busyDig = me.blobbed || me.antlion || me.batHead || me.buried || me.onCatapult || me.ripping
                        || o.pot || gs.storeCount > 0 || (a.qn && a.qKind == kQRevive) || a.reviveTarget >= 0
                        || me.horsePtr || me.jumping || me.bodyY < -5;
            // Mid-mash or mid-dig: finish, even if a foe has wandered closer.
            if (!busyDig && (me.digMash || me.digging)) {
                VPadState w; w.lx = 0; w.ly = 0;
                if (me.digMash) {
                    if (!q.digTapAt) q.digTapAt = now;
                    ULONGLONG dt = now - q.digTapAt;
                    if (dt < 80) w.buttons = kPadB;
                    else if (dt >= 230) q.digTapAt = now;
                    if (now - q.digLogAt > 2000) { q.digLogAt = now; LogDiag("ai: P%d taps B to finish digging", pn); }
                }
                q.digPhase = 3; q.digLootUntil = now + 2500;
                a.qn = 0; a.combo.on = false; calm(); return w;
            }
            if (!busyDig && q.digPhase == 3 && now < q.digLootUntil) {
                // just finished: stand on the claimed spot to grab the drop, then RB back
                float tx = g_digOn[slot] ? g_digCX[slot] : me.x, ty = g_digOn[slot] ? g_digCY[slot] : me.y;
                VPadState w; w.lx = StickTo(tx - me.x, 6); w.ly = StickTo(-(ty - me.y), 3);
                if (fabsf(tx - me.x) < 20 && fabsf(ty - me.y) < 12) {
                    if (q.digPrev && q.digPrev != 2 && me.equipped != q.digPrev) {
                        if (!q.digTapAt) q.digTapAt = now;
                        if (now - q.digTapAt < 80) w.buttons = CycleBtn(me, q.digPrev);
                        else if (now - q.digTapAt >= 350) { q.digTapAt = now; ++q.digPresses; }
                        if (q.digPresses >= 8) { q.digPhase = 0; g_digOn[slot] = false; }
                    } else if (now + 200 >= q.digLootUntil) { q.digPhase = 0; g_digOn[slot] = false; }
                }
                calm(); return w;
            }
            if (q.digPhase == 3 && now >= q.digLootUntil) { q.digPhase = 0; g_digOn[slot] = false; }

            // Combat: if the shovel is equipped and a foe is close, cycle off it (don't swing it).
            if (!busyDig && !me.digging && me.equipped == 2 && foeClose(250) && q.digPhase == 0) {
                VPadState w = out;
                if (!q.digTapAt) q.digTapAt = now;
                if (now - q.digTapAt < 80) w.buttons = CycleBtn(me, me.bow ? 1 : 0);
                else if (now - q.digTapAt >= 350) q.digTapAt = now;
                if (now - q.digLogAt > 3000) { q.digLogAt = now; LogDiag("ai: P%d cycles off the shovel; it is not a combat weapon", pn); }
                return w;
            }

            int digI = -1; float digD = 1e9f;
            bool wantShovel = false; int shI = -1; float shD = 1e9f;
            if (!busyDig && !foeClose(250)) {
                if (me.shovel || (gs.arenaBattle && gs.arenaMode == 2)) {   // v0.7.0 arena treasure gives everyone the shovel
                    for (int i = 0; i < gs.digCount; ++i) {
                        const auto& D = gs.digs[i];
                        if (D.dug || !D.onScreen) continue;
                        if (leadD && fabsf(D.x - leadD->x) > 450) continue;
                        int owner = -1;
                        for (int o2 = 0; o2 < kBotSlotCount; ++o2)
                            if (o2 != slot && g_digOn[o2] && now - g_activeAt[o2] < 1000
                                && fabsf(g_digCX[o2] - D.x) < 12 && fabsf(g_digCY[o2] - D.y) < 12) owner = o2;
                        float d = fabsf(D.x - me.x) + 2.f * fabsf(D.y - me.y);
                        if (owner >= 0) continue;
                        if (d < digD) { digD = d; digI = i; }
                    }
                }
                if (!me.shovel) {
                    for (int i = 0; i < gs.shovelItemCount; ++i) {
                        const auto& S = gs.shovelItems[i];
                        if (!S.onScreen) continue;
                        if (leadD && fabsf(S.x - leadD->x) > 450) continue;
                        float d = fabsf(S.x - me.x) + 2.f * fabsf(S.y - me.y);
                        if (d < shD) { shD = d; shI = i; wantShovel = true; }
                    }
                }
            }
            if (wantShovel && shI >= 0) {
                const auto& S = gs.shovelItems[shI];
                VPadState w; w.lx = StickTo(S.x - me.x, 6); w.ly = StickTo(-(S.y - me.y), 3);
                if (now - q.digLogAt > 3000) { q.digLogAt = now; LogDiag("ai: P%d walks to a shovel at (%d,%d)", pn, (int)S.x, (int)S.y); }
                calm(); return w;
            }
            if (digI >= 0) {
                const auto& D = gs.digs[digI];
                g_digOn[slot] = true; g_digCX[slot] = D.x; g_digCY[slot] = D.y;
                // Stand slightly off the X so it sits in front (f_ShovelCheck rejects overlap).
                float side = (me.x <= D.x) ? -1.f : 1.f;
                if (leadD && fabsf(leadD->x - D.x) > 8) side = leadD->x < D.x ? -1.f : 1.f;
                float tx = D.x + side * 20.f, ty = D.y;
                int want = side < 0 ? 1 : -1;
                bool inFront = (want > 0) ? (D.x > me.x && D.x < me.x + 40) : (D.x < me.x && D.x > me.x - 40);
                bool lined = fabsf(D.y - me.y) < 8;
                bool ready = inFront && lined && me.facing == want;
                VPadState w;
                if (!ready) {
                    w.lx = StickTo(tx - me.x, 4);
                    w.ly = StickTo(-(ty - me.y), 3);
                    if (lined && fabsf(tx - me.x) < 10 && me.facing != want && me.facing != 0)
                        { w.lx = (SHORT)(want * 20000); w.ly = 0; }
                    q.digPhase = 1; q.digTapAt = 0; q.digPresses = 0;
                    if (now - q.digLogAt > 3000) { q.digLogAt = now; LogDiag("ai: P%d walks to the dig spot at (%d,%d)", pn, (int)D.x, (int)D.y); }
                    calm(); return w;
                }
                // In the check window: cycle to the shovel, then tap B once to start.
                if (me.equipped != 2) {
                    if (!q.digPrev || q.digPhase != 2) q.digPrev = me.equipped;
                    q.digPhase = 2;
                    if (!q.digTapAt) q.digTapAt = now;
                    ULONGLONG dt = now - q.digTapAt;
                    if (dt < 80) w.buttons = CycleBtn(me, 2);
                    else if (dt >= 350) { q.digTapAt = now; ++q.digPresses; }
                    if (q.digPresses >= 8) { LogDiag("ai: P%d couldn't cycle to the shovel (item %d)", pn, me.equipped); q.digPhase = 0; g_digOn[slot] = false; }
                    if (now - q.digLogAt > 3000) { q.digLogAt = now; LogDiag("ai: P%d switches to the shovel to dig at (%d,%d)", pn, (int)D.x, (int)D.y); }
                    calm(); return w;
                }
                // equipped 2, in position: fresh B edge to enter "dig"
                q.digPhase = 2;
                if (!q.digTapAt) q.digTapAt = now;
                ULONGLONG dt = now - q.digTapAt;
                if (dt < 80) w.buttons = kPadB;
                else if (dt >= 400) q.digTapAt = now;
                if (now - q.digLogAt > 2000) { q.digLogAt = now; LogDiag("ai: P%d digs the spot at (%d,%d) with the shovel", pn, (int)D.x, (int)D.y); }
                a.qn = 0; a.combo.on = false; calm(); return w;
            }
            if (!me.digging && !me.digMash && q.digPhase != 3) { g_digOn[slot] = false; if (q.digPhase && q.digPhase != 3) q.digPhase = 0; }
        }
        // ---- jump arrow (A, then B in the air). f_Punch + equippeditem==1 while jumping: freeze, f_SetFloat(zone, 11),
        //      gotoAndStop("bow") — same clip as the ground shot, arrow starts higher (punch_pt + body._y).
        //      Default player arrow: speed_x = 21+pow*1.15, speed_y = -5, gravity = 1 (agility >= 25 flattens a ground
        //      shot). Hit is f_ProjectileHitArrow: DMGFLAG_JUGGLE (knockback, not a hard knockdown).
        //      Use when there's a reason (a flier, a high target, or sometimes a blocking foe at mid range), with a
        //      cooldown; never constantly, and never while riding, on the catapult, climbing, drinking, shopping,
        //      or bat-grabbed. Existing jump / attack / ground-bow logic is unchanged.
        if (me.bow && me.equipped == 1 && a.mode == kFight && now >= a.nextJumpArrow
            && !me.beefy
            && !(q.juggleNext && now + 600 < q.juggleNext)   // a boss air juggle is running
            && !me.jumping && me.bodyY > -5 && !me.horsePtr && !me.onCatapult && !me.batHead && !me.buried
            && !me.blobbed && !me.antlion && !a.pinned && !o.climb && !o.pot
            && gs.storeCount == 0 && !gs.autoRun && !gs.vsFight
            && !gs.catKnown && !(a.qn && a.qKind == kQRevive) && a.reviveTarget < 0) {
            const GsThing* tgt = nullptr; const char* why = nullptr;
            for (int i = 0; i < gs.enemyCount; ++i) { const GsThing& e = gs.enemies[i];
                if (e.health <= 0 || !e.onScreen) continue;
                float dx = e.x - me.x, adx = fabsf(dx), ady = fabsf(e.y - me.y);
                if (adx < 70 || adx > 450 || ady > 80) continue;
                if (EnemyIsFlyer(e) || e.bodyY < -50) { tgt = &e; why = EnemyIsFlyer(e) ? "at a flier" : "at a high target"; break; }
                if (e.blocking && adx >= 100 && adx <= 400 && ady < 40 && Chance(a, 40)) {
                    tgt = &e; why = "over a shield"; break; }
            }
            if (tgt) {
                a.nextJumpArrow = now + 4000 + Rand(a) % 2000;
                SHORT lx = (SHORT)((tgt->x >= me.x ? 1 : -1) * 20000);
                LogDiag("ai: P%d jump-arrow (A then B in the air) %s", pn, why);
                a.qn = 0; a.combo.on = false;
                Step s[] = {
                    { kPadA, 0, 0, lx, 0, 110 },
                    { 0,     0, 0, lx, 0, 180 },
                    { kPadB, 0, 0, lx, 0, 100 },
                    { 0,     0, 0, 0,  0, 400 }
                };
                Queue(a, s, 4, now);
                Running(a, now, out);
                return out;
            }
        }
        return out;
    }
    calm();
    VPadState g;
    if (me.facing != q.guardDir && me.facing != 0) {    // turn toward it first (a block only counts facing it)
        g.lx = (SHORT)(q.guardDir * 20000); q.turnAt = now;
        return g;
    }
    g.lt = 255;
    return g;
}

void BotAiResetOv(int slot) { if (slot >= 0 && slot < kBotSlotCount) { g_arch[slot] = ArchState(); g_ov[slot] = Ov(); g_ov4[slot] = Ov4(); g_loot[slot] = LootState(); g_lootClaim[slot] = LootClaim(); g_catClaim[slot] = g_catClaim2[slot] = -1; g_mountClaim[slot] = 0; g_raftClaim[slot] = 0; g_digOn[slot] = false; } }

} // namespace castlebots

namespace castlebots {
bool BoomerangTargetOk(const GsThing& e, const GsPlayer& me) { return BoomTargetOkI(e, me); }
bool BoomerangAirNear(const GameSnapshot& gs, const GsPlayer& me) { return BoomAirNearI(gs, me); }
}
