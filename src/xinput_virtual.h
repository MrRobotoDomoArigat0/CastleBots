#pragma once
// Virtual XInput controllers for the bots.
//
// castle.exe loads xinput1_4.dll (else xinput1_3.dll) itself and polls XInputGetState(0..3)
// to find new controllers (PlatformInputPadDriverXInput). We hook those exports so a bot that
// is ON appears as a plugged-in Xbox 360 pad on a free user index. Bots that are OFF, and every
// index no bot owns, pass straight through to the real XInput: with all bots OFF the game sees
// exactly what it saw before.
#include <windows.h>

namespace castlebots {

// XInput wButtons bits
enum : WORD {
    kPadUp = 0x0001, kPadDown = 0x0002, kPadLeft = 0x0004, kPadRight = 0x0008,
    kPadStart = 0x0010, kPadBack = 0x0020, kPadLThumb = 0x0040, kPadRThumb = 0x0080,
    kPadLB = 0x0100, kPadRB = 0x0200, kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000, kPadY = 0x8000,
};

struct VPadState {
    WORD  buttons = 0;
    BYTE  lt = 0, rt = 0;     // triggers 0..255 (game treats >= 0x40 as pressed)
    SHORT lx = 0, ly = 0;     // left stick, y up = positive
    SHORT rx = 0, ry = 0;
};

// v0.7.2d: which XInput user index a bot's virtual pad takes. castle.exe seats a new player on game pad i by claiming the
// FIRST unclaimed connected XInput index (ascending), and re-enumerates the same way after a mode switch. So the bots must sit in
// ascending index order too: P2 -> 1, P3 -> 2, P4 -> 3 (port N-1 = XInput N-1). Index 0 stays with the human's controller.
// taken[i] = another bot owns index i, real[i] = a real controller answers on index i. Falls back to the lowest free of 1,2,3,0.
inline int VPadPickIndex(int slot, const bool taken[4], const bool real[4]) {
    static const int kFallback[4] = { 1, 2, 3, 0 };
    int pref = (slot >= 0 && slot < 3) ? slot + 1 : -1;
    if (pref >= 0 && !taken[pref] && !real[pref]) return pref;
    for (int k = 0; k < 4; ++k) { int i = kFallback[k]; if (!taken[i] && !real[i]) return i; }
    return -1;
}

bool InstallXInputHooks();                      // worker thread, before the game polls
void VPadSetConnected(int slot, bool connected); // slot 0..2 (P2..P4)
void VPadSetState(int slot, const VPadState& s);
int  VPadIndexForSlot(int slot);                // XInput user index or -1
int  VPadSlotForIndex(int xinputIndex);         // bot slot owning an index or -1
bool XInputRealState(int xinputIndex, VPadState& out); // last state the game read from a real pad

} // namespace castlebots
