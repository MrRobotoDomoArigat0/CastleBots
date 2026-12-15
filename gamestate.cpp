// Read-only bridge into castle.exe's ActionScript objects.
//
// Layout (castle.exe Update 3.3 2026, verified statically against the unpacked image):
//   Script object:  +0x00 vtable, +0x04 property table {u32 count; Entry* entries}, +0x18 type, +0x1c u16 refs
//                   Entry = {u16 nameId; u16 pad; Cell* cell}, sorted by nameId (Object::GetMember 0x51db60,
//                   lookup 0x5156d0). Cell = {Object* obj; u32 type; u32 payload}; type 1 = object (real type
//                   at obj+0x18), 2 bool, 4 int, 8 string id, 0x10 float, 0x80000000 undefined.
//   MovieClip:      GetMember 0x51cf40: builtin props (vtable[24]), then the property table, then children
//                   (first child +0xc8, next sibling +0xbc, instance name id u16 +0xb2), then table +0x134.
//   Array (0x80):   +0x20 Value* elems (16 bytes: obj, type, ?, payload), +0x24 u16 count.
//   VM context:     +0x58 root clip, +0x2f2c names table {+0x14 u32 count, +0x1c char** strings}.
//   MovieClip::CallMethod (vtable[5], 0x51b2e0, thiscall(clip, ctx, name, ...)) runs every script call.
//   Its detour only records which VM contexts are active (there are several Flash players); the reading
//   itself runs from EndScene on the same thread, spread over frames with a hard per-frame time budget.
// Script names (MAIN.swf): _root.loader.game.game["p1".."p4"] players, ["e"+i] (1..total_enemies) enemies,
//   ["object_pt"+i] (1..total_objects) objects on screen; _root.pickupArrayOb["pickup"+i] (1..total_pickups);
//   _root.game_x / scaled_screen_width camera (f_OnScreen: 0 < x + game_x < scaled_screen_width);
//   LOBBY.swf: _root.loader.selectscreen["portrait"+n] (player_type, selected, can_select, num_chars),
//   _root.loader.lobby_player[n-1] (active, is_local, local_port, selected).
#include <windows.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "gamestate.h"
#include "weapons_table.h"
#include "rtti.h"
#include "mhutil.h"
#include "botconfig.h"
#include "log.h"
#include "gamediag.h"

namespace castlebots {

// ---------------------------------------------------------------- timing / budget
static LARGE_INTEGER g_qpf;
static LARGE_INTEGER g_frameT0;
static const double kFrameBudgetMs = 0.5;     // per frame, all state work together
enum Sec { kSecIndex, kSecChildren, kSecCore, kSecEnemies, kSecObjects, kSecPickups, kSecLobby, kSecGetter, kSecCount };
static const char* kSecNames[kSecCount] = { "names", "children", "players", "enemies", "objects", "pickups", "lobby+hud", "getters" };
static double g_secMs[kSecCount];
static double g_secWin[kSecCount];      // same, for the circuit-breaker window
static LONGLONG Qpc() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static double QpcMs(LONGLONG d) { return (double)d * 1000.0 / (double)g_qpf.QuadPart; }
static double FrameMs() { return QpcMs(Qpc() - g_frameT0.QuadPart); }
static bool OverBudget() { return FrameMs() > kFrameBudgetMs; }
struct SecTimer {
    int sec; LONGLONG t0;
    explicit SecTimer(int s) : sec(s), t0(Qpc()) {}
    ~SecTimer() { double d = QpcMs(Qpc() - t0); g_secMs[sec] += d; g_secWin[sec] += d; }
};

// ---------------------------------------------------------------- safe memory access
// v0.4.0-0.4.3 checked every pointer with VirtualQuery. On the user's PC a single VirtualQuery costs
// 1-5 ms (the game reserves huge regions and RegionSize makes the kernel walk their page tables), so
// a handful per frame was the whole stutter. Now reads are plain copies guarded by a vectored
// exception handler: an access violation inside cb_safecopy returns 0 instead of crashing. No
// system call on the normal path.
extern "C" {
void* volatile g_scEsp = nullptr;
volatile LONG g_scFaults = 0;
int cb_safecopy(void* dst, const void* src, unsigned n);
void cb_sc_start(); void cb_sc_end(); void cb_sc_fail();
}
__asm__(
    ".text\n"
    ".globl _cb_safecopy\n"
    "_cb_safecopy:\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    movl 12(%esp), %edi\n"
    "    movl 16(%esp), %esi\n"
    "    movl 20(%esp), %ecx\n"
    "    movl %esp, _g_scEsp\n"
    ".globl _cb_sc_start\n"
    "_cb_sc_start:\n"
    "    cld\n"
    "    rep movsb\n"
    ".globl _cb_sc_end\n"
    "_cb_sc_end:\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    movl $1, %eax\n"
    "    ret\n"
    ".globl _cb_sc_fail\n"
    "_cb_sc_fail:\n"
    "    movl _g_scEsp, %esp\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
);
static LONG CALLBACK SafeCopyVeh(PEXCEPTION_POINTERS ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR && code != STATUS_GUARD_PAGE_VIOLATION)
        return EXCEPTION_CONTINUE_SEARCH;
    DWORD eip = ep->ContextRecord->Eip;
    if (eip < (DWORD)(uintptr_t)&cb_sc_start || eip > (DWORD)(uintptr_t)&cb_sc_end) return EXCEPTION_CONTINUE_SEARCH;
    InterlockedIncrement(&g_scFaults);
    ep->ContextRecord->Eip = (DWORD)(uintptr_t)&cb_sc_fail;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static void SafeCopyInstall() {
    static bool done = false;
    if (done) return;
    done = true;
    AddVectoredExceptionHandler(1, SafeCopyVeh);
}
static DWORD g_vqCalls = 0;          // (kept for the perf line: now counts guarded-read faults)
static void RegionsReset() {}
static bool Copy(void* dst, const void* src, size_t n) {
    if ((uintptr_t)src < 0x10000 || (uintptr_t)src + n < (uintptr_t)src) return false;
    if (!cb_safecopy(dst, src, (unsigned)n)) { ++g_vqCalls; return false; }
    return true;
}
// Every page of [p, p+n) readable (probes one byte per page).
static bool Readable(const void* p, size_t n) {
    const BYTE* a = (const BYTE*)p;
    if ((uintptr_t)a < 0x10000 || !n || (uintptr_t)a + n < (uintptr_t)a) return false;
    BYTE b;
    if (!Copy(&b, a, 1)) return false;
    for (uintptr_t pg = ((uintptr_t)a & ~0xfffu) + 0x1000; pg < (uintptr_t)a + n; pg += 0x1000)
        if (!Copy(&b, (const void*)pg, 1)) return false;
    return Copy(&b, a + n - 1, 1);
}
template <class T> static bool Rd(const void* p, T& out) { return Copy(&out, p, sizeof(T)); }

// ---------------------------------------------------------------- values
enum : DWORD { kTUndef = 0x80000000, kTObj = 1, kTBool = 2, kTInt = 4, kTStr = 8, kTFloat = 0x10,
               kTScene = 0x40, kTArray = 0x80, kTClip = 0x400 };
struct AsVal { DWORD type = kTUndef; DWORD bits = 0; BYTE* obj = nullptr; };

static DWORD ObjType(BYTE* o) { DWORD t = 0; return Rd(o + 0x18, t) ? t : 0; }
static bool IsClip(BYTE* o) { DWORD t = ObjType(o); return t == kTClip || t == kTScene; }

static bool CellToVal(BYTE* cell, AsVal& v) {
    DWORD c[3];
    if (!Rd(cell, c)) return false;
    v.type = c[1]; v.bits = c[2]; v.obj = nullptr;
    if (v.type == kTObj) {
        v.obj = (BYTE*)(uintptr_t)c[0];
        v.type = v.obj ? ObjType(v.obj) : kTUndef;
    }
    return true;
}

// Sorted {u16 id; ptr} table (property table at +4, instance table at +0x134): binary search.
static BYTE* TableFind(BYTE* tbl, WORD id) {
    DWORD hdr[2];
    if (!Rd(tbl, hdr)) return nullptr;
    DWORD cnt = hdr[0]; BYTE* arr = (BYTE*)(uintptr_t)hdr[1];
    if (!cnt || cnt > 200000 || !Readable(arr, cnt * 8)) return nullptr;
    int lo = 0, hi = (int)cnt - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        WORD n = *(WORD*)(arr + mid * 8);
        if (n == id) return *(BYTE**)(arr + mid * 8 + 4);
        if (n < id) lo = mid + 1; else hi = mid - 1;
    }
    return nullptr;
}

// Children of a clip, hashed by instance name. Built once per frame per clip (a single list walk),
// so looking up hundreds of "e17"/"object_pt9" names costs one walk instead of one walk each.
struct ChildMap { BYTE* clip; DWORD frame; int count; WORD ids[2048]; BYTE* ptrs[2048]; };
static ChildMap g_childMaps[4];
static int g_childMapNext = 0;
static DWORD g_frameNo = 0;
static ChildMap* GetChildMap(BYTE* clip) {
    for (auto& m : g_childMaps) if (m.clip == clip && m.frame == g_frameNo) return &m;
    SecTimer st(kSecChildren);
    ChildMap& m = g_childMaps[g_childMapNext]; g_childMapNext = (g_childMapNext + 1) & 3;
    m.clip = clip; m.frame = g_frameNo; m.count = 0;
    memset(m.ids, 0, sizeof(m.ids));
    BYTE* c = nullptr;
    if (!Rd(clip + 0xc8, c)) return &m;
    for (int guard = 0; c && guard < 8192 && m.count < 1500; ++guard) {
        WORD n = 0;
        if (!Rd(c + 0xb2, n)) break;
        if (n) {
            DWORD h = (n * 2654435761u) >> 21;   // 11 bits
            while (m.ids[h] && m.ids[h] != n) h = (h + 1) & 2047;
            if (!m.ids[h]) { m.ids[h] = n; m.ptrs[h] = c; ++m.count; }   // first one wins, like the game
        }
        if (!Rd(c + 0xbc, c)) break;
    }
    return &m;
}

static bool Member(BYTE* o, WORD id, AsVal& v) {
    if (!o || !id) return false;
    if (BYTE* cell = TableFind(o + 4, id)) return CellToVal(cell, v);
    if (!IsClip(o)) return false;
    // Short child lists: walk them. Long ones (the level's game clip): use the per-frame hash.
    BYTE* c = nullptr;
    bool longList = false;
    if (Rd(o + 0xc8, c)) {
        int k = 0;
        for (; c && k < 64; ++k) {
            WORD n = 0;
            if (!Rd(c + 0xb2, n)) { c = nullptr; break; }
            if (n == id) { v.obj = c; v.type = ObjType(c); v.bits = 0; return true; }
            if (!Rd(c + 0xbc, c)) { c = nullptr; break; }
        }
        longList = c != nullptr;
    }
    if (longList) {
        ChildMap* m = GetChildMap(o);
        for (DWORD h = (id * 2654435761u) >> 21; m->ids[h]; h = (h + 1) & 2047)
            if (m->ids[h] == id) { v.obj = m->ptrs[h]; v.type = ObjType(v.obj); v.bits = 0; return true; }
    }
    if (BYTE* obj = TableFind(o + 0x134, id)) { v.obj = obj; v.type = ObjType(obj); v.bits = 0; return true; }
    return false;
}

static float Num(const AsVal& v, float dflt = 0) {
    switch (v.type) {
    case kTInt:   return (float)(int)v.bits;
    case kTFloat: { float f; memcpy(&f, &v.bits, 4); return f; }
    case kTBool:  return (v.bits & 0xff) ? 1.f : 0.f;
    default:      return dflt;
    }
}
static bool Truthy(const AsVal& v) {
    switch (v.type) {
    case kTUndef: return false;
    case kTBool:  return (v.bits & 0xff) != 0;
    case kTInt:   return v.bits != 0;
    case kTFloat: { float f; memcpy(&f, &v.bits, 4); return f != 0; }
    default:      return v.obj != nullptr || v.type == kTStr;
    }
}
static bool ArrayAt(BYTE* arr, int i, AsVal& v) {
    if (ObjType(arr) != kTArray) return false;
    WORD cnt = 0; BYTE* elems = nullptr;
    if (!Rd(arr + 0x24, cnt) || !Rd(arr + 0x20, elems) || i < 0 || i >= cnt) return false;
    DWORD e[4];
    if (!Rd(elems + i * 16, e)) return false;
    v.type = e[1]; v.bits = e[3]; v.obj = nullptr;
    if (v.type & (kTObj | kTScene | kTArray | kTClip | 0x200 | 0x4000 | 0x8000 | 0x10000 | 0x40000)) {
        v.obj = (BYTE*)(uintptr_t)e[0];
        if (!v.obj) v.type = kTUndef;
    }
    return true;
}

// ---------------------------------------------------------------- names
// Index of the active context's interned names, built incrementally under the frame budget.
enum { kIdxSize = 1 << 17 };
static BYTE*  g_namesTable = nullptr;
static DWORD  g_sigIds[5] = {}, g_sigHash[5] = {}; static bool g_sigOk = false;   // v0.7.2e names signature
static WORD*  g_idx = nullptr;
static DWORD* g_idxHash = nullptr;          // full hash per slot (skips strcmp on mismatches)           // open addressing: name id per slot (0 = empty)
static char** g_idxStrs = nullptr;
static DWORD  g_idxDone = 0;             // ids [1, g_idxDone) are indexed
static DWORD  g_idxTarget = 0;           // table count when we last looked
static DWORD Fnv(const char* s) { DWORD h = 2166136261u; while (*s) { h ^= (BYTE)*s++; h *= 16777619u; } return h; }

static bool SafeStr(const char* p, size_t maxLen) {   // readable and NUL-terminated within maxLen
    char buf[256];
    if (maxLen > sizeof(buf)) maxLen = sizeof(buf);
    size_t off = 0;
    while (off < maxLen) {
        uintptr_t cur = (uintptr_t)p + off;
        size_t chunk = 0x1000 - (cur & 0xfff);
        if (chunk > maxLen - off) chunk = maxLen - off;
        if (!Copy(buf, (const void*)cur, chunk)) return false;
        if (memchr(buf, 0, chunk)) return true;
        off += chunk;
    }
    return false;
}

struct NameCache { const char* s; WORD id; DWORD triedAt; };
static NameCache g_names[1024];

static void NamesSelect(BYTE* T) {          // switch the index to another names table
    if (T == g_namesTable) return;
    g_namesTable = T;
    memset(g_names, 0, sizeof(g_names));
    if (g_idx) memset(g_idx, 0, kIdxSize * sizeof(WORD));
    if (g_idxHash) memset(g_idxHash, 0, kIdxSize * sizeof(DWORD));
    g_idxStrs = nullptr; g_idxDone = 0; g_idxTarget = 0; g_sigOk = false;
}

// Index more names (until the table is covered or the time cap is hit). True when complete.
// The table can hold many duplicate/empty strings: duplicates are skipped by comparing the stored
// full hash first (v0.4.2 chained every duplicate onto one probe run: quadratic, ~10 ms/frame).
static const double kIndexStepMs = 0.5;
static bool NamesIndexStep() {
    SecTimer st(kSecIndex);
    BYTE* T = g_namesTable;
    DWORD count = 0; char** strs = nullptr;
    if (!T || !Rd(T + 0x14, count) || !Rd(T + 0x1c, strs) || count == 0 || count > 65535) return false;
    if (!Readable(strs, count * sizeof(char*))) return false;
    if (!g_idx) g_idx = (WORD*)VirtualAlloc(nullptr, kIdxSize * sizeof(WORD), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_idxHash) g_idxHash = (DWORD*)VirtualAlloc(nullptr, kIdxSize * sizeof(DWORD), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_idx || !g_idxHash) return false;
    if (count < g_idxDone) { memset(g_idx, 0, kIdxSize * sizeof(WORD)); g_idxDone = 0; memset(g_names, 0, sizeof(g_names)); }
    g_idxStrs = strs; g_idxTarget = count;   // the array can move when it grows; ids stay the same
    LONGLONG t0 = Qpc();
    DWORD i = g_idxDone ? g_idxDone : 1;
    for (; i < count; ++i) {
        if ((i & 15) == 0 && (QpcMs(Qpc() - t0) > kIndexStepMs || OverBudget())) break;
        const char* p = strs[i];
        if (!p || !SafeStr(p, 256) || !*p) continue;
        DWORD full = Fnv(p), h = full & (kIdxSize - 1);
        bool dup = false;
        for (int probe = 0; g_idx[h]; h = (h + 1) & (kIdxSize - 1)) {
            if (g_idxHash[h] == full) {
                const char* q = strs[g_idx[h]];
                if (q && strcmp(q, p) == 0) { dup = true; break; }   // keep the first (lowest) id
            }
            if (++probe > 4096) { dup = true; break; }               // pathological: give up on this one
        }
        if (dup) continue;
        g_idx[h] = (WORD)i; g_idxHash[h] = full;
    }
    g_idxDone = i;
    return g_idxDone >= count;
}
static bool NamesComplete() { return g_idxStrs && g_idxDone >= g_idxTarget && g_idxTarget; }

// v0.7.2e: a signature of the indexed names (a few ids and their text), taken when the index completes. If the game movie is reloaded
// (quit to the title and start again) its names table can come back at the SAME address with other contents; the pointer check in
// NamesSelect can't see that, and every name id from the old index would then silently resolve to nothing or to the wrong member
// ("no character select data" until the next game start). Compare the signature each tick and re-index when it no longer matches.
static void NamesForget() {
    g_namesTable = nullptr; memset(g_names, 0, sizeof(g_names));
    if (g_idx) memset(g_idx, 0, kIdxSize * sizeof(WORD));
    if (g_idxHash) memset(g_idxHash, 0, kIdxSize * sizeof(DWORD));
    g_idxStrs = nullptr; g_idxDone = 0; g_idxTarget = 0; g_sigOk = false;
}
static DWORD SigHashOf(BYTE* T, DWORD id) {
    DWORD count = 0; char** strs = nullptr;
    if (!Rd(T + 0x14, count) || !Rd(T + 0x1c, strs) || id >= count || !Readable(strs, (id + 1) * sizeof(char*))) return 0;
    const char* p = strs[id];
    return (p && SafeStr(p, 256) && *p) ? Fnv(p) : 0;
}
static bool NamesSigCheck() {      // true = still the same names (or nothing to compare yet)
    if (!g_namesTable || !NamesComplete()) return true;
    if (!g_sigOk) {
        DWORD d = g_idxDone; if (d < 8) return true;
        g_sigIds[0] = 1; g_sigIds[1] = 2; g_sigIds[2] = 3; g_sigIds[3] = d / 2; g_sigIds[4] = d - 1;
        for (int k = 0; k < 5; ++k) g_sigHash[k] = SigHashOf(g_namesTable, g_sigIds[k]);
        g_sigOk = true; return true;
    }
    for (int k = 0; k < 5; ++k) if (SigHashOf(g_namesTable, g_sigIds[k]) != g_sigHash[k]) return false;
    return true;
}

static WORD LookupName(const char* s) {
    if (!g_idx || !g_idxStrs) return 0;
    DWORD full = Fnv(s);
    for (DWORD h = full & (kIdxSize - 1); g_idx[h]; h = (h + 1) & (kIdxSize - 1)) {
        if (g_idxHash[h] != full) continue;
        WORD id = g_idx[h];
        const char* p = g_idxStrs[id];
        if (p && SafeStr(p, 256) && strcmp(p, s) == 0) return id;
    }
    return 0;
}

// Name ids cached by string pointer (literals or Indexed() entries, both persistent). A name the VM
// hasn't interned yet is retried at most once a second, after indexing any newly interned names.
static WORD Name(const char* s) {
    DWORD h = ((DWORD)(uintptr_t)s >> 2) & 1023;
    for (int k = 0; k < 1024; ++k, h = (h + 1) & 1023) {
        NameCache& c = g_names[h];
        if (c.s == s && c.id) return c.id;
        if (c.s == s || !c.s) {
            DWORD now = GetTickCount();
            if (c.s == s && now - c.triedAt < 1000) return 0;
            DWORD count = 0;
            if (Rd(g_namesTable + 0x14, count) && count > g_idxDone && !OverBudget()) NamesIndexStep();
            c.s = s; c.triedAt = now; c.id = LookupName(s);
            return c.id;
        }
    }
    return 0;
}

// "p1", "e17", ...: fixed tables built once, so each name has one persistent pointer.
static const char* Indexed(const char* prefix, int i) {
    struct Tab { const char* prefix; int max; char (*names)[16]; };
    static char tp[5][16], te[201][16], to[301][16], tk[201][16], tpo[5][16], tov[5][16], th[5][16], tst[kGsMaxStores + 1][16], tg[201][16], tw[87][16], tdo[9][16], tpt[9][16], tsx[17][16], tps[9][16], tob[301][16], tho[7][16], tm2[7][16], tm3[7][16], tm4[7][16], tan[33][16], tfx[221][16], tbe[4][16];
    static Tab tabs[] = { {"p", 4, tp}, {"e", 200, te}, {"object_pt", 300, to}, {"pickup", 200, tk},
                          {"portrait", 4, tpo}, {"overlay", 4, tov}, {"hud", 4, th}, {"store", kGsMaxStores, tst}, {"g", 200, tg}, {"w", 86, tw}, {"door", 8, tdo}, {"portal", 8, tpt}, {"s", 16, tsx}, {"p1_start", 8, tps}, {"object", 300, tob},
                          {"horse", 6, tho}, {"mount2", 6, tm2}, {"mount3", 6, tm3}, {"mount4", 6, tm4}, {"animal", 32, tan}, {"fx", 220, tfx}, {"bullseye", 3, tbe} };   // v0.6.2
    static bool built = false;
    if (!built) {
        for (auto& t : tabs) for (int k = 0; k <= t.max; ++k) wsprintfA(t.names[k], "%s%d", t.prefix, k);
        built = true;
    }
    for (auto& t : tabs) if (strcmp(t.prefix, prefix) == 0) return (i >= 0 && i <= t.max) ? t.names[i] : "";
    return "";
}

