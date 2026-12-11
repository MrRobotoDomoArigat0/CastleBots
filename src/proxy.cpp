// Castle Bots - dinput8.dll proxy. Forwards every export to the real system dinput8.dll.
#include <windows.h>
#include "log.h"
#include "proxy.h"
#include "mhutil.h"
#include "botconfig.h"

using namespace castlebots;

extern HMODULE g_selfModule;   // defined in dllmain.cpp

typedef HRESULT (WINAPI *PFN_DirectInput8Create)(HINSTANCE, DWORD, REFIID, LPVOID*, void*);
typedef HRESULT (WINAPI *PFN_DllCanUnloadNow)(void);
typedef HRESULT (WINAPI *PFN_DllGetClassObject)(REFCLSID, REFIID, LPVOID*);
typedef HRESULT (WINAPI *PFN_DllRegisterServer)(void);

static HMODULE volatile g_realDll = nullptr;
static LONG volatile g_loadLogged = 0;

// Loads <system dir>\dinput8.dll by full path. For a 32-bit process on 64-bit Windows,
// GetSystemDirectoryA returns C:\Windows\SysWOW64 (WOW64 redirection), which is what we want.
HMODULE castlebots::GetRealDInput8() {
    HMODULE h = g_realDll;
    if (h) return h;

    char path[MAX_PATH] = {};
    UINT n = GetSystemDirectoryA(path, MAX_PATH);
    if (n == 0 || n + 14 >= MAX_PATH) {
        Log("proxy: GetSystemDirectoryA failed (err %lu)", GetLastError());
        return nullptr;
    }
    lstrcatA(path, "\\dinput8.dll");

    h = LoadLibraryA(path);
    // Never forward to ourselves (would recurse forever).
    if (h && h == g_selfModule) {
        Log("proxy: ERROR '%s' resolved to this proxy DLL; refusing to forward", path);
        FreeLibrary(h);
        h = nullptr;
    }
    if (InterlockedExchange(&g_loadLogged, 1) == 0)
        Log("proxy: LoadLibrary('%s') -> %p (err %lu)", path, (void*)h, h ? 0UL : GetLastError());
    if (!h) return nullptr;

    HMODULE prev = (HMODULE)InterlockedCompareExchangePointer((PVOID volatile*)&g_realDll, h, nullptr);
    if (prev) { FreeLibrary(h); return prev; }  // another thread won the race
    return h;
}

static FARPROC RealProc(const char* name) {
    HMODULE h = GetRealDInput8();
    if (!h) return nullptr;
    FARPROC p = GetProcAddress(h, name);
    if (!p) Log("proxy: GetProcAddress(%s) failed", name);
    return p;
}

