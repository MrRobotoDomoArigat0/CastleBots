// Castle Bots - DLL entry point.
#include <windows.h>
#include "log.h"
#include "hooks.h"
#include "xinput_virtual.h"
#include "botini.h"

HMODULE g_selfModule = nullptr;

using namespace castlebots;

static DWORD WINAPI InitThread(LPVOID) {
    Log("init thread started");
    BotIniLoad();   // v0.7.0 castlebots.ini next to castle.exe
    // Virtual controllers first (system DLL, safe before the exe is unpacked). With every bot
    // OFF these hooks only pass calls through.
    if (!InstallXInputHooks())
        Log("XInput hooks NOT installed; bots can't join, menu still works");
    if (!InstallD3D9Hooks())
        Log("D3D9 hooks NOT installed; game will run without the Castle Bots menu");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH: {
        g_selfModule = hinst;
        DisableThreadLibraryCalls(hinst);
        LogInit();
        char exe[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        Log("==== Castle Bots v0.7.2 (2026-12-04) (by MrRobotoDomoArigato) attached to '%s' (pid %lu) ====",
            exe, (unsigned long)GetCurrentProcessId());
        // No heavy work under the loader lock: do everything in a worker thread.
        HANDLE t = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
        else Log("CreateThread failed (err %lu)", GetLastError());
        break;
    }
    case DLL_PROCESS_DETACH:
        if (reserved == nullptr) {   // FreeLibrary, not process exit
            Log("detaching (FreeLibrary)");
            RemoveD3D9Hooks();
        } else {
            Log("process exiting");
            LogFlush(true);
        }
        break;
    }
    return TRUE;
}