static bool Get(BYTE* o, const char* name, AsVal& v) { WORD id = Name(name); return id && Member(o, id, v); }
static BYTE* GetObj(BYTE* o, const char* name) { AsVal v; return (Get(o, name, v) && v.obj) ? v.obj : nullptr; }
static float GetNum(BYTE* o, const char* name, float d = 0) { AsVal v; return Get(o, name, v) ? Num(v, d) : d; }
static bool GetBool(BYTE* o, const char* name) { AsVal v; return Get(o, name, v) && Truthy(v); }
// Raw property cell (pointer word + type word) for identity checks (function objects such as punch_function).
static bool RawCell(BYTE* o, const char* name, DWORD& ptr, DWORD& type) {
    WORD id = Name(name); if (!o || !id) return false;
    BYTE* cell = TableFind(o + 4, id); DWORD c[3];
    if (!cell || !Rd(cell, c)) return false;
    ptr = c[0] ? c[0] : (c[1] & (kTInt | kTFloat | kTBool | kTStr)) ? 0 : c[2]; type = c[1]; return ptr != 0;
}
// One-time diagnostics for a root lookup that fails live (function ids, a_BSP): what the cell looks like.
static void LogCell(BYTE* o, const char* name) {
    WORD id = Name(name);
    BYTE* cell = (o && id) ? TableFind(o + 4, id) : nullptr; DWORD c[3] = {};
    if (cell) Rd(cell, c);
    LogDiag("state: lookup '%s': name id %u, %s (words %08lx %08lx %08lx)", name, (unsigned)id, !id ? "name not in the table" : !cell ? "not a property of _root" : "found",
        (unsigned long)c[0], (unsigned long)c[1], (unsigned long)c[2]);
}
// v0.7.3-test3: MAIN f_SetGenerator(zone, health_max): health = health_max * active_players, has_shadow = false,
// weight = 2, uniquehit = true, closed = true (no n_health, never locked). Only placed in the LEVEL53 / 55 / 56 boss
// rooms (DefineSprite frame 10: f_AddObject + f_SetGenerator).
bool GsGeneratorSignature(int level, float hp, float hmax, bool hasShadow, float weight, bool uniquehit, bool closed, float nhMax, bool locked) {
    if (level != 53 && level != 55 && level != 56) return false;
    // health can be NaN when a room never set the clip's health_max (undefined * active_players): still a crystal
    bool hpOk = hp > 0 || hp != hp, maxOk = hmax > 0 || hmax != hmax;
    return hpOk && maxOk && !hasShadow && weight == 2 && uniquehit && closed && !(nhMax > 0) && !locked;
}
static bool SameFn(BYTE* o, const char* prop, DWORD fnPtr) { DWORD p = 0, t = 0; return fnPtr && RawCell(o, prop, p, t) && p == fnPtr; }
static DWORD RootFn(BYTE* root, const char* name) { DWORD p = 0, t = 0; return RawCell(root, name, p, t) ? p : 0; }
static int ArrayInt(BYTE* o, const char* name, int i, int dflt) {   // o[name][i] as a number, dflt if missing
    BYTE* arr = GetObj(o, name); AsVal v;
    if (!arr || !ArrayAt(arr, i, v)) return dflt;
    if (v.type == kTUndef) return 0;
    return (int)Num(v, 0);
}

// Builtin clip property (vtable[24], thiscall(id, Value* out) -> bool): 0x4c _x .. 0x4e _xscale,
// 0x50 _currentframe, 0x53 _visible (ids confirmed from the exe's name registration code).
typedef bool (__thiscall *PFN_GetProp)(void* self, DWORD id, void* out);
// Calls into the game's own code, so it's timed: if single calls ever take > 1 ms (twice), builtin
// properties are switched off for the session rather than risk stutter.
static bool g_clipPropOff = false;
static int g_clipPropStrikes = 0;
static DWORD g_clipPropCalls = 0;
static double g_clipPropMax = 0;
static float ClipProp(BYTE* clip, DWORD id, float d = 0) {
    if (g_clipPropOff) return d;
    SecTimer st(kSecGetter);
    if (!IsClip(clip)) return d;
    struct T { LONGLONG t0 = Qpc(); ~T() {
        double ms = QpcMs(Qpc() - t0); ++g_clipPropCalls; if (ms > g_clipPropMax) g_clipPropMax = ms;
        if (ms > 1.0 && ++g_clipPropStrikes >= 2 && !g_clipPropOff) {
            g_clipPropOff = true; Log("state: builtin clip properties took %.2f ms per call; switched off (no _visible/_xscale/_currentframe)", ms); }
    } } timer;
    void** vt = nullptr;
    if (!Rd(clip, vt) || !Readable(vt + 24, 4)) return d;
    PFN_GetProp fn = (PFN_GetProp)vt[24];
    if (!InGameCode((void*)fn)) return d;
    DWORD out[4] = { 0, kTUndef, 0, 0 };
    if (!fn(clip, id, out)) return d;
    AsVal v; v.type = out[1]; v.bits = out[3];
    return Num(v, d);
}

// ---------------------------------------------------------------- snapshot (resumable)
static CRITICAL_SECTION g_snapLock;
static GameSnapshot g_snap;
static bool g_haveSnap = false;
static bool g_fastState = false;   // v0.6.2: deer chase -> 33 ms snapshots
static DWORD g_lastLogAt = 0;
static BYTE* g_lastRoot = nullptr;

static void FillPlayer(BYTE* p, int num, GsPlayer& o) {
    o = GsPlayer();
    if (!p) return;
    o.present = GetBool(p, "spawned") || GetBool(p, "active") || GetBool(p, "alive");
    o.num = num;
    o.alive = GetBool(p, "alive");
    o.human = GetBool(p, "human");
    o.npc = GetBool(p, "npc");
    o.port = (int)GetNum(p, "port");
    o.charId = (int)GetNum(p, "p_type");
    o.x = GetNum(p, "x"); o.y = GetNum(p, "y"); o.bodyY = GetNum(p, "body_y");
    o.health = GetNum(p, "health"); o.healthMax = GetNum(p, "health_max");
    o.magic = GetNum(p, "magic_current"); o.magicMax = GetNum(p, "magic_max");
    o.level = (int)GetNum(p, "level");
    o.weapon = (int)GetNum(p, "weapon");
    o.weaponStrength = (int)GetNum(p, "weapon_strength");
    o.strength = (int)GetNum(p, "strength");
    o.jumping = GetBool(p, "jumping"); o.blocking = GetBool(p, "blocking");
    o.punching = GetBool(p, "punching"); o.magicMode = GetBool(p, "magicmode");
    o.ground = (int)GetNum(p, "n_groundtype");
    float xs = ClipProp(p, 0x4e /* _xscale */, 0);
    o.facing = xs > 0 ? 1 : (xs < 0 ? -1 : 0);
    o.buried = GetBool(p, "burried"); o.nohit = GetBool(p, "nohit");
    o.gold = (int)GetNum(p, "gold");
    o.equipped = (int)GetNum(p, "equippeditem");
    o.potions = (int)GetNum(p, "healthpots"); o.bombs = (int)GetNum(p, "bombs"); o.beefies = (int)GetNum(p, "beefies");
    o.airSpin = ArrayInt(p, "combo_unlocks", 1, -1);
    if (BYTE* hp = GetObj(p, "hud_pt")) {
        o.hudActive = GetBool(hp, "active"); o.bow = ArrayInt(hp, "item_unlocks", 1, 0) != 0;
        o.shovel = ArrayInt(hp, "item_unlocks", 2, 0) != 0;
        o.boomerang = ArrayInt(hp, "item_unlocks", 3, 0) != 0;   // v0.7.0 boomerang (equippeditem 3)
        o.horn = ArrayInt(hp, "item_unlocks", 6, 0) != 0;        // v0.7.0 horn (equippeditem 6)
        if (BYTE* au = GetObj(hp, "animal_unlocks")) {          // v0.6.2: which animal orbs this player may pick up
            o.animalUnlocksKnown = true;
            for (int t = 1; t < 32; ++t) { AsVal v; if (ArrayAt(au, t, v) && v.type != kTUndef && Truthy(v)) o.animalUnlocks |= 1u << t; }
        }
    }
    // v0.6.2: mount, pet, sprint, damage
    if (BYTE* h = GetObj(p, "horse")) { o.horsePtr = (DWORD)(uintptr_t)h; o.horseH = GetNum(h, "h", 0); o.horseType = (int)GetNum(h, "mount_type", 0); o.horseChase = GetBool(h, "chasejump"); }
    o.clipFrame = (int)ClipProp(p, 0x50, 0); o.batHead = o.clipFrame == 189;
    o.beefy = GetBool(p, "beefy");
    o.blobbed = (o.clipFrame == 187 || o.clipFrame == 188) && GetObj(p, "hostage") != nullptr;   // v0.6.4 cave slime
    o.ripping = o.beefy && !o.blobbed && GetObj(p, "hostage") != nullptr;   // door mash: f_PunchSet200 sets hostage
    if (BYTE* body = GetObj(p, "body")) o.bodyFrame = (int)ClipProp(body, 0x50, 0);
    o.digging = o.clipFrame == 118 || o.clipFrame == 119;   // "dig" / "dig2"
    o.digMash = o.clipFrame == 119 && o.bodyFrame >= 34 && o.bodyFrame < 39;  // B prompt, f_ShovelMash
    o.antlion = o.clipFrame == 163;   // "antlion": sand worm has the player
    o.flag = (int)GetNum(p, "flag", 0);   // v0.7.0 arena team
    o.arrowSpeed = GetNum(p, "arrow_speed_x", 0);   // v0.7.2
    o.grappling = GetObj(p, "grappler") != nullptr;
    o.boomOut = GetBool(p, "boomeranged");
    o.frozen = o.clipFrame == 84 || o.clipFrame == 85;   // v0.7.0 "freeze" / "freeze_beefy" (ice block): body frames 8..16 R,L,R,...
    if (BYTE* cap = GetObj(p, "captor")) {
        o.captor = true;
        o.captorX = GetNum(cap, "x"); o.captorY = GetNum(cap, "y");
        if (o.clipFrame == 163) o.antlion = true;
    }
    o.onCatapult = GetBool(p, "oncatapult"); o.catapulted = GetBool(p, "catapulted") || GetBool(p, "catapulted2");
    o.hasPet = GetObj(p, "pet") != nullptr;
    o.dashing = GetBool(p, "dashing");
    o.magicPow = (int)GetNum(p, "magic_pow", 0); o.punchPow = (int)GetNum(p, "punch_pow_low", 0);
}

static bool OnScreen(const GameSnapshot& s, float x) {
    float sx = x + s.gameX;
    return sx > 0 && sx < s.screenW;
}

enum JobPhase { kJobIdle, kJobCore, kJobEnemies, kJobObjects, kJobGrass, kJobPickups, kJobRack, kJobDoors, kJobRide, kJobBsp, kJobMenus, kJobPublish };
struct Job {
    int phase = kJobIdle;
    int next = 1;            // resume index for the list phases
    int core = 0;            // resume index inside the core phase
    int anyPlayer = 0;
    BYTE* lp = nullptr;
    int total = 0;
    BYTE* ctx = nullptr;
    GameSnapshot s;
    DWORD fnBarrel = 0, fnRoundTable = 0, fnChair = 0, fnDummy = 0, fnObjCheck = 0, fnGeneral = 0, fnTombstone = 0;   // _root function objects
    DWORD fnGenerator = 0;               // v0.7.0 _root.f_HitGenerator (purple crystals in LEVEL53/55/56 boss rooms)
    int dumpN = 0; char dump[24][120];   // objectN summary for the level-entry log
    BYTE* bossChest = nullptr;           // game.bosschest (giant chest after a boss)
    bool chestSeen = false;
};
// Walk a clip's display children (first at +0xc8, next at +0xbc) looking for one that has property `id`.
// Resumable: *cursor carries the next child between calls; returns the match or null (and *done when finished).
static BYTE* FindChildWithProp(BYTE* parent, WORD id, BYTE** cursor, int maxSteps, bool* done) {
    *done = false;
    BYTE* c = *cursor;
    if (!c && !Rd(parent + 0xc8, c)) { *done = true; return nullptr; }
    for (int k = 0; c && k < maxSteps; ++k) {
        if (TableFind(c + 4, id)) { *cursor = nullptr; *done = true; return c; }
        BYTE* nx = nullptr; if (!Rd(c + 0xbc, nx)) { c = nullptr; break; }
        c = nx;
    }
    *cursor = c;
    if (!c) *done = true;
    return nullptr;
}
static Job g_job;
static bool g_offered[kGsMaxChars];
static bool g_offeredKnown = false;
bool GameStateCharOffered(int id) { return !g_offeredKnown || (id >= 0 && id < kGsMaxChars && g_offered[id]); }
void GameStateTestSetOffered(const bool* o, bool known) { if (o) memcpy(g_offered, o, sizeof(g_offered)); else memset(g_offered, 0, sizeof(g_offered)); g_offeredKnown = known; GameRosterRefresh(); }
bool GameStateOfferedKnown() { return g_offeredKnown; }

struct Roots { BYTE* root; BYTE* loader; BYTE* game2; BYTE* sel; };
// Landing spots of enemy lobs (Parade conehead bombs: projectile_type 22 / gravity >= 1.5 with a shadow) and of
// boss cannonballs that carry a crosshair (LEVEL11 f_WarMachineShoot, LEVEL29 f_OrganCannonFire: fx.crosshair =
// the "bomb_crosshair" FX at the target). Slow gravity lobs with a shadow count too; fast arrows (|speed_x| >= 14) don't.
static void ScanLandings(const Roots& r, GameSnapshot& s) {
    int tot = (int)GetNum(r.root, "total_fx", 0); if (tot > 220) tot = 220;
    for (int i = 1; i <= tot && s.bombLandCount < 8; ++i) {
        BYTE* fx = GetObj(r.game2, Indexed("fx", i)); if (!fx) continue;
        if (BYTE* ow = GetObj(fx, "owner")) if (GetBool(ow, "human")) continue;
        auto& B = s.bombLands[s.bombLandCount];
        if (BYTE* ch = GetObj(fx, "crosshair")) {
            B.x = GetNum(ch, "x", ClipProp(ch, 0x4c, 0)); B.y = GetNum(ch, "y", ClipProp(ch, 0x4d, 0));
            ++s.bombLandCount; continue;
        }
        int pt = (int)GetNum(fx, "projectile_type", 0);
        float g = GetNum(fx, "gravity", 0), sx = GetNum(fx, "speed_x", 0);
        BYTE* sh = GetObj(fx, "shadow_pt");
        bool shOn = sh && GetBool(sh, "active");
        bool bomb = pt == 22 || (g >= 1.5f && shOn) || (s.bossFight && g >= 1.f && shOn && fabsf(sx) < 14);
        if (!bomb) continue;
        B.x = sh ? ClipProp(sh, 0x4c, GetNum(fx, "x", 0)) : GetNum(fx, "x", ClipProp(fx, 0x4c, 0));
        B.y = sh ? ClipProp(sh, 0x4d, GetNum(fx, "y", 0)) : GetNum(fx, "y", ClipProp(fx, 0x4d, 0));
        ++s.bombLandCount;
    }
}
// ---------------------------------------------------------------- v0.7.0 Back Off Barbarian
// Separate movie (LOBBY f_ExitLobby: QuitTo("backoffb.cok6")). _root.o_game: o_level (a_tiles, n_minX/n_minY/n_maxX/n_maxY,
// n_width, n_height; index = x-minX + (y-minY)*width), a_actors (16: b_isActive, b_isPlayer, b_isEnemy, n_portIndex,
// n_tileX/n_tileY; while moving n_tileX/Y is the DESTINATION tile and mc_prevTile the origin), a_playerInfos,
// mc_potion (extra life pickup, n_tileX/Y), b_isGameStarted, b_isGameOver.
// Tile: b_hasCollision, n_button (0..3), n_tileType (tile graphic frame; 7 = "lava").
static GameSnapshot g_bobPre;
static void ReadBob(BYTE* og, GameSnapshot& s) {
    DWORD tick = s.tick;
    s = GameSnapshot(); s.tick = tick;
    s.bob = true;
    s.bobStarted = GetBool(og, "b_isGameStarted");
    s.bobOver = GetBool(og, "b_isGameOver");
    BYTE* lv = GetObj(og, "o_level");
    BYTE* tiles = lv ? GetObj(lv, "a_tiles") : nullptr;
    if (lv && tiles) {
        s.bobMinX = (int)GetNum(lv, "n_minX"); s.bobMinY = (int)GetNum(lv, "n_minY");
        int mx = (int)GetNum(lv, "n_maxX"), my = (int)GetNum(lv, "n_maxY");
        s.bobW = mx - s.bobMinX; s.bobH = my - s.bobMinY;
        if (s.bobW < 0) s.bobW = 0; if (s.bobH < 0) s.bobH = 0;
        if (s.bobW > GameSnapshot::kBobMaxW) s.bobW = GameSnapshot::kBobMaxW; if (s.bobH > GameSnapshot::kBobMaxH) s.bobH = GameSnapshot::kBobMaxH;
        for (int y = 0; y < s.bobH; ++y) for (int x = 0; x < s.bobW; ++x) {
            int idx = x + y * s.bobW;
            AsVal v; BYTE* t = (ArrayAt(tiles, idx, v) && v.obj) ? v.obj : nullptr;
            if (!t) { s.bobBlocked[idx] = 1; s.bobButton[idx] = 0; s.bobLava[idx] = 0; continue; }
            int tt = (int)GetNum(t, "n_tileType", 0);
            s.bobBlocked[idx] = (GetBool(t, "b_hasCollision") || tt <= 1) ? 1 : 0;
            AsVal bv; s.bobButton[idx] = (Get(t, "n_button", bv) && bv.type != kTUndef) ? (unsigned char)((int)Num(bv, 0) & 3) : 0;
            s.bobLava[idx] = tt == 7 ? 1 : 0;
        }
    }
    BYTE* acts = GetObj(og, "a_actors");
    int na = (int)GetNum(og, "n_numActors", 0); if (na > 16) na = 16;
    s.bobActorCount = 0;
    for (int i = 0; acts && i < na && s.bobActorCount < 32; ++i) {
        AsVal v; BYTE* a = (ArrayAt(acts, i, v) && v.obj) ? v.obj : nullptr;
        if (!a || !GetBool(a, "b_isActive")) continue;
        auto& A = s.bobActors[s.bobActorCount++];
        A = GameSnapshot::BobActor{};
        A.used = true;
        A.player = GetBool(a, "b_isPlayer");
        A.enemy = GetBool(a, "b_isEnemy");
        A.port = A.player ? (int)GetNum(a, "n_portIndex", -1) : -1;
        A.tx = (int)GetNum(a, "n_tileX"); A.ty = (int)GetNum(a, "n_tileY");
        A.moving = GetBool(a, "b_isMoving");
        if (BYTE* pt = GetObj(a, "mc_prevTile")) { A.prev = true; A.ptx = (int)GetNum(pt, "n_tileX"); A.pty = (int)GetNum(pt, "n_tileY"); }
    }
    if (BYTE* po = GetObj(og, "mc_potion")) { s.bobPotion = true; s.bobPotionOk = true; s.bobPotionX = (int)GetNum(po, "n_tileX"); s.bobPotionY = (int)GetNum(po, "n_tileY"); s.bobPotionLife = GetNum(po, "f_lifeTimer", -1); }
}

