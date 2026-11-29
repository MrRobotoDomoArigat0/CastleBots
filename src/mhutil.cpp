#include <windows.h>
#include "MinHook.h"
#include "mhutil.h"
#include "log.h"

namespace castlebots {

static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
static bool g_ok = false;

static BOOL CALLBACK InitMH(PINIT_ONCE, PVOID, PVOID*) {
    MH_STATUS s = MH_Initialize();
    g_ok = (s == MH_OK || s == MH_ERROR_ALREADY_INITIALIZED);
    Log("hooks: MH_Initialize -> %s", MH_StatusToString(s));
    return TRUE;
}

bool EnsureMinHook() {
    InitOnceExecuteOnce(&g_once, InitMH, nullptr, nullptr);
    return g_ok;
}

bool InstallHook(const char* name, void* target, void* detour, void** original) {
    if (!target) { Log("hooks: %s: target is null, skipped", name); return false; }
    if (!EnsureMinHook()) return false;
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s != MH_OK) { Log("hooks: MH_CreateHook(%s @ %p) -> %s", name, target, MH_StatusToString(s)); return false; }
    s = MH_EnableHook(target);
    Log("hooks: %s @ %p -> %s", name, target, MH_StatusToString(s));
    if (s != MH_OK) { MH_RemoveHook(target); return false; }
    return true;
}

} // namespace castlebots
