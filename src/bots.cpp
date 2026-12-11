#include <stdio.h>
#include <string.h>
#include <windows.h>
#include "bots.h"
#include "inputblock.h"
#include "botconfig.h"
#include "xinput_virtual.h"
#include "gamediag.h"
#include "log.h"
#include "gamestate.h"
#include "botai.h"
#include "botmenu.h"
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
static const ULONGLONG kConfirmBlindMs = 10000;   // v0.7.2e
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
    ULONGLONG readyAt = 0;    // v0.7.2e: when the bot reached kPickReady (the unverified-confirm timeout counts from here)
    bool forced = false;      // v0.7.2e: confirming on whatever character it has after the timeout
    GsLobbySlot before[4];
};
static PickState g_pick[kBotSlotCount];
// Survives test restarts (so a second run doesn't tap A again and lock in the character);
// cleared when the bot is turned off or character select is left.
static bool g_joined[kBotSlotCount] = {};
static int  g_joinedPortrait[kBotSlotCount] = { -1, -1, -1 };
static ULONGLONG g_lobbySeenAt = 0;
static bool g_lobbyNow = false;   // v0.7.1: LobbyNow() this tick
static ULONGLONG g_lastLobbyAt = 0;   // v0.7.2e: last tick character select was classified (portraits or flag)
static ULONGLONG g_f7At = 0;          // v0.7.2e: last tick the F7 menu was open

// v0.7.2e: is the world map positively what is on screen, so the blind "copy the human's A" fallback may run? The game's map flag is 1 on
// the world map AND in character select, so it is not enough: the lobby flag must be 0, the title screen (g_bMenu / g_bExitGame) must not
// be up, no portraits may have been read for 3 s, the F7 menu must be shut (and have been for 300 ms), and this bot must have been through
// a game (inGameSeen), because a bot that has only just joined character select has no business on the map.
bool MapBlindAllowed(int mapF, int menuF, int lobbyF, int exitF, unsigned long long now, unsigned long long lastLobbyAt, unsigned long long f7At, bool inGameSeen) {
    if (mapF != 1 || menuF == 1 || lobbyF != 0 || exitF == 1) return false;
    if (lastLobbyAt && now - lastLobbyAt <= 3000) return false;
    if (f7At && now - f7At < 300) return false;
    return inGameSeen;
}
// v0.7.2 scene classification (what the bots think they're looking at), logged on every change.
enum Scene { kScNone, kScStale, kScLobby, kScLevel, kScBob, kScArenaMenu, kScMap, kScMapBlind, kScOther };
static int g_scene = kScNone;
static const char* g_menuGate[kBotSlotCount] = {};   // why Auto skipped the menu drivers last time (nullptr = it didn't)
static const char* SceneName(int s) {
    switch (s) { case kScNone: return "no game state"; case kScStale: return "game state is stale"; case kScLobby: return "character select";
        case kScLevel: return "in a level"; case kScBob: return "Back Off Barbarian"; case kScArenaMenu: return "arena menu";
        case kScMap: return "world map"; case kScMapBlind: return "world map (not readable)"; default: return "other screen"; }
}
int BotsScene() { return g_scene; }
void BotsTestSetScene(int sc) { g_scene = sc; }
// v0.7.2b: on the world map the engine's "paused" byte (ctx+0x2f3d) came up right after the human pressed A on the Insane node
// (log 16:06:09 "menu driver skipped: game paused") and silenced the bots exactly when they had to press. On the map, ignore that
// one reason unless the pause menu belongs to this bot's own pad (port states == 2, "a player paused", still block).
bool MapPauseIgnorable(int slot, const char* why) {
    if (!why || strcmp(why, "game paused") != 0) return false;
    if (g_scene != kScMap && g_scene != kScMapBlind) return false;
    int owner = GameUiPauseOwnerPad();
    if (owner >= 0 && owner == g_BotConfig.status[slot].gamePad) return false;
    static ULONGLONG s_logAt = 0; ULONGLONG t = GetTickCount64();
    if (t - s_logAt > 5000) { s_logAt = t; Log("bots: world map: the game reports \"paused\" (owner pad %d); not treated as a pause on the map", owner); }
    return true;
}
static bool g_confirmed[kBotSlotCount] = {};   // pressed A to lock in its character
// OFF while in the game: the pad stays plugged in and idle (unplugging pops the game's
// "controller disconnected" pause); the bot backs out properly at the next character select.
static bool g_parked[kBotSlotCount] = {};
static bool g_inGameSeen[kBotSlotCount] = {};   // was joined when character select ended
struct LeaveState { int step = -1; ULONGLONG nextAt = 0, holdUntil = 0; VPadState hold; };
static LeaveState g_leave[kBotSlotCount];
static bool HumanLockedIn(int slot);
static long HumanAEffective(ULONGLONG now);
static bool BotJoinPending(int slot, ULONGLONG now);
static bool MenuHoldsConfirm(ULONGLONG now);