static const char* StrOf(const AsVal& v) {
    if (v.type != kTStr) return nullptr;
    if (v.obj && SafeStr((char*)v.obj, 64)) return (char*)v.obj;
    if (v.bits && SafeStr((const char*)(uintptr_t)v.bits, 64)) return (const char*)(uintptr_t)v.bits;
    return nullptr;
}
// v0.7.0 world map: loader.map -> unnamed child (the node layer) -> unnamed cursor (children c1..c4, property goal).
static int g_mapNodesScanned = 0;
static BYTE* s_cursorParent = nullptr;   // v0.7.2b: the clip holding the cursor = MAP_NEW's zone._parent (node103, insanetext)
static BYTE* FindMapCursor(BYTE* loader) {
    static BYTE* s_cursor = nullptr; static BYTE* s_for = nullptr; static DWORD s_triedAt = 0;
    WORD idC1 = Name("c1"), idGoal = Name("goal"), idAction = Name("action");
    if (!loader || !idGoal) return nullptr;
    if (s_for == loader && s_cursor && TableFind(s_cursor + 4, idGoal)) return s_cursor;
    if (s_for != loader) { s_triedAt = 0; }
    s_for = loader; s_cursor = nullptr; s_cursorParent = nullptr;
    DWORD now = GetTickCount();
    if (s_triedAt && now - s_triedAt < 700) return nullptr;   // negative cache: the scan below is the expensive part
    s_triedAt = now;
    g_mapNodesScanned = 0;
    // v0.7.2: breadth-first over the display list below _root.loader (depth <= 5, <= 900 clips). The cursor is the clip
    // with the dynamic properties goal + action (f_GuyInit/f_Guy); c1..c4 are its placed children (Member finds those).
    struct Q { BYTE* c; int d; BYTE* parent; };
    static Q q[1024]; int h = 0, t = 0;
    BYTE* first = nullptr;
    BYTE* map = GetObj(loader, "map");
    BYTE* roots[2] = { map, loader };
    for (int ri = 0; ri < 2; ++ri) {
        if (!roots[ri]) continue;
        h = t = 0;
        if (Rd(roots[ri] + 0xc8, first) && first) q[t++] = { first, 1, roots[ri] };
        while (h < t && g_mapNodesScanned < 900) {
            Q cur = q[h++];
            for (BYTE* c = cur.c; c && g_mapNodesScanned < 900; ) {
                ++g_mapNodesScanned;
                if (TableFind(c + 4, idGoal) && (!idAction || TableFind(c + 4, idAction) || (idC1 && GetObj(c, "c1")))) { s_cursor = c; s_cursorParent = cur.parent; return c; }
                if (cur.d < 5 && t < 1024) { BYTE* k = nullptr; if (Rd(c + 0xc8, k) && k) q[t++] = { k, cur.d + 1, c }; }
                if (!Rd(c + 0xbc, c)) break;
            }
        }
    }
    return nullptr;
}
static void ReadWorldMap(const Roots& r, GameSnapshot& s) {
    BYTE* mapClip = GetObj(r.loader, "map");
    s.mapScan = mapClip ? 2 : 1;
    BYTE* z = FindMapCursor(r.loader);
    s.mapNodes = g_mapNodesScanned;
    {   static int s_lastScan = -1; static BYTE* s_lastLoader = nullptr;
        int cur = z ? 3 : s.mapScan;
        if (cur != s_lastScan || r.loader != s_lastLoader) {
            s_lastScan = cur; s_lastLoader = r.loader;
            Log("state: world map reading: %s (%d clips scanned)", z ? "cursor found" : mapClip ? "loader.map is there but no cursor with goal/action found" : "no loader.map child (not the world map, or the movie is laid out differently)", g_mapNodesScanned);
        }
    }
    if (!z) return;
    BYTE* goal = GetObj(z, "goal");
    if (!goal) return;
    s.mapScan = 4;
    s.mapKnown = true;
    float zx = ClipProp(z, 0x4c, 0), zy = ClipProp(z, 0x4d, 0), gx = ClipProp(goal, 0x4c, 1e9f), gy = ClipProp(goal, 0x4d, 1e9f);
    // v0.7.1: f_Goal lets players press accept once the cursor is within 40 px of the goal (it only snaps
    // exactly onto it under 15 px), so match that instead of requiring the exact position.
    float mdx = zx - gx, mdy = zy - gy;
    s.mapAtGoal = mdx * mdx + mdy * mdy < 40.f * 40.f;
    if (g_clipPropOff || gx > 1e8f) s.mapAtGoal = true;   // positions unreadable: the game ignores A while walking anyway
    s.mapAction = GetBool(z, "action");
    s.mapSelected = GetBool(z, "selected");
    // v0.7.2b: which node is the Insane one? MAP_NEW f_MapInit: zone.node103.name = "insane", node103.ntext = 374 (its
    // bottom-bar text id), f_SetNode(node103, 50). The string read (StrOf) failed in game ("node insane 0" while standing on it),
    // so use signals that don't need a string: the goal is the node103 clip of the cursor's parent, or goal.ntext == 374;
    // the string compare stays as a third way. insanetext (frame 1/2 on the node, "blank" elsewhere) is logged for diagnosis.
    {
        AsVal nv; bool byName = Get(goal, "name", nv) && StrOf(nv) && !strcmp(StrOf(nv), "insane");
        bool byText = GetNum(goal, "ntext", -1) == 374.f;
        BYTE* par = s_cursorParent;
        BYTE* n103 = par ? GetObj(par, "node103") : nullptr;
        bool byClip = n103 && n103 == goal;
        s.mapGoalInsane = byName || byText || byClip;
        s.mapInsaneHow = byClip ? 1 : byText ? 2 : byName ? 3 : 0;
        s.mapGoalText = (int)GetNum(goal, "ntext", -1);
        s.mapGoalLevel = (int)GetNum(goal, "level", -1);
    }
    static const char* kC[4] = { "c1", "c2", "c3", "c4" };
    for (int i = 0; i < 4; ++i) if (BYTE* c = GetObj(z, kC[i])) s.mapIconInsane[i] = GetBool(c, "insane");
}
// v0.7.0 arena select menu: _root.loader.stats1["hud"+n].currentslot, _root.hudN.arenaselected
static void ReadArenaMenu(const Roots& r, GameSnapshot& s) {
    BYTE* st = GetObj(r.loader, "stats1");
    if (!st) return;
    bool any = false;
    for (int n = 1; n <= 4; ++n) {
        BYTE* hs = GetObj(st, Indexed("hud", n));
        BYTE* hud = GetObj(r.root, Indexed("hud", n));
        if (!hs) continue;
        AsVal v;
        if (!Get(hs, "currentslot", v) || v.type == kTUndef) continue;
        any = true;
        s.arenaSlot[n - 1] = (int)Num(v, 0);
        s.arenaSel[n - 1] = hud && GetBool(hud, "arenaselected");
    }
    s.arenaMenu = any;
}

// Re-resolved at the start of every frame's work: objects can be freed between frames.
static bool ResolveRoots(BYTE* ctx, Roots& r) {
    r = Roots{};
    BYTE* T = nullptr;
    if (!Rd(ctx + 0x2f2c, T) || T != g_namesTable || !Rd(ctx + 0x58, r.root) || !r.root) return false;
    r.loader = GetObj(r.root, "loader");
    if (!r.loader) {
        // v0.7.0: Back Off Barbarian replaces the whole movie (QuitTo("backoffb.cok6")); its root has o_game, no loader.
        if (BYTE* og = GetObj(r.root, "o_game")) { ReadBob(og, g_bobPre); return true; }
        return false;
    }
    BYTE* game = GetObj(r.loader, "game");
    r.game2 = game ? GetObj(game, "game") : nullptr;
    r.sel = GetObj(r.loader, "selectscreen");
    return true;
}

static void LogSnapshot(const GameSnapshot& s) {
    if (s.inLevel) {
        LogDiag("state: level %d camera x %d (screen %d wide) | enemies %d (%d on screen) | pickups %d | breakables %d (%d grass, %d on screen)",
            s.level, (int)s.gameX, (int)s.screenW, s.enemyCount, s.enemiesOnScreen, s.pickupCount, s.breakableCount, s.grassCount, s.breakablesOnScreen);
        for (int n = 0; n < 4; ++n) {
            const GsPlayer& p = s.players[n];
            if (!p.present) continue;
            LogDiag("state:   P%d port %d char %d %s%s pos (%d,%d) h %d hp %d/%d mp %d/%d lvl %d weapon %d (str %+d) face %+d%s%s",
                p.num, p.port, p.charId, p.alive ? "alive" : "DOWN", p.human ? "" : " (cpu)", (int)p.x, (int)p.y,
                (int)p.bodyY, (int)p.health, (int)p.healthMax, (int)p.magic, (int)p.magicMax, p.level, p.weapon,
                p.weaponStrength, p.facing, p.jumping ? " jumping" : "", p.blocking ? " blocking" : "");
        }
        for (int i = 0; i < s.enemyCount && i < 4; ++i)
            LogDiag("state:   enemy %d at (%d,%d) hp %d%s", i + 1, (int)s.enemies[i].x, (int)s.enemies[i].y,
                (int)s.enemies[i].health, s.enemies[i].onScreen ? " on screen" : "");
        for (int i = 0; i < s.pickupCount && i < 3; ++i)
            LogDiag("state:   pickup type %d weapon %d at (%d,%d)%s", s.pickups[i].kind, s.pickups[i].weaponType,
                (int)s.pickups[i].x, (int)s.pickups[i].y, s.pickups[i].onScreen ? " on screen" : "");
        for (int i = 0; i < s.breakableCount && i < 3; ++i)
            LogDiag("state:   %s at (%d,%d) hp %d%s", s.breakables[i].kind == 2 ? "grass" : "breakable", (int)s.breakables[i].x, (int)s.breakables[i].y,
                (int)s.breakables[i].health, s.breakables[i].onScreen ? " on screen" : "");
        for (int n = 0; n < 4; ++n) {
            const GsHud& h = s.hud[n];
            if (h.present) LogDiag("state:   hud%d port %d player %d frame %d profile %d", n + 1, h.port, h.hasPlayer, h.frame, h.profile);
        }
        for (int i = 0; i < s.doorCount; ++i) {
            const GsDoor& d = s.doors[i];
            if (d.kind == 1) LogDiag("state:   door %d at (%d,%d) %s%s", d.num, (int)d.x, (int)d.y, d.open ? "open" : "closed", s.spawnPortal == d.num ? " (we came in here)" : "");
            else LogDiag("state:   exit zone %d at (%d,%d) half-size %dx%d%s", d.num, (int)d.x, (int)d.y, (int)d.w, (int)d.h, d.open ? "" : " (used)");
        }
        if (s.doorCount || s.startKnown) LogDiag("state:   portals active %d, came in through door %d, walk-in spot %s(%d,%d)", s.portalsActive, s.spawnPortal,
                                            s.startKnown ? "" : "unknown ", (int)s.startX, (int)s.startY);
        for (int i = 0; i < s.storeCount; ++i)
            LogDiag("state:   store at x %d..%d y %d item %d gold %d mode %d", (int)s.stores[i].x, (int)(s.stores[i].x + s.stores[i].w),
                (int)s.stores[i].y, s.stores[i].item, s.stores[i].gold, s.stores[i].mode);
    }
    if (s.inLobby)
        for (int n = 0; n < 4; ++n) {
            const GsLobbySlot& L = s.lobby[n];
            char list[272]; int o = 0; list[0] = 0;
            for (int i = 1; i <= L.numChars && i < kGsMaxChars && o < 250; ++i) o += wsprintfA(list + o, i > 1 ? ",%d" : "%d", L.chars[i]);
            LogDiag("state: lobby P%d %s active %d local %d port %d | portrait char %d (index %d of %d: %s) selected %d can_select %d overlay_visible %d",
                n + 1, L.lobbyPlayerRead ? "lobby_player ok" : "lobby_player UNREAD", L.active, L.local, L.localPort,
                L.playerType, L.charIndex, L.numChars, list, L.selected, L.canSelect, L.overlayVisible);
        }
}

// Core: globals, players, lobby and HUDs (small, bounded work).
// Core phase, split into small resumable steps so the frame budget is checked between each one.
// Every step is timed; a step that takes > 3 ms twice is switched off for the session (logged), so
// no single read can keep stuttering the game.
enum { kStepGlobals = 0, kStepPlayer1 = 1, kStepHud1 = 5, kStepLobbyPlayer = 9, kStepPortrait1 = 10, kStepCount = 14 };
static const char* StepName(int k) {
    static char buf[kStepCount][16];
    static bool built = false;
    if (!built) {
        built = true;
        for (int i = 0; i < kStepCount; ++i) {
            if (i == kStepGlobals) wsprintfA(buf[i], "globals");
            else if (i < kStepHud1) wsprintfA(buf[i], "player%d", i - kStepPlayer1 + 1);
            else if (i < kStepLobbyPlayer) wsprintfA(buf[i], "hud%d", i - kStepHud1 + 1);
            else if (i == kStepLobbyPlayer) wsprintfA(buf[i], "lobby_player");
            else wsprintfA(buf[i], "portrait%d", i - kStepPortrait1 + 1);
        }
    }
    return buf[k];
}
static double g_stepMax[kStepCount], g_stepWinMax[kStepCount];
static int g_stepStrikes[kStepCount];
static bool g_stepOff[kStepCount];

static void CoreStep(const Roots& r, GameSnapshot& s, int k) {
    if (k == kStepGlobals) {
        SecTimer st(kSecCore);
        s.level = (int)GetNum(r.root, "level");
        if (r.game2) {
            s.gameX = GetNum(r.root, "game_x"); s.gameY = GetNum(r.root, "game_y");
            float w = GetNum(r.root, "scaled_screen_width", 0);
            if (w > 100) s.screenW = w;
            s.vsFight = GetBool(r.root, "vs_fight");
            s.arenaBattle = GetBool(r.root, "arenabattle");   // v0.7.0
            if (s.arenaBattle && r.game2) {
                AsVal sm;
                if (Get(r.game2, "specialmode", sm) && sm.type != kTUndef) s.arenaMode = (int)Num(sm, -1);
                else s.arenaMode = (int)GetNum(r.root, "arena_mode", -1);
                int tc = (int)GetNum(r.root, "total_chickens", 0); if (tc > 20) tc = 20;
                s.chickenTotal = tc;
                // v0.7.3-test9: keep every chicken clip we can see (not only active ones), with the raw fields, so the log can show what
                // the game really holds; the bot AI decides which are valid. total_chickens unreadable -> look at chicken1..6.
                int probe = tc > 0 ? tc : 6; if (probe > 6) probe = 6;
                for (int i = 1; i <= probe; ++i) {
                    BYTE* c = GetObj(r.game2, Indexed("chicken", i));
                    ++s.chickenProbed;
                    if (!c) continue;
                    auto& C = s.chickens[s.chickenCount++];
                    C.actFlag = GetBool(c, "active"); C.active = C.actFlag;
                    float px = ClipProp(c, 0x4c, 1e9f), py = ClipProp(c, 0x4d, 1e9f);
                    C.px = px; C.py = py;
                    C.x = GetNum(c, "x", px < 1e8f ? px : 0); C.y = GetNum(c, "y", py < 1e8f ? py : 0);
                    C.num = i; { float v = ClipProp(c, 0x53 /* _visible */, -1); C.vis = v; C.shown = v < 0 || v != 0; }
                    if (!C.actFlag && tc <= 0) C.active = false;
                }
            }
            s.autoRun = GetBool(r.root, "AutoRun");
        }
    } else if (k < kStepHud1) {
        if (!r.game2) return;
        SecTimer st(kSecCore);
        int n = k - kStepPlayer1 + 1;
        FillPlayer(GetObj(r.game2, Indexed("p", n)), n, s.players[n - 1]);
        if (s.players[n - 1].present) ++g_job.anyPlayer;
        if (n == 4) s.inLevel = g_job.anyPlayer > 0;
    } else if (k < kStepLobbyPlayer) {
        // v0.7.1: huds are also read outside levels (world map Insane node, arena select menu need hudN.active/port)
        SecTimer st(kSecLobby);
        int n = k - kStepHud1 + 1;
        BYTE* h = GetObj(r.root, Indexed("hud", n));
        if (!h) return;
        GsHud& H = s.hud[n - 1];
        H.present = true;
        H.port = (int)GetNum(h, "port");
        // Player clips carry no port: f_SpawnPlayer links pN.hud_pt = _root.hudN, and the port lives on the hud.
        if (s.players[n - 1].present && s.players[n - 1].port <= 0 && H.port > 0) { s.players[n - 1].port = H.port; s.portsFromHud = true; }
        H.hasPlayer = GetObj(h, "player_pt") != nullptr;
        H.frame = (int)ClipProp(h, 0x50 /* _currentframe */, 0);
        H.active = GetBool(h, "active");
        BYTE* prof = GetObj(h, "profile");
        H.profile = prof ? (int)ClipProp(prof, 0x50, 0) : 0;
        if (n == 4 && r.game2) {            // shop counters (only in shop levels)
            s.storeCount = 0;
            for (int i = 1; i <= kGsMaxStores; ++i) {
                BYTE* st = GetObj(r.game2, Indexed("store", i));
                if (!st) continue;
                GsStore& S = s.stores[s.storeCount++];
                S.x = ClipProp(st, 0x4c /* _x */, 0); S.y = ClipProp(st, 0x4d /* _y */, 0);
                S.w = ClipProp(st, 0x54 /* _width */, 0);
                S.item = (int)GetNum(st, "item"); S.gold = (int)GetNum(st, "gold"); S.mode = (int)GetNum(st, "mode");
                S.locked = (int)GetNum(st, "locked"); S.num = i;
            }
        }
        if (n == 4 && r.game2) {            // v0.7.0 horn spots
            if (BYTE* mud = GetObj(r.game2, "mud")) {
                s.mudKnown = true;
                s.mudX = ClipProp(mud, 0x4c, GetNum(mud, "x", 0)); s.mudY = ClipProp(mud, 0x4d, GetNum(mud, "y", 0));
                s.mudW = ClipProp(mud, 0x54, 0); s.mudH = ClipProp(mud, 0x55, 0);
            }
            { AsVal hf; if (Get(r.game2, "hawksterfound", hf) && hf.type != kTUndef) s.hawksterFound = Truthy(hf) ? 1 : 0; }
            s.bullseyeCount = 0;               // v0.7.3-test3 training room archery targets
            if (s.level == 2 || s.level == 59) {
                for (int i = 1; i <= 3; ++i) {
                    BYTE* b = GetObj(r.game2, Indexed("bullseye", i));
                    if (!b) continue;
                    GsBullseye& B = s.bullseyes[s.bullseyeCount++];
                    B.num = i;
                    B.x = GetNum(b, "x", ClipProp(b, 0x4c, 0)); B.y = GetNum(b, "y", ClipProp(b, 0x4d, 0));
                    B.zoneY = B.y; B.zoneH = 10;
                    if (BYTE* z = GetObj(b, "zone")) { B.zoneY = GetNum(z, "y", B.y); B.zoneH = GetNum(z, "h", 10); }
                    B.hitY = B.y - 30; B.hitH = 20; B.hitL = B.x - 10; B.hitR = B.x + 10;
                    if (BYTE* hz = GetObj(b, "hitzone")) {
                        B.hitY = GetNum(hz, "y", B.hitY); B.hitH = GetNum(hz, "h", B.hitH);
                        float hx = GetNum(hz, "x", B.x), hw = GetNum(hz, "w", 10);
                        B.hitL = GetNum(hz, "left", hx - hw); B.hitR = GetNum(hz, "right", hx + hw);
                    }
                }
            }
            if (BYTE* bd = GetObj(r.game2, "bossdoor1")) {
                s.bossDoorKnown = true;
                s.bossDoorClosed = GetBool(bd, "closed");
                s.bossDoorX = GetNum(bd, "x", ClipProp(bd, 0x4c, 0)); s.bossDoorY = GetNum(bd, "y", ClipProp(bd, 0x4d, 0));
            }
        }
    } else if (k == kStepLobbyPlayer) {
        g_job.lp = nullptr;
        if (!r.sel) return;
        SecTimer st(kSecLobby);
        static BYTE* s_lpLoggedFor = nullptr;
        const char* lpWhere = "nowhere";
        AsVal lv;
        if (Get(r.loader, "lobby_player", lv) && lv.obj) { g_job.lp = lv.obj; lpWhere = "loader"; }
        else if (Get(r.root, "lobby_player", lv) && lv.obj) { g_job.lp = lv.obj; lpWhere = "_root"; }
        if (r.sel != s_lpLoggedFor) {
            s_lpLoggedFor = r.sel;
            BYTE* lp = g_job.lp;
            WORD cnt = 0; BYTE* el = nullptr; DWORD e0[4] = {};
            if (lp) { Rd(lp + 0x24, cnt); Rd(lp + 0x20, el); if (el) Rd(el, e0); }
            LogDiag("state: character select found; lobby_player on %s: obj %p type 0x%lx count %u elem0 {obj %08lx type 0x%lx pay %08lx}",
                lpWhere, lp, lp ? (unsigned long)ObjType(lp) : 0UL, (unsigned)cnt, (unsigned long)e0[0], (unsigned long)e0[1],
                (unsigned long)e0[3]);
        }
    } else {
        if (!r.sel) return;
        SecTimer st(kSecLobby);
        int n = k - kStepPortrait1 + 1;
        GsLobbySlot& L = s.lobby[n - 1];
        BYTE* por = GetObj(r.sel, Indexed("portrait", n));
        if (por) {
            s.inLobby = true;
            L.playerType = (int)GetNum(por, "player_type");
            L.canSelect = GetBool(por, "can_select");
            L.numChars = (int)GetNum(por, "num_chars");
            L.charIndex = (int)GetNum(por, "char_index");
            L.selected = GetBool(por, "selected");
            BYTE* chars = GetObj(por, "characters");
            for (int i = 1; chars && i <= L.numChars && i < kGsMaxChars; ++i) {
                AsVal cv;
                if (ArrayAt(chars, i, cv)) L.chars[i] = (unsigned char)Num(cv, 0);
            }
        }
        BYTE* ov = GetObj(r.sel, Indexed("overlay", n));
        if (ov) { float vis = ClipProp(ov, 0x53 /* _visible */, -1); L.overlayVisible = vis < 0 ? -1 : (vis != 0); }
        AsVal ev;
        if (g_job.lp && ArrayAt(g_job.lp, n - 1, ev) && ev.obj) {
            L.lobbyPlayerRead = true;
            L.active = GetBool(ev.obj, "active");
            L.local = GetBool(ev.obj, "is_local");
            L.localPort = L.local ? (int)GetNum(ev.obj, "local_port", -1) : -1;
            if (GetBool(ev.obj, "selected")) L.selected = true;
        }
    }
}

