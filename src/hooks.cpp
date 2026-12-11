// Castle Bots - D3D9 EndScene/Reset/Present hooks + ImGui lifetime.
#include <windows.h>
#include <d3d9.h>
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"
#include "botconfig.h"
#include "hooks.h"
#include "menu.h"
#include "inputblock.h"
#include "bots.h"
#include "gamediag.h"
#include "mhutil.h"
#include "log.h"
#include "font_dejavu_bold.h"   // DejaVu Sans Bold (Latin subset), compressed

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace castlebots {

typedef HRESULT (APIENTRY *PFN_EndScene)(IDirect3DDevice9*);
typedef HRESULT (APIENTRY *PFN_Reset)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
typedef HRESULT (APIENTRY *PFN_Present)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef IDirect3D9* (WINAPI *PFN_Direct3DCreate9)(UINT);

enum { VT_RESET = 16, VT_PRESENT = 17, VT_ENDSCENE = 42 };

static PFN_EndScene oEndScene = nullptr;
static PFN_Reset    oReset    = nullptr;
static PFN_Present  oPresent  = nullptr;
static void* g_targets[3] = {};     // hooked function addresses (EndScene, Reset, Present)
static bool g_mhInit = false;

// ImGui state (touched only on the game's render thread)
static bool              g_imguiReady   = false;
static bool              g_imguiFailed  = false;
static IDirect3DDevice9* g_device       = nullptr;
static HWND              g_hwnd         = nullptr;
static WNDPROC           g_origWndProc  = nullptr;
static volatile LONG     g_presentCount = 0;
static LONG              g_lastDrawnPresent = -1;

// ---------------------------------------------------------------- WndProc
static LRESULT CALLBACK HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // Feed ImGui only while the menu is open; the game always keeps getting its input.
    if (g_imguiReady && g_BotConfig.menuOpen)
        ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);
    // While the menu is open (and briefly after), keyboard messages never reach the game.
    if (InputBlockFilterMessage(msg, wParam, lParam))
        return 0;
    if (g_origWndProc)
        return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
    return DefWindowProcA(hWnd, msg, wParam, lParam);
}

static void SubclassWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) { Log("subclass: invalid hwnd %p", (void*)hwnd); return; }
    SetLastError(0);
    LONG_PTR prev = SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)HookedWndProc);
    if (prev == 0 && GetLastError() != 0) {
        Log("subclass: SetWindowLongPtrA failed (err %lu); F7 polling still works", GetLastError());
        return;
    }
    g_origWndProc = (WNDPROC)prev;
    Log("subclass: hwnd %p WndProc %p -> %p", (void*)hwnd, (void*)prev, (void*)HookedWndProc);
}

static void UnsubclassWindow() {
    if (g_hwnd && g_origWndProc && IsWindow(g_hwnd)) {
        if ((WNDPROC)GetWindowLongPtrA(g_hwnd, GWLP_WNDPROC) == HookedWndProc)
            SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_origWndProc);
    }
    g_origWndProc = nullptr;
}

// ---------------------------------------------------------------- ImGui init
static const float kMenuScale = 1.25f;   // whole menu ~25% bigger (v0.2 feedback)
static const float kBodyFontPx = 18.0f;  // was 13px ProggyClean

static void ApplyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding   = 8.0f;
    s.FrameRounding    = 4.0f;
    s.WindowPadding    = ImVec2(14, 12);
    s.ItemSpacing      = ImVec2(8, 5);
    s.WindowBorderSize = 1.0f;
    s.ScaleAllSizes(kMenuScale);         // padding, spacing, rounding, borders x1.25
    s.FontSizeBase     = kBodyFontPx;
    // Selected row: deep blue so gold/green/red text stays readable on it.
    s.Colors[ImGuiCol_Header]        = ImVec4(0.12f, 0.28f, 0.62f, 0.90f);
    s.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.16f, 0.34f, 0.70f, 0.18f);   // mouse hover: faint, keyboard selection stays obvious
    s.Colors[ImGuiCol_HeaderActive]  = ImVec4(0.20f, 0.40f, 0.80f, 0.95f);
    s.Colors[ImGuiCol_Border]        = ImVec4(0.95f, 0.70f, 0.20f, 0.70f);
}

static void LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    cfg.OversampleH = 2; cfg.OversampleV = 1;
    lstrcpynA(cfg.Name, "DejaVu Sans Bold", sizeof(cfg.Name));
    ImFont* f = io.Fonts->AddFontFromMemoryCompressedTTF(DejaVuSansBold_compressed_data,
                    (int)DejaVuSansBold_compressed_size, kBodyFontPx, &cfg);
    if (f) { io.FontDefault = f; Log("imgui: bold font loaded (%.0fpx base)", kBodyFontPx); }
    else   { Log("imgui: bold font FAILED, using default font"); }
}

