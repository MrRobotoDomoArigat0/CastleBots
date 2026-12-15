// v0.7.0: bots outside levels - world map (Insane node), arena select menu (AMENU), Back Off Barbarian.
#include <windows.h>
#include <math.h>
#include <string.h>
#include "botmenu.h"
#include "botconfig.h"
#include "botini.h"
#include "log.h"

namespace castlebots {

// Which hud (1..4) belongs to this bot's game pad; 0 if unknown. _root.hudN.port is 1-based.
static int HudForPad(const GameSnapshot& gs, int gamePad) {
    if (gamePad < 0) return 0;
    for (int n = 0; n < 4; ++n) if (gs.hud[n].present && gs.hud[n].active && gs.hud[n].port == gamePad + 1) return n + 1;
    return 0;
}

// ---------------------------------------------------------------- world map: Insane node
struct MapOv { ULONGLONG pressAt = 0, nextAt = 0; int presses = 0; bool wasOn = false; ULONGLONG logAt = 0; };
static MapOv g_map[kBotSlotCount];

static bool MapDrive(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    MapOv& m = g_map[slot];
    const int pn = slot + 2;
    bool on = gs.mapKnown && gs.mapAtGoal && gs.mapAction && gs.mapGoalInsane && !gs.mapSelected;
    if (!on) { if (m.wasOn) { m = MapOv(); } return false; }
    int hud = HudForPad(gs, gamePad);
    if (!hud) {
        if (now - m.logAt > 3000) {
            m.logAt = now;
            Log("bots: P%d on the Insane node but can't find its hud (game pad %d; huds:%s%s%s%s)", pn, gamePad,
                gs.hud[0].present ? (gs.hud[0].active ? " 1=active" : " 1=inactive") : " 1=missing",
                gs.hud[1].present ? (gs.hud[1].active ? " 2=active" : " 2=inactive") : " 2=missing",
                gs.hud[2].present ? (gs.hud[2].active ? " 3=active" : " 3=inactive") : " 3=missing",
                gs.hud[3].present ? (gs.hud[3].active ? " 4=active" : " 4=inactive") : " 4=missing");
        }
        return false;
    }
    if (!m.wasOn) { m = MapOv(); m.wasOn = true; Log("bots: P%d is on the Insane node (hud%d)", pn, hud); }
    if (gs.mapIconInsane[hud - 1]) return true;          // already pressed A once (a second press would toggle it off)
    out = VPadState();
    if (now < m.nextAt) return true;
    if (m.presses >= 4) return true;
    // fresh edge: 100 ms down, then release for 400 ms
    ++m.presses;
    m.pressAt = now; m.nextAt = now + 600;
    out.buttons = kPadA;   // 100 ms down (MapHold keeps it), then released: one fresh edge
    Log("bots: P%d presses A on the Insane node (hud%d, try %d)", pn, hud, m.presses);
    return true;
}

const char* BotMenuMapWhy(const GameSnapshot& gs, int gamePad) {
    if (!gs.mapKnown) return gs.mapScan == 2 ? "map clip found but its cursor isn't readable" : gs.mapScan == 1 ? "no world map clip" : "map cursor not read";
    if (!gs.mapGoalInsane) return "cursor isn't on the Insane node";
    if (gs.mapSelected) return "node already selected";
    if (!gs.mapAction) return "map isn't taking input yet (action off)";
    if (!gs.mapAtGoal) return "cursor still walking to the node";
    int hud = HudForPad(gs, gamePad);
    if (!hud) return "no active hud for this game pad";
    if (gs.mapIconInsane[hud - 1]) return "already pressed (icon is Insane)";
    return nullptr;
}

struct BlindOv { long seenA = 0; bool init = false; ULONGLONG pressAt = 0; };
static BlindOv g_blind[kBotSlotCount];
bool BotMenuMapUncertain(const GameSnapshot& gs, int gamePad) {
    const char* why = BotMenuMapWhy(gs, gamePad);
    if (!why) return false;                                               // detection sure: the normal driver presses
    if (gs.mapKnown && (gs.mapSelected || !gs.mapAction)) return false;   // node chosen / map not taking input
    if (gs.mapKnown && gs.mapGoalInsane && !gs.mapAtGoal) return false;   // still walking onto the node
    return true;
}
int BotMenuMapOwnFlag(const GameSnapshot& gs, int gamePad) {
    if (!gs.mapKnown) return -1;
    int hud = HudForPad(gs, gamePad);
    if (!hud) return -1;
    return gs.mapIconInsane[hud - 1] ? 1 : 0;
}
bool BotMenuMapBlind(int slot, bool active, long humanA, int ownFlag, ULONGLONG now, VPadState& out) {
    BlindOv& b = g_blind[slot];
    out = VPadState();
    if (!active) { b.init = false; return false; }
    if (!b.init) { b.init = true; b.seenA = humanA; b.pressAt = 0; }
    if (humanA > b.seenA) {
        b.seenA = humanA;
        if (ownFlag == 1) {   // our Insane flag is already up: a press would toggle it off
            b.pressAt = 0;
            Log("bots: P%d you pressed A on the map; its Insane flag is already set, not pressing", slot + 2);
        } else {
            b.pressAt = now + 120 + (ULONGLONG)slot * 100;
            Log("bots: P%d you pressed A on the map; copying it (map detection %s, its flag %s)", slot + 2,
                ownFlag < 0 ? "unreadable" : "uncertain", ownFlag < 0 ? "unknown" : "not set");
        }
    }
    if (ownFlag == 1 && b.pressAt && now < b.pressAt) b.pressAt = 0;   // flag came up meanwhile (e.g. the normal driver pressed)
    if (b.pressAt && now >= b.pressAt && now < b.pressAt + 120) { out.buttons = kPadA; return true; }
    return active;
}

// We need to release after 100 ms. Track in m.pressAt: if within 100 ms keep pressed.
static bool MapHold(int slot, ULONGLONG now, VPadState& out) {
    MapOv& m = g_map[slot];
    if (m.pressAt && now - m.pressAt < 100) { out.buttons = kPadA; return true; }
    return false;
}

// ---------------------------------------------------------------- arena select menu
struct ArenaMenuOv { ULONGLONG holdUntil = 0, nextAt = 0; VPadState hold; int tries = 0; bool logged = false; ULONGLONG logAt = 0; };
static ArenaMenuOv g_am[kBotSlotCount];

static bool ArenaMenuDrive(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    ArenaMenuOv& m = g_am[slot];
    if (!gs.arenaMenu) { if (m.logged) m = ArenaMenuOv(); return false; }
    int hud = HudForPad(gs, gamePad);
    if (!hud) {
        if (now - m.logAt > 3000) {
            m.logAt = now;
            Log("bots: P%d arena menu: can't find its hud (game pad %d; slots %d/%d/%d/%d)", slot + 2, gamePad,
                gs.arenaSlot[0], gs.arenaSlot[1], gs.arenaSlot[2], gs.arenaSlot[3]);
        }
        return false;
    }
    // the human: first active hud that isn't a bot
    int humanHud = 0;
    for (int n = 1; n <= 4 && !humanHud; ++n) {
        if (!gs.hud[n - 1].present || !gs.hud[n - 1].active) continue;
        bool bot = false;
        for (int k = 0; k < kBotSlotCount; ++k)
            if (g_BotConfig.slot[k].enabled && g_BotConfig.status[k].gamePad >= 0 && gs.hud[n - 1].port == g_BotConfig.status[k].gamePad + 1) bot = true;
        if (!bot) humanHud = n;
    }
    if (!humanHud || humanHud == hud) return false;
    int target = gs.arenaSlot[humanHud - 1];
    int mine = gs.arenaSlot[hud - 1];
    if (target < 1 || target > 5 || mine < 1) return false;
    if (!m.logged) { m.logged = true; Log("bots: P%d arena menu: following hud%d's choice (slot %d, mine %d)", slot + 2, humanHud, target, mine); }
    out = VPadState();
    if (now < m.holdUntil) { out = m.hold; return true; }
    if (now < m.nextAt) return true;
    auto press = [&](WORD b) {   // v0.7.1: up/down also on the stick (like the stat screen), 120 ms down, fresh edge each time
        m.hold = VPadState(); m.hold.buttons = b;
        if (b & kPadUp) m.hold.ly = 30000; else if (b & kPadDown) m.hold.ly = -30000;
        m.holdUntil = now + 120; m.nextAt = now + 400; out = m.hold; };
    bool meSel = gs.arenaSel[hud - 1], huSel = gs.arenaSel[humanHud - 1];
    if (meSel && !huSel) { press(kPadB); return true; }        // human un-readied: undo ours (B = back toggles off)
    if (meSel) return true;                                    // both ready: wait
    if (mine != target) {
        // v0.7.1: straight up/down (works whether or not the list wraps around)
        press(target > mine ? kPadDown : kPadUp);
        return true;
    }
    if (huSel) { press(kPadA); return true; }                  // same slot and the human is ready: ready too
    return true;
}

// ---------------------------------------------------------------- Back Off Barbarian
// Tile button index n_button 0..3 = DIR_UP / DIR_RIGHT / DIR_DOWN / DIR_LEFT. Tile icons (buttons_pc): 0 yellow Y,
// 1 red B, 2 green A, 3 blue X. The KEY_BUTTON_* bindings on PC are the arrow keys (port 0) / WASD etc., and the
// engine turns pad d-pad/stick bits into those Key.isDown codes. We press the matching face button AND d-pad.
static WORD BobButtons(int button) {
    switch (button & 3) {
    case 0: return kPadY | kPadUp;
    case 1: return kPadB | kPadRight;
    case 2: return kPadA | kPadDown;
    default: return kPadX | kPadLeft;
    }
}
static const int kDX[4] = { 0, 1, 0, -1 };   // neighbour by DIR: up, right, down, left (tile coords)
static const int kDY[4] = { -1, 0, 1, 0 };

struct BobOv { ULONGLONG holdUntil = 0, nextAt = 0, logAt = 0; int lastBtn = -1; VPadState hold; int lastTx = -999, lastTy = -999; ULONGLONG movedAt = 0; ULONGLONG lastHopAt = 0, statusAt = 0, missLogAt = 0, standLogAt = 0; bool wasStarted = false;
               float heat[GameSnapshot::kBobMaxTiles] = {}; ULONGLONG heatAt = 0, idleSince = 0; int hops = 0, stays = 0; };
static BobOv g_bob[kBotSlotCount];

static int BobIdx(const GameSnapshot& gs, int x, int y) {
    int ix = x - gs.bobMinX, iy = y - gs.bobMinY;
    if (ix < 0 || iy < 0 || ix >= gs.bobW || iy >= gs.bobH) return -1;
    return ix + iy * gs.bobW;
}
static bool BobWalkable(const GameSnapshot& gs, int x, int y) {
    int i = BobIdx(gs, x, y);
    return i >= 0 && i < GameSnapshot::kBobMaxTiles && !gs.bobBlocked[i];
}
// BFS distance (in hops) from (sx,sy) to every tile over walkable tiles; -1 unreachable.
static void BobBfs(const GameSnapshot& gs, int sx, int sy, int* dist) {
    for (int i = 0; i < GameSnapshot::kBobMaxTiles; ++i) dist[i] = -1;
    int s = BobIdx(gs, sx, sy);
    if (s < 0 || gs.bobBlocked[s]) return;
    int q[GameSnapshot::kBobMaxTiles]; int h = 0, t = 0;
    q[t++] = s; dist[s] = 0;
    while (h < t) {
        int c = q[h++];
        int cx = c % gs.bobW + gs.bobMinX, cy = c / gs.bobW + gs.bobMinY;
        for (int d = 0; d < 4; ++d) {
            int n = BobIdx(gs, cx + kDX[d], cy + kDY[d]);
            if (n < 0 || gs.bobBlocked[n] || dist[n] >= 0) continue;
            dist[n] = dist[c] + 1; q[t++] = n;
        }
    }
}

static bool BobDrive(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    BobOv& b = g_bob[slot];
    if (!gs.bob) { b = BobOv(); return false; }
    out = VPadState();
    if (now < b.holdUntil) { out = b.hold; return true; }
    if (gs.bobOver || gs.bobW <= 0) return true;
    if (!gs.bobStarted) {   // PC lobby: any key tapped joins the round (f_UpdateJoinGameMonitor)
        // v0.7.3-test7: every round starts from a clean slate (the per-bot state used to survive from one round, or from a bot being
        // switched off and on, to the next: idle clock, last hop time, heat map, last tile).
        if (b.wasStarted || b.lastHopAt || b.idleSince) {
            int hops = b.hops, stays = b.stays; ULONGLONG nextAt = b.nextAt;
            b = BobOv(); b.hops = hops; b.stays = stays; b.nextAt = nextAt;
        }
        if (now >= b.nextAt) { b.hold = VPadState(); b.hold.buttons = kPadA; b.holdUntil = now + 80; b.nextAt = now + 900; out = b.hold; }
        return true;
    }
    b.wasStarted = true;
    {   // v0.7.9-fix1: say which board this round is (the levels differ in size; the board used to be clamped to 20x20)
        static int lw = -1, lh = -1, lx = 0, ly = 0;
        if (gs.bobW != lw || gs.bobH != lh || gs.bobMinX != lx || gs.bobMinY != ly) { lw = gs.bobW; lh = gs.bobH; lx = gs.bobMinX; ly = gs.bobMinY;
            Log("bots: back off barbarian: board %dx%d, tiles x %d..%d, y %d..%d", lw, lh, lx, lx + lw - 1, ly, ly + lh - 1); }
    }
    // our player actor (port index 0-based = game pad)
    const GameSnapshot::BobActor* me = nullptr;
    for (int i = 0; i < gs.bobActorCount; ++i) { const auto& A = gs.bobActors[i];
        if (A.player && A.port == gamePad) { me = &A; break; } }
    if (!me) {
        // v0.7.3-test7: not among the player actors by pad. Say so (it used to be a silent idle for the whole round) and, when the pad
        // number is unknown / not on the board, take the one player actor no other bot owns (seats fill in join order, so a bot that
        // was switched off and on can sit on a different port than its pad).
        // Free player actors (not on a pad another enabled bot owns), ascending by port; the human is the extra lowest one, so when there
        // are more free actors than unmatched bots the lowest ports are dropped. Unmatched bots take them in slot order.
        bool ownedPort[8] = {}; auto onBoard = [&](int pp) { for (int i = 0; i < gs.bobActorCount; ++i) if (gs.bobActors[i].player && gs.bobActors[i].port == pp) return true; return false; };
        int unmatched[4], nUn = 0, myRank = -1;
        for (int k = 0; k < kBotSlotCount; ++k) { if (!g_BotConfig.slot[k].enabled) continue; int gp = g_BotConfig.status[k].gamePad;
            if (gp >= 0 && gp < 8 && onBoard(gp)) { ownedPort[gp] = true; continue; }
            if (k == slot) myRank = nUn; unmatched[nUn++] = k; }
        int freeP[8], nFree = 0;
        for (int pp = 0; pp < 8; ++pp) if (!ownedPort[pp] && onBoard(pp)) freeP[nFree++] = pp;
        int drop = nFree > nUn ? nFree - nUn : 0;
        const GameSnapshot::BobActor* cand = nullptr; int nCand = nFree - drop;
        if (myRank >= 0 && myRank < nCand) { int want = freeP[drop + myRank];
            for (int i = 0; i < gs.bobActorCount; ++i) if (gs.bobActors[i].player && gs.bobActors[i].port == want) cand = &gs.bobActors[i]; }
        int unmatchedBots = (cand != nullptr) ? 1 : 0;
        if (now - b.missLogAt > 5000) { b.missLogAt = now; char ports[96]; int o = 0; ports[0] = 0;
            for (int i = 0; i < gs.bobActorCount && o < 80; ++i) if (gs.bobActors[i].player) o += wsprintfA(ports + o, "%s%d", o ? "," : "", gs.bobActors[i].port);
            Log("bots: P%d back off barbarian: no player actor on game pad %d (player ports on the board: %s)%s", slot + 2, gamePad, ports,
                cand ? "; taking a free actor (port shown in the next line)" : "; not hopping"); }
        if (!cand) return true;
        (void)nCand; (void)unmatchedBots;
        me = cand;
    }
    if (me->tx != b.lastTx || me->ty != b.lastTy) { b.lastTx = me->tx; b.lastTy = me->ty; b.movedAt = now; b.idleSince = now; }
    if (!b.idleSince) b.idleSince = now;
    const int mi = BobIdx(gs, me->tx, me->ty);
    // ---- where have we been: a heat map that cools over ~8 s (roaming = prefer tiles we haven't stood on lately)
    if (b.heatAt) {
        float dt = (float)(now - b.heatAt);
        if (dt > 0 && dt < 2000) {
            float k = 1.f - dt / 8000.f; if (k < 0) k = 0;
            for (int i = 0; i < GameSnapshot::kBobMaxTiles; ++i) b.heat[i] *= k;
            if (mi >= 0) b.heat[mi] += dt / 1000.f * 2.f;
        }
    }
    b.heatAt = now;
    // ---- enemy distance maps: current tile and previous tile
    static int dE[GameSnapshot::kBobMaxTiles], dEp[GameSnapshot::kBobMaxTiles], dP[GameSnapshot::kBobMaxTiles], tmp[GameSnapshot::kBobMaxTiles], dPot[GameSnapshot::kBobMaxTiles];
    for (int i = 0; i < GameSnapshot::kBobMaxTiles; ++i) { dE[i] = 99; dEp[i] = 99; dPot[i] = -1; }
    int nEnemy = 0;
    for (int i = 0; i < gs.bobActorCount; ++i) { const auto& A = gs.bobActors[i];
        if (!A.enemy) continue;
        ++nEnemy;
        BobBfs(gs, A.tx, A.ty, tmp);
        for (int k = 0; k < GameSnapshot::kBobMaxTiles; ++k) if (tmp[k] >= 0 && tmp[k] < dE[k]) dE[k] = tmp[k];
        if (A.prev && (A.ptx != A.tx || A.pty != A.ty)) {
            BobBfs(gs, A.ptx, A.pty, tmp);
            for (int k = 0; k < GameSnapshot::kBobMaxTiles; ++k) if (tmp[k] >= 0 && tmp[k] < dEp[k]) dEp[k] = tmp[k];
        }
    }
    // ---- the only item in the game is the extra-life potion (f_Potion_New, spawns when someone is down, lives 12..20 s):
    //      go for it when we are the closest player, it's reachable in time and the way isn't a death trap.
    bool fetch = false; int potDist = -1; float potLife = gs.bobPotionLife;
    if (gs.bobPotion && mi >= 0) {
        int pi = BobIdx(gs, gs.bobPotionX, gs.bobPotionY);
        if (pi >= 0) {
            BobBfs(gs, gs.bobPotionX, gs.bobPotionY, dPot);
            potDist = dPot[mi];
            if (potDist >= 0) {
                int best = 99;   // are we the closest living player? (ties go to the lower port)
                for (int i = 0; i < gs.bobActorCount; ++i) { const auto& A = gs.bobActors[i];
                    if (!A.player || &A == me) continue;
                    int ti = BobIdx(gs, A.tx, A.ty); if (ti < 0 || dPot[ti] < 0) continue;
                    int d = dPot[ti] * 2 + (A.port < me->port ? 1 : 0);
                    if (d < best) best = d; }
                bool closest = potDist * 2 + 1 <= best + 1;
                float hopSec = (g_Ini.bobHopDelayMs > 250 ? g_Ini.bobHopDelayMs : 250) / 1000.f + 0.25f;
                bool inTime = potLife < 0 || potLife > potDist * hopSec - 0.2f;
                fetch = closest && inTime;
            }
        }
    }
    // ---- nearest other player (don't crowd them: spread over the board)
    BobBfs(gs, me->tx, me->ty, dP);
    int bestBtn = -1; float bestScore = -1e9f; int bestX = 0, bestY = 0, bestDe = 0;
    auto tileScore = [&](int nx, int ny, int ni, bool isStay) -> float {
        int de = dE[ni]; if (de > 7) de = 7;
        float sc = (float)de * 9.f;
        if (gs.bobLava[ni]) sc -= 60.f;
        if (dE[ni] <= 1) sc -= 100.f;                  // enemy on or next to it
        if (dE[ni] == 2) sc -= 30.f;                   // nearP-miss: speeds the barbarians up
        if (dEp[ni] <= 1) sc -= 20.f;
        // edges and corners are dead ends: penalise by how few open neighbours there are
        int exits = 0; for (int e = 0; e < 4; ++e) if (BobWalkable(gs, nx + kDX[e], ny + kDY[e])) ++exits;
        sc -= (4 - exits) * ((4 - exits) >= 2 ? 12.f : 10.f);
        // roaming: tiles we haven't stood on lately; away from the other players
        sc -= b.heat[ni] * 10.f;
        int nearP = 99;
        for (int i = 0; i < gs.bobActorCount; ++i) { const auto& A = gs.bobActors[i]; if (!A.player || &A == me) continue;
            int d = abs(A.tx - nx) + abs(A.ty - ny); if (d < nearP) nearP = d; }
        if (nearP <= 1) sc -= 14.f; else if (nearP == 2) sc -= 5.f; else if (nearP >= 4) sc += 3.f;
        // pull toward the middle of the board (the edge ring is where the barbarians trap you)
        float cx = gs.bobMinX + (gs.bobW - 1) * 0.5f, cy = gs.bobMinY + (gs.bobH - 1) * 0.5f;
        sc -= (fabsf(nx - cx) + fabsf(ny - cy)) * 2.f;
        if (fetch && dPot[ni] >= 0 && dE[ni] >= 2) {
            sc += (float)(potDist - dPot[ni]) * 40.f;           // closer to the potion than now
            if (nx == gs.bobPotionX && ny == gs.bobPotionY) sc += 90.f;
        }
        (void)isStay;
        return sc;
    };
    for (int d = 0; d < 4; ++d) {
        int nx = me->tx + kDX[d], ny = me->ty + kDY[d];
        int ni = BobIdx(gs, nx, ny);
        if (ni < 0 || gs.bobBlocked[ni]) continue;
        bool occupied = false;   // another actor standing / landing there (can't hop onto it; never into a barbarian)
        for (int i = 0; i < gs.bobActorCount; ++i) { const auto& A = gs.bobActors[i];
            if (&A == me) continue;
            if (A.tx == nx && A.ty == ny) occupied = true;
            if (A.prev && A.moving && A.ptx == nx && A.pty == ny) occupied = true; }   // (a standing actor's old tile is free)
        if (occupied || dE[ni] == 0) continue;
        float score = tileScore(nx, ny, ni, false);
        if (score > bestScore) { bestScore = score; bestBtn = gs.bobButton[ni]; bestX = nx; bestY = ny; bestDe = dE[ni]; }
    }
    // staying is an option too, but only briefly: the longer we've stood here the worse it scores
    float stayScore = -1e9f; float lingerMs = (float)(now - b.idleSince);
    if (mi >= 0) { stayScore = tileScore(me->tx, me->ty, mi, true) - lingerMs / 1000.f * 40.f; }
    const int delay = g_Ini.bobHopDelayMs;
    bool emergency = mi >= 0 && dE[mi] <= 1;          // enemy on or next to our tile: hop right away
    bool allUnsafe = bestBtn >= 0 && bestDe <= 1;     // every move lands next to a barbarian: staying put is as good as it gets
    const char* mode = fetch ? "fetching the potion" : "roaming";
    bool stay = false;
    if (bestBtn < 0) stay = true;                                                    // nowhere to hop
    else if (!emergency) {
        if (allUnsafe && stayScore >= bestScore - 30.f) stay = true;
        else if (lingerMs < 1500.f && stayScore >= bestScore) stay = true;           // briefly idle is fine when it is the best tile
    }
    // v0.7.3-test7: the bots hop constantly. Idle for more than 2.5 s (4 s when every hop lands next to a barbarian) -> hop now.
    if (stay && bestBtn >= 0 && !emergency && b.lastHopAt && now - b.lastHopAt > (allUnsafe ? 4000u : 2500u)) stay = false;
    if (bestBtn < 0) b.nextAt = now + (ULONGLONG)delay;
    if (now - b.statusAt > 5000) {   // essential, rate limited: proves the driver is running and shows what it decided
        b.statusAt = now;
        Log("bots: P%d back off barbarian: at (%d,%d), %d barbarians, nearest %d hops, potion %s%s, %s, %s (hops %d, stays %d)", slot + 2, me->tx, me->ty, nEnemy,
            mi >= 0 ? dE[mi] : -1, gs.bobPotion ? "on the board" : "none", gs.bobPotion && potDist >= 0 ? (potDist ? " " : "") : "", mode,
            stay ? "standing" : "hopping", b.hops, b.stays);
        if (stay && b.lastHopAt && now - b.lastHopAt > 5000 && now - b.standLogAt > 5000) { b.standLogAt = now;
            Log("bots: P%d back off barbarian: has not hopped for %d s (%s)", slot + 2, (int)((now - b.lastHopAt) / 1000),
                bestBtn < 0 ? (mi < 0 ? "its tile is outside the board the bot reads" : "no free tile to hop to") : "waiting for a safer tile"); }
    }
    if (stay) { if (!b.stays || now - b.lastHopAt > 800) ++b.stays; return true; }
    if (!emergency && b.lastHopAt && now - b.lastHopAt < (ULONGLONG)delay) return true;   // wait between hops
    if (emergency && b.lastHopAt && now - b.lastHopAt < 250) return true;   // the last hop may still be in the air
    b.lastHopAt = now; ++b.hops;
    b.hold = VPadState(); b.hold.buttons = BobButtons(bestBtn);
    b.holdUntil = now + 70; b.nextAt = now + 160;    // tap = fresh edge
    out = b.hold;
    if (now - b.logAt > 4000 || b.hops == 1) { b.logAt = now; LogDiag("bots: P%d back off barbarian: hop to (%d,%d) button %d (score %d, %s)", slot + 2, bestX, bestY, bestBtn, (int)bestScore, mode); }
    return true;
}

bool BotMenuDrive(int slot, int gamePad, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    out = VPadState();
    if (gs.bob) return BobDrive(slot, gamePad, gs, now, out);
    if (gs.inLevel) return false;
    if (MapHold(slot, now, out)) return true;
    if (MapDrive(slot, gamePad, gs, now, out)) { MapHold(slot, now, out); return true; }
    if (ArenaMenuDrive(slot, gamePad, gs, now, out)) return true;
    return false;
}

} // namespace castlebots