// Runs core steps until done (true) or out of budget (false, resumes next frame).
static bool JobCore(const Roots& r, GameSnapshot& s) {
    for (; g_job.core < kStepCount; ++g_job.core) {
        if (OverBudget()) return false;
        int k = g_job.core;
        if (g_stepOff[k]) continue;
        LONGLONG t0 = Qpc();
        CoreStep(r, s, k);
        double ms = QpcMs(Qpc() - t0);
        if (ms > g_stepMax[k]) g_stepMax[k] = ms;
        if (ms > g_stepWinMax[k]) g_stepWinMax[k] = ms;
        if (ms > 3.0 && ++g_stepStrikes[k] >= 2) {
            g_stepOff[k] = true;
            Log("state: read step '%s' took %.2f ms (twice over 3 ms); switched off for this session", StepName(k), ms);
        }
    }
    return true;
}

static void JobStart(BYTE* ctx) {
    g_job.phase = kJobCore; g_job.ctx = ctx; g_job.core = 0; g_job.anyPlayer = 0; g_job.lp = nullptr;
    g_job.s = GameSnapshot(); g_job.s.tick = GetTickCount();
}
static double g_rootsMax = 0;

// Runs the current job until it finishes or the frame budget is used. Returns false if the context
// doesn't look like the main game movie (no _root.loader).
static bool JobStep(BYTE* ctx) {
    Roots r;
    LONGLONG rt0 = Qpc();
    bool rok = ResolveRoots(ctx, r);
    double rms = QpcMs(Qpc() - rt0); if (rms > g_rootsMax) g_rootsMax = rms;
    if (!rok) { g_job.phase = kJobIdle; return false; }
    if (!r.loader) {   // v0.7.0 Back Off Barbarian movie: publish the board and stop
        g_bobPre.tick = g_job.s.tick;
        EnterCriticalSection(&g_snapLock);
        g_snap = g_bobPre; g_haveSnap = true;
        LeaveCriticalSection(&g_snapLock);
        g_job.phase = kJobIdle;
        return true;
    }
    if (r.root != g_lastRoot) { g_lastRoot = r.root; Log("state: game movie found: context %p root %p loader %p names %p", ctx, r.root, r.loader, g_namesTable); }
    GameSnapshot& s = g_job.s;
    while (g_job.phase != kJobIdle && !OverBudget()) {
        switch (g_job.phase) {
        case kJobCore:
            if (!JobCore(r, s)) return true;
            g_job.core = 0; g_job.anyPlayer = 0; g_job.lp = nullptr;
            g_job.phase = s.inLevel ? kJobEnemies : (s.inLobby ? kJobPublish : kJobMenus);
            g_job.next = 1; g_job.total = s.inLevel ? (int)GetNum(r.root, "total_enemies") : 0;
            g_job.fnObjCheck = s.inLevel ? RootFn(r.root, "f_ObjectCheckYSpace") : 0;
            break;
        case kJobEnemies: {
            if (!r.game2) { g_job.phase = kJobIdle; break; }
            SecTimer st(kSecEnemies);
            for (; g_job.next <= g_job.total && g_job.next <= 200 && s.enemyCount < kGsMaxEnemies; ++g_job.next) {
                if (OverBudget()) return true;
                BYTE* e = GetObj(r.game2, Indexed("e", g_job.next));
                if (!e || !GetBool(e, "alive")) continue;
                GsThing& t = s.enemies[s.enemyCount++];
                t.id = (DWORD)(uintptr_t)e;
                t.x = GetNum(e, "x"); t.y = GetNum(e, "y"); t.bodyY = GetNum(e, "body_y");
                t.health = GetNum(e, "health");
                t.onScreen = OnScreen(s, t.x);
                if (t.onScreen) ++s.enemiesOnScreen;
                // hit geometry: f_MeleeCheckHit uses x + zone._x*(_xscale/100) +- w, and the enemy's fp_CheckYSpace
                t.healthMax = GetNum(e, "health_max");
                float xs = ClipProp(e, 0x4e /* _xscale */, 100);
                t.facing = xs >= 0 ? 1 : -1;
                t.hitW = GetNum(e, "w", 20); if (t.hitW <= 0 || t.hitW > 400) t.hitW = 20;
                t.hitX = t.x;
                if (BYTE* z = GetObj(e, "zone")) {
                    float zx = ClipProp(z, 0x4c /* _x */, 0);
                    t.hitX = t.x + zx * xs / 100.f;
                    t.zoneY = GetNum(z, "y"); t.zoneH = GetNum(z, "h");
                }
                // f_UnresponsiveDefaults (large bosses like the war machine) sets fp_CheckYSpace = f_ObjectCheckYSpace and
                // nofight = true; the function id isn't readable from _root live, so nofight + a zone height counts too.
                t.objCheck = t.zoneH > 0 && ((g_job.fnObjCheck && SameFn(e, "fp_CheckYSpace", g_job.fnObjCheck)) || GetBool(e, "nofight"));
                t.grab = GetBool(e, "grab"); t.beefy = GetBool(e, "beefy"); t.onground = GetBool(e, "onground");
                t.nohit = GetBool(e, "nohit"); t.punching = GetBool(e, "punching");
                t.flying = GetBool(e, "flying"); t.stun = (int)GetNum(e, "stun_timer"); t.blocking = GetBool(e, "blocking");
                t.eType = (int)GetNum(e, "e_type");
                if (!t.eType) t.eType = (int)GetNum(e, "helmet");
                t.weight = GetNum(e, "weight", -1); t.weightPlus = GetNum(e, "weightplus", -1);   // v0.7.3-test3
                { AsVal tv; t.tossable = (Get(e, "tossable", tv) && tv.type != kTUndef) ? (Truthy(tv) ? 1 : 0) : -1; }
                t.holding = GetObj(e, "hostage") != nullptr;
                t.nofight = GetBool(e, "nofight");
                t.boss = GsIsBossEnemy(t.hitW, t.healthMax, t.nofight, t.eType);   // v0.8.1: not by scaled health alone
                if (t.boss) {
                    t.mode = (int)GetNum(e, "mode"); t.stunned = GetBool(e, "stunned");
                    if (s.level == 10) { t.digging = GetBool(e, "digging"); t.spinning = GetBool(e, "spinning"); t.slapping = GetBool(e, "slapping"); }
                }
            }
            g_job.phase = kJobObjects; g_job.next = 1; g_job.total = (int)GetNum(r.root, "object_index");
            s.objectIndex = g_job.total; g_job.dumpN = 0; s.catapultCount = 0;
            g_job.fnBarrel = RootFn(r.root, "f_HitBarrel"); g_job.fnRoundTable = RootFn(r.root, "f_HitRoundTable");
            g_job.fnChair = RootFn(r.root, "f_HitRoundTableChair"); g_job.fnDummy = RootFn(r.root, "f_HitDummy");
            g_job.fnGenerator = RootFn(r.root, "f_HitGenerator");   // v0.7.0
            g_job.fnGeneral = RootFn(r.root, "f_HitGeneral"); g_job.fnTombstone = RootFn(r.root, "f_HitTombstone");
            g_job.bossChest = r.game2 ? GetObj(r.game2, "bosschest") : nullptr;
            g_job.chestSeen = false;
            {   static bool s_diag = false;
                if (!s_diag && s.inLevel) { s_diag = true; LogCell(r.root, "f_HitBarrel"); LogCell(r.root, "f_ObjectCheckYSpace"); LogCell(r.root, "a_BSP"); LogCell(r.root, "object_index"); } }
            break;
        }
        case kJobObjects: {
            if (!r.game2) { g_job.phase = kJobIdle; break; }
            SecTimer st(kSecObjects);
            for (; g_job.next <= g_job.total && g_job.next <= 300 && s.breakableCount < kGsMaxBreakables; ++g_job.next) {
                if (OverBudget()) return true;
                // f_AddObject: game["object"+n], n = 1.._root.object_index (the object_pt list is stale).
                BYTE* o = GetObj(r.game2, Indexed("object", g_job.next));
                if (!o) continue;
                {   DWORD fp = 0, ft = 0;   // v0.6.4 catapults (see gamestate.h)
                    if (s.level == 28 && s.catapultCount < 6 && RawCell(o, "f_Shoot", fp, ft)) {
                        auto& C = s.catapults[s.catapultCount++];
                        C.x = GetNum(o, "x", ClipProp(o, 0x4c, 0)); C.y = GetNum(o, "y", ClipProp(o, 0x4d, 0));
                        C.frame = (int)ClipProp(o, 0x50, 0); C.npc = GetBool(o, "npc"); C.ready = C.frame == 5 && !C.npc;
                        continue; } }
                bool punch = GetBool(o, "punch"), active = GetBool(o, "active");
                float hp = GetNum(o, "health", 0), nh = GetNum(o, "n_health", 0), nhMax = GetNum(o, "n_health_max", 0);
                int kind = 0;
                bool chest = GetBool(o, "treasurechest");
                float hmax = GetNum(o, "health_max", 0);
                if (punch && active) {
                    if (chest && o == g_job.bossChest && hp > 0) kind = 5;                          // the giant chest after a boss
                    else if (chest && hp > 0 && !GetBool(o, "locked")) kind = 6;                    // v0.6.2: small treasure chests (f_SetChest, 3 hits)
                    else if (chest) kind = 0;                                                        // opened / locked chests stay excluded
                    // v0.7.3-test3 purple crystals (MAIN f_SetGenerator). _root functions are not readable live ("lookup
                    // 'f_HitBarrel': not a property of _root" in every log), so fnGenerator was always 0 and the kind-8
                    // check never matched. Fall back to f_SetGenerator's own field signature in the generator boss rooms.
                    else if ((g_job.fnGenerator && hp > 0 && SameFn(o, "punch_function", g_job.fnGenerator))
                             || GsGeneratorSignature(s.level, hp, hmax, GetBool(o, "has_shadow"), GetNum(o, "weight", -1),
                                                     GetBool(o, "uniquehit"), GetBool(o, "closed"), nhMax, GetBool(o, "locked"))) kind = 8;
                    else if (SameFn(o, "punch_function", g_job.fnDummy)) kind = 4;
                    else if (!g_job.fnDummy && hp <= 0 && nhMax <= 0 && hmax <= 0 && GetBool(o, "has_shadow") && GetNum(o, "weight", 0) == 2 &&
                             !GetBool(o, "uniquehit") && !GetBool(o, "locked")) kind = 4;   // f_SetDummy's signature (no function ids)
                    else if (nhMax > 0 && nh > 0 && !GetBool(o, "locked")) kind = 3;              // f_SetDoor/WoodDoor/Lavarock: log/wood/stone gates
                    else if (hp > 0 && (SameFn(o, "punch_function", g_job.fnBarrel) || SameFn(o, "punch_function", g_job.fnRoundTable) ||
                                        SameFn(o, "punch_function", g_job.fnChair))) kind = 1;
                    // v0.6.8: Lava World grey statues (LEVEL30 goldN clips, MAIN f_SetGeneral(this, 4),
                    // ash_shrapnel die, items from f_HitGeneral if item_type/gem_type/weapon_type is set)
                    // and graveyard tombstones (f_SetTombstone, health 3, die frame spawns the item).
                    // Not the LEVEL30 mini-volcanoes (local f_SetGeneral: punch=false, alive, health 50+).
                    else if (hp > 0 && hp <= 9 && (hmax <= 0 || hmax <= 9) && !GetBool(o, "alive") && !chest
                             && (SameFn(o, "punch_function", g_job.fnGeneral) || SameFn(o, "punch_function", g_job.fnTombstone)
                                 || (!g_job.fnGeneral && !g_job.fnTombstone && !g_job.fnBarrel))) kind = 7;
                    else if (hp > 0 && hp <= 4 && !g_job.fnBarrel && hmax <= 0) kind = 1;   // fallback: no function ids (barrel/table/chair/tree/hay cart)
                }
                float ox = GetNum(o, "x"), oy = GetNum(o, "y");
                if (g_job.dumpN < 24)
                    snprintf(g_job.dump[g_job.dumpN++], sizeof(g_job.dump[0]), "object%d at (%d,%d) punch %d active %d health %d n_health %d/%d -> %s",
                             g_job.next, (int)ox, (int)oy, punch, active, (int)hp, (int)nh, (int)nhMax,
                             kind == 1 ? "prop (bots break it)" : kind == 3 ? "gate (bots break it)" : kind == 4 ? "dummy" : kind == 5 ? "BOSS CHEST (bots break it)" : kind == 6 ? "small chest (bots break it)" : kind == 7 ? "statue (bots break it)" : kind == 8 ? "purple crystal (bots break it)" : "ignored");
                if (!kind) continue;
                if (kind == 8 && hp != hp) hp = 1;   // NaN health (see GsGeneratorSignature): keep it targetable
                if (kind == 8 && hmax != hmax) hmax = 0;
                if (kind == 5) g_job.chestSeen = true;
                if (kind == 8) {   // v0.7.3-test3: essential log, once per crystal per level visit
                    static BYTE* s_seen[16]; static int s_seenN = 0, s_seenSeq = -1, s_seenLevel = -1;
                    if (s_seenSeq != s.entrySeq || s_seenLevel != s.level) { s_seenN = 0; s_seenSeq = s.entrySeq; s_seenLevel = s.level; }
                    bool known = false; for (int k = 0; k < s_seenN; ++k) if (s_seen[k] == o) known = true;
                    if (!known && s_seenN < 16) {
                        s_seen[s_seenN++] = o;
                        Log("state: purple crystal (bots break it): object%d at (%d,%d), health %d/%d (level %d)",
                            g_job.next, (int)ox, (int)oy, (int)hp, (int)hmax, s.level);
                    }
                }
                GsThing& t = s.breakables[s.breakableCount++];
                t.x = ox; t.y = oy; t.health = kind == 3 ? nh : (kind == 4 ? 1 : hp); t.healthMax = kind == 3 ? nhMax : ((kind == 5 || kind == 6 || kind == 7) ? (hmax > 0 ? hmax : hp) : 0); t.kind = kind;
                t.hitX = ox; t.hitW = GetNum(o, "w", 20); t.angle = GetNum(o, "angle", 0);
                if (BYTE* hz = GetObj(o, "hitzone")) { float hx = GetNum(hz, "x", 0), hw = GetNum(hz, "w", 0); if (hw > 0) { t.hitX = hx; t.hitW = hw; } }
                if (BYTE* z = GetObj(o, "zone")) { t.zoneY = GetNum(z, "y", oy); t.zoneH = GetNum(z, "h", 0); }
                if (t.hitW <= 0 || t.hitW > 600) t.hitW = 20;
                t.w = t.hitW;
                t.onScreen = OnScreen(s, t.hitX);
                if (t.onScreen) ++s.breakablesOnScreen;
            }
            if (!g_job.chestSeen && g_job.bossChest && s.breakableCount < kGsMaxBreakables) {   // the boss chest outside the objectN list
                BYTE* o = g_job.bossChest;
                float hp = GetNum(o, "health", 0);
                if (GetBool(o, "treasurechest") && GetBool(o, "punch") && GetBool(o, "active") && hp > 0) {
                    GsThing& t = s.breakables[s.breakableCount++];
                    t.x = GetNum(o, "x"); t.y = GetNum(o, "y"); t.health = hp; t.healthMax = GetNum(o, "health_max", 3); t.kind = 5;
                    t.hitX = t.x; t.hitW = GetNum(o, "w", 40);
                    if (BYTE* z = GetObj(o, "zone")) { t.zoneY = GetNum(z, "y", t.y); t.zoneH = GetNum(z, "h", 0); }
                    if (t.hitW <= 0 || t.hitW > 600) t.hitW = 40;
                    t.w = t.hitW; t.onScreen = OnScreen(s, t.hitX);
                    if (t.onScreen) ++s.breakablesOnScreen;
                }
            }
            g_job.phase = kJobGrass; g_job.next = 1; g_job.total = (int)GetNum(r.root, "grass_total");
            break;
        }
        case kJobGrass: {     // _root.grass["g"+n] (f_RegisterGrass): x, y, w = _width/2, cut
            SecTimer st(kSecObjects);
            BYTE* gr = g_job.total > 0 ? GetObj(r.root, "grass") : nullptr;
            for (; gr && g_job.next <= g_job.total && g_job.next <= 200 && s.breakableCount < kGsMaxBreakables; ++g_job.next) {
                if (OverBudget()) return true;
                BYTE* o = GetObj(gr, Indexed("g", g_job.next));
                if (!o || GetBool(o, "cut")) continue;
                GsThing& t = s.breakables[s.breakableCount++];
                t.x = GetNum(o, "x"); t.y = GetNum(o, "y"); t.w = GetNum(o, "w", 20); t.health = 1; t.kind = 2;
                t.onScreen = OnScreen(s, t.x);
                ++s.grassCount; if (t.onScreen) { ++s.grassOnScreen; ++s.breakablesOnScreen; }
            }
            g_job.phase = kJobPickups; g_job.next = 1; g_job.total = (int)GetNum(r.root, "total_pickups");
            break;
        }
        case kJobPickups: {
            SecTimer st(kSecPickups);
            BYTE* pk = GetObj(r.root, "pickupArrayOb");
            for (; pk && g_job.next <= g_job.total && g_job.next <= 200 && s.pickupCount < kGsMaxPickups; ++g_job.next) {
                if (OverBudget()) return true;
                BYTE* o = GetObj(pk, Indexed("pickup", g_job.next));
                if (!o) continue;
                GsThing& t = s.pickups[s.pickupCount++];
                t.x = GetNum(o, "x"); t.y = GetNum(o, "y");
                t.kind = (int)GetNum(o, "item_type");
                t.weaponType = (int)GetNum(o, "weapon_type");
                t.gem = (int)GetNum(o, "gem_type");
                t.onScreen = OnScreen(s, t.x);
            }
            g_job.phase = kJobRack; g_job.next = 2;
            break;
        }
        case kJobRack: {      // blacksmith weapon wall; static, so read fully at most every 3 s
            static GsRack s_cache; static BYTE* s_for = nullptr; static DWORD s_at = 0;
            if (!r.game2) { g_job.phase = kJobDoors; break; }
            DWORD tnow = GetTickCount();
            if (g_job.next == 2 && s_for == r.game2 && tnow - s_at < 3000) { s.rack = s_cache; g_job.phase = kJobDoors; break; }
            SecTimer st(kSecObjects);
            if (g_job.next == 2) {
                s.rack = GsRack();
                BYTE* ctr = GetObj(r.game2, "counter");
                if (!ctr || !GetObj(r.game2, Indexed("w", 2))) {   // not the blacksmith
                    s_cache = s.rack; s_for = r.game2; s_at = tnow; g_job.phase = kJobDoors; break;
                }
                s.rack.present = true;
                s.rack.counterX = ClipProp(ctr, 0x4c, 0); s.rack.counterY = ClipProp(ctr, 0x4d, 0);
            }
            for (; g_job.next <= 86; ++g_job.next) {
                if (OverBudget()) return true;
                BYTE* w = GetObj(r.game2, Indexed("w", g_job.next));
                if (!w || s.rack.n >= kGsMaxRack) continue;
                GsRackItem& it = s.rack.items[s.rack.n++];
                it.id = (short)g_job.next; it.locked = GetBool(w, "locked");
                it.x = ClipProp(w, 0x4c, 0); it.y = ClipProp(w, 0x4d, 0);
            }
            s_cache = s.rack; s_for = r.game2; s_at = tnow;
            g_job.phase = kJobDoors;
            break;
        }
        case kJobDoors: {     // room doors and exit zones (a handful of objects)
            SecTimer st(kSecObjects);
            s.doorCount = 0;
            if (r.game2 && s.inLevel) {
                BYTE* mainObj = GetObj(r.root, "main");
                s.portalsActive = mainObj ? GetBool(mainObj, "portals_active") : false;
                if (mainObj) {   // f_SZ_PlayerWithinSafeScreen: players stop at left + safe*scale_mod / right - safe*scale_mod
                    float L = GetNum(mainObj, "left", 0), R = GetNum(mainObj, "right", 0);
                    float safe = GetNum(mainObj, "safe_screen_size", 40), sm = GetNum(mainObj, "scale_mod", 1);
                    if (sm <= 0 || sm > 4) sm = 1;
                    float viewL = -s.gameX, viewR = -s.gameX + s.screenW;
                    if (R - L > 200 && fabsf(L - viewL) < 1500 && fabsf(R - viewR) < 1500) {
                        s.edgesKnown = true; s.edgeL = L + safe * sm; s.edgeR = R - safe * sm;
                    }
                }
                s.spawnPortal = (int)GetNum(r.root, "spawn_portal_num");
                s.bossFight = GetBool(r.root, "boss_fight");
                int np = (int)GetNum(r.root, "num_portals"); if (np > 4) np = 4;
                for (int n = 1; n <= np && s.doorCount < kGsMaxDoors; ++n) {
                    BYTE* d = GetObj(r.game2, Indexed("door", n));
                    if (!d) continue;
                    GsDoor& o = s.doors[s.doorCount++]; o.kind = 1; o.num = n;
                    o.x = ClipProp(d, 0x4c, 0); o.y = ClipProp(d, 0x4d, 0);
                    BYTE* pt = GetObj(r.root, Indexed("portal", n));
                    o.open = pt && GetBool(pt, "open");
                }
                int ne = (int)GetNum(r.root, "exits_total"); if (ne > 16) ne = 16;
                BYTE* ex = ne > 0 ? GetObj(r.root, "exits") : nullptr;
                for (int n = 1; ex && n <= ne && s.doorCount < kGsMaxDoors; ++n) {
                    BYTE* z = GetObj(ex, Indexed("s", n));
                    if (!z) continue;
                    GsDoor& o = s.doors[s.doorCount++]; o.kind = 2; o.num = n;
                    o.x = GetNum(z, "x"); o.y = GetNum(z, "y"); o.w = GetNum(z, "w"); o.h = GetNum(z, "h");
                    o.open = !GetBool(z, "dug");
                }
                // P1's walk-in spot for the door we came through (f_PlayersEnter: p1_start or p1_start<n>)
                BYTE* st1 = GetObj(r.game2, s.spawnPortal > 1 ? Indexed("p1_start", s.spawnPortal) : "p1_start");
                if (st1) { s.startKnown = true; s.startX = ClipProp(st1, 0x4c, 0); s.startY = ClipProp(st1, 0x4d, 0); }
            }
            {   // princess brawl: find the kiss princess (the clip whose kiss watcher set "achievement") once per room
                static BYTE* s_pr = nullptr; static BYTE* s_for = nullptr; static BYTE* s_cur = nullptr; static bool s_scanDone = false;
                if (r.game2 != s_for) { s_for = r.game2; s_pr = nullptr; s_cur = nullptr; s_scanDone = false; }
                if (s.vsFight && r.game2) {
                    WORD id = Name("achievement");
                    if (s_pr && !TableFind(s_pr + 4, id)) s_pr = nullptr;
                    if (!s_pr && id) {
                        if (s_scanDone) { s_scanDone = false; s_cur = nullptr; }      // rescan (it may appear later)
                        bool done = false;
                        s_pr = FindChildWithProp(r.game2, id, &s_cur, 400, &done);
                        if (done) s_scanDone = true;
                        if (s_pr) LogDiag("state: princess found (kiss clip) at (%d,%d)", (int)GetNum(s_pr, "x", ClipProp(s_pr, 0x4c, 0)), (int)GetNum(s_pr, "y", ClipProp(s_pr, 0x4d, 0)));
                    }
                    if (s_pr) { s.princessKnown = true; s.princessX = GetNum(s_pr, "x", ClipProp(s_pr, 0x4c, 0)); s.princessY = GetNum(s_pr, "y", ClipProp(s_pr, 0x4d, 0)); }
                }
            }
            g_job.phase = kJobRide; g_job.next = 1;
            break;
        }
        case kJobRide: {      // v0.6.2: mounts, free animal orbs, the deer chase's logs (all budgeted, resumable by stage)
            SecTimer st(kSecObjects);
            if (!r.game2 || !s.inLevel) { s.projCount = 0; g_job.phase = kJobBsp; g_job.next = 0; break; }
            // stage 1: mounts (a handful)
            if (g_job.next == 1) {
                s.mountCount = 0;
                static const char* kMt[4] = { "horse", "mount2", "mount3", "mount4" };
                static const char* kTot[4] = { "total_horses", "total_mount2", "total_mount3", "total_mount4" };
                for (int t = 0; t < 4; ++t) {
                    int tot = (int)GetNum(r.root, kTot[t], 0); if (tot > 6) tot = 6;
                    for (int i = 1; i <= tot && s.mountCount < kGsMaxMounts; ++i) {
                        BYTE* m = GetObj(r.game2, Indexed(kMt[t], i));
                        if (!m || !GetBool(m, "active")) continue;
                        GsMount& M = s.mounts[s.mountCount++];
                        M.ptr = (DWORD)(uintptr_t)m;
                        M.x = GetNum(m, "x", ClipProp(m, 0x4c, 0)); M.y = GetNum(m, "y", ClipProp(m, 0x4d, 0));
                        M.h = GetNum(m, "h", 0); M.type = (int)GetNum(m, "mount_type", t + 1);
                        for (int k = 0; k < 4; ++k) if (s.players[k].present && s.players[k].horsePtr == M.ptr) M.ridden = true;
                        if (!M.ridden) if (BYTE* rd = GetObj(m, "rider")) {        // f_HorseWaitCheck sets rider; it stays set after a dismount
                            if (GetObj(rd, "horse") == m && GetBool(rd, "alive")) { M.ridden = true; M.enemyRider = !GetBool(rd, "human"); } }
                        M.onScreen = OnScreen(s, M.x);
                    }
                }
                g_job.next = 2;
                if (OverBudget()) return true;
            }
            // stage 2+: animals (game["animal"+i], up to 32 in one level): free orbs only; next = 2 + i
            if (g_job.next < 1000) {
                int tot = (int)GetNum(r.root, "total_animals", 0); if (tot > 32) tot = 32;
                if (g_job.next == 2) s.animalCount = 0;
                for (int i = g_job.next - 1; i <= tot && s.animalCount < kGsMaxAnimals; ++i) {
                    if (OverBudget()) { g_job.next = i + 1; return true; }
                    BYTE* an = GetObj(r.game2, Indexed("animal", i));
                    if (!an || !GetBool(an, "active")) continue;
                    if ((int)GetNum(an, "state", -1) != 150 || GetObj(an, "owner")) continue;   // ignore_timer > 0 too: it'll be free in a moment (bots must step away now)
                    GsAnimal& A = s.animals[s.animalCount++];
                    A.x = GetNum(an, "x", ClipProp(an, 0x4c, 0)); A.y = GetNum(an, "y", ClipProp(an, 0x4d, 0));
                    A.type = (int)GetNum(an, "animal_type", 0); A.unlock = GetBool(an, "unlock"); A.onScreen = OnScreen(s, A.x);
                }
                g_job.next = 1000;
            }
            // v0.6.4 stage: enemy projectiles in the fx pool (see gamestate.h); next = 2000 + i.
            // Always scan (not only when enemies are on screen): LEVEL58 pipe emitters
            // (industrial_poison, f_AddNeutral) can fire in an empty room.
            if (g_job.next < 3000) {
                static float s_px[221]; static DWORD s_pt[221];
                if (g_job.next < 2000) { g_job.next = 2001; s.projCount = 0; s.poisonCount = 0; }
                int tot = (int)GetNum(r.root, "total_fx", 0); if (tot > 220) tot = 220;
                for (int i = g_job.next - 2000; i <= tot; ++i) {
                    if ((i & 15) == 0 && OverBudget()) { g_job.next = 2000 + i; return true; }
                    BYTE* fx = GetObj(r.game2, Indexed("fx", i));
                    if (!fx) continue;
                    BYTE* sh = GetObj(fx, "shadow_pt");
                    if (!sh || !GetBool(sh, "active")) { s_pt[i] = 0; continue; }
                    float sx = GetNum(fx, "speed_x", 0);
                    if (fabsf(sx) < 1) { s_pt[i] = 0; continue; }
                    float grav = GetNum(fx, "gravity", 0), pow = GetNum(fx, "attack_pow", 0);
                    bool poison = (grav <= 0 && fabsf(sx) >= 10 && fabsf(sx) <= 14 && pow >= 40);
                    AsVal it;
                    if (Get(fx, "item_type", it) && it.type == kTStr) {
                        const char* p = nullptr;
                        if (it.obj && SafeStr((char*)it.obj, 64)) p = (char*)it.obj;
                        else if (it.bits && SafeStr((const char*)(uintptr_t)it.bits, 64)) p = (const char*)(uintptr_t)it.bits;
                        if (p && strstr(p, "industrial_poison")) poison = true;
                    }
                    BYTE* ow = GetObj(fx, "owner");
                    if (!poison) {
                        bool arenaArrow = s.arenaBattle && ow;   // v0.7.2: in an arena every arrow is a player's
                        if (!ow || ((GetBool(ow, "human") || GetBool(ow, "npc")) && !arenaArrow)) { s_pt[i] = 0; continue; }
                        if (GetBool(fx, "unblockable") || GetBool(fx, "splashattack")) { s_pt[i] = 0; continue; }
                    }
                    float x = GetNum(fx, "x", ClipProp(fx, 0x4c, 0)), y = GetNum(fx, "y", ClipProp(fx, 0x4d, 0));
                    float vx = sx * 30.f;
                    DWORD dt = s.tick - s_pt[i];
                    if (s_pt[i] && dt >= 15 && dt < 400) { float m = (x - s_px[i]) * 1000.f / dt; if (m * sx > 0) vx = m; else if (fabsf(x - s_px[i]) < 1) vx = 0; }
                    s_px[i] = x; s_pt[i] = s.tick;
                    bool on = OnScreen(s, x);
                    if (poison && !on) {   // blobs spawn just past the right edge
                        float el = s.edgesKnown ? s.edgeL : -s.gameX, er = s.edgesKnown ? s.edgeR : -s.gameX + s.screenW;
                        on = x > el - 80 && x < er + 80;
                    }
                    if (vx == 0 || !on || s.projCount >= kGsMaxProjs) continue;
                    auto& P = s.projs[s.projCount++];
                    P.x = x; P.y = y; P.vx = vx; P.w = GetNum(fx, "w", 10); P.type = i; P.poison = poison; P.owner = (s.arenaBattle && ow) ? (int)GetNum(ow, "player_num", 0) : 0;
                    if (poison) ++s.poisonCount;
                }
                g_job.next = 3000;
            }
            // last stage: the deer chase (rolling logs, the troll)
            if (s.autoRun || s.level == 22) {
                static const char* kLg[3] = { "log1", "log2", "log3" };
                for (int i = 0; i < 3; ++i) {
                    GsLog& L = s.logs[i]; L = GsLog();
                    BYTE* lg = GetObj(r.game2, kLg[i]);
                    if (!lg) continue;
                    L.present = true;
                    L.x = ClipProp(lg, 0x4c, GetNum(lg, "x", 0)); L.y = ClipProp(lg, 0x4d, GetNum(lg, "y", 0));
                    L.frame = (int)ClipProp(lg, 0x50, GetNum(lg, "frame", 0));
                    if (BYTE* hz = GetObj(lg, "hitzone")) {
                        L.hz = true;
                        L.hzX = ClipProp(hz, 0x4c, GetNum(hz, "x", 0)); L.hzY = ClipProp(hz, 0x4d, GetNum(hz, "y", 0));
                        L.hzW = ClipProp(hz, 0x54, GetNum(hz, "w", 0)); L.hzH = ClipProp(hz, 0x55, GetNum(hz, "h", 0));
                        if (L.hzW <= 0 || L.hzH <= 0) L.hz = false;
                    }
                    BYTE* tp = GetObj(lg, "top"); BYTE* bt = GetObj(lg, "bottom");
                    if (tp && bt) { L.gap = true; L.topY = ClipProp(tp, 0x4d, GetNum(tp, "y", 0)); L.bottomY = ClipProp(bt, 0x4d, GetNum(bt, "y", 0)); }
                }
                if (BYTE* mo = GetObj(r.game2, "monster")) { s.monsterKnown = true; s.monsterX = GetNum(mo, "x", ClipProp(mo, 0x4c, 0)); }
            }
            s.river = s.level == 23 || (s.level == 102 && GetObj(r.game2, "kingboat"));
            s.catKnown = s.boatKnown = s.hairOn = false;
            if (s.river) {            // v0.6.3 Catfish fight
                if (BYTE* bt = GetObj(r.game2, "kingboat")) { s.boatKnown = true; s.boatX = GetNum(bt, "x", ClipProp(bt, 0x4c, 0)); s.boatY = ClipProp(bt, 0x4d, GetNum(bt, "y", 0)); }
                BYTE* cb = GetObj(r.game2, "boss");
                if (cb && s.boatKnown && GetBool(cb, "active") && GetNum(cb, "health", 0) > 0) {
                    static float s_px = 0; static DWORD s_pt = 0;
                    s.catKnown = true; s.catX = GetNum(cb, "x", ClipProp(cb, 0x4c, 0)); s.catY = GetNum(cb, "y", ClipProp(cb, 0x4d, 0));
                    s.catHp = GetNum(cb, "health", 0); s.catHpMax = GetNum(cb, "health_max", 1); if (s.catHpMax <= 0) s.catHpMax = 1;
                    s.catMode = (int)GetNum(cb, "mode", 0); s.catStun = (int)GetNum(cb, "stun_timer", 0); s.catBusy = GetBool(cb, "busy");
                    s.catDefY = GetNum(cb, "default_y", s.catY);
                    s.catMoveDir = (s.tick - s_pt < 300 && fabsf(s.catX - s_px) > 25) ? (s.catX > s_px ? 1 : -1) : 0;   // charging (20 px/frame)
                    s_px = s.catX; s_pt = s.tick;
                }
                if (BYTE* hb = GetObj(r.game2, "punch1_1")) if (GetBool(hb, "active")) {
                    s.hairOn = true; s.hairX = GetNum(hb, "x", ClipProp(hb, 0x4c, 0)); s.hairY = ClipProp(hb, 0x4d, GetNum(hb, "y", 0)); }
            }
            if (s.level == 28) {   // v0.6.5: named clips (objectN + f_Shoot never found these live on 2026-11-28)
                static const char* kCa[2] = { "catapult1", "catapult2" };
                for (int i = 0; i < 2 && s.catapultCount < 6; ++i) if (BYTE* o = GetObj(r.game2, kCa[i])) {
                    float x = GetNum(o, "x", ClipProp(o, 0x4c, 0)), y = GetNum(o, "y", ClipProp(o, 0x4d, 0));
                    bool dup = false;
                    for (int k = 0; k < s.catapultCount; ++k)
                        if (fabsf(s.catapults[k].x - x) < 4 && fabsf(s.catapults[k].y - y) < 4) dup = true;
                    if (dup) continue;
                    auto& C = s.catapults[s.catapultCount++];
                    C.x = x; C.y = y; C.frame = (int)ClipProp(o, 0x50, 0); C.npc = GetBool(o, "npc");
                    C.ready = !C.npc && (C.frame == 5 || (C.frame == 0 && !GetBool(o, "active"))); }
                static int s_miss = 0;
                if (!s.catapultCount) {
                    if (++s_miss == 1 || s_miss == 40)
                        LogDiag("state: level 28: no catapults found (object_index %d); catapult1 %s catapult2 %s",
                            s.objectIndex, GetObj(r.game2, "catapult1") ? "yes" : "missing",
                            GetObj(r.game2, "catapult2") ? "yes" : "missing");
                } else s_miss = 0;
            }
            {   // v0.6.4 ripoff doors
                s.ripoffCount = 0;
                int tot = (int)GetNum(r.root, "ripoffs_total", 0); if (tot > 4) tot = 4;
                BYTE* ro = tot > 0 ? GetObj(r.root, "ripoffs") : nullptr;
                for (int i = 1; ro && i <= tot; ++i) if (BYTE* z = GetObj(ro, Indexed("s", i))) if (BYTE* rp = GetObj(z, "ripoff")) {
                    auto& R = s.ripoffs[s.ripoffCount++];
                    R.x = GetNum(rp, "x", 0); R.y = GetNum(rp, "y", 0); R.w = GetNum(rp, "w", 30); R.h = GetNum(rp, "h", 20);
                    R.active = GetBool(z, "active"); R.busy = GetBool(z, "busy");
                    R.ready = R.active && !R.busy; }
            }
            {   // dig spots (_root.shovelspots) and LEVEL41 shovel pickups (p_game.shovel1..4)
                s.digCount = 0;
                int tot = (int)GetNum(r.root, "shovelspots_total", 0); if (tot > kGsMaxDigs) tot = kGsMaxDigs;
                BYTE* ss = tot > 0 ? GetObj(r.root, "shovelspots") : nullptr;
                for (int i = 1; ss && i <= tot && s.digCount < kGsMaxDigs; ++i)
                    if (BYTE* z = GetObj(ss, Indexed("s", i))) {
                        auto& D = s.digs[s.digCount++];
                        D.x = GetNum(z, "x", ClipProp(z, 0x4c, 0));
                        D.y = GetNum(z, "y", ClipProp(z, 0x4d, 0));
                        D.dug = GetBool(z, "dug");
                        D.onScreen = OnScreen(s, D.x);
                    }
                s.shovelItemCount = 0;
                if (r.game2) {
                    for (int i = 1; i <= 4 && s.shovelItemCount < 4; ++i)
                        if (BYTE* sh = GetObj(r.game2, Indexed("shovel", i))) {
                            int fr = (int)ClipProp(sh, 0x50, 0);
                            if (fr <= 1) continue;   // "blank" after f_GetShovel
                            auto& S = s.shovelItems[s.shovelItemCount++];
                            S.x = GetNum(sh, "x", ClipProp(sh, 0x4c, 0));
                            S.y = GetNum(sh, "y", ClipProp(sh, 0x4d, 0));
                            S.onScreen = OnScreen(s, S.x);
                        }
                }
                static int s_digLog = -1;
                if (s.digCount != s_digLog && (s.digCount || s.shovelItemCount)) {
                    s_digLog = s.digCount;
                    LogDiag("state: %d dig spot%s, %d shovel pickup%s", s.digCount, s.digCount == 1 ? "" : "s",
                        s.shovelItemCount, s.shovelItemCount == 1 ? "" : "s");
                }
            }
            if (s.river) {      // v0.6.3 river: rafts log1..4, rocks rock1..4
                static const char* kRf[4] = { "log1", "log2", "log3", "log4" };
                static const char* kRk[4] = { "rock1", "rock2", "rock3", "rock4" };
                s.raftCount = 0; s.rockCount = 0;
                for (int i = 0; i < 4; ++i) if (BYTE* lg = GetObj(r.game2, kRf[i])) {
                    auto& R = s.rafts[s.raftCount++]; R.ptr = (DWORD)(uintptr_t)lg;
                    R.x = GetNum(lg, "x", ClipProp(lg, 0x4c, 0)); R.y = GetNum(lg, "y", ClipProp(lg, 0x4d, 0));
                    R.ridden = false; for (int k = 0; k < 4; ++k) if (s.players[k].present && s.players[k].horsePtr == R.ptr) R.ridden = true;
                    R.onScreen = OnScreen(s, R.x); }
                for (int i = 0; i < 4; ++i) if (BYTE* rk = GetObj(r.game2, kRk[i])) {
                    if (!GetBool(rk, "active")) continue;
                    auto& K = s.rocks[s.rockCount++];
                    K.x = GetNum(rk, "x", ClipProp(rk, 0x4c, 0)); K.y = GetNum(rk, "y", ClipProp(rk, 0x4d, 0)); K.vx = GetNum(rk, "speed_x", -12); K.onScreen = OnScreen(s, K.x); }
            }
            // Parade (LEVEL35): Giant Troll, laser charge/beam, deck corners, conehead bombs
            s.parade = s.level == 35;
            s.paradeTroll = s.paradeCharge = s.paradeBeam = s.paradeDeck = false;
            s.bombLandCount = 0; s.paradeLaser = 0;
            if (s.parade && r.game2) {
                if (BYTE* mo = GetObj(r.game2, "monster")) {
                    s.paradeTrollX = GetNum(mo, "x", ClipProp(mo, 0x4c, 0));
                    s.paradeTrollY = GetNum(mo, "y", ClipProp(mo, 0x4d, 0));
                    s.paradeTrollHp = GetNum(mo, "health", 0);
                    s.paradeTrollHpMax = GetNum(mo, "health_max", 1); if (s.paradeTrollHpMax <= 0) s.paradeTrollHpMax = 1;
                    int mf = (int)ClipProp(mo, 0x50, 0);
                    s.paradeTroll = s.paradeTrollHp > 0 && mf == 2;   // events frame 686: gotoAndStop(2); 960 hides at 1
                    BYTE* b = GetObj(mo, "body"); if (b) b = GetObj(b, "body"); if (b) b = GetObj(b, "body");
                    if (BYTE* laser = b ? GetObj(b, "laser") : nullptr) {
                        s.paradeLaser = (int)ClipProp(laser, 0x50, 0);
                        bool act = GetBool(laser, "active");
                        s.paradeCharge = s.paradeLaser >= 2 && s.paradeLaser <= 60;
                        s.paradeBeam = act || (s.paradeLaser >= 61 && s.paradeLaser < 122);
                    }
                }
                auto corner = [&](const char* n, float& x, float& y) -> bool {
                    BYTE* o = GetObj(r.game2, n); if (!o) return false;
                    x = GetNum(o, "x", ClipProp(o, 0x4c, 0)); y = GetNum(o, "y", ClipProp(o, 0x4d, 0)); return true; };
                float tx, ty, bx, by, rx, ry, qx, qy;
                if (corner("topl", tx, ty) && corner("bottoml", bx, by)) {
                    s.paradeDeck = true; s.paradeTopY = ty; s.paradeBotY = by;
                    s.paradeLeftX = fminf(tx, bx);
                    if (corner("topr", rx, ry) && corner("bottomr", qx, qy)) s.paradeRightX = fmaxf(rx, qx);
                    else s.paradeRightX = s.paradeLeftX + 400;
                }
                ScanLandings(r, s);
                static int s_pf = -1, s_pb = -1; static bool s_pt = false, s_pc = false, s_pbm = false;
                if (s.paradeTroll != s_pt || s.paradeCharge != s_pc || s.paradeBeam != s_pbm || s.paradeLaser != s_pf || s.bombLandCount != s_pb) {
                    s_pt = s.paradeTroll; s_pc = s.paradeCharge; s_pbm = s.paradeBeam; s_pf = s.paradeLaser; s_pb = s.bombLandCount;
                    if (s.paradeTroll || s.paradeCharge || s.paradeBeam || s.bombLandCount)
                        LogDiag("state: parade%s troll%s hp %d/%d at (%d,%d) laser frame %d%s%s%s",
                            s.paradeDeck ? "" : " (no deck clips)",
                            s.paradeTroll ? "" : " not out",
                            (int)s.paradeTrollHp, (int)s.paradeTrollHpMax,
                            (int)s.paradeTrollX, (int)s.paradeTrollY, s.paradeLaser,
                            s.paradeCharge ? " charging" : "", s.paradeBeam ? " BEAM" : "",
                            s.bombLandCount ? " bombs" : "");
                }
            }
            if (!s.parade && s.bossFight && r.game2) {
                ScanLandings(r, s);
                static int s_bl = -1;
                if (s.bombLandCount != s_bl) { s_bl = s.bombLandCount; if (s_bl) LogDiag("state: boss fight: %d landing marker%s (first at %d,%d)", s_bl, s_bl == 1 ? "" : "s", (int)s.bombLands[0].x, (int)s.bombLands[0].y); }
            }
            // Lava geysers: no registry. Budgeted walk of p_game children for geyser=true (LEVEL30/47).
            s.geyserCount = 0;
            if (r.game2 && s.inLevel && (s.level == 30 || s.level == 47)) {
                static BYTE* s_gFor = nullptr; static BYTE* s_gPtrs[24]; static int s_gN = 0;
                static BYTE* s_gCur = nullptr; static bool s_gDone = false; static int s_gLog = -1;
                if (r.game2 != s_gFor) { s_gFor = r.game2; s_gN = 0; s_gCur = nullptr; s_gDone = false; s_gLog = -1; }
                WORD gid = Name("geyser");
                if (gid && !s_gDone) {
                    BYTE* c = s_gCur;
                    if (!c) { if (!Rd(r.game2 + 0xc8, c)) s_gDone = true; }
                    for (int k = 0; c && s_gN < 24 && k < 200; ++k) {
                        if (TableFind(c + 4, gid) && GetBool(c, "geyser")) {
                            bool dup = false;
                            for (int i = 0; i < s_gN; ++i) if (s_gPtrs[i] == c) dup = true;
                            if (!dup) s_gPtrs[s_gN++] = c;
                        }
                        BYTE* nx = nullptr; if (!Rd(c + 0xbc, nx)) { c = nullptr; break; }
                        c = nx;
                    }
                    s_gCur = c;
                    if (!c && !s_gDone) { s_gDone = true; if (s_gN) LogDiag("state: found %d geyser clips", s_gN); }
                }
                int eruptingN = 0;
                for (int i = 0; i < s_gN && s.geyserCount < 24; ++i) {
                    BYTE* g = s_gPtrs[i];
                    if (!g || !gid || !TableFind(g + 4, gid) || !GetBool(g, "geyser")) continue;
                    float x = GetNum(g, "x", ClipProp(g, 0x4c, 0));
                    float y = GetNum(g, "y", ClipProp(g, 0x4d, 0));
                    int fr = (int)ClipProp(g, 0x50, 0);
                    BYTE* zc = GetObj(g, "zone");
                    float half = zc ? ClipProp(zc, 0x54, 0) / 2 : ClipProp(g, 0x54, 0) / 2;
                    if (half < 24) half = 40;
                    if (half > 120) half = 120;
                    bool erupting = zc != nullptr;
                    if (!erupting) {
                        if (s.level == 30 && fr >= 50 && fr < 258) erupting = true;   // windup from frame 50, blast 57-257
                        if (s.level == 47 && fr >= 185 && fr < 392) erupting = true;
                    }
                    auto& G = s.geysers[s.geyserCount++];
                    G.x = x; G.y = y; G.halfW = half; G.frame = fr; G.erupting = erupting;
                    if (erupting) ++eruptingN;
                }
                if (eruptingN != s_gLog) {
                    s_gLog = eruptingN;
                    if (eruptingN) LogDiag("state: %d lava geyser%s erupting (%d clips)", eruptingN, eruptingN == 1 ? "" : "s", s.geyserCount);
                }
            }
            // LEVEL58 (and any room that places them): p_game.spike1..6 crushers.
            s.spikeCount = 0; s.acidRoom = false; s.acidX0 = s.acidX1 = s.walkY = 0;
            if (r.game2 && s.inLevel) {
                static const char* kSp[6] = { "spike1", "spike2", "spike3", "spike4", "spike5", "spike6" };
                float sx0 = 1e9f, sx1 = -1e9f, sy = 0; int ny = 0;
                for (int i = 0; i < 6; ++i) if (BYTE* sp = GetObj(r.game2, kSp[i])) {
                    auto& S = s.spikes[s.spikeCount++];
                    S.x = GetNum(sp, "x", ClipProp(sp, 0x4c, 0));
                    S.y = GetNum(sp, "y", ClipProp(sp, 0x4d, 0));
                    S.frame = (int)ClipProp(sp, 0x50, 0);
                    S.active = GetBool(sp, "active");
                    S.bodyY = 0;
                    if (BYTE* bd = GetObj(sp, "body")) S.bodyY = GetNum(bd, "_y", ClipProp(bd, 0x4d, 0));
                    if (S.x < sx0) sx0 = S.x;
                    if (S.x > sx1) sx1 = S.x;
                    sy += S.y; ++ny;
                }
                if (ny) {
                    s.acidRoom = true;
                    s.walkY = sy / ny;
                    s.acidX0 = sx0 - 80; s.acidX1 = sx1 + 80;
                    static int s_spLog = -1;
                    if (s.spikeCount != s_spLog) {
                        s_spLog = s.spikeCount;
                        LogDiag("state: %d spike crushers, walkway y %d, acid x %d..%d", s.spikeCount, (int)s.walkY, (int)s.acidX0, (int)s.acidX1);
                    }
                }
            }
            g_job.phase = kJobBsp; g_job.next = 0;
            break;
        }
        case kJobBsp: {       // table segments from _root.a_BSP; static per level, so cached by array pointer + length
            static GsSeg s_segs[kGsMaxSegs]; static int s_n = 0; static BYTE* s_arr = nullptr; static WORD s_len = 0; static bool s_done = false; static int s_next = 0;
            SecTimer st(kSecObjects);
            BYTE* arr = s.inLevel ? GetObj(r.root, "a_BSP") : nullptr;
            WORD len = 0; if (arr && ObjType(arr) == kTArray) Rd(arr + 0x24, len); else arr = nullptr;
            if (!arr) { s.segCount = 0; g_job.phase = kJobPublish; break; }
            if (arr != s_arr || len != s_len) { s_arr = arr; s_len = len; s_n = 0; s_done = false; s_next = 0;
                if (len) LogDiag("state: reading the level's floor plan (%d BSP numbers) for tables", (int)len); }
            int sz = (int)GetNum(r.root, "n_bspstructsize", 8); if (sz < 6 || sz > 16) sz = 8;
            while (!s_done) {
                if (OverBudget()) { s.segCount = s_n; memcpy(s.segs, s_segs, sizeof(GsSeg) * s_n); return true; }
                int i = s_next;
                if (i + 5 >= (int)len || s_n >= kGsMaxSegs) {
                    s_done = true;
                    int tops = 0; for (int k = 0; k < s_n; ++k) tops += s_segs[k].type == 1000;
                    if (len) LogDiag("state: floor plan: %d table segments (%d tops)", s_n, tops);
                    break;
                }
                s_next = i + sz;
                AsVal v; if (!ArrayAt(arr, i + 5, v)) continue;
                int type = (int)Num(v, 0);
                if (type != 1000 && type != 1001) continue;
                GsSeg g; g.type = type; AsVal a1, a2, a3, a4;
                if (!ArrayAt(arr, i + 1, a1) || !ArrayAt(arr, i + 2, a2) || !ArrayAt(arr, i + 3, a3) || !ArrayAt(arr, i + 4, a4)) continue;
                g.x1 = Num(a1); g.y1 = Num(a2); g.x2 = Num(a3); g.y2 = Num(a4);
                s_segs[s_n++] = g;
            }
            s.segCount = s_n; memcpy(s.segs, s_segs, sizeof(GsSeg) * s_n);
            g_job.phase = kJobPublish;
            break;
        }
        case kJobMenus: {     // map: the level-up stat screen (a child of _root.loader with stat1..stat4)
            SecTimer st(kSecLobby);
            static BYTE* s_cur = nullptr; static BYTE* s_clip = nullptr; static BYTE* s_for = nullptr;
            if (r.loader != s_for) { s_for = r.loader; s_cur = nullptr; s_clip = nullptr; }
            WORD id4 = Name("stat4");
            if (s_clip && (!id4 || !TableFind(s_clip + 4, id4))) s_clip = nullptr;
            if (!s_clip && id4) { bool done = false; s_clip = FindChildWithProp(r.loader, id4, &s_cur, 256, &done); if (!s_clip && !done) return true; }
            if (s_clip) {
                GsStatScreen& S = s.stat;
                BYTE* hud = GetObj(s_clip, "player");
                S.ready = GetBool(s_clip, "statscreen_ready");
                S.playerNum = (int)GetNum(s_clip, "playernum");
                S.pos = (int)GetNum(s_clip, "pos");
                S.areYouSure = GetBool(s_clip, "areyousure");
                if (hud) { S.points = (int)GetNum(hud, "xpgained"); S.port = (int)GetNum(hud, "port"); }
                static const char* kSt[4] = { "stat1", "stat2", "stat3", "stat4" };
                bool ok = hud != nullptr && S.pos >= 1 && S.pos <= 4;
                for (int i = 0; i < 4; ++i) { BYTE* so = GetObj(s_clip, kSt[i]); if (!so) { ok = false; continue; }
                    S.stat[i] = (int)GetNum(so, "oldstat") + (int)GetNum(so, "newstat"); }
                if (BYTE* hl = GetObj(s_clip, "highlight")) { float v = ClipProp(hl, 0x53 /* _visible */, -1); S.highlightVisible = v < 0 ? -1 : (v != 0); }
                S.active = ok && !S.ready && S.port >= 1 && S.port <= 4;
            }
            if (!s.inLobby) { ReadWorldMap(r, s); ReadArenaMenu(r, s); }   // v0.7.0
            g_job.phase = kJobPublish;
            break;
        }
        case kJobPublish: {
            static int s_entrySeq = 0; static bool s_wasIn = false; static BYTE* s_game2 = nullptr;
            if (s.inLevel && (!s_wasIn || r.game2 != s_game2)) ++s_entrySeq;
            s_wasIn = s.inLevel; s_game2 = r.game2;
            s.entrySeq = s_entrySeq;
        }
            g_fastState = s.inLevel && (((s.autoRun || s.level == 22) && (s.logs[0].present || s.logs[1].present || s.logs[2].present))
                                        || s.projCount > 0);   // v0.6.4: enemy projectiles in flight -> 33 ms snapshots for guarding
            EnterCriticalSection(&g_snapLock);
            g_snap = s; g_haveSnap = true;
            LeaveCriticalSection(&g_snapLock);
            if (s.inLobby) {                    // characters the game offers (unlocked), for the menu
                bool any = false, off[kGsMaxChars] = {};
                for (auto& L : s.lobby) for (int i = 1; i <= L.numChars && i < kGsMaxChars; ++i) if (L.chars[i] < kGsMaxChars) { off[L.chars[i]] = true; any = true; }
                if (any) {
                    bool changed = !g_offeredKnown || memcmp(g_offered, off, sizeof(off)) != 0;
                    memcpy(g_offered, off, sizeof(off)); g_offeredKnown = true;
                    if (changed) GameRosterRefresh();   // custom / downloaded characters appear in the picker
                }
            }
            g_job.phase = kJobIdle;
            static bool s_wasInLevel = false;
            if (s.inLevel && !s_wasInLevel) { Log("state: entered level %d (players' ports %s)", s.level, s.portsFromHud ? "from hudN.port" : "from player clips"); LogSnapshot(s); }
            {   static bool s_wasBoss = false;
                if (s.inLevel) {
                    if (s.bossFight && !s_wasBoss) Log("state: boss fight started (level %d)", s.level);
                    else if (!s.bossFight && s_wasBoss) Log("state: boss fight ended (level %d)", s.level);
                    s_wasBoss = s.bossFight;
                } else if (s_wasBoss) { Log("state: boss fight ended (left the level)"); s_wasBoss = false; }
            }
            {   // every room entry: objects (props/gates/dummies) and the real screen edges
                static int s_dumpSeq = -1;
                if (s.inLevel && s.entrySeq != s_dumpSeq) {
                    s_dumpSeq = s.entrySeq;
                    LogDiag("state: room objects: object_index %d, %d listed%s", s.objectIndex, g_job.dumpN, g_job.fnBarrel ? "" : " (function ids not found: kind by health)");
                    for (int i = 0; i < g_job.dumpN; ++i) LogDiag("state:   %s", g_job.dump[i]);
                    if (s.edgesKnown) LogDiag("state: screen edges for players %d..%d (view %d..%d)", (int)s.edgeL, (int)s.edgeR, (int)-s.gameX, (int)(-s.gameX + s.screenW));
                    else LogDiag("state: screen edges unknown (main.left/right missing); using the view minus 50 px");
                }
            }
            {   // stat screen and princess brawl transitions
                static int s_statKey = -1; static bool s_vs = false;
                int key = s.stat.active ? s.stat.playerNum * 16 + s.stat.port : -1;
                if (key != s_statKey) {
                    s_statKey = key;
                    if (s.stat.active) Log("state: level-up stat screen for player %d (port %d): %d points, stats %d/%d/%d/%d, row %d",
                                           s.stat.playerNum, s.stat.port, s.stat.points, s.stat.stat[0], s.stat.stat[1], s.stat.stat[2], s.stat.stat[3], s.stat.pos);
                    else Log("state: level-up stat screen closed");
                }
                if (s.inLevel && s.vsFight != s_vs) { s_vs = s.vsFight; Log("state: princess brawl %s", s_vs ? "STARTED (players fight each other)" : "over"); }
            }
            if (s.inLevel) {   // v0.6.2: mounts / orbs / deer chase, logged on change so the next run shows the live fields
                static int s_seq = -1, s_nm = -1, s_na = -1; static DWORD s_ride[4] = {}; static bool s_pet[4] = {}, s_auto = false, s_dash[4] = {};
                static int s_logPresent = -1; static DWORD s_logAt = 0;
                bool room = s.entrySeq != s_seq; s_seq = s.entrySeq;
                if (room || s.mountCount != s_nm) {
                    s_nm = s.mountCount;
                    if (s.mountCount || !room) { char b[400]; int n = 0;
                        for (int i = 0; i < s.mountCount && n < 360; ++i) n += snprintf(b + n, sizeof(b) - n, " [type %d at (%d,%d) h %d%s%s]", s.mounts[i].type, (int)s.mounts[i].x, (int)s.mounts[i].y,
                                                                   (int)s.mounts[i].h, s.mounts[i].ridden ? (s.mounts[i].enemyRider ? " ridden by an enemy" : " ridden") : " free", s.mounts[i].onScreen ? " on screen" : "");
                        b[n] = 0; LogDiag("state: mounts %d:%s", s.mountCount, b); }
                }
                if (room || s.animalCount != s_na) {
                    s_na = s.animalCount;
                    if (s.animalCount || !room) { char b[400]; int n = 0;
                        for (int i = 0; i < s.animalCount && n < 360; ++i) n += snprintf(b + n, sizeof(b) - n, " [type %d at (%d,%d)%s%s]", s.animals[i].type, (int)s.animals[i].x, (int)s.animals[i].y,
                                                                    s.animals[i].unlock ? " new" : "", s.animals[i].onScreen ? " on screen" : "");
                        b[n] = 0; LogDiag("state: free animal orbs %d:%s", s.animalCount, b); }
                }
                for (int i = 0; i < 4; ++i) { const GsPlayer& p = s.players[i]; if (!p.present) continue;
                    if (p.horsePtr != s_ride[i]) { s_ride[i] = p.horsePtr; LogDiag("state: P%d %s", p.num, p.horsePtr ? "is riding" : "is on foot");
                        if (p.horsePtr) LogDiag("state:   mount type %d height %d (body_y %d)", p.horseType, (int)p.horseH, (int)p.bodyY); }
                    if (p.hasPet != s_pet[i]) { s_pet[i] = p.hasPet; LogDiag("state: P%d %s an animal orb (unlocks %s 0x%08x)", p.num, p.hasPet ? "has" : "lost", p.animalUnlocksKnown ? "read" : "unknown", p.animalUnlocks); }
                    if (p.dashing != s_dash[i] && p.dashing) LogDiag("state: P%d sprinting (dashing)", p.num);
                    s_dash[i] = p.dashing; }
                { static bool s_bat[4] = {}; for (int i = 0; i < 4; ++i) { const GsPlayer& p = s.players[i]; if (!p.present) continue;
                    if (p.batHead != s_bat[i]) { s_bat[i] = p.batHead; LogDiag("state: P%d %s (player clip frame %d)", p.num, p.batHead ? "is caught by a bat (bathead)" : "is free of the bat", p.clipFrame); } } }
                { static bool s_blob[4] = {}; for (int i = 0; i < 4; ++i) { const GsPlayer& p = s.players[i]; if (!p.present) continue;
                    if (p.blobbed != s_blob[i]) { s_blob[i] = p.blobbed; LogDiag("state: P%d %s (player clip frame %d)", p.num, p.blobbed ? "is engulfed by a slime (blobbed)" : "is free of the slime", p.clipFrame); } } }
                { static bool s_ant[4] = {}; for (int i = 0; i < 4; ++i) { const GsPlayer& p = s.players[i]; if (!p.present) continue;
                    if (p.antlion != s_ant[i]) { s_ant[i] = p.antlion; LogDiag("state: P%d %s (player clip frame %d, captor %s at %d,%d)", p.num, p.antlion ? "is grabbed by a sand worm (antlion)" : "is free of the sand worm", p.clipFrame, p.captor ? "set" : "cleared", (int)p.captorX, (int)p.captorY); } } }
                { static bool s_oc[4] = {}, s_cu[4] = {}; for (int i = 0; i < 4; ++i) { const GsPlayer& p = s.players[i]; if (!p.present) continue;
                    if (p.onCatapult != s_oc[i]) { s_oc[i] = p.onCatapult; LogDiag("state: P%d %s", p.num, p.onCatapult ? "is on the catapult (press a button to fire)" : "left the catapult"); }
                    if (p.catapulted != s_cu[i]) { s_cu[i] = p.catapulted; if (p.catapulted) LogDiag("state: P%d has been launched over the wall", p.num); } } }
                { static int s_cr = -1, s_cf = -1, s_n = -1; int cr = 0, cf = 0;
                    for (int i = 0; i < s.catapultCount; ++i) { cr += s.catapults[i].ready; cf += s.catapults[i].frame; }
                    if (s.catapultCount && (cr != s_cr || cf != s_cf || s.catapultCount != s_n)) {
                        LogDiag("state: catapults %d, %d ready - first at (%d,%d) frame %d%s%s", s.catapultCount, cr,
                            (int)s.catapults[0].x, (int)s.catapults[0].y, s.catapults[0].frame,
                            s.catapults[0].npc ? " npc" : "", s.catapults[0].ready ? " wait" : "");
                        if (s.catapultCount > 1) LogDiag("state:   catapult2 at (%d,%d) frame %d%s%s", (int)s.catapults[1].x, (int)s.catapults[1].y,
                            s.catapults[1].frame, s.catapults[1].npc ? " npc" : "", s.catapults[1].ready ? " wait" : ""); }
                    s_cr = cr; s_cf = cf; s_n = s.catapultCount; }
                { static int s_ro = 0; if (s.ripoffCount != s_ro) { s_ro = s.ripoffCount;
                    if (s.ripoffCount) LogDiag("state: ripoff door at (%d,%d) box %dx%d (only a beefy player can break it)", (int)s.ripoffs[0].x, (int)s.ripoffs[0].y, (int)s.ripoffs[0].w, (int)s.ripoffs[0].h); } }
                { static int s_np = 0; static DWORD s_npAt = 0;
                    if ((s.projCount > 0) != (s_np > 0) && s.tick - s_npAt > 3000) { s_npAt = s.tick;
                        if (s.projCount) LogDiag("state: enemy projectile in flight: fx%d at (%d,%d) %d px/s (%d in flight)", s.projs[0].type, (int)s.projs[0].x, (int)s.projs[0].y, (int)s.projs[0].vx, s.projCount); }
                    s_np = s.projCount; }
                if (s.catKnown) { static int s_m = -99, s_st = -1; static bool s_h = false;
                    if (s.catMode != s_m || (s.catStun > 0) != (s_st > 0) || s.hairOn != s_h) { s_m = s.catMode; s_st = s.catStun; s_h = s.hairOn;
                        LogDiag("state: catfish mode %d stun %d busy %d hp %d/%d at (%d,%d) lane %d; boat (%d,%d)%s", s.catMode, s.catStun, (int)s.catBusy, (int)s.catHp, (int)s.catHpMax,
                            (int)s.catX, (int)s.catY, (int)s.catDefY, (int)s.boatX, (int)s.boatY, s.hairOn ? " HAIRBALL" : ""); } }
                if (s.river) { static int s_rf = -1, s_rk = -1; static DWORD s_rAt = 0;
                    if (s.raftCount != s_rf || s.rockCount != s_rk || s.tick - s_rAt > 10000) { s_rf = s.raftCount; s_rk = s.rockCount; s_rAt = s.tick;
                        char b[300]; int n = 0;
                        for (int i = 0; i < s.raftCount && n < 260; ++i) n += snprintf(b + n, sizeof(b) - n, " raft(%d,%d)%s", (int)s.rafts[i].x, (int)s.rafts[i].y, s.rafts[i].ridden ? "*" : "");
                        for (int i = 0; i < s.rockCount && n < 260; ++i) n += snprintf(b + n, sizeof(b) - n, " rock(%d,%d v%d)", (int)s.rocks[i].x, (int)s.rocks[i].y, (int)s.rocks[i].vx);
                        b[n] = 0; LogDiag("state: river: %d rafts, %d rocks:%s", s.raftCount, s.rockCount, b); } }
                if (s.autoRun != s_auto) { s_auto = s.autoRun; LogDiag("state: AutoRun %s (level %d)%s", s_auto ? "ON: forced ride, A = deer jump" : "off", s.level, s.monsterKnown ? " troll found" : ""); }
                int lp = (s.logs[0].present ? 1 : 0) | (s.logs[1].present ? 2 : 0) | (s.logs[2].present ? 4 : 0);
                if (lp && (lp != s_logPresent || s.tick - s_logAt > 4000)) { s_logPresent = lp; s_logAt = s.tick;
                    for (int i = 0; i < 3; ++i) { const GsLog& L = s.logs[i]; if (!L.present) continue;
                        LogDiag("state: log%d at (%d,%d) frame %d hitzone %s (%d,%d %dx%d)%s troll x %d", i + 1, (int)L.x, (int)L.y, L.frame, L.hz ? "yes" : "no", (int)L.hzX, (int)L.hzY, (int)L.hzW, (int)L.hzH,
                            L.gap ? " has a depth gap (top/bottom)" : "", (int)s.monsterX); } }
            }
            static bool s_rackLogged = false;
            if (s.rack.present && !s_rackLogged) {
                s_rackLogged = true;
                int unl = 0; for (int i = 0; i < s.rack.n; ++i) unl += !s.rack.items[i].locked;
                LogDiag("state: blacksmith weapon wall: %d weapons (%d unlocked), counter at (%d,%d)", s.rack.n, unl, (int)s.rack.counterX, (int)s.rack.counterY);
            } else if (!s.rack.present && s.inLevel) s_rackLogged = false;
            s_wasInLevel = s.inLevel;
            if (g_BotConfig.diagnostics && s.tick - g_lastLogAt >= 3000 && (s.inLevel || s.inLobby)) {
                g_lastLogAt = s.tick;
                LogSnapshot(s);
            }
            break;
        }
    }
    return true;
}

