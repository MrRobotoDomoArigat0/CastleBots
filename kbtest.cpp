// Wine/host test for the keyboard/pause routing in gamediag.cpp: four fake PlatformInputPads sampled with
// the game's combine rule (driver bits, then OR the keyboard device at +0xfc).
#include "../src/gamediag.cpp"
#include <stdio.h>
namespace castlebots {
static int g_owner = -1;
int GameUiPauseOwnerPad() { return g_owner; }
const char* RttiClassOf(const void*) { return ".?AVPlatformInputPadDriverXInput@@"; }
bool InputBlockActive() { return false; }
int VPadSlotForIndex(int i) { return i == 3 ? 2 : -1; }   // pad 3's driver is the P4 bot (xinput #3, v0.7.2d)
void InputBlockInstallGameHooks() {}
void GameStateInstall() {}
bool RttiInit() { return false; }
void** RttiFindVTable(const char*) { return nullptr; }
bool InGameCode(const void*) { return false; }
bool InstallHook(const char*, void*, void*, void**) { return false; }
}
using namespace castlebots;
static BYTE pads[4][0x108]; static BYTE kbd[0x100];
static WORD drvButtons[4];
static void __fastcall FakeSample(void* self, void*, int) {      // mirrors 0x4ee790
    BYTE* p = (BYTE*)self; int i = *(int*)(p + 4);
    *(WORD*)(p + 0x24) = drvButtons[i]; p[0x26] = 0;
    BYTE* k = *(BYTE**)(p + 0xfc);
    if (k) { p[0x104] = 1; *(WORD*)(p + 0x24) |= *(WORD*)(k + 0x20); p[0x26] |= k[0x22]; }
}
int main() {
    LogInit();
    oSample = FakeSample;
    for (int i = 0; i < 4; ++i) { *(int*)(pads[i] + 4) = i; pads[i][0x104] = 1; }
    static BYTE drv[0x20]; *(int*)(drv + 0xc) = 1; *(BYTE**)(pads[3] + 0x100) = drv;   // P4 bot's virtual pad
    *(BYTE**)(pads[3] + 0xfc) = kbd;                                  // keyboard lives on pad 3 (port 4)
    auto frame = [&]() { for (int i = 0; i < 4; ++i) hkSample(pads[i], nullptr, 0); };
    int fails = 0;
    auto check = [&](const char* what, int pad, WORD want) {
        WORD got = *(WORD*)(pads[pad] + 0x24); bool ok = (got & want) == want;
        printf("%-58s port %d buttons 0x%04x %s\n", what, pad + 1, got, ok ? "ok" : "FAIL"); fails += !ok; };
    *(WORD*)(kbd + 0x20) = 0x0002;                                    // keyboard: d-pad down
    frame(); check("not paused: keyboard reaches its usual port", 3, 0x0002);
    check("not paused: port 1 has no keyboard", 0, 0x0000); if (*(WORD*)(pads[0] + 0x24)) ++fails;
    g_owner = 0; frame(); frame();                                    // v0.6.0: no hand-off (vanilla)
    check("paused on the controller (port 1): keyboard stays on port 4", 3, 0x0002);
    if (*(WORD*)(pads[0] + 0x24) & 2) { printf("FAIL: keyboard moved to port 1\n"); ++fails; }
    drvButtons[0] = 0x2000; frame(); check("controller still works while paused", 0, 0x2000);
    drvButtons[0] = 0;
    g_owner = -1; frame(); frame(); check("unpaused: keyboard on port 4", 3, 0x0002);
    g_owner = 3; frame(); check("paused by the keyboard itself (port 4): stays on port 4", 3, 0x0002);
    g_owner = -1; frame();
    printf("RESULT %s\n", fails ? "FAIL" : "PASS");
    LogFlush(true);
    return 0;
}
