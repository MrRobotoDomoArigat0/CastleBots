// Wine test: build a fake script VM (names table, objects, clips, arrays) with the castle.exe layout
// and run the state reader on it frame by frame; checks results and per-frame cost.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <algorithm>
#include <string>
#include "gamestate.h"
#include "botai.h"
#include "botconfig.h"
#include "log.h"
#include "xinput_virtual.h"
static castlebots::VPadState g_vpad[3];
static int g_mapAfterReady = 0;
using namespace castlebots;
namespace castlebots { void BotsTick(); void BotsTestMarkInGame(int slot); }
extern "C" void* volatile g_cbRing[8];

static std::vector<std::string> g_strs(1);           // id 0 unused
static std::vector<char*> g_strPtrs;
static WORD Id(const char* s) {
    for (size_t i = 1; i < g_strs.size(); ++i) if (g_strs[i] == s) return (WORD)i;
    g_strs.push_back(s); return (WORD)(g_strs.size() - 1);
}
static void* vtDummy[32];
struct Obj { BYTE* p; std::vector<std::pair<WORD, BYTE*>> props; };
static BYTE* NewObj(DWORD type) {
    BYTE* o = (BYTE*)calloc(1, 0x200); *(void***)o = vtDummy; *(DWORD*)(o + 0x18) = type; return o;
}
static std::vector<std::pair<BYTE*, std::vector<std::pair<WORD, BYTE*>>>> g_tables;
static DWORD* g_lastCell; static DWORD* g_p1sel; static DWORD *g_p2type, *g_p2num, *g_p2idx;
static void SetProp(BYTE* o, const char* name, DWORD type, DWORD payload, BYTE* obj = nullptr) {
    DWORD* cell = (DWORD*)calloc(1, 12); cell[0] = (DWORD)(uintptr_t)obj; cell[1] = type; cell[2] = payload; g_lastCell = cell;
    for (auto& t : g_tables) if (t.first == o) { t.second.push_back({ Id(name), (BYTE*)cell }); return; }
    g_tables.push_back({ o, { { Id(name), (BYTE*)cell } } });
}
static DWORD F(float f) { DWORD d; memcpy(&d, &f, 4); return d; }
static void Finish() {
    for (auto& t : g_tables) {
        auto v = t.second;
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first < b.first; });
        BYTE* arr = (BYTE*)calloc(v.size(), 8);
        for (size_t i = 0; i < v.size(); ++i) { *(WORD*)(arr + i * 8) = v[i].first; *(BYTE**)(arr + i * 8 + 4) = v[i].second; }
        *(DWORD*)(t.first + 4) = (DWORD)v.size(); *(BYTE**)(t.first + 8) = arr;
    }
}
static void AddChild(BYTE* parent, BYTE* child, const char* name) {
    *(WORD*)(child + 0xb2) = name ? Id(name) : 0;
    *(BYTE**)(child + 0xbc) = *(BYTE**)(parent + 0xc8);
    *(BYTE**)(parent + 0xc8) = child;
}
int main(int argc, char** argv) {
    LogInit();
    bool mapMode = argc > 1 && !strcmp(argv[1], "map");     // v0.6.1: the map with P2's level-up stat screen up
    bool lobby = argc > 1 && !mapMode;
    bool botsMode = argc > 1 && !strcmp(argv[1], "bots");
    DWORD *stPos = nullptr, *stPts = nullptr, *stAys = nullptr, *stReady = nullptr, *stNew[4] = {}; int stOld[4] = { 3, 1, 2, 2 };
    BYTE* root = NewObj(0x40);
    BYTE* loader = NewObj(0x400); AddChild(root, loader, "loader");
    for (int i = 0; i < 30; ++i) AddChild(root, NewObj(0x400), nullptr);
    SetProp(root, "level", 4, 3);
    if (mapMode) {
        for (int n = 1; n <= 2; ++n) { BYTE* h = NewObj(0x400); char nm[16]; sprintf(nm, "hud%d", n); AddChild(root, h, strdup(nm)); SetProp(h, "port", 4, n);
            if (n == 2) { SetProp(h, "xpgained", 4, 5); stPts = g_lastCell; SetProp(loader, "_hud2", 1, 0, h); } }
        for (int i = 0; i < 12; ++i) AddChild(loader, NewObj(0x400), nullptr);          // other loader clips (map, buttons...)
        BYTE* sc = NewObj(0x400); AddChild(loader, sc, "instance42");
        for (int i = 0; i < 5; ++i) AddChild(loader, NewObj(0x400), nullptr);
        BYTE* hud2 = nullptr; for (auto& t : g_tables) if (t.first == loader) for (auto& pr : t.second) if (pr.first == Id("_hud2")) hud2 = (BYTE*)(uintptr_t)((DWORD*)pr.second)[0];
        SetProp(sc, "player", 1, 0, hud2); SetProp(sc, "playernum", 4, 2); SetProp(sc, "pos", 4, 1); stPos = g_lastCell;
        SetProp(sc, "areyousure", 2, 0); stAys = g_lastCell; SetProp(sc, "statscreen_ready", 2, 0); stReady = g_lastCell;
        BYTE* hl = NewObj(0x400); AddChild(sc, hl, "highlight"); SetProp(sc, "highlight", 1, 0, hl);
        for (int i = 0; i < 4; ++i) { BYTE* so = NewObj(0x400); char nm[8]; sprintf(nm, "stat%d", i + 1); AddChild(sc, so, strdup(nm)); SetProp(sc, strdup(nm), 1, 0, so);
            SetProp(so, "oldstat", 4, stOld[i]); SetProp(so, "newstat", 4, 0); stNew[i] = g_lastCell; }
    } else if (!lobby) {
        BYTE* game = NewObj(0x400); AddChild(loader, game, "game");
        BYTE* g2 = NewObj(0x400); AddChild(game, g2, "game");
        SetProp(root, "game_x", 0x10, F(-1000)); SetProp(root, "scaled_screen_width", 0x10, F(848));
        SetProp(root, "total_enemies", 4, 150); SetProp(root, "total_objects", 4, 250); SetProp(root, "total_pickups", 4, 10);
        for (int i = 0; i < 900; ++i) AddChild(g2, NewObj(0x400), (i % 3) ? nullptr : "fx");
        for (int n = 1; n <= 4; ++n) {
            if (n > 2) continue;
            BYTE* p = NewObj(0x400); char nm[16]; sprintf(nm, "p%d", n); AddChild(g2, p, nm);
            SetProp(p, "alive", 2, 1); SetProp(p, "spawned", 2, 1); SetProp(p, "human", 2, n == 1);
            SetProp(p, "x", 0x10, F(1100.f + n * 50)); SetProp(p, "y", 0x10, F(300)); if (!getenv("CLIPPORT")) {} else SetProp(p, "port", 4, n);
            SetProp(p, "p_type", 4, n); SetProp(p, "health", 4, 100); SetProp(p, "level", 4, 5);
            SetProp(p, "burried", 2, n == 2); SetProp(p, "gold", 4, 30 + n); SetProp(p, "equippeditem", 4, 9); SetProp(p, "healthpots", 4, 2);
            for (int k = 0; k < 10; ++k) AddChild(p, NewObj(0x400), "body");
            if (n == 1) { SetProp(p, "magic_pow", 4, 9); SetProp(p, "punch_pow_low", 4, 7); SetProp(p, "dashing", 2, 1); }
            if (n == 2) {   // v0.6.2: P2 rides mount2 #1 (a free mount2 #2 and an inactive one too)
                SetProp(root, "total_mount2", 4, 3);
                for (int m = 1; m <= 3; ++m) { BYTE* mo = NewObj(0x400); char mn[16]; sprintf(mn, "mount2%d", m); AddChild(g2, mo, strdup(mn));
                    SetProp(mo, "active", 2, m != 3); SetProp(mo, "x", 0x10, F(1100.f + m * 100)); SetProp(mo, "y", 0x10, F(305)); SetProp(mo, "h", 4, 44); SetProp(mo, "mount_type", 4, 2);
                    if (m == 1) { SetProp(p, "horse", 1, 0, mo); SetProp(mo, "rider", 1, 0, p); } }
            }
        }
        {   // v0.6.2 animal orbs: #1 free, #2 owned by P1, #3 state 150 but still on ignore_timer (listed: bots must step away)
            SetProp(root, "total_animals", 4, 3);
            for (int m = 1; m <= 3; ++m) { BYTE* an = NewObj(0x400); char mn[16]; sprintf(mn, "animal%d", m); AddChild(g2, an, strdup(mn));
                SetProp(an, "active", 2, 1); SetProp(an, "state", 4, 150); SetProp(an, "x", 0x10, F(1300.f + m * 20)); SetProp(an, "y", 0x10, F(300)); SetProp(an, "animal_type", 4, m + 2);
                if (m == 2) SetProp(an, "owner", 1, 0, NewObj(1)); if (m == 3) SetProp(an, "ignore_timer", 4, 20); }
            if (getenv("DEER")) { SetProp(root, "AutoRun", 2, 1);
                BYTE* lg = NewObj(0x400); AddChild(g2, lg, "log1"); SetProp(lg, "x", 0x10, F(1500)); SetProp(lg, "y", 0x10, F(300));
                BYTE* hz = NewObj(0x400); AddChild(lg, hz, "hitzone"); SetProp(hz, "x", 0x10, F(5)); SetProp(hz, "y", 0x10, F(-10)); SetProp(hz, "w", 0x10, F(40)); SetProp(hz, "h", 0x10, F(200));
                BYTE* l2 = NewObj(0x400); AddChild(g2, l2, "log2"); SetProp(l2, "x", 0x10, F(1900)); SetProp(l2, "y", 0x10, F(300));
                BYTE* tp = NewObj(0x400); AddChild(l2, tp, "top"); SetProp(tp, "y", 0x10, F(30)); BYTE* bt = NewObj(0x400); AddChild(l2, bt, "bottom"); SetProp(bt, "y", 0x10, F(70));
                BYTE* mo = NewObj(0x400); AddChild(g2, mo, "monster"); SetProp(mo, "x", 0x10, F(900)); }
        }
        for (int n = 1; n <= 4; ++n) {        // _root.hudN carries the port (player clips don't)
            BYTE* h = NewObj(0x400); char nm[16]; sprintf(nm, "hud%d", n); AddChild(root, h, nm);
            SetProp(h, "port", 4, n <= 2 ? (n == 1 ? 1 : (getenv("PAUSETEST") ? 2 : 3)) : 0);   // P2's pad is port 3 to prove the mapping
        }
        { BYTE* st = NewObj(0x400); AddChild(g2, st, "store2"); SetProp(st, "item", 4, 9); SetProp(st, "gold", 4, 11); }
        for (int i = 1; i <= 150; ++i) {
            if (i % 3) continue;
            BYTE* e = NewObj(0x400); char nm[16]; sprintf(nm, "e%d", i); AddChild(g2, e, nm);
            SetProp(e, "alive", 2, i > 120); SetProp(e, "x", 0x10, F(1000.f + i * 10)); SetProp(e, "y", 0x10, F(320)); SetProp(e, "health", 4, 30);
        }
        // v0.6.0: game["object"+n] for n = 1.._root.object_index; kinds by punch_function identity / n_health
        BYTE* fnB = NewObj(1); BYTE* fnD = NewObj(1); BYTE* fnG = NewObj(1);
        SetProp(root, "f_HitBarrel", 1, 0, fnB); SetProp(root, "f_HitRoundTable", 1, 0, NewObj(1)); SetProp(root, "f_HitRoundTableChair", 1, 0, NewObj(1));
        SetProp(root, "f_HitDummy", 1, 0, fnD); SetProp(root, "f_HitGeneral", 1, 0, fnG); SetProp(root, "object_index", 4, 250);
        for (int i = 1; i <= 250; ++i) {
            if (i % 2) continue;
            BYTE* o = NewObj(0x400); char nm[16]; sprintf(nm, "object%d", i); AddChild(g2, o, strdup(nm));
            SetProp(o, "punch", 2, i % 10 == 0); SetProp(o, "active", 2, 1);
            SetProp(o, "x", 0x10, F(900.f + i * 7)); SetProp(o, "y", 0x10, F(310));
            if (i % 50 == 0 || i == 30) {          // gates (wood door): n_health; object 30 is padlocked -> skipped
                SetProp(o, "n_health", 4, 300); SetProp(o, "n_health_max", 4, 300); SetProp(o, "punch_function", 1, 0, fnG);
                if (i == 30) SetProp(o, "locked", 2, 1);
                BYTE* hz = NewObj(1); SetProp(o, "hitzone", 1, 0, hz); SetProp(hz, "x", 0x10, F(900.f + i * 7 + 10)); SetProp(hz, "w", 0x10, F(40));
                BYTE* z = NewObj(1); SetProp(o, "zone", 1, 0, z); SetProp(z, "y", 0x10, F(300)); SetProp(z, "h", 0x10, F(60));
            } else if (i == 240 || i == 220) {      // v0.6.1: 240 = the boss chest (game.bosschest), 220 = an ordinary chest (ignored)
                SetProp(o, "treasurechest", 2, 1); SetProp(o, "health_max", 4, 3); SetProp(o, "health", 4, 3); SetProp(o, "uniquehit", 2, 1); SetProp(o, "punch_function", 1, 0, fnG);
                if (i == 240) SetProp(g2, "bosschest", 1, 0, o);
            } else if (i == 10) { SetProp(o, "punch_function", 1, 0, fnD); }
            else { SetProp(o, "health", 4, 3); SetProp(o, "punch_function", 1, 0, i % 10 == 0 ? fnB : fnG);
                   BYTE* hz = NewObj(1); SetProp(o, "hitzone", 1, 0, hz); SetProp(hz, "x", 0x10, F(900.f + i * 7)); SetProp(hz, "w", 0x10, F(25)); }
        }
        {   // _root.a_BSP: one table (top + blocking side) and a plain wall
            static const float bsp[] = { 0, 1200, 280, 1300, 280, 1000, 0, 0,   0, 1200, 320, 1300, 320, 1001, 0, 0,   0, 0, 400, 3000, 400, 0, 0, 0 };
            BYTE* arr = NewObj(0x80); int n = sizeof(bsp) / sizeof(bsp[0]); BYTE* el = (BYTE*)calloc(n, 16);
            for (int k = 0; k < n; ++k) { *(DWORD*)(el + k * 16 + 4) = 0x10; *(DWORD*)(el + k * 16 + 12) = F(bsp[k]); }
            *(BYTE**)(arr + 0x20) = el; *(WORD*)(arr + 0x24) = (WORD)n; SetProp(root, "a_BSP", 1, 0, arr); SetProp(root, "n_bspstructsize", 4, 8);
        }
        { SetProp(root, "num_portals", 4, 2); SetProp(root, "spawn_portal_num", 4, 1); SetProp(root, "exits_total", 4, 1);
          BYTE* mn = NewObj(1); SetProp(root, "main", 1, 0, mn); SetProp(mn, "portals_active", 2, 1);
          SetProp(mn, "left", 0x10, F(1000)); SetProp(mn, "right", 0x10, F(1848)); SetProp(mn, "safe_screen_size", 0x10, F(40)); SetProp(mn, "scale_mod", 0x10, F(1));
          for (int n = 1; n <= 2; ++n) { char nm[16]; sprintf(nm, "door%d", n); AddChild(g2, NewObj(0x400), strdup(nm));
            BYTE* po = NewObj(1); sprintf(nm, "portal%d", n); SetProp(root, strdup(nm), 1, 0, po); SetProp(po, "open", 2, n == 1); }
          AddChild(g2, NewObj(0x400), "p1_start");
          BYTE* ex = NewObj(1); SetProp(root, "exits", 1, 0, ex); BYTE* z = NewObj(0x400); SetProp(ex, "s1", 1, 0, z);
          SetProp(z, "x", 0x10, F(2000)); SetProp(z, "y", 0x10, F(300)); SetProp(z, "w", 0x10, F(40)); SetProp(z, "h", 0x10, F(60)); SetProp(z, "dug", 2, 0); }
        { BYTE* ctr = NewObj(0x400); AddChild(g2, ctr, "counter");
          for (int id = 2; id <= 86; ++id) { BYTE* w = NewObj(0x400); char nm[8]; sprintf(nm, "w%d", id); AddChild(g2, w, nm); SetProp(w, "locked", 2, id % 4 != 0); } }
        { BYTE* gr = NewObj(1); SetProp(root, "grass", 1, 0, gr); SetProp(root, "grass_total", 4, 6);
          for (int i = 1; i <= 6; ++i) { BYTE* o = NewObj(0x400); char nm[8]; sprintf(nm, "g%d", i); SetProp(gr, strdup(nm), 1, 0, o);
            SetProp(o, "cut", 2, i % 3 == 0); SetProp(o, "x", 0x10, F(1100.f + i * 40)); SetProp(o, "y", 0x10, F(300)); SetProp(o, "w", 0x10, F(17)); } }
        if (getenv("VSTEST")) { SetProp(root, "vs_fight", 2, 1);
            BYTE* pr = NewObj(0x400); AddChild(g2, pr, "instance77"); SetProp(pr, "achievement", 2, 1); SetProp(pr, "x", 0x10, F(1700)); SetProp(pr, "y", 0x10, F(290)); }
        BYTE* pk = NewObj(1); SetProp(root, "pickupArrayOb", 1, 0, pk);
        for (int i = 1; i <= 10; ++i) {
            BYTE* o = NewObj(0x400); char nm[16]; sprintf(nm, "pickup%d", i); SetProp(pk, strdup(nm), 1, 0, o);
            SetProp(o, "item_type", 4, 14); SetProp(o, "weapon_type", 4, 30 + i); SetProp(o, "x", 0x10, F(1200)); SetProp(o, "y", 0x10, F(300));
        }
    } else {
        BYTE* sel = NewObj(0x400); AddChild(loader, sel, "selectscreen");
        BYTE* lp = NewObj(0x80); SetProp(loader, "lobby_player", 1, 0, lp);
        BYTE* elems = (BYTE*)calloc(4, 16); *(BYTE**)(lp + 0x20) = elems; *(WORD*)(lp + 0x24) = 4;
        for (int n = 1; n <= 4; ++n) {
            BYTE* por = NewObj(0x400); char nm[16]; sprintf(nm, "portrait%d", n); AddChild(sel, por, nm);
            BYTE* ov = NewObj(0x400); sprintf(nm, "overlay%d", n); AddChild(sel, ov, nm);
            bool pre = botsMode ? n == 1 : n <= 2;
            SetProp(por, "player_type", 4, pre ? n : 0); if (n == 2) g_p2type = g_lastCell;
            SetProp(por, "num_chars", 4, pre ? 7 : 0); if (n == 2) g_p2num = g_lastCell;
            SetProp(por, "char_index", 4, pre ? n : 0); if (n == 2) g_p2idx = g_lastCell; SetProp(por, "selected", 2, n == 1); if (n == 1) g_p1sel = g_lastCell;
            BYTE* chars = NewObj(0x80); SetProp(por, "characters", 1, 0, chars);
            BYTE* ce = (BYTE*)calloc(8, 16); *(BYTE**)(chars + 0x20) = ce; *(WORD*)(chars + 0x24) = 8;
            int ids[8] = { 0, 1, 2, 3, 4, 6, 9, 12 };
            for (int k = 0; k < 8; ++k) { *(DWORD*)(ce + k * 16 + 4) = 4; *(DWORD*)(ce + k * 16 + 12) = ids[k]; }
            BYTE* lpo = NewObj(1); *(BYTE**)(elems + (n - 1) * 16) = lpo; *(DWORD*)(elems + (n - 1) * 16 + 4) = 1;
            SetProp(lpo, "active", 2, botsMode ? n == 1 : n <= 2); SetProp(lpo, "is_local", 2, botsMode ? n == 1 : n <= 2); SetProp(lpo, "local_port", 4, n - 1);
        }
    }
    int fill = getenv("NAMES") ? atoi(getenv("NAMES")) : 30000;
    for (int i = 0; i < fill; ++i) { char nm[32]; sprintf(nm, "filler_%d", i); g_strs.push_back(nm); }
    for (int i = 0; i < (getenv("NAMES") ? 0 : 20000); ++i) g_strs.push_back(i & 1 ? "" : "dup_name");   // duplicates/empties (v0.4.2 went quadratic)
    Finish();
    for (auto& s : g_strs) g_strPtrs.push_back(strdup(s.c_str()));
    BYTE* T = (BYTE*)calloc(1, 0x40); *(DWORD*)(T + 0x14) = (DWORD)g_strPtrs.size(); *(char***)(T + 0x1c) = g_strPtrs.data();
    BYTE* ctx = (BYTE*)calloc(1, 0x3000); *(BYTE**)(ctx + 0x2f2c) = T; *(BYTE**)(ctx + 0x58) = root;
    BYTE* other = (BYTE*)calloc(1, 0x3000);   // a second, non-game context (no loader)
    BYTE* T2 = (BYTE*)calloc(1, 0x40); *(DWORD*)(T2 + 0x14) = 2; static char* s2[2] = { (char*)"", (char*)"x" }; *(char***)(T2 + 0x1c) = s2;
    *(BYTE**)(other + 0x2f2c) = T2; *(BYTE**)(other + 0x58) = NewObj(0x40);

    GameStateTestInit(other);        // the reader must reject this one and find the game context

    bool noState = argc > 2 && !strcmp(argv[2], "nostate");
    if (!noState) g_cbRing[1] = ctx;
    if (getenv("BADCTX")) { g_cbRing[2] = (void*)0x7ffd0000; g_cbRing[3] = VirtualAlloc(nullptr, 4096, MEM_RESERVE, PAGE_NOACCESS); }
    g_BotConfig.slot[0].enabled = true; g_BotConfig.diagnostics = true;
    // Fake engine app object for the pause test: app+0x190 -> p, p+0x70 -> game ctx, app+0x814 = std::map<ushort,int>.
    const bool pauseTest = getenv("PAUSETEST") != nullptr;
    int* portState2 = nullptr;
    if (pauseTest) {
        BYTE* app = (BYTE*)calloc(1, 0x1000); BYTE* p = (BYTE*)calloc(1, 0x100); *(BYTE**)(p + 0x70) = ctx; *(BYTE**)(app + 0x190) = p;
        BYTE* head = (BYTE*)calloc(1, 0x20); head[0xd] = 1; *(BYTE**)head = head; *(BYTE**)(head + 4) = head; *(BYTE**)(head + 8) = head;
        static const WORD keys[] = { 0x110, 0xf8, 0x119, 0xf7, 0xf9, 0x115, 0x118, 0xfa, 0x10f, 0x11e, 0x11f };   // insertion order
        for (WORD k : keys) {
            BYTE* n = (BYTE*)calloc(1, 0x20); *(BYTE**)n = head; *(BYTE**)(n + 8) = head; *(WORD*)(n + 0x10) = k; *(int*)(n + 0x14) = (k >= 0xf7 && k <= 0xfa) ? 1 : 0;
            if (k == 0xf8) portState2 = (int*)(n + 0x14);
            BYTE* root0 = *(BYTE**)(head + 4);
            if (root0 == head) { *(BYTE**)(head + 4) = n; *(BYTE**)(n + 4) = head; continue; }
            BYTE* cur = root0;
            for (;;) { WORD ck = *(WORD*)(cur + 0x10); BYTE** next = (BYTE**)(cur + (ck < k ? 8 : 0));
                       if (*next == head) { *next = n; *(BYTE**)(n + 4) = cur; break; } cur = *next; }
        }
        *(BYTE**)(app + 0x814) = head;
        GameStateTestSetApp(app);
        static BYTE fakeMgr[0x200] = {}; *(int*)(fakeMgr + 0x118) = 0; GameStateTestSetMgr(fakeMgr);
        g_BotConfig.status[0].gamePad = 2;      // fake hud2.port = 3
        castlebots::BotsTestMarkInGame(0);
        castlebots::BotAiTestNoEntryGrace(true);
    }
    int phaseFrames[5] = {}, phaseActive[5] = {};
    LARGE_INTEGER q, a, b; QueryPerformanceFrequency(&q);
    double maxMs = 0, total = 0; int frames = 0;
    DWORD start = GetTickCount();
    while (GetTickCount() - start < 12000) {
        if (pauseTest) {
            DWORD el = GetTickCount() - start;
            int ph = el < 4000 ? 0 : el < 7000 ? 1 : el < 9000 ? 2 : el < 10500 ? 3 : 4;   // 4: game state unreadable (stale)   // 1: engine paused byte, 2: port 2 state "paused"
            static void* savedRoot = nullptr; if (ph == 4 && !savedRoot) { savedRoot = *(void**)(ctx + 0x58); *(void**)(ctx + 0x58) = nullptr; }
            ctx[0x2f3d] = ph == 1; if (portState2) *portState2 = ph == 2 ? 2 : 1;
            castlebots::BotsTick();
            const VPadState& v = g_vpad[0];
            ++phaseFrames[ph]; if (v.buttons || v.lt || v.rt || v.lx || v.ly) ++phaseActive[ph];
            ++frames; Sleep(16); continue;
        }
        QueryPerformanceCounter(&a); if (botsMode || mapMode || getenv("TRACK")) castlebots::BotsTick(); else GameStateTick(); QueryPerformanceCounter(&b);
        { static bool marked = false; if (mapMode && !marked) { marked = true; castlebots::BotsTestMarkInGame(0); } }   // it played the level that just ended
        if (mapMode && stPos) {                  // the fake stat screen reacts to the bot's pad (edge-triggered, like f_StatScreen)
            static WORD prev = 0; static int prevLy = 0, prevLx = 0; static int afterReady = 0;
            const VPadState& v = g_vpad[0]; WORD bt = v.buttons;
            int ly = v.ly > 16000 ? 1 : (v.ly < -16000 ? -1 : 0), lx = v.lx > 16000 ? 1 : (v.lx < -16000 ? -1 : 0);
            bool up = ((bt & kPadUp) && !(prev & kPadUp)) || (ly == 1 && prevLy != 1), dn = ((bt & kPadDown) && !(prev & kPadDown)) || (ly == -1 && prevLy != -1);
            bool rt = ((bt & kPadRight) && !(prev & kPadRight)) || (lx == 1 && prevLx != 1), aa = (bt & kPadA) && !(prev & kPadA);
            DWORD el = GetTickCount() - start;
            if (stReady[2]) { if (up || dn || rt || aa) { ++afterReady; printf("[fake] %5lu ms press after ready: b %x lx %d ly %d\n", el, bt, v.lx, v.ly); } }
            else if (up) { stPos[2] = stPos[2] == 1 ? 4 : stPos[2] - 1; printf("[fake] %5lu ms up -> row %lu\n", el, stPos[2]); }
            else if (dn) { stPos[2] = stPos[2] == 4 ? 1 : stPos[2] + 1; printf("[fake] %5lu ms down -> row %lu\n", el, stPos[2]); }
            else if (rt) { int i = (int)stPos[2] - 1; if (stPts[2] > 0 && stOld[i] + (int)stNew[i][2] < 25) { ++stNew[i][2]; --stPts[2]; } printf("[fake] %5lu ms right -> stat%d +1, %lu left\n", el, i + 1, stPts[2]); }
            else if (aa) { if (stPts[2] == 0 || stAys[2]) stReady[2] = 1; else stAys[2] = 1; printf("[fake] %5lu ms A -> ready %lu sure %lu\n", el, stReady[2], stAys[2]); }
            prev = bt; prevLy = ly; prevLx = lx;
            g_mapAfterReady = afterReady;
        }
        if (botsMode && lobby && g_p2idx) {        // the fake lobby reacts to the bot's pad
            static WORD prev = 0; WORD b = g_vpad[0].buttons;
            static const int ids[8] = { 0, 1, 2, 3, 4, 6, 9, 12 };
            DWORD el = GetTickCount() - start;
            if ((b & kPadA) && !(prev & kPadA) && g_p2num[2] == 0) { g_p2num[2] = 7; g_p2idx[2] = 1; g_p2type[2] = 1; printf("[fake] P2 joined\n"); }
            else if ((b & (kPadUp | kPadDown)) && !(prev & (kPadUp | kPadDown)) && g_p2num[2]) {
                int i = (int)g_p2idx[2] + ((b & kPadUp) ? 1 : -1); if (i < 1) i = 7; if (i > 7) i = 1;
                g_p2idx[2] = i; g_p2type[2] = ids[i]; printf("[fake] %5lu ms P2 %s -> index %d char %d\n", el, (b & kPadUp) ? "up" : "down", i, ids[i]);
            } else if ((b & kPadA) && !(prev & kPadA)) printf("[fake] %5lu ms P2 pressed A (lock in) on char %lu\n", el, g_p2type[2]);
            prev = b;
            if (el > 3000 && el < 3100) g_BotConfig.slot[0].character = 27;   // Paint Junior-ish (id 31): not offered
            if (el > 3200 && el < 3300) g_BotConfig.slot[0].character = 8;    // id 9: offered at index 6
            g_p1sel[2] = el > 8000;
        }
        if (botsMode && GetTickCount() - start > 10500) g_BotConfig.slot[0].enabled = false;
        double ms = (b.QuadPart - a.QuadPart) * 1000.0 / q.QuadPart;
        total += ms; if (ms > maxMs) maxMs = ms; ++frames;
        Sleep(16);
    }
    GameSnapshot s;
    bool have = GameStateGet(s);
    printf("frames %d avg %.3f ms max %.3f ms | snapshot %d inLevel %d inLobby %d level %d\n", frames, total / frames, maxMs, have, s.inLevel, s.inLobby, s.level);
    if (pauseTest) printf("PAUSE frames with bot input: running %d/%d | engine paused %d/%d | port paused %d/%d | resumed %d/%d | state unreadable %d/%d\n",
        phaseActive[0], phaseFrames[0], phaseActive[1], phaseFrames[1], phaseActive[2], phaseFrames[2], phaseActive[3], phaseFrames[3], phaseActive[4], phaseFrames[4]);
    if (mapMode) {
        int st[4]; for (int i = 0; i < 4; ++i) st[i] = stOld[i] + (int)stNew[i][2];
        bool ok = stReady[2] && stPts[2] == 0 && st[0] == 4 && st[1] == 3 && st[2] == 3 && st[3] == 3 && g_mapAfterReady == 0;
        printf("map: stat screen ready %lu, points left %lu, stats %d/%d/%d/%d (expect 4/3/3/3), presses after ready %d\nV061 MAP %s\n",
               stReady[2], stPts[2], st[0], st[1], st[2], st[3], g_mapAfterReady, ok ? "PASS" : "FAIL");
        LogFlush(); return 0;
    }
    printf("rack present %d n %d\n", s.rack.present, s.rack.n);
    printf("doors %d:", s.doorCount); for (int i = 0; i < s.doorCount; ++i) printf(" kind %d #%d open %d (%.0f,%.0f w %.0f h %.0f)", s.doors[i].kind, s.doors[i].num, s.doors[i].open, s.doors[i].x, s.doors[i].y, s.doors[i].w, s.doors[i].h);
    printf(" | portals active %d spawn portal %d start known %d entry seq %d\n", s.portalsActive, s.spawnPortal, s.startKnown, s.entrySeq);
    if (!lobby) {
        printf("players: P1 present %d x %.0f port %d char %d | P2 present %d x %.0f port %d | P3 present %d | stores %d (item %d gold %d) portsFromHud %d\n", s.players[0].present, s.players[0].x,
               s.players[0].port, s.players[0].charId, s.players[1].present, s.players[1].x, s.players[1].port, s.players[2].present, s.storeCount, s.stores[0].item, s.stores[0].gold, s.portsFromHud);
        { int k1 = 0, k3 = 0, k4 = 0, k5 = 0, hz = 0; for (int i = 0; i < s.breakableCount; ++i) { auto& t = s.breakables[i]; k1 += t.kind == 1; k3 += t.kind == 3; k4 += t.kind == 4; k5 += t.kind == 5;
              if (t.kind == 3 && t.hitW == 40 && t.zoneH == 60 && t.health == 300) ++hz; }
          printf("objects: boss chest %d (expect 1; the ordinary chest is kind 6 since v0.6.2) | vs_fight %d princess %d at %.0f,%.0f (VSTEST expects 1 1 1700,290)\n", k5, s.vsFight, s.princessKnown, s.princessX, s.princessY);
          bool vsOk = getenv("VSTEST") ? (s.vsFight && s.princessKnown && s.princessX == 1700 && s.princessY == 290) : (!s.vsFight && !s.princessKnown);
          printf("V061 STATE %s\n", k5 == 1 && vsOk ? "PASS" : "FAIL");
          printf("objects: props %d (expect 16) gates %d (expect 5; padlocked one skipped; hit box ok %d) dummies %d (expect 1) | edges %d %.0f..%.0f (expect 1040..1808) | table segs %d (expect 2) | P2 burried %d P1 gold %d item %d pots %d\n",
                 k1, k3, hz, k4, s.edgesKnown, s.edgeL, s.edgeR, s.segCount, s.players[1].buried, s.players[0].gold, s.players[0].equipped, s.players[0].potions);
          bool ok = k1 == 16 && k3 == 5 && hz == 5 && k4 == 1 && s.edgesKnown && s.edgeL == 1040 && s.edgeR == 1808 && s.segCount == 2 && s.players[1].buried && s.players[0].gold == 31;
          printf("V060 STATE %s\n", ok ? "PASS" : "FAIL"); }
        { int k6 = 0; for (int i = 0; i < s.breakableCount; ++i) k6 += s.breakables[i].kind == 6;
          const GsPlayer& p2 = s.players[1]; int freeM = 0, rid = 0; for (int i = 0; i < s.mountCount; ++i) { freeM += !s.mounts[i].ridden; rid += s.mounts[i].ridden && s.mounts[i].ptr == p2.horsePtr; }
          printf("v0.6.2: small chests %d (expect 1) | mounts %d (expect 2) free %d ridden-by-P2 %d P2 horse type %d h %.0f | orbs %d (expect 2) | P1 pet %d magic %d punch %d dashing %d | autoRun %d logs %d%d%d log1 hz %d (%.0f,%.0f %.0fx%.0f) log2 gap %d %.0f..%.0f troll %d %.0f\n",
                 k6, s.mountCount, freeM, rid, p2.horseType, p2.horseH, s.animalCount, s.players[0].hasPet, s.players[0].magicPow, s.players[0].punchPow, s.players[0].dashing,
                 s.autoRun, s.logs[0].present, s.logs[1].present, s.logs[2].present, s.logs[0].hz, s.logs[0].hzX, s.logs[0].hzY, s.logs[0].hzW, s.logs[0].hzH, s.logs[1].gap, s.logs[1].topY, s.logs[1].bottomY, s.monsterKnown, s.monsterX);
          bool deer = getenv("DEER") != nullptr;
          bool ok = k6 == 1 && s.mountCount == 2 && freeM == 1 && rid == 1 && p2.horseType == 2 && p2.horseH == 44 && s.animalCount == 2 && s.players[0].magicPow == 9 && s.players[0].punchPow == 7 && s.players[0].dashing
                    && (!deer || (s.autoRun && s.logs[0].present && s.logs[1].present && !s.logs[2].present && s.logs[0].hz && s.logs[0].hzW == 40 && s.logs[1].gap && s.logs[1].topY == 30 && s.logs[1].bottomY == 70 && s.monsterKnown && s.monsterX == 900));
          printf("V062 STATE %s\n", ok ? "PASS" : "FAIL"); }
        printf("grass %d (expect 4) on screen %d | ", s.grassCount, s.grassOnScreen); printf("enemies %d (expect 10) onscreen %d | breakables %d (expect 28: 24 objects (v0.6.2: + the small chest) + 4 grass) | pickups %d (expect 10) weapon0 %d\n",
               s.enemyCount, s.enemiesOnScreen, s.breakableCount, s.pickupCount, s.pickups[0].weaponType);
    } else {
        for (int n = 0; n < 4; ++n)
            printf("lobby P%d read %d active %d local %d port %d char %d idx %d/%d chars %d,%d,%d selected %d\n", n + 1, s.lobby[n].lobbyPlayerRead,
                   s.lobby[n].active, s.lobby[n].local, s.lobby[n].localPort, s.lobby[n].playerType, s.lobby[n].charIndex,
                   s.lobby[n].numChars, s.lobby[n].chars[1], s.lobby[n].chars[5], s.lobby[n].chars[7], s.lobby[n].selected);
    }
    LogFlush();
    return 0;
}
static DWORD g_t0 = GetTickCount();
namespace castlebots {
long GameHumanAPresses() { return GetTickCount() - g_t0 > (getenv("HUMANA") ? 5000 : 9000) ? 1 : 0; }
void VPadSetConnected(int, bool) {}
void VPadSetState(int slot, const VPadState& s) { if (slot >= 0 && slot < 3) g_vpad[slot] = s; }
int VPadIndexForSlot(int slot) { return slot + 1; }
int VPadSlotForIndex(int i) { return i - 1; }
bool XInputRealState(int i, VPadState& o) { if (i != 0) return false; o = VPadState(); if ((GetTickCount() / 700) % 2) { o.buttons = kPadX; o.lx = 20000; } return true; }
bool GamePadSampled(int pad, unsigned short& b, unsigned char& st, bool& conn, bool& bot, bool& kb) {
    b = 0; st = 0; conn = pad <= 1; bot = pad == 1; kb = false; if (pad == 0 && (GetTickCount() / 700) % 2) b = 0x4000; return true; }
int GamePadForXInputIndex(int i) { return i; } }