// ---------------------------------------------------------------- hook (MovieClip::CallMethod)
// Pass-through detour: remembers recently seen VM contexts (a ring of 8, written only when the context
// changes) and counts calls. No call, no lock, no reads besides its own stack.
extern "C" {
void* g_cbCallMethodOrig = nullptr;
volatile void* g_cbCtxLast = nullptr;
volatile DWORD g_cbCalls = 0;
volatile DWORD g_cbRingPos = 0;
void* volatile g_cbRing[8] = {};
}
__asm__(
    ".text\n"
    ".globl _CastleBots_CallMethodDetour\n"
    "_CastleBots_CallMethodDetour:\n"
    "    pushl %eax\n"
    "    movl 8(%esp), %eax\n"            // ctx (first stack argument)
    "    cmpl _g_cbCtxLast, %eax\n"
    "    je 1f\n"
    "    movl %eax, _g_cbCtxLast\n"
    "    pushl %ecx\n"
    "    movl _g_cbRingPos, %ecx\n"
    "    andl $7, %ecx\n"
    "    movl %eax, _g_cbRing(,%ecx,4)\n"
    "    incl _g_cbRingPos\n"
    "    popl %ecx\n"
    "1:  incl _g_cbCalls\n"
    "    popl %eax\n"
    "    jmp *_g_cbCallMethodOrig\n"
);
extern "C" void CastleBots_CallMethodDetour();