// ---------------------------------------------------------------- DirectInput diagnostics
// Logs every device castle.exe's DirectInput enumeration sees, so the first real run tells us
// how the user's controllers show up. Pure pass-through.
namespace {
typedef BOOL (CALLBACK *PFN_EnumCb)(const void* inst, void* ref);
typedef HRESULT (WINAPI *PFN_EnumDevices)(void* self, DWORD type, PFN_EnumCb cb, void* ref, DWORD flags);
typedef HRESULT (WINAPI *PFN_CreateDevice)(void* self, REFGUID guid, void** out, void* outer);
PFN_EnumDevices oEnumA = nullptr, oEnumW = nullptr;
PFN_CreateDevice oCreateA = nullptr, oCreateW = nullptr;
struct EnumCtx { PFN_EnumCb cb; void* ref; bool wide; int n; };

void LogGuid(const char* what, const GUID& g) {
    LogDiag("dinput: %s {%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", what, (unsigned long)g.Data1, g.Data2, g.Data3,
        g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}

BOOL CALLBACK EnumThunk(const void* inst, void* ref) {
    EnumCtx* c = (EnumCtx*)ref;
    // DIDEVICEINSTANCE{A,W}: dwSize, guidInstance, guidProduct, dwDevType, tszInstanceName[260], tszProductName[260]
    const BYTE* b = (const BYTE*)inst;
    DWORD devType = *(const DWORD*)(b + 36);
    const GUID& prod = *(const GUID*)(b + 20);
    char name[128] = {};
    if (c->wide) WideCharToMultiByte(CP_ACP, 0, (const wchar_t*)(b + 40 + 260 * 2), -1, name, sizeof(name) - 1, nullptr, nullptr);
    else lstrcpynA(name, (const char*)(b + 40 + 260), sizeof(name));
    LogDiag("dinput: device %d: '%s' type 0x%08lx VID_%04X PID_%04X", ++c->n, name, (unsigned long)devType,
        (unsigned)(prod.Data1 & 0xFFFF), (unsigned)(prod.Data1 >> 16));
    return c->cb ? c->cb(inst, c->ref) : TRUE;
}

HRESULT EnumCommon(PFN_EnumDevices orig, bool wide, void* self, DWORD type, PFN_EnumCb cb, void* ref, DWORD flags) {
    if (!g_BotConfig.diagnostics) return orig(self, type, cb, ref, flags);
    EnumCtx c = { cb, ref, wide, 0 };
    HRESULT hr = orig(self, type, EnumThunk, &c, flags);
    LogDiag("dinput: EnumDevices(type %lu, flags 0x%lx) -> %d device(s), hr 0x%08lx", (unsigned long)type,
        (unsigned long)flags, c.n, (unsigned long)hr);
    return hr;
}
HRESULT WINAPI hkEnumA(void* s, DWORD t, PFN_EnumCb cb, void* r, DWORD f) { return EnumCommon(oEnumA, false, s, t, cb, r, f); }
HRESULT WINAPI hkEnumW(void* s, DWORD t, PFN_EnumCb cb, void* r, DWORD f) { return EnumCommon(oEnumW, true, s, t, cb, r, f); }
HRESULT WINAPI hkCreateA(void* s, REFGUID g, void** o, void* u) {
    HRESULT hr = oCreateA(s, g, o, u);
    if (g_BotConfig.diagnostics) { LogGuid("CreateDevice", g); LogDiag("dinput:   -> hr 0x%08lx", (unsigned long)hr); }
    return hr;
}
HRESULT WINAPI hkCreateW(void* s, REFGUID g, void** o, void* u) {
    HRESULT hr = oCreateW(s, g, o, u);
    if (g_BotConfig.diagnostics) { LogGuid("CreateDevice", g); LogDiag("dinput:   -> hr 0x%08lx", (unsigned long)hr); }
    return hr;
}

void HookDInputObject(void* obj, REFIID riid) {
    static LONG doneA = 0, doneW = 0;
    if (!obj) return;
    bool wide = (riid.Data1 == 0xBF798031);
    if (InterlockedExchange(wide ? &doneW : &doneA, 1)) return;
    void** vt = *(void***)obj;
    if (wide) {
        InstallHook("IDirectInput8W::CreateDevice", vt[3], (void*)hkCreateW, (void**)&oCreateW);
        InstallHook("IDirectInput8W::EnumDevices", vt[4], (void*)hkEnumW, (void**)&oEnumW);
    } else {
        InstallHook("IDirectInput8A::CreateDevice", vt[3], (void*)hkCreateA, (void**)&oCreateA);
        InstallHook("IDirectInput8A::EnumDevices", vt[4], (void*)hkEnumA, (void**)&oEnumA);
    }
}
} // namespace

extern "C" {

HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, void* punkOuter) {
    static LONG logged = 0;
    auto fn = (PFN_DirectInput8Create)RealProc("DirectInput8Create");
    if (!fn) { if (ppvOut) *ppvOut = nullptr; return E_FAIL; }
    HRESULT hr = fn(hinst, dwVersion, riidltf, ppvOut, punkOuter);
    if (SUCCEEDED(hr) && ppvOut && *ppvOut &&
        (riidltf.Data1 == 0xBF798030 || riidltf.Data1 == 0xBF798031))
        HookDInputObject(*ppvOut, riidltf);
    if (InterlockedExchange(&logged, 1) == 0)
        Log("proxy: DirectInput8Create(version 0x%04lx) -> hr 0x%08lx", (unsigned long)dwVersion, (unsigned long)hr);
    return hr;
}

HRESULT WINAPI Proxy_DllCanUnloadNow(void) {
    auto fn = (PFN_DllCanUnloadNow)RealProc("DllCanUnloadNow");
    return fn ? fn() : S_FALSE;
}

HRESULT WINAPI Proxy_DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    auto fn = (PFN_DllGetClassObject)RealProc("DllGetClassObject");
    if (!fn) { if (ppv) *ppv = nullptr; return CLASS_E_CLASSNOTAVAILABLE; }
    return fn(rclsid, riid, ppv);
}

HRESULT WINAPI Proxy_DllRegisterServer(void) {
    auto fn = (PFN_DllRegisterServer)RealProc("DllRegisterServer");
    return fn ? fn() : E_FAIL;
}

HRESULT WINAPI Proxy_DllUnregisterServer(void) {
    auto fn = (PFN_DllRegisterServer)RealProc("DllUnregisterServer");
    return fn ? fn() : E_FAIL;
}

} // extern "C"