static ULONGLONG g_botATapUntil = 0;   // v0.7.3-test4: a bot's own A press is in flight until this time (+ echo margin)
static VPadState Press(PickState& P, ULONGLONG now, WORD buttons, SHORT ly, ULONGLONG holdMs, ULONGLONG gapMs) {
    if (buttons & kPadA) g_botATapUntil = now + holdMs + 400;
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
            P.humanA0 = HumanAEffective(now);
            P.phase = kPickNav; P.navStart = now; P.steps = 0; P.planned = -1;
            return VPadState();
        }
        for (int i = 0; i < 4; ++i) P.before[i] = g_haveGs ? g_gs.lobby[i] : GsLobbySlot();
        Log("bots: P%d tapping A to join (game pad %d)%s", pn, g_BotConfig.status[slot].gamePad,
            g_haveGs ? "" : " [no game state: stays on the default character, locks in on your next A]");
        P.humanA0 = HumanAEffective(now);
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
        if (!P.readyAt) P.readyAt = now;
        if (want != P.readyWant || (!P.verify && stateNow && L->playerType != want) || (P.blindLogged && stateNow)) {
            if (want != P.readyWant) Log("bots: P%d menu character changed; going to character %d", pn, want);
            P.verify = false; P.readyWant = -1; P.blindLogged = false; P.readyAt = 0;
            P.phase = kPickNav; P.navStart = now; P.steps = 0; P.planned = -1; P.pressAt = 0;
            return VPadState();
        }
        bool turn = HumanLockedIn(slot);
        for (int k = 0; k < slot && turn; ++k)
            if (g_BotConfig.slot[k].enabled && !g_parked[k] && g_leave[k].step < 0 && !g_confirmed[k]) turn = false;
        const bool joining = turn && BotJoinPending(slot, now), menuHold = turn && MenuHoldsConfirm(now);
        if (!turn || joining || menuHold) {
            static ULONGLONG lastWait[kBotSlotCount] = {};
            if (now - lastWait[slot] >= 1000) {
                lastWait[slot] = now;
                Log(joining ? "bots: P%d waiting for the other bots to finish joining" : menuHold ? "bots: P%d waiting for the F7 menu to close before locking in"
                    : HumanLockedIn(slot) ? "bots: P%d waiting for the bot before it to lock in" : "bots: P%d waiting for a human to lock in", pn);
            }
            return VPadState();
        }
        // v0.7.2e: only lock in on the character it wants. Unreadable / different (taken, locked, blind): wait kConfirmBlindMs for the
        // reading, then lock in on whatever it has (and say so), so a screen we can't read never blocks the game for good.
        bool onWant = stateNow && L->playerType == want;
        if (!onWant) {
            if (now - P.readyAt < kConfirmBlindMs) {
                static ULONGLONG lastUnv[kBotSlotCount] = {};
                if (now - lastUnv[slot] >= 3000) {
                    lastUnv[slot] = now;
                    Log("bots: P%d not confirming yet: its portrait shows %s, wanted %d (waiting up to %d s for the reading)", pn,
                        stateNow ? "another character" : "nothing readable", want, (int)(kConfirmBlindMs / 1000));
                }
                return VPadState();
            }
            P.forced = true;
        }
        P.phase = kPickConfirm;
        return VPadState();
    }
    case kPickConfirm: {
        const GsLobbySlot* L = (P.portrait >= 0 && g_haveGs && g_gs.inLobby) ? &g_gs.lobby[P.portrait] : nullptr;
        if (!P.forced && !(L && L->numChars > 0 && L->playerType == want)) {   // lost the reading between the checks: never press blind
            P.phase = kPickReady; return VPadState();
        }
        if (P.forced) Log("bots: P%d confirming after %d s on whatever it has (portrait char %d, wanted %d): the screen wasn't readable / the character isn't available",
                          pn, (int)(kConfirmBlindMs / 1000), L ? L->playerType : -1, want);
        else Log("bots: P%d confirming with A (portrait char %d, wanted %d)", pn, L ? L->playerType : -1, want);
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
// v0.7.3-test4: a "selected" portrait only counts as the human's when it can be the human's: not a joined bot's portrait, and not the
// portrait of any enabled bot's pad (portraitN = player port N; a bot that tapped A to join but whose portrait isn't recognised yet
// owns its pad's portrait, and the P4 bot's keyboard/mouse pad 3 did flag its own portrait "selected" at the join tap). lobby_player,
// when read, names the port that seat belongs to.
static bool PortraitCanBeHuman(int i, const GsLobbySlot& L) {
    for (int k = 0; k < kBotSlotCount; ++k) {
        if (!g_BotConfig.slot[k].enabled) continue;
        int pad = g_BotConfig.status[k].gamePad;
        if (pad < 0 && g_joinedPortrait[k] < 0) pad = k + 1;     // pad not known yet: P2 -> 1, P3 -> 2, P4 -> 3
        if (pad == i) return false;
        if (L.lobbyPlayerRead && L.local && L.localPort >= 0 && L.localPort == pad) return false;
    }
    return true;
}
// v0.7.3-test4: the human-A counter, minus increments that landed while one of the bots was pressing A itself (join tap / confirm). The
// P4 bot's pad 3 is the keyboard/mouse pad, so its own join tap could be counted as "the human pressed A" (P2 and P3 then locked in
// 90 ms after P4's tap, in both the 2026-12-04 16:08 and the 2026-12-11 13:49 sessions, and never after P3's tap).
static long HumanAEffective(ULONGLONG now) {
    static long seen = 0, echoes = 0;
    long cur = GameHumanAPresses();
    if (cur != seen) { if (cur > seen && now <= g_botATapUntil) echoes += cur - seen; seen = cur; }
    return cur - echoes;
}
static ULONGLONG g_lockNow = 0;   // the tick being processed (set by Auto)
static bool HumanLockedIn(int slot) {
    if (g_haveGs && g_gs.inLobby)
        for (int i = 0; i < 4; ++i) if (g_gs.lobby[i].selected && !IsBotPortrait(i) && PortraitCanBeHuman(i, g_gs.lobby[i])) return true;
    return HumanAEffective(g_lockNow) - g_pick[slot].humanA0 >= 1;
}
// v0.7.3-test4: is another bot that is ON still on its way into character select (not yet at "on its character" / waiting)? The
// others must not lock in meanwhile: a late joiner (P4 toggled a second after P3) got left out when the game's countdown started.
// Gives up after 10 s so a bot that can't join never blocks the rest.
static ULONGLONG g_joinPendingSince[kBotSlotCount] = {};
static bool BotJoinPending(int slot, ULONGLONG now) {
    bool any = false;
    for (int k = 0; k < kBotSlotCount; ++k) {
        bool pend = k != slot && g_BotConfig.slot[k].enabled && !g_parked[k] && g_leave[k].step < 0 && !g_confirmed[k] && g_pick[k].phase < kPickReady;
        if (!pend) { g_joinPendingSince[k] = 0; continue; }
        if (!g_joinPendingSince[k]) g_joinPendingSince[k] = now;
        if (now - g_joinPendingSince[k] < 10000) any = true;
    }
    return any;
}
// v0.7.3-test4: no bot locks in while the F7 menu is open (or for 1 s after): the human can't pick with the keyboard blocked and the
// character select must not run away from them.
static bool MenuHoldsConfirm(ULONGLONG now) { return InputBlockActive() || (g_f7At && now - g_f7At < 1000); }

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
            LogDiag("bots: P%d stat screen: no reaction to the last press (try %d)", pn, D.fails);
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
            LogDiag("bots: P%d stat screen: moving %s to %s", pn, goDown ? "down" : "up", kStatName[tgt]);
            press(goDown ? kPadDown : kPadUp, 0, goDown ? -30000 : 30000, 1, 700);
            return true;
        }
        LogDiag("bots: P%d stat screen: +1 %s (%d -> %d), %d points left after this", pn, kStatName[tgt], S.stat[tgt], S.stat[tgt] + 1, S.points - 1);
        press(kPadRight, 30000, 0, 2, 700);
        return true;
    }
    // all points spent (or every stat maxed): accept
    if (D.aPresses >= 6) return true;
    ++D.aPresses;
    LogDiag("bots: P%d stat screen: %s", pn, S.areYouSure ? "A again (are you sure? yes)" : S.points > 0 ? "every stat is maxed; A to continue" : "all points spent; A to continue");
    press(kPadA, 0, 0, 3, 700);
    return true;
}