// Known contexts: which one is the game movie.
struct CtxInfo { BYTE* ctx; int status; DWORD checkedAt; bool logged; };   // status 0 unknown, 1 game, 2 other
static CtxInfo g_ctxs[8];
static BYTE* g_ctxMain = nullptr;
static DWORD g_ctxLockedAt = 0;
static DWORD g_ctxMainFailAt = 0;
static bool g_hookOk = false;
static DWORD g_lastJobAt = 0;
static DWORD g_statAt = 0, g_statCalls0 = 0, g_statFrames = 0, g_statWorkFrames = 0, g_statJobs = 0, g_statVq = 0, g_statOver = 0;
static double g_statTotalMs = 0, g_statMaxMs = 0;

static CtxInfo* CtxFind(BYTE* c) {
    for (auto& i : g_ctxs) if (i.ctx == c) return &i;
    return nullptr;
}
static void CtxCollect() {
    for (int k = 0; k < 8; ++k) {
        BYTE* c = (BYTE*)g_cbRing[k];
        if (!c || CtxFind(c)) continue;
        CtxInfo* slot = nullptr;
        for (auto& i : g_ctxs) if (!i.ctx) { slot = &i; break; }
        if (!slot)   // full: reuse the oldest-checked non-game entry (stale contexts must not block new ones)
            for (auto& i : g_ctxs) if (i.status >= 2 && (!slot || i.checkedAt < slot->checkedAt)) slot = &i;
        if (slot) { slot->ctx = c; slot->status = 0; slot->checkedAt = 0; slot->logged = false; }
    }
}