static bool InitImGui(IDirect3DDevice9* dev) {
    D3DDEVICE_CREATION_PARAMETERS cp = {};
    if (FAILED(dev->GetCreationParameters(&cp))) { Log("imgui: GetCreationParameters failed"); return false; }
    HWND hwnd = cp.hFocusWindow;
    if (!hwnd) {
        // Fall back to the swap chain's device window.
        D3DPRESENT_PARAMETERS pp = {};
        IDirect3DSwapChain9* sc = nullptr;
        if (SUCCEEDED(dev->GetSwapChain(0, &sc)) && sc) { sc->GetPresentParameters(&pp); sc->Release(); }
        hwnd = pp.hDeviceWindow;
    }
    if (!hwnd) { Log("imgui: no focus/device window"); return false; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;   // don't write imgui.ini into the game folder
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ApplyStyle();
    LoadFonts();

    if (!ImGui_ImplWin32_Init(hwnd)) { Log("imgui: ImGui_ImplWin32_Init failed"); ImGui::DestroyContext(); return false; }
    if (!ImGui_ImplDX9_Init(dev))    { Log("imgui: ImGui_ImplDX9_Init failed"); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext(); return false; }

    g_device = dev;
    g_hwnd = hwnd;
    SubclassWindow(hwnd);
    char cls[128] = {}, title[128] = {};
    GetClassNameA(hwnd, cls, sizeof(cls));
    GetWindowTextA(hwnd, title, sizeof(title));
    Log("imgui: initialized %s (device %p, hwnd %p, class '%s', title '%s')",
        IMGUI_VERSION, (void*)dev, (void*)hwnd, cls, title);
    return true;
}

// Is the current render target the back buffer? (skip off-screen passes)
static bool RenderingToBackBuffer(IDirect3DDevice9* dev) {
    IDirect3DSurface9* rt = nullptr;
    IDirect3DSurface9* bb = nullptr;
    bool ok = true;
    if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt &&
        SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb)
        ok = (rt == bb);
    if (rt) rt->Release();
    if (bb) bb->Release();
    return ok;
}

// ---------------------------------------------------------------- hooks
static HRESULT APIENTRY hkEndScene(IDirect3DDevice9* dev) {
    if (dev) {
        static bool gameHooksDone = false;
        if (!gameHooksDone) { gameHooksDone = true; GameHooksInit(); }   // exe is unpacked by now

        if (!g_imguiFailed) {
            if (!g_imguiReady) {
                g_imguiReady = InitImGui(dev);
                if (!g_imguiReady) { g_imguiFailed = true; Log("imgui: init failed; menu disabled, game continues"); }
            } else if (dev != g_device) {
                // Game created a new device: move the DX9 renderer over to it.
                Log("imgui: device changed %p -> %p, re-binding DX9 backend", (void*)g_device, (void*)dev);
                ImGui_ImplDX9_Shutdown();
                if (ImGui_ImplDX9_Init(dev)) g_device = dev;
                else { Log("imgui: DX9 re-init failed; menu disabled"); g_imguiFailed = true; }
            }
        }

        LONG pc = g_presentCount;
        bool newFrame = (pc == 0) || (pc != g_lastDrawnPresent);   // at most once per Present
        if (newFrame && RenderingToBackBuffer(dev)) {
            g_lastDrawnPresent = pc;
            MenuPollKeys();
            BotsTick();
            if (g_imguiReady && !g_imguiFailed && dev == g_device && g_BotConfig.menuOpen) {
                ImGui_ImplDX9_NewFrame();
                ImGui_ImplWin32_NewFrame();
                ImGui::NewFrame();
                MenuDraw();
                ImGui::EndFrame();
                ImGui::Render();
                ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            }
        }
    }
    return oEndScene(dev);
}

static HRESULT APIENTRY hkPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) {
    InterlockedIncrement(&g_presentCount);
    if (g_presentCount == 0) InterlockedIncrement(&g_presentCount); // keep 0 meaning "never"
    return oPresent(dev, src, dst, wnd, dirty);
}

static HRESULT APIENTRY hkReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    bool ours = g_imguiReady && !g_imguiFailed && dev == g_device;
    if (ours) ImGui_ImplDX9_InvalidateDeviceObjects();
    HRESULT hr = oReset(dev, pp);
    Log("Reset(device %p, %ux%u, windowed %d) -> hr 0x%08lx", (void*)dev,
        pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0, pp ? pp->Windowed : -1, (unsigned long)hr);
    if (ours && SUCCEEDED(hr)) {
        if (!ImGui_ImplDX9_CreateDeviceObjects()) Log("imgui: CreateDeviceObjects after Reset failed");
    }
    return hr;
}