// v0.7.1: character select = the movie shows the portraits, or (when the movie reading is blind or stale) the
// game's own g_bInLobby flag says so. A fresh snapshot of something else (level, map, arena menu, Back Off) wins
// over the flag, and a stale "in lobby" snapshot no longer counts once the flag says we left.
bool LobbyNow(bool haveGs, const GameSnapshot& gs, DWORD now, int uiLobbyFlag) {
    bool fresh = haveGs && now - gs.tick < 1500;
    bool lobby = haveGs && gs.inLobby;
    if (lobby && !fresh && uiLobbyFlag == 0) lobby = false;
    if (!lobby && uiLobbyFlag == 1 && !(fresh && (gs.inLevel || gs.bob || gs.arenaMenu || gs.mapKnown || gs.mapScan >= 2))) lobby = true;
    return lobby;
}

static VPadState Auto(int slot, ULONGLONG now) {
    g_lockNow = now; HumanAEffective(now);   // v0.7.3-test4: keep the echo filter's counter current every tick
    // Character select, or no game state at all (blind: the user turns bots on at character select).
    // v0.7.1: a stale "in a level" snapshot (e.g. the last arena fight before the title menu) doesn't count at character select.
    bool levelNow = g_haveGs && g_gs.inLevel && !g_lobbyNow;
    if (!levelNow) {
        {   VPadState sd;
            if (StatScreenDrive(slot, now, sd)) return sd; }   // the bot's own level-up screen (the one menu bots press in)
        {   // v0.7.2: world map we can't read: copy the human's A presses (Insane needs every knight to press A).
            // v0.7.2b: also when the map is read but the Insane detection says "not yet" (it was wrong in game), as long as
            // this bot's own flag isn't up; when detection is sure the normal driver presses instead (never both: a 2nd press
            // toggles Insane off).
            VPadState bm;
            const int gp = g_BotConfig.status[slot].gamePad;
            int own = g_haveGs ? BotMenuMapOwnFlag(g_gs, gp) : -1;
            bool uncertain = !g_haveGs || BotMenuMapUncertain(g_gs, gp);
            const int mapF = GameUiMapFlag(), menuF = GameUiMenuFlag(), lobF = GameUiLobbyFlag(), exF = GameUiExitFlag();
            bool positive = MapBlindAllowed(mapF, menuF, lobF, exF, now, g_lastLobbyAt, g_f7At, g_inGameSeen[slot]);
            bool mirror = !g_lobbyNow && ((g_scene == kScMapBlind && positive) ||
                          (g_scene == kScMap && uncertain && menuF != 1 && lobF != 1 && exF != 1 && !(g_lastLobbyAt && now - g_lastLobbyAt <= 3000) && !(g_f7At && now - g_f7At < 300)));
            if (BotMenuMapBlind(slot, mirror, GameHumanAPresses(), own, now, bm) && mirror && bm.buttons) return bm;
        }
        if (g_haveGs) {   // v0.7.0: world map (Insane node), arena select menu, Back Off Barbarian
            VPadState md;
            const char* why = nullptr;
            bool stale = (DWORD)now - g_gs.tick > 350;
            const char* gate = stale ? "snapshot stale" : nullptr;
            if (!stale && GameUiBlocked(false, &why) && !MapPauseIgnorable(slot, why)) gate = why ? why : "paused";
            if (gate != g_menuGate[slot] && (g_scene == kScMap || g_scene == kScMapBlind)) { g_menuGate[slot] = gate; if (gate) Log("bots: P%d menu driver skipped: %s", slot + 2, gate); }
            if (!gate && BotMenuDrive(slot, g_BotConfig.status[slot].gamePad, g_gs, now, md)) return md;
        }
        if (g_haveGs && !g_lobbyNow && g_pick[slot].phase == kPickStart && !g_joined[slot] && g_inGameSeen[slot])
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
            if (w != s_why[slot] || now - s_logAt[slot] > 10000) { s_why[slot] = w; s_logAt[slot] = now; LogDiag("bots: P%d idle (%s)", slot + 2, w); }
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

// v0.7.2c: back at the title menu -> every bot OFF (like the F7 toggle, but unplugged right away: no game is running).
// Signal: the native g_bExitGame flag (castle.exe registers it as key 0x113, next to g_bMap 0x118). The engine sets it when the
// player quits to the main menu; MAIN clears it when a new game starts (SetFlashGlobal("g_bExitGame", false)).
// Only its 0 -> 1 edge counts, so startup and staying on the title do nothing.
static int s_prevExit = -1;
bool BotsMainMenuCheck(int exitFlag) {
    if (exitFlag < 0) return false;                      // unreadable: keep the last state
    bool edge = exitFlag == 1 && s_prevExit == 0;
    s_prevExit = exitFlag;
    if (!edge) return false;
    GameStateRelock("back at the main menu");   // v0.7.2e: the game movie is reloaded for the next game; forget what we cached about the old one
    bool any = false;
    for (int s = 0; s < kBotSlotCount; ++s) {
        bool had = g_BotConfig.slot[s].enabled || g_wasEnabled[s] || g_joined[s] || g_parked[s] || g_leave[s].step >= 0;
        if (!had) continue;
        any = true;
        g_BotConfig.slot[s].enabled = false;             // the chosen character (slot config) is kept
        g_wasEnabled[s] = false;
        BotAiReset(s);
        VPadSetConnected(s, false);
        g_joined[s] = false; g_confirmed[s] = false; g_joinedPortrait[s] = -1; g_pick[s] = PickState();
        g_parked[s] = false; g_leave[s] = LeaveState(); g_inGameSeen[s] = false;
    }
    if (any) Log("bots: back at the main menu, all bots switched off");
    return any;
}
void BotsTestResetMainMenu() { s_prevExit = -1; }

// v0.7.2d: character select feedback. The lobby can be rebuilt without us leaving it for 3 s (map -> back to character select, a
// re-seat after a mode switch): every seat is a red X again, the pads may sit on other seats, but our per-slot state still says
// "joined" and "confirmed", so the bots sat there doing nothing. So each tick (fresh portraits only):
//  * our seat = the portrait whose local_port is our game pad; the stored portrait follows it (seats can swap);
//  * pad known to the lobby, but no seat for it for 1.5 s -> forget the join and join again;
//  * our seat shows no green check for 1.5 s although we confirmed -> confirm again (waits for a human as usual).
static ULONGLONG g_noSeatSince[kBotSlotCount] = {}, g_noCheckSince[kBotSlotCount] = {};
static int g_reconfirms[kBotSlotCount] = {};
static void LobbyResync(ULONGLONG now) {
    if (!g_haveGs || !g_gs.inLobby || (DWORD)now - g_gs.tick > 600) return;
    bool anyRead = false;
    for (int k = 0; k < 4; ++k) if (g_gs.lobby[k].lobbyPlayerRead) anyRead = true;
    for (int s = 0; s < kBotSlotCount; ++s) {
        PickState& P = g_pick[s];
        if (!g_BotConfig.slot[s].enabled || g_parked[s] || g_leave[s].step >= 0 || (!g_joined[s] && !g_confirmed[s])) { g_noSeatSince[s] = g_noCheckSince[s] = 0; continue; }
        int pad = g_BotConfig.status[s].gamePad, seat = -1;
        for (int k = 0; k < 4 && pad >= 0; ++k) {
            const GsLobbySlot& L = g_gs.lobby[k];
            if (L.lobbyPlayerRead && L.active && L.local && L.localPort == pad) seat = k;
        }
        if (seat >= 0) {
            g_noSeatSince[s] = 0;
            if (g_joinedPortrait[s] != seat) {
                if (g_joinedPortrait[s] >= 0) Log("bots: P%d is now on seat %d (was %d); following it", s + 2, seat + 1, g_joinedPortrait[s] + 1);
                g_joinedPortrait[s] = seat;
                if (P.phase != kPickStart && P.phase != kPickWaitJoin) P.portrait = seat;
            }
            const GsLobbySlot& L = g_gs.lobby[seat];
            if (L.selected) { g_noCheckSince[s] = 0; g_reconfirms[s] = 0; continue; }
            if (!g_confirmed[s] || P.phase != kPickDone || now < P.holdUntil || now < P.nextAt) { g_noCheckSince[s] = 0; continue; }
            if (!g_noCheckSince[s]) { g_noCheckSince[s] = now; continue; }
            if (now - g_noCheckSince[s] < 1500) continue;
            g_noCheckSince[s] = 0;
            if (++g_reconfirms[s] > 6) { if (g_reconfirms[s] == 7) Log("bots: P%d: seat %d still shows no check mark after 6 tries; leaving it to you", s + 2, seat + 1); continue; }
            Log("bots: P%d: seat %d shows no check mark (the lobby was reset); will confirm again (try %d)", s + 2, seat + 1, g_reconfirms[s]);
            g_confirmed[s] = false; P.phase = kPickReady; P.verify = false; P.readyWant = -1; P.portrait = seat; P.pressAt = 0; P.readyAt = 0; P.forced = false;
        } else {
            g_noCheckSince[s] = 0;
            if (!anyRead || pad < 0 || (P.phase != kPickDone && P.phase != kPickReady && P.phase != kPickNav)) { g_noSeatSince[s] = 0; continue; }
            if (!g_noSeatSince[s]) { g_noSeatSince[s] = now; continue; }
            if (now - g_noSeatSince[s] < 1500) continue;
            g_noSeatSince[s] = 0;
            Log("bots: P%d has no seat at character select (game pad %d); joining again", s + 2, pad);
            g_joined[s] = false; g_confirmed[s] = false; g_joinedPortrait[s] = -1; g_reconfirms[s] = 0;
            g_pick[s] = PickState(); g_pick[s].nextAt = now + 500;
        }
    }
}

void BotsTick() {
    ULONGLONG now = GetTickCount64();
    GameStateTick();               // reads the game (at most 10x/s, 2 ms budget) on this (the game's) thread
    g_haveGs = GameStateGet(g_gs);
    if (g_haveGs && g_gs.inLevel && (DWORD)now - g_gs.tick < 2000) TrackTick(g_gs, now);
    bool lobbyNow = LobbyNow(g_haveGs, g_gs, (DWORD)now, GameUiLobbyFlag());
    {   // v0.7.2d: a snapshot that goes stale for a moment while the game's map flag is up (the flag is also 1 in character select)
        // must not flip the screen to "world map" for a tick: keep character select for 2 s after it was last really seen.
        static ULONGLONG s_realLobbyAt = 0;
        bool fresh0 = g_haveGs && (DWORD)now - g_gs.tick < 1500;
        if (lobbyNow) s_realLobbyAt = now;
        else if (s_realLobbyAt && now - s_realLobbyAt < 2000 && !fresh0 && GameUiMapFlag() == 1 && GameUiMenuFlag() != 1) lobbyNow = true;
    }
    g_lobbyNow = lobbyNow;
    if (lobbyNow || (g_haveGs && g_gs.inLobby && (DWORD)now - g_gs.tick < 1500)) g_lastLobbyAt = now;
    if (InputBlockActive()) g_f7At = now;
    {   // v0.7.2: classify the screen and log each change (essential), with why the Insane press is or isn't happening
        bool fresh = g_haveGs && (DWORD)now - g_gs.tick < 1500;
        int mapF = GameUiMapFlag(), menuF = GameUiMenuFlag();
        int sc;
        if (lobbyNow) sc = kScLobby;
        else if (fresh && g_gs.bob) sc = kScBob;
        else if (fresh && g_gs.inLevel) sc = kScLevel;
        else if (fresh && g_gs.arenaMenu) sc = kScArenaMenu;
        else if (fresh && g_gs.mapKnown) sc = kScMap;
        else if (mapF == 1 && menuF != 1) sc = kScMapBlind;
        else if (!g_haveGs) sc = kScNone;
        else if (!fresh) sc = kScStale;
        else sc = kScOther;
        static char s_detail[400] = {};
        char d[400]; d[0] = 0;
        if (sc == kScMap || sc == kScMapBlind) {
            int first = -1; for (int i = 0; i < kBotSlotCount && first < 0; ++i) if (g_BotConfig.slot[i].enabled) first = i;
            const char* why = first >= 0 && g_haveGs ? BotMenuMapWhy(g_gs, g_BotConfig.status[first].gamePad) : "no bot on";
            _snprintf(d, sizeof(d), "map flag %d menu flag %d, scan %d (%d clips), snapshot %s, node insane %d (how %d, ntext %d, level %d) at-goal %d action %d selected %d | Insane press: %s%s%s",
                mapF, menuF, g_haveGs ? g_gs.mapScan : -1, g_haveGs ? g_gs.mapNodes : 0, fresh ? "fresh" : g_haveGs ? "stale" : "none",
                g_haveGs && g_gs.mapGoalInsane, g_haveGs ? g_gs.mapInsaneHow : -1, g_haveGs ? g_gs.mapGoalText : -1, g_haveGs ? g_gs.mapGoalLevel : -1, g_haveGs && g_gs.mapAtGoal, g_haveGs && g_gs.mapAction, g_haveGs && g_gs.mapSelected,
                why ? "not yet: " : "yes", why ? why : "", sc == kScMapBlind ? " (copying your A presses)" : "");
        } else if (sc == kScLobby) {
            _snprintf(d, sizeof(d), "lobby flag %d, portraits %s", GameUiLobbyFlag(), g_haveGs && g_gs.inLobby ? "read" : "not read");
        } else if (sc == kScLevel) {
            _snprintf(d, sizeof(d), "level %d%s%s", g_gs.level, g_gs.arenaBattle ? ", arena battle" : "", g_gs.vsFight ? ", vs_fight" : "");
            if (g_gs.arenaBattle) { size_t n = strlen(d); _snprintf(d + n, sizeof(d) - n, " mode %d (specialmode %d)", ArenaModeOf(g_gs), g_gs.arenaMode); }
        } else if (sc == kScBob) {
            _snprintf(d, sizeof(d), "board %dx%d%s, %d actors", g_gs.bobW, g_gs.bobH, g_gs.bobStarted ? "" : " (waiting to start)", g_gs.bobActorCount);
        } else if (sc == kScStale || sc == kScNone) {
            _snprintf(d, sizeof(d), "map flag %d lobby flag %d, age %d ms", mapF, GameUiLobbyFlag(), g_haveGs ? (int)((DWORD)now - g_gs.tick) : -1);
        }
        if (sc != g_scene || (sc == kScMap || sc == kScMapBlind) && strcmp(d, s_detail) != 0) {
            static ULONGLONG s_lastLogAt = 0;
            if (sc != g_scene || now - s_lastLogAt > 2000) {
                s_lastLogAt = now;
                Log("bots: screen %s -> %s%s%s", SceneName(g_scene), SceneName(sc), d[0] ? " | " : "", d);
                strcpy(s_detail, d); g_scene = sc;
            }
        }
        if (sc != g_scene) g_scene = sc;
    }
    {   // v0.7.1: say so once when only the game's own flag shows character select (movie reading blind)
        static bool s_blindLogged = false;
        bool blind = lobbyNow && !(g_haveGs && g_gs.inLobby);
        if (blind && !s_blindLogged) { s_blindLogged = true; Log("bots: character select (the game's lobby flag) but the screen couldn't be read; bots join blind"); }
        if (!lobbyNow) s_blindLogged = false;
    }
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
        LobbyResync(now);   // v0.7.2d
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
    BotsMainMenuCheck(GameUiExitFlag());   // v0.7.2c
    {   // v0.7.2e self-heal: bots are on, but the screen has been unreadable for 4 s (stale/no snapshot, or a snapshot that shows
        // neither a level, nor the map, nor character select): re-lock onto the game movie (rate-limited: 15 s, then 60 s).
        static ULONGLONG s_unreadSince = 0, s_lastRelock = 0; static int s_relocks = 0;
        bool anyOn = false; for (int i = 0; i < kBotSlotCount; ++i) anyOn |= g_BotConfig.slot[i].enabled;
        bool unread = anyOn && !g_lobbyNow && (g_scene == kScStale || g_scene == kScNone || g_scene == kScMapBlind || g_scene == kScOther);
        if (!unread) { s_unreadSince = 0; if (anyOn) s_relocks = 0; }
        else {
            if (!s_unreadSince) s_unreadSince = now;
            if (now - s_unreadSince > 4000 && now - s_lastRelock > (s_relocks < 3 ? 15000u : 60000u)) {
                s_lastRelock = now; ++s_relocks;
                char w[96]; _snprintf(w, sizeof(w), "screen unreadable for %d s (%s)", (int)((now - s_unreadSince) / 1000), SceneName(g_scene));
                GameStateRelock(w);
            }
        }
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
                if (GameUiBlocked(g_haveGs && g_gs.inLevel, &why) && !MapPauseIgnorable(s, why)) {   // paused anywhere: neutral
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


// tests (v0.7.2d): one lobby tick for a slot on a given snapshot: resync, then the bot's normal character select driver
VPadState BotsTestLobbyAuto(int slot, const GameSnapshot& gs, unsigned long long now) {
    g_gs = gs; g_gs.tick = (DWORD)now; g_haveGs = true; g_lobbyNow = true; g_scene = kScLobby;
    LobbyResync(now);
    return Auto(slot, now);
}
void BotsTestLobbyState(int slot, bool* joined, bool* confirmed, int* portrait) {
    if (joined) *joined = g_joined[slot]; if (confirmed) *confirmed = g_confirmed[slot]; if (portrait) *portrait = g_joinedPortrait[slot];
}
void BotsTestLobbyReset() { for (int i = 0; i < kBotSlotCount; ++i) { g_joined[i] = g_confirmed[i] = g_parked[i] = false; g_joinedPortrait[i] = -1; g_pick[i] = PickState(); g_leave[i] = LeaveState();
    g_noSeatSince[i] = g_noCheckSince[i] = 0; g_reconfirms[i] = 0; g_inGameSeen[i] = false; } }

} // namespace castlebots
