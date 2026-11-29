#include <windows.h>
#include <string.h>
#include "xinput_virtual.h"
#include "mhutil.h"
#include "botconfig.h"
#include "log.h"

namespace castlebots {

// Minimal XInput structs (layout identical to <xinput.h>).
struct XGamepad { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; };
struct XState   { DWORD dwPacketNumber; XGamepad Gamepad; };
struct XVibration { WORD l, r; };
struct XCaps    { BYTE Type, SubType; WORD Flags; XGamepad Gamepad; XVibration Vibration; };
struct XCapsEx  { XCaps Capabilities; WORD VendorId, ProductId, ProductVersion, unk1; DWORD unk2; };

typedef DWORD (WINAPI *PFN_GetState)(DWORD, XState*);
typedef DWORD (WINAPI *PFN_SetState)(DWORD, XVibration*);
typedef DWORD (WINAPI *PFN_GetCaps)(DWORD, DWORD, XCaps*);
typedef DWORD (WINAPI *PFN_GetCapsEx)(DWORD, DWORD, DWORD, XCapsEx*);  // xinput1_4 ordinal 108

static PFN_GetState  oGetState   = nullptr;
static PFN_GetState  oGetStateEx = nullptr;   // ordinal 100 (same signature)
static PFN_SetState  oSetState   = nullptr;
static PFN_GetCaps   oGetCaps    = nullptr;
static PFN_GetCapsEx oGetCapsEx  = nullptr;

static const DWORD kNotConnected = ERROR_DEVICE_NOT_CONNECTED;

struct VPad {
    bool      connected = false;
    int       index     = -1;     // sticky XInput index once assigned
    VPadState state;
    DWORD     packet    = 1;
};
static VPad g_pad[kBotSlotCount];
static CRITICAL_SECTION g_lock;
static bool g_lockInit = false;
static DWORD g_realLast[4] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF }; // last real result per index

static int OwnerOf(DWORD idx) {      // caller holds lock
    for (int s = 0; s < kBotSlotCount; ++s)
        if (g_pad[s].connected && g_pad[s].index == (int)idx) return s;
    return -1;
}

static void Fill(const VPad& p, XGamepad& g) {
    g.wButtons = p.state.buttons;
    g.bLeftTrigger = p.state.lt; g.bRightTrigger = p.state.rt;
    g.sThumbLX = p.state.lx; g.sThumbLY = p.state.ly;
    g.sThumbRX = p.state.rx; g.sThumbRY = p.state.ry;
}

static XGamepad g_realPad[4];
static volatile bool g_realOk[4];

static DWORD CallRealGetState(PFN_GetState fn, DWORD idx, XState* st) {
    DWORD r = fn ? fn(idx, st) : kNotConnected;
    if (idx < 4 && st) { g_realOk[idx] = r == ERROR_SUCCESS; if (r == ERROR_SUCCESS) g_realPad[idx] = st->Gamepad; }
    if (idx < 4 && r != g_realLast[idx]) {
        if (g_BotConfig.diagnostics || g_realLast[idx] == 0xFFFFFFFF)
            Log("xinput: real controller %lu -> %s (code %lu)", (unsigned long)idx,
                r == ERROR_SUCCESS ? "CONNECTED" : "not connected", (unsigned long)r);
        g_realLast[idx] = r;
    }
    return r;
}

static DWORD GetStateCommon(PFN_GetState real, DWORD idx, XState* st) {
    if (idx < 4 && st) {
        EnterCriticalSection(&g_lock);
        int s = OwnerOf(idx);
        if (s >= 0) {
            st->dwPacketNumber = g_pad[s].packet;
            Fill(g_pad[s], st->Gamepad);
            LeaveCriticalSection(&g_lock);
            return ERROR_SUCCESS;
        }
        LeaveCriticalSection(&g_lock);
    }
    return CallRealGetState(real, idx, st);
}

static DWORD WINAPI hkGetState(DWORD idx, XState* st)   { return GetStateCommon(oGetState, idx, st); }
static DWORD WINAPI hkGetStateEx(DWORD idx, XState* st) { return GetStateCommon(oGetStateEx, idx, st); }

static DWORD WINAPI hkSetState(DWORD idx, XVibration* v) {
    if (idx < 4) {
        EnterCriticalSection(&g_lock);
        int s = OwnerOf(idx);
        LeaveCriticalSection(&g_lock);
        if (s >= 0) return ERROR_SUCCESS;   // bots don't rumble
    }
    return oSetState ? oSetState(idx, v) : kNotConnected;
}

static void FakeCaps(XCaps& c) {
    ZeroMemory(&c, sizeof(c));
    c.Type = 1;      // XINPUT_DEVTYPE_GAMEPAD
    c.SubType = 1;   // XINPUT_DEVSUBTYPE_GAMEPAD
    c.Gamepad.wButtons = 0xF3FF;
    c.Gamepad.bLeftTrigger = c.Gamepad.bRightTrigger = 0xFF;
    c.Gamepad.sThumbLX = c.Gamepad.sThumbLY = c.Gamepad.sThumbRX = c.Gamepad.sThumbRY = (SHORT)0xFFC0;
    c.Vibration.l = c.Vibration.r = 0xFFFF;
}

static DWORD WINAPI hkGetCaps(DWORD idx, DWORD flags, XCaps* c) {
    if (idx < 4 && c) {
        EnterCriticalSection(&g_lock);
        int s = OwnerOf(idx);
        LeaveCriticalSection(&g_lock);
        if (s >= 0) { FakeCaps(*c); return ERROR_SUCCESS; }
    }
    return oGetCaps ? oGetCaps(idx, flags, c) : kNotConnected;
}

