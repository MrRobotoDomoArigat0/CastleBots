#include <windows.h>
#include <string.h>
#include "gamediag.h"
#include "rtti.h"
#include "mhutil.h"
#include "xinput_virtual.h"
#include "botconfig.h"
#include "log.h"
#include "inputblock.h"
#include "gamestate.h"

namespace castlebots {

// PlatformInputPad (0x108 bytes) fields used here (castle.exe Update 3.3, 2026):
//   +0x004 pad index (0..3, == player port; pad 3 also reads the keyboard)
//   +0x024 sampled buttons (u16, game bits)   +0x026 sampled stick bits (u8)
//   +0x0fc keyboard device (pad 3 only)       +0x100 controller driver object
//   +0x104 connected (u8)
// Driver PlatformInputPadDriverXInput: +0x0c XInput user index.
enum { kPadIndex = 0x4, kPadButtons = 0x24, kPadStick = 0x26, kPadKeyboard = 0xfc, kPadDriver = 0x100, kPadConnected = 0x104 };

typedef void (__fastcall *PFN_Sample)(void* self, void* edx, int arg);
static PFN_Sample oSample = nullptr;
static bool g_tried = false;
static const char* g_xinputDriverClass = ".?AVPlatformInputPadDriverXInput@@";

struct PadSeen { void* driver = (void*)-1; int connected = -1; WORD buttons = 0; BYTE stick = 0; int changes = 0;
                 void* clsFor = (void*)-1; const char* cls = nullptr; DWORD botLogWindow = 0; int botLogs = 0; };
static PadSeen g_seen[4];
static volatile LONG g_xinputToPad[4] = { -1, -1, -1, -1 };

static const WORD kGameA = 0x2000;
static volatile LONG g_humanA = 0;
static DWORD g_humanABlockedAt = 0;   // v0.7.2e: last tick the F7 menu was open (InputBlockActive)
long GameHumanAPresses() { return g_humanA; }
struct PadNow { WORD buttons; BYTE stick; bool connected, bot, keyboard; };
static PadNow g_padNow[4];
bool GamePadSampled(int pad, WORD& buttons, BYTE& stick, bool& connected, bool& isBot, bool& keyboard) {
    if (pad < 0 || pad > 3) return false;
    PadNow p = g_padNow[pad];
    buttons = p.buttons; stick = p.stick; connected = p.connected; isBot = p.bot; keyboard = p.keyboard;
    return true;
}
int GamePadForXInputIndex(int idx) { return (idx >= 0 && idx < 4) ? g_xinputToPad[idx] : -1; }

// Keyboard and the pause menu (v0.6.0: vanilla). PlatformInputPad::Sample (0x4ee790) reads the pad's driver,
// then, if the pad has a keyboard device (+0xfc, normally pad 3 = port 4), ORs the keyboard bits in, so a bot's
// neutral input on port 4 never masks the keyboard. The v0.5.6 hand-off (moving +0xfc to "the port that opened
// the pause menu") was removed: GameManager+0x118 is not the pauser (DESIGN 19.2), so it never ran, and live
// play showed the keyboard drives the pause menu whenever the keyboard itself opened it (run 2, 21:47:17 MT).
// The keyboard always stays on its own pad, like the unmodded game.
static void* g_kbDev = nullptr;
static int g_kbHome = -1;
static WORD g_kbLogButtons = 0xffff; static BYTE g_kbLogStick = 0xff;

static void KeyboardRoute(int idx, BYTE* p) {
    void* kb = *(void**)(p + kPadKeyboard);
    if (!g_kbDev && kb) { g_kbDev = kb; g_kbHome = idx; LogDiag("input: keyboard is on port %d (left there, like the unmodded game)", idx + 1); }
}

static void __fastcall hkSample(void* self, void* edx, int arg) {
    BYTE* p = (BYTE*)self;
    int idx = *(int*)(p + kPadIndex);
    if (idx >= 0 && idx <= 3) KeyboardRoute(idx, p);
    oSample(self, edx, arg);
    if (idx < 0 || idx > 3) return;
    if (g_kbDev && idx == g_kbHome && GameUiPauseOwnerPad() >= 0) {    // keyboard while paused: what reached the game
        BYTE* k = (BYTE*)g_kbDev;
        WORD kb = *(WORD*)(k + 0x20); BYTE ks = k[0x22];
        if (kb != g_kbLogButtons || ks != g_kbLogStick) {
            g_kbLogButtons = kb; g_kbLogStick = ks;
            if (kb || ks) LogDiag("input: keyboard while paused: buttons 0x%04x stick 0x%02x -> port %d (pad now 0x%04x/0x%02x)",
                              kb, ks, idx + 1, *(WORD*)(p + kPadButtons), p[kPadStick]);
        }
    }
    void* drv = *(void**)(p + kPadDriver);
    int conn = p[kPadConnected];
    WORD buttons = *(WORD*)(p + kPadButtons);
    BYTE stick = p[kPadStick];
    PadSeen& s = g_seen[idx];

    int xidx = -1;
    if (drv != s.clsFor) { s.clsFor = drv; s.cls = drv ? RttiClassOf(drv) : nullptr; }   // RTTI walk only on change
    const char* cls = s.cls;
    if (cls && strcmp(cls, g_xinputDriverClass) == 0) {
        xidx = *(int*)((BYTE*)drv + 0xc);
        if (xidx >= 0 && xidx < 4) g_xinputToPad[xidx] = idx;
    }
    int botSlot = xidx >= 0 ? VPadSlotForIndex(xidx) : -1;
    if (botSlot >= 0) g_BotConfig.status[botSlot].gamePad = idx;
    g_padNow[idx] = { buttons, stick, conn != 0, botSlot >= 0, *(void**)(p + kPadKeyboard) != nullptr };

    if (drv != s.driver || conn != s.connected) {
        char xi[16] = "";
        if (xidx >= 0) wsprintfA(xi, " xinput#%d", xidx);
        LogDiag("diag: game pad %d (port %d): driver %p %s%s, connected=%d%s", idx, idx + 1, drv,
            cls ? cls : (drv ? "(unknown class)" : "(none)"), xi,
            conn, *(void**)(p + kPadKeyboard) ? " +keyboard" : "");
        if (botSlot >= 0) LogDiag("diag:   -> this is the P%d bot's virtual controller", botSlot + 2);
        s.driver = drv; s.connected = conn;
    }
    // Human A presses (game bit 0x2000 = A, seen from the bots' own A taps): a cheap lock-in signal
    // for the bots when the Flash state isn't available.
    // v0.7.2e: never while the F7 menu is open or for 300 ms after it closed (Enter / A presses used on the menu were counted as
    // "the human pressed A" and made the bots lock in / copy it). Only the human's pad as the game itself sees it counts.
    bool humanNow = HumanInputCounts(InputBlockActive(), GetTickCount(), g_humanABlockedAt);
    if (botSlot < 0 && conn && (buttons & kGameA) && !(s.buttons & kGameA)) {
        if (humanNow) {
            InterlockedIncrement(&g_humanA);
            LogDiag("diag: pad %d (human) pressed A (%ld so far)", idx, g_humanA);
        } else LogDiag("diag: pad %d pressed A while the Castle Bots menu was open (or just closed); not counted", idx);
    }
    if (buttons != s.buttons || stick != s.stick) {
        bool logBot = false;
        if (botSlot >= 0) {                   // bot pads: at most 20 lines per 5 s
            DWORD now = GetTickCount();
            if (now - s.botLogWindow > 5000) { s.botLogWindow = now; s.botLogs = 0; }
            logBot = ++s.botLogs <= 20;
        }
        if (logBot || (botSlot < 0 && s.changes < 40))   // human pads: first 40 changes
            LogDiag("diag: pad %d input buttons=0x%04x stick=0x%02x%s", idx, buttons, stick,
                botSlot >= 0 ? " (bot)" : "");
        if (botSlot < 0 && ++s.changes == 40) LogDiag("diag: pad %d: further human input changes not logged", idx);
    }
    s.buttons = buttons; s.stick = stick;
}

void GameHooksInit() {
    if (g_tried) return;
    g_tried = true;
    if (!RttiInit()) { Log("diag: RTTI init failed; game pad diagnostics off"); return; }
    void** vt = RttiFindVTable(".?AVPlatformInputPad@@");
    if (!vt) { Log("diag: PlatformInputPad vtable not found; game pad diagnostics off"); return; }
    BYTE* sample = (BYTE*)vt[2];
    // Expected prologue (AOB): 55 8B EC 56 8B F1 83 7E 04 03 76 ?? C6 86 04 01 00 00 00
    static const BYTE sig[] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x03 };
    if (!InGameCode(sample) || memcmp(sample, sig, sizeof(sig)) != 0) {
        Log("diag: PlatformInputPad::Sample @ %p has unexpected bytes (game updated?); not hooked", sample);
        return;
    }
    Log("diag: PlatformInputPad vtable %p, Sample @ %p", (void*)vt, sample);
    InstallHook("PlatformInputPad::Sample", sample, (void*)hkSample, (void**)&oSample);
    InputBlockInstallGameHooks();
    GameStateInstall();
}

} // namespace castlebots