// Cheap test of one candidate context, no name index: read the root's property-table ids and
// top-level child name ids and look their strings up directly in the context's names table.
// Logs what it saw once per context so a failed lock can be diagnosed from the log.
static int CtxHasLoader(CtxInfo& ci) {   // 1 game movie, 0 not, -1 unreadable (never retest)
    BYTE* ctx = ci.ctx;
    BYTE* T = nullptr; BYTE* root = nullptr; DWORD count = 0; char** strs = nullptr;
    bool okT = Rd(ctx + 0x2f2c, T) && T && Rd(T + 0x14, count) && Rd(T + 0x1c, strs) && count && count <= 65535 &&
               Readable(strs, count * sizeof(char*));
    bool okR = Rd(ctx + 0x58, root) && root;
    auto nameOf = [&](WORD id) -> const char* {
        if (!okT || !id || id >= count) return "?";
        const char* p = strs[id];
        return (p && SafeStr(p, 64)) ? p : "?";
    };
    bool found = false;
    char props[200] = "", kids[200] = "";
    int po = 0, ko = 0;
    DWORD rtype = okR ? ObjType(root) : 0;
    if (okT && okR) {
        DWORD hdr[2];
        if (Rd(root + 4, hdr) && hdr[0] && hdr[0] <= 4096 && Readable((BYTE*)(uintptr_t)hdr[1], hdr[0] * 8)) {
            BYTE* arr = (BYTE*)(uintptr_t)hdr[1];
            for (DWORD k = 0; k < hdr[0]; ++k) {
                const char* n = nameOf(*(WORD*)(arr + k * 8));
                if (!strcmp(n, "loader") || !strcmp(n, "o_game")) found = true;
                if (k < 10 && po < 180) po += _snprintf(props + po, sizeof(props) - po, "%s%s", k ? "," : "", n);
            }
        }
        BYTE* c = nullptr;
        if (Rd(root + 0xc8, c)) {
            for (int k = 0; c && k < 64; ++k) {
                WORD n = 0;
                if (!Rd(c + 0xb2, n)) break;
                const char* nm = nameOf(n);
                if (!strcmp(nm, "loader") || !strcmp(nm, "o_game")) found = true;
                if (k < 10 && ko < 180) ko += _snprintf(kids + ko, sizeof(kids) - ko, "%s%s", k ? "," : "", nm);
                if (!Rd(c + 0xbc, c)) break;
            }
        }
    }
    if (!ci.logged) {
        ci.logged = true;
        props[sizeof(props) - 1] = kids[sizeof(kids) - 1] = 0;
        LogDiag("state: candidate context %p: names %p (%lu) root %p type 0x%lx | root props [%s] | children [%s] | loader %s",
            ctx, okT ? T : nullptr, (unsigned long)(okT ? count : 0), okR ? root : nullptr, (unsigned long)rtype, props, kids, found ? "YES" : "no");
    }
    if (found) return 1;
    return (!okT && !okR) ? -1 : 0;
}

// Pick the context to work on this frame: the game movie if known; otherwise test candidates
// (cheaply, a few per frame) and lock onto the first one whose root has "loader".
static BYTE* CtxChoose(DWORD now) {
    if (g_ctxMain) return g_ctxMain;
    CtxCollect();
    int tested = 0;
    for (auto& i : g_ctxs) {
        if (!i.ctx || tested >= 3) continue;
        if (i.status == 1) { g_ctxMain = i.ctx; return i.ctx; }
        if (i.status == 0 || (i.status == 2 && now - i.checkedAt > 5000)) {
            ++tested;
            i.checkedAt = now;
            int res = CtxHasLoader(i);
            if (res < 0) { i.status = 3; continue; }
            if (res > 0) {
                i.status = 1; g_ctxMain = i.ctx; g_ctxLockedAt = now ? now : 1;
                Log("state: locked onto game context %p", i.ctx);
                return i.ctx;
            }
            i.status = 2;
        }
    }
    return nullptr;
}

// Circuit breaker: if our average cost over 2 s ever exceeds 1 ms per game frame, reading is
// switched off for the rest of the session (bots fall back to blind join/pick).
static bool g_disabled = false;
static DWORD g_cbWinAt = 0, g_cbWinFrames = 0;
static int g_badWindows = 0;
static double g_cbWinMs = 0;

bool GameStateDisabled() { return g_disabled || !g_hookOk; }

// ---------------------------------------------------------------- engine UI state (pause/menus)
// castle.exe app object = *(image + 0x391294) (the native GetFlashGlobal reads app+0x814, an MSVC
// std::map<ushort,int> keyed by fixed name ids). Pausing (FUN_0050a1d0) ORs a reason into app+0x3c,
// sets app+0x7ac to the pause screen and sets byte (main context)+0x2f3d = 1; unpausing clears them.
// The main context is *(*(app+0x190)+0x70), which must equal our locked game context.
static void* g_testApp = nullptr;
void GameStateTestSetApp(void* app) { g_testApp = app; }
struct GameUi {
    int ctxPaused = -1; bool appOk = false; DWORD mask = 0; DWORD screen = 0;
    int port[4] = { -1, -1, -1, -1 }; int pausePlayer = -1, menu = -1, loading = -1, map = -1, lobby = -1, hudHidden = -1, noPause = -1;
    bool operator!=(const GameUi& o) const {
        if (ctxPaused != o.ctxPaused || appOk != o.appOk || mask != o.mask || screen != o.screen || pausePlayer != o.pausePlayer ||
            menu != o.menu || loading != o.loading || map != o.map || lobby != o.lobby || hudHidden != o.hudHidden || noPause != o.noPause) return true;
        for (int i = 0; i < 4; ++i) if (port[i] != o.port[i]) return true;
        return false;
    }
};
static GameUi g_ui, g_uiLogged;
static bool g_maskSeen0 = false, g_screenSeen0 = false, g_menuSeen0 = false, g_mapSeen0 = false;
static bool MapGet(BYTE* map, WORD key, int& v) {
    BYTE* head = nullptr; BYTE* node = nullptr;
    if (!Rd(map, head) || !head || !Rd(head + 4, node)) return false;
    for (int depth = 0; depth < 40 && node && node != head; ++depth) {
        BYTE nil = 1; WORD k = 0;
        if (!Rd(node + 0xd, nil) || nil) return false;
        if (!Rd(node + 0x10, k)) return false;
        if (k == key) { int val; if (!Rd(node + 0x14, val)) return false; v = val; return true; }
        if (!Rd(node + (k < key ? 8 : 0), node)) return false;
    }
    return false;
}
static volatile LONG g_pauseOwner = -1;
static volatile LONG g_uiLobbyRaw = -1, g_uiMapRaw = -1, g_uiMenuRaw = -1;
static volatile LONG g_uiExitRaw = -1;   // v0.7.2c g_bExitGame
int GameUiLobbyFlag() { return (int)g_uiLobbyRaw; }
int GameUiExitFlag() { return (int)g_uiExitRaw; }   // v0.7.2c native g_bExitGame (key 0x113): set when the game quits to the title menu
int GameUiMapFlag() { return (int)g_uiMapRaw; }     // native g_bMap: 1 on the world map (MAP/MAP_NEW) and in character select
int GameUiMenuFlag() { return (int)g_uiMenuRaw; }   // native g_bMenu: 1 in the arena menu, quit/end screens
void GameStateTestSetLobbyFlag(int v) { InterlockedExchange(&g_uiLobbyRaw, v); }
void GameStateTestSetMapFlags(int map, int menu) { InterlockedExchange(&g_uiMapRaw, map); InterlockedExchange(&g_uiMenuRaw, menu); }
static void* g_testMgr = nullptr;
void GameStateTestSetMgr(void* mgr) { g_testMgr = mgr; }
int GameUiPauseOwnerPad() { return (int)g_pauseOwner; }
// v0.7.1 primary user pad. GameManager (*(image+0x391284)) +0x114/+0x118 = the "primary" game pad that owns the
// native menus (title menu etc.). A mouse message (0x4c4b50: WM_MOUSEMOVE/LBUTTONDOWN/UP) sets it to pad 3 (the
// keyboard/mouse pad), and 0x4f44e0 keeps it as long as that pad is connected with a gamepad driver (type 2). In the
// vanilla game pad 3 is the keyboard alone, so it falls back to the first real controller; with the P4 bot's
// virtual pad on pad 3 it stays there, and the human's controller is ignored in the menus (keyboard still works,
// because the keyboard feeds pad 3). Rule: the primary pad must never be a bot pad while a human controller is connected.
int PrimaryPadFix(int cur, const bool connected[4], const bool isBot[4]) {
    if (cur < 0 || cur > 3 || !isBot[cur]) return -1;
    for (int i = 0; i < 4; ++i) if (connected[i] && !isBot[i]) return i;
    return -1;
}
static void* g_testMgrPrimary = nullptr;
void GameStateTestSetPrimaryMgr(void* mgr) { g_testMgrPrimary = mgr; }
void GuardPrimaryPad() {
    BYTE* mgr = (BYTE*)g_testMgrPrimary;
    if (!mgr && (g_testApp || g_testMgr)) return;   // tests with a fake app: never touch the test exe's memory
    if (!mgr) { BYTE* base = (BYTE*)GetModuleHandleA(nullptr); if (!Rd(base + 0x391284, mgr)) return; }
    if (!mgr) return;
    int cur = -1, cur2 = -1;
    if (!Rd(mgr + 0x114, cur) || !Rd(mgr + 0x118, cur2)) return;
    if (cur < 0 || cur > 4 || cur2 < 0 || cur2 > 4) return;   // not the GameManager we know
    bool conn[4] = {}, bot[4] = {};
    bool anyBot = false;
    for (int i = 0; i < 4; ++i) { unsigned short b; unsigned char st; bool kb; GamePadSampled(i, b, st, conn[i], bot[i], kb); anyBot |= bot[i]; }
    if (!anyBot) return;
    int fix = PrimaryPadFix(cur, conn, bot);
    int fix2 = PrimaryPadFix(cur2, conn, bot);
    if (fix < 0 && fix2 < 0) return;
    int to = fix >= 0 ? fix : fix2;
    cb_safecopy(mgr + 0x114, &to, 4);
    cb_safecopy(mgr + 0x118, &to, 4);
    static DWORD s_logAt = 0; DWORD t = GetTickCount();
    if (t - s_logAt > 10000) { s_logAt = t; Log("input: the menus belonged to a bot's controller (game pad %d); gave them back to your controller (game pad %d)", fix >= 0 ? cur : cur2, to); }
}
static void UiRead() {
    GameUi u;
    if (g_ctxMain) { BYTE b; if (Rd(g_ctxMain + 0x2f3d, b)) u.ctxPaused = b ? 1 : 0; }
    BYTE* app = (BYTE*)g_testApp;
    if (!app) { BYTE* base = (BYTE*)GetModuleHandleA(nullptr); Rd(base + 0x391294, app); }
    BYTE* p = nullptr; BYTE* ctx = nullptr;
    {   // v0.7.1: the native g_bInLobby flag (LOBBY sets it to 1 once character select runs), read even while we
        // have no game context locked, so the bots can still tell character select when the movie reading is blind.
        int lob = -1;
        if (app && MapGet(app + 0x814, 0x11e, lob)) InterlockedExchange(&g_uiLobbyRaw, lob == 1 ? 1 : 0);
        else InterlockedExchange(&g_uiLobbyRaw, -1);
        int mp = -1, mn = -1;   // v0.7.2: g_bMap / g_bMenu too, so the world map is recognised without reading the movie
        {   int ex = -1; if (app && MapGet(app + 0x814, 0x113, ex)) InterlockedExchange(&g_uiExitRaw, ex ? 1 : 0); else InterlockedExchange(&g_uiExitRaw, -1); }
        if (app && MapGet(app + 0x814, 0x118, mp)) InterlockedExchange(&g_uiMapRaw, mp == 1 ? 1 : 0); else InterlockedExchange(&g_uiMapRaw, -1);
        if (app && MapGet(app + 0x814, 0x119, mn)) InterlockedExchange(&g_uiMenuRaw, mn == 1 ? 1 : 0); else InterlockedExchange(&g_uiMenuRaw, -1);
    }
    if (app && Rd(app + 0x190, p) && p && Rd(p + 0x70, ctx) && ctx && ctx == g_ctxMain) {
        u.appOk = true;
        Rd(app + 0x3c, u.mask); Rd(app + 0x7ac, u.screen);
        BYTE* m = app + 0x814;
        for (int i = 0; i < 4; ++i) MapGet(m, (WORD)(0xf7 + i), u.port[i]);
        MapGet(m, 0x110, u.pausePlayer); MapGet(m, 0x119, u.menu); MapGet(m, 0x115, u.loading);
        MapGet(m, 0x118, u.map); MapGet(m, 0x11e, u.lobby); MapGet(m, 0x11f, u.hudHidden); MapGet(m, 0x10f, u.noPause);
        if (!u.mask) g_maskSeen0 = true;
        if (!u.screen) g_screenSeen0 = true;
    }
    g_ui = u;
    {   // who opened the pause menu: GameManager (*(image+0x391284)) +0x118, read by PauseMenu (0x55bde1)
        int owner = -1;
        if (u.ctxPaused == 1) {
            BYTE* mgr = (BYTE*)g_testMgr;
            if (!mgr) { BYTE* base = (BYTE*)GetModuleHandleA(nullptr); Rd(base + 0x391284, mgr); }
            int v = -1; if (mgr && Rd(mgr + 0x118, v) && v >= 0 && v <= 3) owner = v;
        }
        if (owner != (int)g_pauseOwner) LogDiag("input: pause menu %s", owner >= 0 ? "opened" : "closed");
        InterlockedExchange(&g_pauseOwner, owner);
    }
    static DWORD s_logAt = 0; DWORD tnow = GetTickCount();
    if (u != g_uiLogged && tnow - s_logAt >= 250) {
        g_uiLogged = u; s_logAt = tnow;
        LogDiag("ui: paused %d | engine %s mask 0x%lx screen %08lx | port states %d %d %d %d | pause player %d | menu %d loading %d map %d lobby %d hud_hidden %d no_pause %d",
            u.ctxPaused, u.appOk ? "ok" : "unverified", (unsigned long)u.mask, (unsigned long)u.screen, u.port[0], u.port[1], u.port[2], u.port[3],
            u.pausePlayer, u.menu, u.loading, u.map, u.lobby, u.hudHidden, u.noPause);
    }
}
bool GameUiBlocked(bool inLevel, const char** why) {
    const GameUi& u = g_ui;
    const char* w = nullptr;
    if (inLevel) { if (u.menu == 0) g_menuSeen0 = true; if (u.map == 0) g_mapSeen0 = true; }
    if (u.ctxPaused == 1) w = "game paused";
    else if (u.appOk) {
        for (int i = 0; i < 4 && !w; ++i) if (u.port[i] == 2) w = "a player paused";
        if (!w && inLevel && u.loading == 1) w = "loading";
        else if (!w && inLevel && u.mask && g_maskSeen0) w = "pause/menu flags set";
        else if (!w && inLevel && u.screen && g_screenSeen0) w = "menu screen open";
        else if (!w && inLevel && u.menu == 1 && g_menuSeen0) w = "menu open";
        else if (!w && inLevel && u.map == 1 && g_mapSeen0) w = "map open";
    }
    if (why) *why = w;
    return w != nullptr;
}

// ---- v0.7.2e re-lock: forget everything cached about the game movie and find it again. Requested (from any thread) with
// GameStateRelock(); done at the top of the next GameStateTick. Used when the game goes back to the title menu, when state reading
// resumes after being idle (all bots were off), and by the bots when the screen has been unreadable for a few seconds.
static volatile LONG g_relockReq = 0; static char g_relockWhy[96] = "";
void GameStateRelock(const char* why) {   // full: also drops the names index
    strncpy(g_relockWhy, why ? why : "?", sizeof(g_relockWhy) - 1); g_relockWhy[sizeof(g_relockWhy) - 1] = 0;
    InterlockedExchange(&g_relockReq, 1);
}
static void DoRelock(const char* why, DWORD now, bool forgetNames = true) {
    int off = 0; for (int k = 0; k < kStepCount; ++k) off += g_stepOff[k] ? 1 : 0;
    Log("state: re-locking onto the game (%s): context %s, names %lu/%lu indexed, %d read step(s) were off, reading was %s",
        why, g_ctxMain ? "known" : "not locked", (unsigned long)g_idxDone, (unsigned long)g_idxTarget, off, g_disabled ? "DISABLED" : "on");
    g_ctxMain = nullptr; g_ctxMainFailAt = 0; g_ctxLockedAt = 0;
    for (auto& i : g_ctxs) if (i.ctx) { i.status = 0; i.checkedAt = 0; }
    g_job.phase = kJobIdle; g_job.lp = nullptr; g_job.ctx = nullptr;
    if (forgetNames) NamesForget();   // (the names signature check also catches a reload that reused the table address)
    memset(g_stepOff, 0, sizeof(g_stepOff)); memset(g_stepStrikes, 0, sizeof(g_stepStrikes));
    g_disabled = false; g_badWindows = 0; g_cbWinAt = 0; g_cbWinFrames = 0; g_cbWinMs = 0;
    g_lastRoot = nullptr; g_lastJobAt = 0;
    (void)now;
}
void GameStateTestRelock(const char* why) { DoRelock(why, GetTickCount()); }
unsigned long GameStateNamesDone() { return (unsigned long)g_idxDone; }