// castle.exe calls XInputGetCapabilitiesEx(1, idx, 0, &caps) and looks VID/PID up in its
// controller table; 045E:028E (Xbox 360 pad) is entry type 0.
static DWORD WINAPI hkGetCapsEx(DWORD a1, DWORD idx, DWORD flags, XCapsEx* c) {
    if (idx < 4 && c) {
        EnterCriticalSection(&g_lock);
        int s = OwnerOf(idx);
        LeaveCriticalSection(&g_lock);
        if (s >= 0) {
            ZeroMemory(c, sizeof(*c));
            FakeCaps(c->Capabilities);
            c->VendorId = 0x045E; c->ProductId = 0x028E; c->ProductVersion = 0x0114;
            return ERROR_SUCCESS;
        }
    }
    return oGetCapsEx ? oGetCapsEx(a1, idx, flags, c) : kNotConnected;
}

bool InstallXInputHooks() {
    if (!g_lockInit) { InitializeCriticalSection(&g_lock); g_lockInit = true; }
    // Same names castle.exe uses, so we patch the very module it will load.
    const char* name = "xinput1_4.dll";
    HMODULE h = LoadLibraryA(name);
    if (!h) { name = "xinput1_3.dll"; h = LoadLibraryA(name); }
    if (!h) { Log("xinput: neither xinput1_4.dll nor xinput1_3.dll could be loaded; bots disabled"); return false; }
    char path[MAX_PATH] = {};
    GetModuleFileNameA(h, path, MAX_PATH);
    Log("xinput: using %s (%s)", name, path);

    bool ok = InstallHook("XInputGetState", (void*)GetProcAddress(h, "XInputGetState"), (void*)hkGetState, (void**)&oGetState);
    InstallHook("XInputSetState", (void*)GetProcAddress(h, "XInputSetState"), (void*)hkSetState, (void**)&oSetState);
    InstallHook("XInputGetCapabilities", (void*)GetProcAddress(h, "XInputGetCapabilities"), (void*)hkGetCaps, (void**)&oGetCaps);
    void* ex = (void*)GetProcAddress(h, (LPCSTR)(ULONG_PTR)100);
    if (ex) InstallHook("XInputGetStateEx(#100)", ex, (void*)hkGetStateEx, (void**)&oGetStateEx);
    void* capsEx = (void*)GetProcAddress(h, (LPCSTR)(ULONG_PTR)108);
    if (capsEx) InstallHook("XInputGetCapabilitiesEx(#108)", capsEx, (void*)hkGetCapsEx, (void**)&oGetCapsEx);

    // Initial real-controller census for the log.
    for (DWORD i = 0; i < 4; ++i) { XState st = {}; CallRealGetState(oGetState, i, &st); }
    return ok;
}

void VPadSetConnected(int slot, bool connected) {
    if (slot < 0 || slot >= kBotSlotCount || !g_lockInit || !oGetState) return;
    EnterCriticalSection(&g_lock);
    VPad& p = g_pad[slot];
    if (connected && !p.connected) {
        // Keep the old index if it is still free of a real controller (so the game's pad that
        // claimed it gets it back); otherwise pick the highest free index (3, 2, 1, 0), which
        // keeps low indices for real controllers Windows may assign later.
        bool keep = false;
        if (p.index >= 0) {
            XState st = {};
            keep = (OwnerOf(p.index) < 0) && CallRealGetState(oGetState, p.index, &st) != ERROR_SUCCESS;
        }
        if (!keep) {
            p.index = -1;
            for (int i = 3; i >= 0; --i) {
                bool used = false;
                for (int s = 0; s < kBotSlotCount; ++s) if (s != slot && g_pad[s].index == i) used = true;
                if (used) continue;
                XState st = {};
                if (CallRealGetState(oGetState, i, &st) == ERROR_SUCCESS) continue;  // real pad there
                p.index = i;
                break;
            }
        }
        if (p.index < 0) {
            Log("xinput: P%d bot: no free XInput slot (4 controllers in use); bot stays unplugged", slot + 2);
        } else {
            p.connected = true;
            p.state = VPadState();
            p.packet++;
            Log("xinput: P%d bot plugged in as XInput controller %d", slot + 2, p.index);
        }
    } else if (!connected && p.connected) {
        p.connected = false;
        p.state = VPadState();
        Log("xinput: P%d bot unplugged (XInput %d now passes through to real hardware)", slot + 2, p.index);
    }
    g_BotConfig.status[slot].xinputIndex = p.index;
    g_BotConfig.status[slot].connected = p.connected;
    LeaveCriticalSection(&g_lock);
}

void VPadSetState(int slot, const VPadState& s) {
    if (slot < 0 || slot >= kBotSlotCount || !g_lockInit) return;
    EnterCriticalSection(&g_lock);
    VPad& p = g_pad[slot];
    if (memcmp(&p.state, &s, sizeof(s)) != 0) { p.state = s; p.packet++; }
    LeaveCriticalSection(&g_lock);
}

int VPadIndexForSlot(int slot) {
    return (slot >= 0 && slot < kBotSlotCount) ? g_pad[slot].index : -1;
}

int VPadSlotForIndex(int idx) {
    for (int s = 0; s < kBotSlotCount; ++s) if (g_pad[s].index == idx) return s;
    return -1;
}

bool XInputRealState(int idx, VPadState& out) {
    if (idx < 0 || idx > 3 || !g_realOk[idx]) return false;
    XGamepad g = g_realPad[idx];
    out.buttons = g.wButtons; out.lt = g.bLeftTrigger; out.rt = g.bRightTrigger;
    out.lx = g.sThumbLX; out.ly = g.sThumbLY; out.rx = g.sThumbRX; out.ry = g.sThumbRY;
    return true;
}

} // namespace castlebots
