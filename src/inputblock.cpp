// Keyboard isolation while the Castle Bots menu is open.
//
// castle.exe keyboard path (Update 3.3, 2026):
//   WndProc WM_KEYDOWN/WM_KEYUP/WM_SYSKEY* -> key event queue -> window key array (CastleWnd obj +0x134, 256 bytes)
//   PlatformInputKeyboard::Update (vtable[2]) maps that array through the current keyboard mapping into
//   game button bits (+0x20 / +0x24 u16, +0x22 / +0x26 stick u8, +0xec..+0xf8 analog floats);
//   PlatformInputPad::Sample ORs them into the pad that owns the keyboard (pad 3 = port 4).
// Layer 1: swallow keyboard window messages while blocked (the key array never changes).
// Layer 2: zero the keyboard device's output in Update while blocked (catches anything already held).
// Real controllers are untouched: they go through XInput/DInput/HID/Steam drivers, not this path.
#include <windows.h>
#include <string.h>
#include "inputblock.h"
#include "botconfig.h"
#include "rtti.h"
#include "mhutil.h"
#include "log.h"

namespace castlebots {

static const DWORD kGraceMs = 250;          // after the menu closes
static const DWORD kF7LeadMs = 400;          // F7 seen in WndProc before the render thread toggles the menu
static volatile DWORD g_closedAt = 0;
static volatile DWORD g_blockUntil = 0;
static volatile bool  g_hadClose = false;
static BYTE g_gameDown[256];                 // keys whose key-down the game actually received (WndProc thread only)
static volatile LONG g_swallowed = 0;

bool InputBlockActive() {
    if (g_BotConfig.menuOpen) return true;
    DWORD now = GetTickCount();
    if ((LONG)(g_blockUntil - now) > 0) return true;
    if (g_hadClose && now - g_closedAt < kGraceMs) return true;
    return false;
}

void InputBlockOnMenuToggle(bool open) {
    if (!open) { g_closedAt = GetTickCount(); g_hadClose = true; }
    if (open) InterlockedExchange(&g_swallowed, 0);
    else Log("input: menu closed; %ld keyboard messages were kept from the game", (long)g_swallowed);
}

bool InputBlockFilterMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    (void)lParam;
    switch (msg) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        UINT vk = (UINT)wParam & 0xff;
        if (vk == VK_F7) { g_blockUntil = GetTickCount() + kF7LeadMs; InterlockedIncrement(&g_swallowed); return true; }
        if (msg == WM_SYSKEYDOWN && vk == VK_F4) { g_gameDown[vk] = 1; return false; }   // keep Alt+F4 working
        if (InputBlockActive()) { InterlockedIncrement(&g_swallowed); return true; }
        g_gameDown[vk] = 1;
        return false;
    }
    case WM_KEYUP: case WM_SYSKEYUP: {
        UINT vk = (UINT)wParam & 0xff;
        if (vk == VK_F7) return true;
        // A key-up for a key the game saw go down always passes, so nothing sticks.
        if (InputBlockActive() && !g_gameDown[vk]) { InterlockedIncrement(&g_swallowed); return true; }
        g_gameDown[vk] = 0;
        return false;
    }
    case WM_CHAR: case WM_SYSCHAR: case WM_DEADCHAR: case WM_SYSDEADCHAR: case WM_UNICHAR:
        return InputBlockActive();
    // v0.7.1: mouse messages too while the Castle Bots menu is open. The game makes the keyboard/mouse pad (pad 3,
    // where the P4 bot's controller sits) the menus' primary pad on any mouse move/click, which locked the human's
    // controller out of the title menu after clicking bot toggles.
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK: case WM_MOUSEWHEEL: case 0x020E /* WM_MOUSEHWHEEL */:
        return g_BotConfig.menuOpen;
    }
    return false;
}

// ---------------------------------------------------------------- PlatformInputKeyboard::Update
typedef void (__fastcall *PFN_KbUpdate)(void* self, void* edx, int arg);
static PFN_KbUpdate oKbUpdate = nullptr;

static void __fastcall hkKbUpdate(void* self, void* edx, int arg) {
    oKbUpdate(self, edx, arg);
    if (!InputBlockActive()) return;
    BYTE* k = (BYTE*)self;
    *(WORD*)(k + 0x20) = 0; k[0x22] = 0;
    *(WORD*)(k + 0x24) = 0; k[0x26] = 0;
    *(float*)(k + 0xec) = 0; *(float*)(k + 0xf0) = 0; *(float*)(k + 0xf4) = 0; *(float*)(k + 0xf8) = 0;
}

void InputBlockInstallGameHooks() {
    void** vt = RttiFindVTable(".?AVPlatformInputKeyboard@@");
    if (!vt) { Log("input: PlatformInputKeyboard vtable not found; relying on WndProc block only"); return; }
    BYTE* f = (BYTE*)vt[2];
    // Expected: E8 rel32 (call Update impl) ; C2 04 00 (ret 4)
    if (!InGameCode(f) || f[0] != 0xE8 || f[5] != 0xC2 || f[6] != 0x04 || f[7] != 0x00) {
        Log("input: PlatformInputKeyboard::Update @ %p has unexpected bytes; relying on WndProc block only", f);
        return;
    }
    Log("input: PlatformInputKeyboard vtable %p, Update @ %p", (void*)vt, f);
    InstallHook("PlatformInputKeyboard::Update", f, (void*)hkKbUpdate, (void**)&oKbUpdate);
}

} // namespace castlebots