// ---------------------------------------------------------------- install
static LRESULT CALLBACK DummyWndProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

// Builds a throwaway device just to read the IDirect3DDevice9 vtable (the methods live in
// d3d9.dll and are shared by every device the game creates, before or after us).
static bool GetDeviceVTable(void** out, size_t count) {
    HMODULE d3d9 = LoadLibraryA("d3d9.dll");
    if (!d3d9) { Log("hooks: LoadLibrary(d3d9.dll) failed (err %lu)", GetLastError()); return false; }
    auto create = (PFN_Direct3DCreate9)GetProcAddress(d3d9, "Direct3DCreate9");
    if (!create) { Log("hooks: Direct3DCreate9 not found"); return false; }

    WNDCLASSEXA wc = { sizeof(wc) };
    wc.lpfnWndProc = DummyWndProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "CastleBotsDummyD3D";
    RegisterClassExA(&wc);
    HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "CastleBots dummy", WS_OVERLAPPEDWINDOW,
                                0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { Log("hooks: dummy window failed (err %lu)", GetLastError()); return false; }

    bool ok = false;
    IDirect3D9* d3d = create(D3D_SDK_VERSION);
    if (!d3d) Log("hooks: Direct3DCreate9 returned null");
    else {
        D3DPRESENT_PARAMETERS pp = {};
        pp.Windowed = TRUE;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferFormat = D3DFMT_UNKNOWN;
        pp.BackBufferWidth = 1; pp.BackBufferHeight = 1; pp.BackBufferCount = 1;
        pp.hDeviceWindow = hwnd;
        IDirect3DDevice9* dev = nullptr;
        const D3DDEVTYPE types[] = { D3DDEVTYPE_HAL, D3DDEVTYPE_NULLREF, D3DDEVTYPE_REF };
        for (D3DDEVTYPE t : types) {
            HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, t, hwnd,
                         D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_DISABLE_DRIVER_MANAGEMENT, &pp, &dev);
            Log("hooks: dummy CreateDevice(type %d) -> hr 0x%08lx", (int)t, (unsigned long)hr);
            if (SUCCEEDED(hr) && dev) break;
            dev = nullptr;
        }
        if (dev) {
            void** vt = *(void***)dev;
            for (size_t i = 0; i < count; ++i) out[i] = vt[i];
            dev->Release();
            ok = true;
        }
        d3d->Release();
    }
    DestroyWindow(hwnd);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    return ok;
}

static bool HookOne(const char* name, void* target, void* detour, void** orig) {
    return InstallHook(name, target, detour, orig);
}

bool InstallD3D9Hooks() {
    void* vt[119] = {};
    if (!GetDeviceVTable(vt, 119)) return false;
    Log("hooks: vtable Reset=%p Present=%p EndScene=%p", vt[VT_RESET], vt[VT_PRESENT], vt[VT_ENDSCENE]);

    if (!EnsureMinHook()) return false;
    g_mhInit = true;

    // Reset + Present first so EndScene never runs with an unhooked Reset.
    bool okReset = HookOne("Reset", vt[VT_RESET], (void*)hkReset, (void**)&oReset);
    if (okReset) g_targets[1] = vt[VT_RESET];
    if (HookOne("Present", vt[VT_PRESENT], (void*)hkPresent, (void**)&oPresent)) g_targets[2] = vt[VT_PRESENT];
    if (!okReset) Log("hooks: WARNING Reset not hooked; alt-tab/resolution change may misbehave");
    if (!HookOne("EndScene", vt[VT_ENDSCENE], (void*)hkEndScene, (void**)&oEndScene)) {
        // Without EndScene there's no menu: undo the rest so we leave the game untouched.
        for (void*& t : g_targets) if (t) { MH_DisableHook(t); MH_RemoveHook(t); t = nullptr; }
        return false;
    }
    g_targets[0] = vt[VT_ENDSCENE];
    Log("hooks: installed; press F7 in game to open Castle Bots");
    return true;
}

void RemoveD3D9Hooks() {
    if (!g_mhInit) return;
    MH_DisableHook(MH_ALL_HOOKS);
    UnsubclassWindow();
    // ImGui teardown is skipped on unload: we may not be on the render thread.
    MH_Uninitialize();
    g_mhInit = false;
}

} // namespace castlebots