void GameStateTick() {
    if (g_relockReq && g_hookOk) { InterlockedExchange(&g_relockReq, 0); DoRelock(g_relockWhy, GetTickCount()); }
    if (!g_hookOk || g_disabled) return;
    {
        bool want = g_BotConfig.diagnostics, bots = false;
        for (int i = 0; i < kBotSlotCount; ++i) bots |= g_BotConfig.slot[i].enabled || g_BotConfig.status[i].connected;
        want |= bots;
        if (want) UiRead();
        if (bots) GuardPrimaryPad();   // v0.7.1
    }
    ++g_frameNo;
    DWORD now = GetTickCount();
    ++g_statFrames; ++g_cbWinFrames;
    if (!g_statAt) { g_statAt = now; g_statCalls0 = g_cbCalls; }
    if (!g_cbWinAt) g_cbWinAt = now;
    if (now - g_cbWinAt >= 2000) {
        // Judge steady state only: skip the first 3 s after locking onto the game (index build, first
        // lookups), and trip only after two consecutive 2 s windows over 1 ms per frame.
        double avg = g_cbWinFrames ? g_cbWinMs / g_cbWinFrames : 0;
        bool warm = g_ctxLockedAt && now - g_ctxLockedAt > 3000;
        if (avg > 1.0) {
            char sec[300]; int o = 0;
            for (int i = 0; i < kSecCount; ++i) o += _snprintf(sec + o, sizeof(sec) - o, "%s%s %.1f", i ? ", " : "", kSecNames[i], g_secWin[i]);
            char steps[400]; int so = 0;
            for (int k = 0; k < kStepCount; ++k)
                if (g_stepWinMax[k] > 0.2 && so < 360) so += _snprintf(steps + so, sizeof(steps) - so, " %s %.2f", StepName(k), g_stepWinMax[k]);
            steps[so] = 0;
            Log("state: slow window: %.2f ms/frame over %lu frames (%s) | ms in window: %s | step max ms:%s | roots max %.2f | "
                "clip props %lu calls, max %.2f ms", avg, (unsigned long)g_cbWinFrames, warm ? "counts" : "warm-up, ignored",
                sec, so ? steps : " (none > 0.2)", g_rootsMax, (unsigned long)g_clipPropCalls, g_clipPropMax);
            if (warm && ++g_badWindows >= 2) {
                g_disabled = true;
                g_job.phase = kJobIdle;
                EnterCriticalSection(&g_snapLock); g_haveSnap = false; LeaveCriticalSection(&g_snapLock);
                Log("state: DISABLED for this session: two windows in a row over 1 ms per frame; bots carry on without game state");
                return;
            }
        } else g_badWindows = 0;
        g_cbWinAt = now; g_cbWinFrames = 0; g_cbWinMs = 0;
        memset(g_secWin, 0, sizeof(g_secWin)); memset(g_stepWinMax, 0, sizeof(g_stepWinMax));
        g_rootsMax = 0; g_clipPropMax = 0; g_clipPropCalls = 0;
    }
    if (now - g_statAt >= 10000) {
        if (g_statWorkFrames) {
            DWORD dt = now - g_statAt;
            char sec[256]; int o = 0;
            for (int i = 0; i < kSecCount; ++i)
                o += _snprintf(sec + o, sizeof(sec) - o, "%s%s %.1f", i ? ", " : "", kSecNames[i], g_secMs[i]);
            int cands = 0; for (auto& c : g_ctxs) if (c.ctx) ++cands;
            char stepsTxt[400]; int so = 0; stepsTxt[0] = 0;
            for (int k = 0; k < kStepCount; ++k)
                if (g_stepMax[k] > 0 && so < 360) so += _snprintf(stepsTxt + so, sizeof(stepsTxt) - so, " %s %.2f%s", StepName(k), g_stepMax[k], g_stepOff[k] ? "(off)" : "");
            memset(g_stepMax, 0, sizeof(g_stepMax));
            LogDiag("perf: %lu frames, state work on %lu: avg %.3f ms/frame overall, avg %.3f ms on working frames, max %.3f ms, "
                "%lu over 0.5 ms | %lu snapshots | ms per section in 10 s: %s | guarded-read faults %lu | script calls %lu/s | "
                "context %s (%d candidates) | names %lu/%lu indexed | step max ms:%s",
                (unsigned long)g_statFrames, (unsigned long)g_statWorkFrames,
                g_statFrames ? g_statTotalMs / g_statFrames : 0.0, g_statWorkFrames ? g_statTotalMs / g_statWorkFrames : 0.0,
                g_statMaxMs, (unsigned long)g_statOver, (unsigned long)g_statJobs, sec, (unsigned long)g_statVq,
                (unsigned long)((g_cbCalls - g_statCalls0) * 1000 / dt), g_ctxMain ? "found" : "searching", cands,
                (unsigned long)g_idxDone, (unsigned long)g_idxTarget, stepsTxt);
        }
        g_statAt = now; g_statCalls0 = g_cbCalls; g_statFrames = g_statWorkFrames = g_statJobs = g_statVq = g_statOver = 0;
        g_statTotalMs = g_statMaxMs = 0;
        memset(g_secMs, 0, sizeof(g_secMs));
    }

    bool anyBot = false;
    for (int i = 0; i < kBotSlotCount; ++i) anyBot |= g_BotConfig.slot[i].enabled;
    // v0.6.2: the deer chase's logs move ~1000 px/s; read 3x as often there so the jump timing isn't 100 ms stale
    DWORD period = anyBot ? (g_fastState ? 33 : 100) : (g_BotConfig.diagnostics ? 1000 : 0);
    static DWORD s_idleSince = 0;      // v0.7.2e: state reading was off (no bot on): the movie may have been reloaded meanwhile
    if (!period) { if (!s_idleSince) s_idleSince = now; g_job.phase = kJobIdle; return; }          // nothing wants state: zero work
    if (s_idleSince) { DWORD idle = now - s_idleSince; s_idleSince = 0; if (idle > 4000) { char w[64]; _snprintf(w, sizeof(w), "state reading resumed after %lu s idle", (unsigned long)(idle / 1000)); DoRelock(w, now, false); } }
    bool indexing = g_ctxMain && g_namesTable && !NamesComplete();
    bool searching = !g_ctxMain;
    if (g_job.phase == kJobIdle && !indexing && now - g_lastJobAt < (searching ? 250 : period)) return;   // nothing due
    if (searching) g_lastJobAt = now;

    QueryPerformanceCounter(&g_frameT0);
    RegionsReset(); g_vqCalls = 0;
    BYTE* ctx = CtxChoose(now);
    if (ctx) {
        BYTE* T = nullptr;
        CtxInfo* ci = CtxFind(ctx);
        if (!Rd(ctx + 0x2f2c, T) || !T) {
            if (ci) { ci->status = 2; ci->checkedAt = now; }
            g_ctxMain = nullptr;
        } else {
            NamesSelect(T);
            if (!NamesSigCheck()) { Log("state: the game's names table at %p changed contents (movie reloaded); re-indexing", T); NamesForget(); NamesSelect(T); }
            if (!NamesComplete()) NamesIndexStep();             // spread over frames, 0.5 ms per step
            if (NamesComplete() && !OverBudget()) {
                if (g_job.phase == kJobIdle || g_job.ctx != ctx) { JobStart(ctx); g_lastJobAt = now; }
                bool wasCore = g_job.phase == kJobCore;
                bool ok = JobStep(ctx);
                if (ok) {
                    g_ctxMainFailAt = 0;
                    if (g_job.phase == kJobIdle) ++g_statJobs;
                } else if (wasCore || g_job.phase == kJobIdle) {   // game movie gone (reload)? search again after 2 s
                    if (!g_ctxMainFailAt) g_ctxMainFailAt = now;
                    else if (now - g_ctxMainFailAt > 2000) {
                        g_ctxMain = nullptr; g_ctxMainFailAt = 0;
                        if (ci) { ci->status = 2; ci->checkedAt = now; }
                        Log("state: game context %p lost _root.loader; searching again", ctx);
                    }
                }
            }
        }
    }
    double ms = FrameMs();
    ++g_statWorkFrames; g_statTotalMs += ms; g_cbWinMs += ms; if (ms > g_statMaxMs) g_statMaxMs = ms;
    if (ms > kFrameBudgetMs) ++g_statOver;
    g_statVq += g_vqCalls;
}

void GameStateInstall() {
    SafeCopyInstall();
    InitializeCriticalSection(&g_snapLock);
    QueryPerformanceFrequency(&g_qpf);
    void** vt = RttiFindVTable(".?AVMovieClip@@");
    if (!vt) { Log("state: MovieClip vtable not found; game state reading off"); return; }
    BYTE* f = (BYTE*)vt[5];
    // Expected prologue: 55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 6C
    static const BYTE sig1[] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 };
    static const BYTE sig2[] = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x50, 0x83, 0xEC, 0x6C };
    if (!InGameCode(f) || memcmp(f, sig1, sizeof(sig1)) != 0 || memcmp(f + 10, sig2, sizeof(sig2)) != 0) {
        Log("state: MovieClip::CallMethod @ %p has unexpected bytes (game updated?); game state reading off", f);
        return;
    }
    Log("state: MovieClip vtable %p, CallMethod @ %p", (void*)vt, f);
    g_hookOk = InstallHook("MovieClip::CallMethod", f, (void*)CastleBots_CallMethodDetour, &g_cbCallMethodOrig);
}

// Wine test hook: run the reader against a fake VM context (no castle.exe).
void GameStateTestInit(void* ctx) {
    SafeCopyInstall();
    InitializeCriticalSection(&g_snapLock);
    QueryPerformanceFrequency(&g_qpf);
    g_cbRing[0] = ctx; g_cbCtxLast = ctx;
    g_hookOk = true;
}

bool GameStateGet(GameSnapshot& out) {
    if (!g_haveSnap) return false;
    EnterCriticalSection(&g_snapLock);
    out = g_snap;
    LeaveCriticalSection(&g_snapLock);
    return true;
}

bool WeaponStats(int id, int& str, int& def, int& mag, int& agi, int& lvl) {
    if (id < 0 || id >= (int)(sizeof(kWeaponRows) / sizeof(kWeaponRows[0]))) return false;
    const WeaponRow& r = kWeaponRows[id];
    str = r.str; def = r.def; mag = r.mag; agi = r.agi; lvl = r.level;
    return true;
}

// Menu roster (botconfig.h order) -> game character id (castle.exe name table, 1-based).
static const int kMenuToGameId[32] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 16, 14, 19, 22, 15,
    21, 24, 26, 27, 17, 25, 18, 13, 28, 20, 12, 31, 23, 29, 30, 32,
};

// ---- v0.6.9 custom / downloaded characters (Character Creator, "pbp") ---------------------------------------------
// The game's own list: the lobby's portraitN.characters[] holds every unlocked id (1..72). Ids 33.. are the add-on
// slots; the user's Character Creator characters fill them in order (savesmap slot n -> id 32 + n). The ids come from
// the live lobby list (g_offered); the NAMES are not in the script world (native AttachSkinGraphic), so they are read
// from the files the game keeps:
//   <steam>\userdata\<uid>\204360\remote\ccpbp_config.dat   <savesmap><save slot="1"><local>aliceblue</local></save>
//                                                            <save slot="2"><id>3750412886</id></save> ...
//   <game>\data\pbplocal\<local>\pbp.xml                     <character displayname="UNTITLED">
//   <steamapps>\workshop\content\204360\<id>\<NAME>          (workshop item: the one file is named after the character)
struct Roster { int n = 0; int id[kGsMaxChars]; char name[kGsMaxChars][40]; };
static Roster g_roster[2];
static volatile LONG g_rosterCur = 0;
static char g_gameDir[MAX_PATH] = "", g_steamRoot[MAX_PATH] = "";
static char g_diskName[kGsMaxChars][40];      // by game id
static bool g_diskHas[kGsMaxChars];
static bool g_pathsSet = false;

static bool ReadSmallFile(const char* path, char* buf, int cap, int* outLen) {
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD got = 0; BOOL ok = ReadFile(h, buf, cap - 1, &got, nullptr); CloseHandle(h);
    if (!ok) return false;
    buf[got] = 0; if (outLen) *outLen = (int)got; return true;
}
static void CleanName(char* dst, int cap, const char* src, int len) {   // ASCII only (the menu font is a Latin subset)
    int o = 0;
    for (int i = 0; i < len && o < cap - 1; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '&') {
            if (!strncmp(src + i, "&amp;", 5)) { dst[o++] = '&'; i += 4; continue; }
            if (!strncmp(src + i, "&lt;", 4)) { dst[o++] = '<'; i += 3; continue; }
            if (!strncmp(src + i, "&gt;", 4)) { dst[o++] = '>'; i += 3; continue; }
            if (!strncmp(src + i, "&quot;", 6)) { dst[o++] = '"'; i += 5; continue; }
            if (!strncmp(src + i, "&apos;", 6)) { dst[o++] = '\''; i += 5; continue; }
        }
        if (c < 32) continue;
        dst[o++] = c < 127 ? (char)c : '?';
    }
    while (o > 0 && dst[o - 1] == ' ') --o;
    dst[o] = 0;
}
static bool SafeFolder(const char* s) { if (!*s) return false; for (; *s; ++s) if (*s == '\\' || *s == '/' || *s == ':' || (*s == '.' && s[1] == '.')) return false; return true; }

static void ScanCustomFiles() {
    memset(g_diskName, 0, sizeof(g_diskName)); memset(g_diskHas, 0, sizeof(g_diskHas));
    if (!g_pathsSet) {
        char exe[MAX_PATH]; DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) return;
        char* sl = strrchr(exe, '\\'); if (!sl) return; *sl = 0;
        strncpy(g_gameDir, exe, MAX_PATH - 1);
        // <steam>\steamapps\common\CastleCrashers -> <steam>
        char r[MAX_PATH]; strncpy(r, exe, MAX_PATH - 1); r[MAX_PATH - 1] = 0;
        for (int k = 0; k < 3; ++k) { char* s2 = strrchr(r, '\\'); if (!s2) break; *s2 = 0; }
        strncpy(g_steamRoot, r, MAX_PATH - 1);
        g_pathsSet = true;
    }
    // steamapps folder that holds the game (workshop items live in the same library)
    char apps[MAX_PATH]; strncpy(apps, g_gameDir, MAX_PATH - 1); apps[MAX_PATH - 1] = 0;
    for (int k = 0; k < 2; ++k) { char* s2 = strrchr(apps, '\\'); if (!s2) break; *s2 = 0; }   // ...\steamapps
    // newest userdata\*\204360\remote\ccpbp_config.dat
    char cfg[MAX_PATH] = ""; FILETIME best = {};
    const char* roots[2] = { g_steamRoot, nullptr };
    char pf[MAX_PATH] = ""; { DWORD n = GetEnvironmentVariableA("ProgramFiles(x86)", pf, MAX_PATH - 8); if (n > 0 && n < MAX_PATH - 8) { strcat(pf, "\\Steam"); roots[1] = pf; } }
    for (int ri = 0; ri < 2; ++ri) {
        if (!roots[ri] || !*roots[ri]) continue;
        char pat[MAX_PATH]; wsprintfA(pat, "%s\\userdata\\*", roots[ri]);
        WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
            char f[MAX_PATH]; wsprintfA(f, "%s\\userdata\\%s\\204360\\remote\\ccpbp_config.dat", roots[ri], fd.cFileName);
            WIN32_FILE_ATTRIBUTE_DATA ad;
            if (GetFileAttributesExA(f, GetFileExInfoStandard, &ad) && (!cfg[0] || CompareFileTime(&ad.ftLastWriteTime, &best) > 0)) { best = ad.ftLastWriteTime; strncpy(cfg, f, MAX_PATH - 1); }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        if (cfg[0]) break;
    }
    if (!cfg[0]) { Log("roster: no ccpbp_config.dat found (steam root '%s'); custom characters will be named by id", g_steamRoot); return; }
    static char xml[16384]; int len = 0;
    if (!ReadSmallFile(cfg, xml, sizeof(xml), &len)) { Log("roster: couldn't read %s", cfg); return; }
    int found = 0;
    const char* p = xml;
    while ((p = strstr(p, "<save slot=\"")) != nullptr) {
        p += 12; int slot = atoi(p);
        const char* end = strstr(p, "</save>"); if (!end) break;
        char name[40] = ""; char what[24] = "";
        const char* loc = strstr(p, "<local>"); const char* idt = strstr(p, "<id>");
        if (loc && loc < end) {
            loc += 7; const char* e2 = strstr(loc, "</local>");
            if (e2 && e2 < end && e2 - loc < 64) {
                char folder[72]; memcpy(folder, loc, e2 - loc); folder[e2 - loc] = 0;
                strcpy(what, "local");
                if (SafeFolder(folder)) {
                    char f[MAX_PATH]; wsprintfA(f, "%s\\data\\pbplocal\\%s\\pbp.xml", g_gameDir, folder);
                    static char px[4096]; int pl = 0;
                    if (ReadSmallFile(f, px, sizeof(px), &pl)) {
                        const char* a = strstr(px, "displayname=\"");
                        if (a) { a += 13; const char* q = strchr(a, '"'); if (q) CleanName(name, sizeof(name), a, (int)(q - a)); }
                    }
                    if (!name[0]) CleanName(name, sizeof(name), folder, (int)strlen(folder));
                }
            }
        } else if (idt && idt < end) {
            idt += 4; const char* e2 = strstr(idt, "</id>");
            if (e2 && e2 < end && e2 - idt < 24) {
                char wid[28]; memcpy(wid, idt, e2 - idt); wid[e2 - idt] = 0;
                strcpy(what, "workshop");
                if (SafeFolder(wid)) {
                    char pat[MAX_PATH]; wsprintfA(pat, "%s\\workshop\\content\\204360\\%s\\*", apps, wid);
                    WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
                    if (h != INVALID_HANDLE_VALUE) {
                        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                            char base[MAX_PATH]; strncpy(base, fd.cFileName, MAX_PATH - 1); base[MAX_PATH - 1] = 0;
                            char* dot = strrchr(base, '.'); if (dot && dot != base && strlen(dot) <= 5) *dot = 0;   // optional extension
                            CleanName(name, sizeof(name), base, (int)strlen(base)); break; } } while (FindNextFileA(h, &fd));
                        FindClose(h);
                    }
                    if (!name[0]) wsprintfA(name, "Workshop %s", wid);
                }
            }
        }
        int id = 32 + slot;
        if (what[0] && slot >= 1 && id < kGsMaxChars) {
            if (!name[0]) wsprintfA(name, "Custom %d", id);
            strncpy(g_diskName[id], name, sizeof(g_diskName[id]) - 1); g_diskHas[id] = true; ++found;
            LogDiag("roster: save slot %d (%s) -> game id %d '%s'", slot, what, id, name);
        }
        p = end;
    }
    Log("roster: %d custom character slot(s) read from %s", found, cfg);
}

static volatile LONG g_rosterBusy = 0;
void GameRosterRefresh() {
    if (InterlockedCompareExchange(&g_rosterBusy, 1, 0) != 0) return;   // state thread and menu thread: one rebuild at a time
    ScanCustomFiles();
    Roster& R = g_roster[1 - g_rosterCur];
    R.n = 0;
    for (int i = 0; i < 32 && R.n < kGsMaxChars; ++i) { R.id[R.n] = kMenuToGameId[i]; strncpy(R.name[R.n], kCharacterNames[i], 39); R.name[R.n][39] = 0; ++R.n; }
    for (int id = 33; id < kGsMaxChars && R.n < kGsMaxChars; ++id) {
        bool use = g_offeredKnown ? g_offered[id] : g_diskHas[id];   // the game's own list wins once character select was read
        if (!use) continue;
        R.id[R.n] = id;
        if (g_diskHas[id]) strncpy(R.name[R.n], g_diskName[id], 39); else wsprintfA(R.name[R.n], "Custom %d", id);
        R.name[R.n][39] = 0; ++R.n;
    }
    InterlockedExchange(&g_rosterCur, 1 - g_rosterCur);
    Log("roster: %d characters in the picker (32 built-in + %d custom%s)", R.n, R.n - 32, g_offeredKnown ? ", ids from the game's own list" : ", ids from the files; character select not read yet");
    InterlockedExchange(&g_rosterBusy, 0);
}
static const Roster& CurRoster() {
    static bool s_init = false;
    if (!s_init) { s_init = true; GameRosterRefresh(); }
    return g_roster[g_rosterCur];
}
int GameRosterCount() { return CurRoster().n; }
const char* GameRosterName(int i) { const Roster& R = CurRoster(); return (i >= 0 && i < R.n) ? R.name[i] : "?"; }
int GameCharIdForMenuIndex(int i) { const Roster& R = CurRoster(); return (i >= 0 && i < R.n) ? R.id[i] : 1; }
void GameRosterTestSetPaths(const char* gameDir, const char* steamRoot) {
    strncpy(g_gameDir, gameDir, MAX_PATH - 1); strncpy(g_steamRoot, steamRoot, MAX_PATH - 1); g_pathsSet = true; GameRosterRefresh();
}

} // namespace castlebots
