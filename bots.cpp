#include <windows.h>
#include "bots.h"
#include "botconfig.h"
#include "xinput_virtual.h"
#include "gamediag.h"
#include "log.h"
#include "gamestate.h"
#include "botai.h"
#include "track.h"

namespace castlebots {

static bool      g_wasEnabled[kBotSlotCount] = {};
static unsigned  g_lastRunId = 0;
static ULONGLONG g_testStart = 0;
static int       g_testMode = kTestOff;

static bool Tap(ULONGLONG t, ULONGLONG at, ULONGLONG len = 120) { return t >= at && t < at + len; }

static GameSnapshot g_gs;
static bool g_haveGs = false;

// ---- character select autopilot: join with A, step up (+1) until the portrait shows the menu
// character, then confirm with A. Up/down are lobby button_mapping[6]/[4] (+1/-1).
enum PickPhase { kPickStart, kPickWaitJoin, kPickNav, kPickReady, kPickConfirm, kPickDone };
struct PickState {
    int phase = kPickStart;
    ULONGLONG nextAt = 0, holdUntil = 0, navStart = 0;
    VPadState hold;
    int portrait = -1;        // 0..3 = selectscreen.portraitN-1 we believe is ours, -1 unknown
    int steps = 0, planned = 0;
    bool verify = false;      // true = gave up / can't verify; don't re-navigate on our own
    int readyWant = -1;
    long humanA0 = 0;         // human A presses seen when we joined (blind lock-in signal)
    int lastWant = -1; ULONGLONG wantAt = 0;   // menu character debounce
    ULONGLONG pressAt = 0;    // last navigation press (wait for a fresh read after it)
    int idxBefore = -1;       // portrait char_index before that press
    bool blindLogged = false;
    GsLobbySlot before[4];
};
static PickState g_pick[kBotSlotCount];
// Survives test restarts (so a second run doesn't tap A again and lock in the character);
// cleared when the bot is turned off or character select is left.
static bool g_joined[kBotSlotCount] = {};
static int  g_joinedPortrait[kBotSlotCount] = { -1, -1, -1 };
static ULONGLONG g_lobbySeenAt = 0;
static bool g_confirmed[kBotSlotCount] = {};   // pressed A to lock in its character
// OFF while in the game: the pad stays plugged in and idle (unplugging pops the game's
// "controller disconnected" pause); the bot backs out properly at the next character select.
static bool g_parked[kBotSlotCount] = {};
static bool g_inGameSeen[kBotSlotCount] = {};   // was joined when character select ended
struct LeaveState { int step = -1; ULONGLONG nextAt = 0, holdUntil = 0; VPadState hold; };
static LeaveState g_leave[kBotSlotCount];
static bool HumanLockedIn(int slot);

static VPadState Press(PickState& P, ULONGLONG now, WORD buttons, SHORT ly, ULONGLONG holdMs, ULONGLONG gapMs) {
    P.hold = VPadState(); P.hold.buttons = buttons; P.hold.ly = ly;
    P.holdUntil = now + holdMs; P.nextAt = now + holdMs + gapMs;
    return P.hold;
}

static int FindOurPortrait(int slot, const PickState& P) {
    if (!g_haveGs || !g_gs.inLobby) return -1;
    int pad = g_BotConfig.status[slot].gamePad;
    for (int i = 0; i < 4; ++i) {          // best: lobby_player says which player is on our pad
        const GsLobbySlot& L = g_gs.lobby[i];
        if (L.lobbyPlayerRead && L.active && L.local && L.localPort == pad && pad >= 0) return i;
    }
    for (int i = 0; i < 4; ++i) {          // else: the portrait that started character picking since our A
        const GsLobbySlot& L = g_gs.lobby[i]; const GsLobbySlot& B = P.before[i];
        if (L.overlayVisible == 1 && B.overlayVisible == 0) return i;
    }
    for (int i = 0; i < 4; ++i) {
        const GsLobbySlot& L = g_gs.lobby[i]; const GsLobbySlot& B = P.before[i];
        if (L.numChars > 0 && (B.numChars == 0 || L.charIndex != B.charIndex || L.playerType != B.playerType)) return i;
    }
    if (pad >= 0 && pad < 4 && g_gs.lobby[pad].numChars > 0) return pad;   // portraitN = player port N
    return -1;
}

static void LogSlot(int pn, const char* why, int portrait) {
    if (!g_haveGs || portrait < 0) return;
    const GsLobbySlot& L = g_gs.lobby[portrait];
    char list[272]; int o = 0; list[0] = 0;
    for (int i = 1; i <= L.numChars && i < kGsMaxChars && o < 250; ++i) o += wsprintfA(list + o, "%s%d", i > 1 ? "," : "", L.chars[i]);
    Log("bots: P%d %s: portrait %d char %d index %d/%d offered [%s] selected %d overlay %d lobby_player %s active %d port %d",
        pn, why, portrait + 1, L.playerType, L.charIndex, L.numChars, list, L.selected, L.overlayVisible,
        L.lobbyPlayerRead ? "read" : "unread", L.active, L.localPort);
}

static VPadState AutoPick(int slot, ULONGLONG now) {
    PickState& P = g_pick[slot];
    if (now < P.holdUntil) return P.hold;
    if (now < P.nextAt || P.phase == kPickDone) return VPadState();
    const int want = GameCharIdForMenuIndex(g_BotConfig.slot[slot].character);
    const int pn = slot + 2;
    if (want != P.lastWant) { if (P.lastWant >= 0) P.wantAt = now; P.lastWant = want; }
    switch (P.phase) {
    case kPickStart:
        if (g_joined[slot]) {
            P.portrait = g_joinedPortrait[slot];
            Log("bots: P%d already joined (portrait %d); going straight to character %d", pn, P.portrait + 1, want);
            P.humanA0 = GameHumanAPresses();
            P.phase = kPickNav; P.navStart = now; P.steps = 0; P.planned = -1;
            return VPadState();
        }
        for (int i = 0; i < 4; ++i) P.before[i] = g_haveGs ? g_gs.lobby[i] : GsLobbySlot();
        Log("bots: P%d tapping A to join (game pad %d)%s", pn, g_BotConfig.status[slot].gamePad,
            g_haveGs ? "" : " [no game state: stays on the default character, locks in on your next A]");
        P.humanA0 = GameHumanAPresses();
        P.phase = kPickWaitJoin; g_joined[slot] = true;   // (so OFF right now still backs out)
        return Press(P, now, kPadA, 0, 150, 1350);
    case kPickWaitJoin:
        P.portrait = FindOurPortrait(slot, P);
        g_joined[slot] = true; g_joinedPortrait[slot] = P.portrait;
        if (P.portrait >= 0) LogSlot(pn, "joined", P.portrait);
        else Log("bots: P%d joined; no character select data yet%s", pn, g_haveGs ? "" : " (game state unavailable)");
        P.phase = kPickNav; P.navStart = now; P.steps = 0; P.planned = -1;
        return VPadState();
    case kPickNav: {
        if (now - P.wantAt < 600) return VPadState();          // menu character still changing
        if (P.portrait < 0 && g_haveGs && g_gs.inLobby) {      // state came up after we joined
            P.portrait = FindOurPortrait(slot, P);
            if (P.portrait >= 0) { g_joinedPortrait[slot] = P.portrait; LogSlot(pn, "found its portrait", P.portrait); }
        }
        const GsLobbySlot* L = (P.portrait >= 0 && g_haveGs && g_gs.inLobby) ? &g_gs.lobby[P.portrait] : nullptr;
        if (!L || L->numChars <= 0 || L->playerType <= 0) {
            // Blind: never scroll (better a wrong knight than endless scrolling).
            if (!P.blindLogged) {
                P.blindLogged = true;
                Log("bots: P%d: no character select data; staying on the default character", pn);
            }
            P.phase = kPickReady; P.verify = true; return VPadState();
        }
        if (P.pressAt) {                                        // feedback: wait for a read after the press
            if (g_gs.tick < P.pressAt + 150) return VPadState();
            if (L->charIndex == P.idxBefore && now - P.pressAt < 1200) return VPadState();
            if (L->charIndex == P.idxBefore) {
                LogSlot(pn, "press didn't move the portrait; stopping", P.portrait);
                P.pressAt = 0; P.phase = kPickReady; P.verify = true; return VPadState();
            }
            P.pressAt = 0;
        }
        if (L->playerType == want) {
            LogSlot(pn, "on its character", P.portrait);
            P.phase = kPickReady; P.verify = false; return VPadState();
        }
        int target = 0;
        for (int i = 1; i <= L->numChars && i < kGsMaxChars; ++i) if (L->chars[i] == want) target = i;
        if (!target) {
            LogSlot(pn, "wanted character isn't offered (locked or taken); staying", P.portrait);
            P.phase = kPickReady; P.verify = true; return VPadState();
        }
        if (P.steps >= L->numChars || now - P.navStart > 15000) {
            LogSlot(pn, "couldn't reach its character in one full cycle; staying", P.portrait);
            P.phase = kPickReady; P.verify = true; return VPadState();
        }
        int dir = 1;   // up = next (+1), down = previous (-1), wraps
        if (L->charIndex > 0) {
            int fwd = (target - L->charIndex + L->numChars) % L->numChars;
            dir = (fwd <= L->numChars - fwd) ? 1 : -1;
        }
        if (P.steps == 0) LogSlot(pn, dir > 0 ? "navigating up" : "navigating down", P.portrait);
        ++P.steps;
        P.idxBefore = L->charIndex; P.pressAt = now;
        return Press(P, now, dir > 0 ? kPadUp : kPadDown, dir > 0 ? 30000 : -30000, 120, 200);
    }
    case kPickReady: {
        // On the menu character; lock in only after a human has locked in (P2 first, then P3, P4).
        const GsLobbySlot* L = (P.portrait >= 0 && g_haveGs && g_gs.inLobby) ? &g_gs.lobby[P.portrait] : nullptr;
        if (P.readyWant < 0) P.readyWant = want;
        bool stateNow = L && L->numChars > 0 && L->playerType > 0;
        if (want != P.readyWant || (!P.verify && stateNow && L->playerType != want) || (P.blindLogged && stateNow)) {
            if (want != P.readyWant) Log("bots: P%d menu character changed; going to character %d", pn, want);
            P.verify = false; P.readyWant = -1; P.blindLogged = false;
            P.phase = kPickNav; P.navStart = now; P.steps = 0; P.planned = -1; P.pressAt = 0;
            return VPadState();
        }
        bool turn = HumanLockedIn(slot);
        for (int k = 0; k < slot && turn; ++k)
            if (g_BotConfig.slot[k].enabled && !g_parked[k] && g_leave[k].step < 0 && !g_confirmed[k]) turn = false;
        if (!turn) {
            static ULONGLONG lastWait[kBotSlotCount] = {};
            if (now - lastWait[slot] >= 1000) {
                lastWait[slot] = now;
                Log(HumanLockedIn(slot) ? "bots: P%d waiting for the bot before it to lock in" : "bots: P%d waiting for a human to lock in", pn);
            }
            return VPadState();
        }
        P.phase = kPickConfirm;
        return VPadState();
    }
    case kPickConfirm: {
        const GsLobbySlot* L = (P.portrait >= 0 && g_haveGs && g_gs.inLobby) ? &g_gs.lobby[P.portrait] : nullptr;
        Log("bots: P%d confirming with A (portrait char %d, wanted %d)", pn, L ? L->playerType : -1, want);
        P.phase = kPickDone; g_confirmed[slot] = true;
        return Press(P, now, kPadA, 0, 150, 500);
    }
    }
    return VPadState();
}

static bool IsBotPortrait(int i) {
    for (int k = 0; k < kBotSlotCount; ++k) if (g_joinedPortrait[k] == i) return true;
    return false;
}

// A human has locked in: the lobby state says a non-bot portrait is selected, or (works without any
// game state) a human pad pressed A after this bot joined. The human is already on the picker when
// the bot is turned on, so their next A is their lock-in.
static bool HumanLockedIn(int slot) {
    if (g_haveGs && g_gs.inLobby)
        for (int i = 0; i < 4; ++i) if (g_gs.lobby[i].selected && !IsBotPortrait(i)) return true;
    return GameHumanAPresses() - g_pick[slot].humanA0 >= 1;
}

// Automatic behaviour of a bot that is ON: character select -> drop in right away (one bot at a
// time, P2 first), go to the menu character, lock in once a human has locked in; in a level ->
// follow and fight.

// ---- end-of-stage level-up stat screen (MAP f_StatScreen): only the bot whose screen is up (hudN.port ==
// gamePad+1) presses anything. Points go one at a time to the lowest stat (ties: Strength, Magic, Defense,
// Agility), moving the highlight with up/down and adding with RIGHT; every press waits for the game to show
// it (row changed / points dropped). With no points left: A (and A again if it asks "are you sure").
struct StatDrive {
    int key = -1;                 // playerNum*16+port of the screen we're on
    ULONGLONG seenAt = 0, holdUntil = 0, nextAt = 0, waitUntil = 0;
    VPadState hold;
    int expect = 0;               // 0 none, 1 row change, 2 points drop, 3 accept
    int lastPos = 0, lastPoints = 0, lastSum = 0, fails = 0, aPresses = 0;
    bool lastAys = false;
    bool gaveUp = false, doneLogged = false;
};
static StatDrive g_sd[kBotSlotCount];
static const char* kStatName[4] = { "Strength", "Magic", "Defense", "Agility" };

static int StatTarget(const GsStatScreen& S) {
    int best = -1;
    for (int i = 0; i < 4; ++i) if (S.stat[i] < 25 && (best < 0 || S.stat[i] < S.stat[best])) best = i;
    return best;   // 0..3, -1 all maxed
}

// Returns true (and the pad state) while this bot is driving its stat screen.
static bool StatScreenDrive(int slot, ULONGLONG now, VPadState& out) {
    out = VPadState();
    StatDrive& D = g_sd[slot];
    const GsStatScreen& S = g_gs.stat;
    int pad = g_BotConfig.status[slot].gamePad;
    bool fresh = (DWORD)now - g_gs.tick < 400;
    if (!g_haveGs || g_gs.inLevel || g_gs.inLobby || !S.active || pad < 0 || S.port != pad + 1) {
        if (D.key >= 0 && (!g_haveGs || !S.active || S.port != pad + 1)) {
            Log("bots: P%d stat screen finished", slot + 2);
            D = StatDrive();
        }
        return false;
    }
    const int pn = slot + 2;
    int key = S.playerNum * 16 + S.port;
    if (key != D.key) {
        D = StatDrive(); D.key = key; D.seenAt = now;
        Log("bots: P%d level-up stat screen: %d points to spend (Str %d, Mag %d, Def %d, Agi %d)", pn, S.points, S.stat[0], S.stat[1], S.stat[2], S.stat[3]);
    }
    if (now < D.holdUntil) { out = D.hold; return true; }
    if (now < D.nextAt || now - D.seenAt < 800 || !fresh) return true;      // release gap / let the screen settle
    if (D.gaveUp) return true;
    // feedback from the last press
    if (D.expect) {
        int sum = S.stat[0] + S.stat[1] + S.stat[2] + S.stat[3];
        bool got = D.expect == 1 ? S.pos != D.lastPos : D.expect == 2 ? (S.points < D.lastPoints || sum > D.lastSum) : false;
        if (D.expect == 3) got = S.ready || (S.areYouSure && !D.lastAys);
        if (got) { D.expect = 0; D.fails = 0; }
        else if (now < D.waitUntil) return true;
        else {
            D.expect = 0;
            if (++D.fails >= 8) { D.gaveUp = true; Log("bots: P%d stat screen: the game isn't reacting to its presses; leaving it to you", pn); return true; }
            Log("bots: P%d stat screen: no reaction to the last press (try %d)", pn, D.fails);
        }
    }
    auto press = [&](WORD b, SHORT lx, SHORT ly, int expect, ULONGLONG wait) {
        D.hold = VPadState(); D.hold.buttons = b; D.hold.lx = lx; D.hold.ly = ly;
        D.holdUntil = now + 100; D.nextAt = now + 220;
        D.expect = expect; D.lastPos = S.pos; D.lastPoints = S.points; D.waitUntil = now + 700;
        D.lastSum = S.stat[0] + S.stat[1] + S.stat[2] + S.stat[3]; D.lastAys = S.areYouSure;
        (void)wait;
        out = D.hold;
    };
    int tgt = S.points > 0 ? StatTarget(S) : -1;
    if (tgt >= 0) {
        int want = tgt + 1;
        if (S.pos != want) {
            int down = (want - S.pos + 4) % 4;               // presses down (pos+1, wraps)
            bool goDown = down <= 2;
            Log("bots: P%d stat screen: moving %s to %s", pn, goDown ? "down" : "up", kStatName[tgt]);
            press(goDown ? kPadDown : kPadUp, 0, goDown ? -30000 : 30000, 1, 700);
            return true;
        }
        Log("bots: P%d stat screen: +1 %s (%d -> %d), %d points left after this", pn, kStatName[tgt], S.stat[tgt], S.stat[tgt] + 1, S.points - 1);
        press(kPadRight, 30000, 0, 2, 700);
        return true;
    }
    // all points spent (or every stat maxed): accept
    if (D.aPresses >= 6) return true;
    ++D.aPresses;
    Log("bots: P%d stat screen: %s", pn, S.areYouSure ? "A again (are you sure? yes)" : S.points > 0 ? "every stat is maxed; A to continue" : "all points spent; A to continue");
    press(kPadA, 0, 0, 3, 700);
    return true;
}

static VPadState Auto(int slot, ULONGLONG now) {
    // Character select, or no game state at all (blind: the user turns bots on at character select).
    if (!g_haveGs || !g_gs.inLevel) {
        {   VPadState sd;
            if (StatScreenDrive(slot, now, sd)) return sd; }   // the bot's own level-up screen (the one menu bots press in)
        if (g_haveGs && !g_gs.inLobby && g_pick[slot].phase == kPickStart && !g_joined[slot] && g_inGameSeen[slot])
            return VPadState();   // map/menus after a level: wait for character select
        PickState& P = g_pick[slot];
        if (P.phase == kPickStart && !g_joined[slot]) {
            // Join one bot at a time (P2 first) so each one's portrait is easy to tell apart.
            for (int k = 0; k < slot; ++k)
                if (g_BotConfig.slot[k].enabled && !g_parked[k] && g_leave[k].step < 0 &&
                    (g_pick[k].phase == kPickStart || g_pick[k].phase == kPickWaitJoin)) return VPadState();
            // Already in the session (e.g. back at character select after a level)? Don't tap A,
            // that would lock in the current character.
            int pad = g_haveGs ? g_BotConfig.status[slot].gamePad : -1;
            for (int i = 0; i < 4 && pad >= 0; ++i) {
                const GsLobbySlot& L = g_gs.lobby[i];
                if (L.lobbyPlayerRead && L.active && L.local && L.localPort == pad) {
                    g_joined[slot] = true; g_joinedPortrait[slot] = i;
                    if (L.selected) g_confirmed[slot] = true;
                    Log("bots: P%d is already in character select (portrait %d)", slot + 2, i + 1);
                    break;
                }
            }
        }
        if (g_confirmed[slot] && P.phase != kPickDone && !(now < P.holdUntil)) P.phase = kPickDone;
        return AutoPick(slot, now);
    }
    if (g_gs.inLevel) {
        if (!g_joined[slot] && !g_inGameSeen[slot]) {
            static ULONGLONG last[kBotSlotCount] = {};
            if (now - last[slot] > 5000) {
                last[slot] = now;
                Log("bots: P%d is ON but not in this level; it joins at the next character select "
                    "(the PC game only lets players join there)", slot + 2);
            }
            return VPadState();
        }
        // Paused / menus / loading, or a stale snapshot: hands off the controller entirely.
        const char* why = nullptr;
        bool stale = (DWORD)now - g_gs.tick > 350;
        if (stale || GameUiBlocked(true, &why)) {
            static ULONGLONG s_logAt[kBotSlotCount] = {}; static const char* s_why[kBotSlotCount] = {};
            const char* w = stale ? "game state is stale" : why;
            if (w != s_why[slot] || now - s_logAt[slot] > 10000) { s_why[slot] = w; s_logAt[slot] = now; Log("bots: P%d idle (%s)", slot + 2, w); }
            BotAiInterrupt(slot);
            return VPadState();
        }
        return BotAiTick(slot, g_BotConfig.status[slot].gamePad, g_gs, now);
    }
    return VPadState();
}

// OFF at character select: back out like a player would (B to un-pick if it locked in, B to
// leave), then unplug the pad.
static VPadState LeaveLobby(int slot, ULONGLONG now) {
    LeaveState& V = g_leave[slot];
    if (now < V.holdUntil) return V.hold;
    if (now < V.nextAt) return VPadState();
    auto press = [&](WORD b, ULONGLONG gap) {
        V.hold = VPadState(); V.hold.buttons = b; V.holdUntil = now + 150; V.nextAt = now + 150 + gap; return V.hold;
    };
    const int pn = slot + 2;
    int por = g_joinedPortrait[slot];
    bool selected = (por >= 0 && g_haveGs && g_gs.inLobby) ? g_gs.lobby[por].selected != 0 : g_confirmed[slot];
    switch (V.step) {
    case 0:
        if (!g_joined[slot]) { V.step = 2; return VPadState(); }
        if (selected) { Log("bots: P%d leaving: B to un-pick its character", pn); V.step = 1; return press(kPadB, 650); }
        V.step = 1; return VPadState();
    case 1:
        Log("bots: P%d leaving: B to leave character select", pn);
        g_joined[slot] = false; g_confirmed[slot] = false; g_joinedPortrait[slot] = -1;
        V.step = 2; return press(kPadB, 700);
    case 2:
        Log("bots: P%d left; controller unplugged", pn);
        VPadSetConnected(slot, false);
        g_parked[slot] = false; g_inGameSeen[slot] = false; g_pick[slot] = PickState();
        V = LeaveState();
        return VPadState();
    }
    return VPadState();
}

static VPadState Script(int slot, ULONGLONG now) {
    VPadState s;
    if (g_testMode == kTestOff || !g_testStart) return s;
    // Stagger the bots (P2 first) so they join in order.
    ULONGLONG start = g_testStart + (ULONGLONG)slot * 700;
    if (now < start) return s;
    ULONGLONG t = now - start;
    switch (g_testMode) {
    case kTestTapA:       if (Tap(t, 0)) s.buttons |= kPadA; break;
    case kTestTapARepeat: if (t < 30000 && (t % 2000) < 120) s.buttons |= kPadA; break;
    case kTestTapStart:   if (Tap(t, 0)) s.buttons |= kPadStart; break;
    case kTestWalk:
        if (t < 1500) s.lx = 30000;
        else if (t < 3000) s.lx = -30000;
        break;
    case kTestJumpAttack:
        if (Tap(t, 0, 150)) s.buttons |= kPadA;
        if (Tap(t, 300, 120)) s.buttons |= kPadX;
        break;
    }
    return s;
}

bool BotsTestStatDrive(int slot, const GameSnapshot& gs, ULONGLONG now, VPadState& out) {
    g_gs = gs; g_haveGs = true;
    return StatScreenDrive(slot, now, out);
}

void BotsTestMarkInGame(int slot) { g_joined[slot] = true; g_inGameSeen[slot] = true; g_pick[slot].phase = kPickDone; }

void BotsTick() {
    ULONGLONG now = GetTickCount64();
    GameStateTick();               // reads the game (at most 10x/s, 2 ms budget) on this (the game's) thread
    g_haveGs = GameStateGet(g_gs);
    if (g_haveGs && g_gs.inLevel && (DWORD)now - g_gs.tick < 2000) TrackTick(g_gs, now);
    bool lobbyNow = g_haveGs && g_gs.inLobby;
    if (lobbyNow) {
        if (!g_lobbySeenAt) {                      // (re)entered character select: start fresh
            for (int i = 0; i < kBotSlotCount; ++i) {
                g_joined[i] = false; g_confirmed[i] = false; g_joinedPortrait[i] = -1; g_pick[i] = PickState();
                if (g_parked[i] && g_leave[i].step < 0) {
                    g_leave[i] = LeaveState(); g_leave[i].step = 0;
                    g_joined[i] = true;            // it was in the game; assume it's still in the session
                    int pad = g_BotConfig.status[i].gamePad;
                    for (int k = 0; k < 4; ++k)
                        if (g_gs.lobby[k].lobbyPlayerRead && g_gs.lobby[k].active && g_gs.lobby[k].localPort == pad) g_joinedPortrait[i] = k;
                    Log("bots: P%d was turned OFF during the game; leaving now", i + 2);
                }
            }
        }
        g_lobbySeenAt = now;
    } else if (g_lobbySeenAt && now - g_lobbySeenAt > 3000) {   // left character select
        g_lobbySeenAt = 0;
        for (int i = 0; i < kBotSlotCount; ++i) {
            g_inGameSeen[i] = g_joined[i] && g_BotConfig.slot[i].enabled;
            if (g_leave[i].step >= 0) { g_leave[i] = LeaveState(); g_parked[i] = true; }   // finish at next select
            g_pick[i] = PickState(); g_pick[i].phase = kPickDone;   // nothing to pick until the next select
        }
    }
    if (g_BotConfig.testRunId != g_lastRunId) {
        g_lastRunId = g_BotConfig.testRunId;
        g_testMode = g_BotConfig.testMode;
        g_testStart = now + 300;   // small delay so the Enter press isn't mixed in
        for (auto& p : g_pick) p = PickState();   // restart cleanly: drop any held button and pending steps
        Log("bots: running test '%s' on bots that are ON", kTestModeNames[g_testMode]);
    }
    for (int s = 0; s < kBotSlotCount; ++s) {
        bool en = g_BotConfig.slot[s].enabled;
        if (en != g_wasEnabled[s]) {
            g_wasEnabled[s] = en;
            BotAiReset(s);
            if (en) {
                bool wasHeld = g_parked[s] || g_leave[s].step >= 0;
                g_parked[s] = false; g_leave[s] = LeaveState();
                VPadSetConnected(s, true);
                if (!wasHeld) { g_pick[s] = PickState(); g_pick[s].nextAt = now + 500; }   // let the game see the new pad first
                else Log("bots: P%d back ON before it left; carrying on", s + 2);
            } else if ((lobbyNow || (!g_haveGs && !g_confirmed[s])) && g_joined[s]) {
                g_leave[s] = LeaveState(); g_leave[s].step = 0; g_pick[s] = PickState();
            } else if (!lobbyNow && (g_joined[s] || g_inGameSeen[s])) {
                g_parked[s] = true;
                Log("bots: P%d OFF during the game: controller stays plugged in and idle (unplugging pauses the "
                    "game); it leaves at the next character select", s + 2);
            } else {
                VPadSetConnected(s, false);
                g_joined[s] = false; g_confirmed[s] = false; g_joinedPortrait[s] = -1; g_pick[s] = PickState();
            }
        }
        if (en) {
            bool testing = g_testMode != kTestOff && g_testStart && now < g_testStart + 30000;
            VPadState st = testing ? Script(s, now) : Auto(s, now);
            if (!testing) {
                st.buttons &= (WORD)~(kPadStart | kPadBack);          // bots never press Start/Back
                const char* why = nullptr;
                if (GameUiBlocked(g_haveGs && g_gs.inLevel, &why)) {   // paused anywhere: neutral
                    static ULONGLONG s_statBlockLog = 0;
                    if (g_haveGs && g_gs.stat.active && now - s_statBlockLog > 5000) {
                        s_statBlockLog = now; Log("bots: level-up stat screen is up but the game reports %s; bots not pressing", why ? why : "paused");
                    }
                    st = VPadState();
                }
            }
            VPadSetState(s, st);
        } else if (g_leave[s].step >= 0) {
            VPadSetState(s, (lobbyNow || !g_haveGs) ? LeaveLobby(s, now) : VPadState());
        } else if (g_parked[s]) {
            VPadSetState(s, VPadState());
        }
        int xi = VPadIndexForSlot(s);
        if (xi >= 0) g_BotConfig.status[s].gamePad = GamePadForXInputIndex(xi);
    }
}

} // namespace castlebots
