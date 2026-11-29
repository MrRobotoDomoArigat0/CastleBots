#include <windows.h>
#include <string.h>
#include "rtti.h"
#include "log.h"

namespace castlebots {

static BYTE*  g_base = nullptr;
static DWORD  g_size = 0;
static BYTE*  g_codeLo = nullptr; static BYTE* g_codeHi = nullptr;
struct Range { BYTE* lo; BYTE* hi; };
static Range  g_data[8]; static int g_dataCount = 0;   // readable non-code sections

bool RttiInitModule(HMODULE exe) {
    if (g_base) return true;
    if (!exe) return false;
    BYTE* b = (BYTE*)exe;
    auto dos = (IMAGE_DOS_HEADER*)b;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto nt = (IMAGE_NT_HEADERS32*)(b + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    g_size = nt->OptionalHeader.SizeOfImage;
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        BYTE* lo = b + sec[i].VirtualAddress;
        BYTE* hi = lo + sec[i].Misc.VirtualSize;
        char name[9] = {}; memcpy(name, sec[i].Name, 8);
        if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) && !g_codeLo && strncmp(name, ".text", 5) == 0) {
            g_codeLo = lo; g_codeHi = hi;
        } else if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) && (sec[i].Characteristics & IMAGE_SCN_MEM_READ) &&
                   g_dataCount < 8) {
            g_data[g_dataCount++] = { lo, hi };
        }
    }
    g_base = b;
    Log("rtti: castle.exe @ %p size 0x%lx, code %p-%p, %d data sections", b, (unsigned long)g_size, g_codeLo, g_codeHi, g_dataCount);
    return g_codeLo != nullptr;
}

bool RttiInit() { return RttiInitModule(GetModuleHandleA(nullptr)); }

bool InGameCode(const void* p) { return g_codeLo && (BYTE*)p >= g_codeLo && (BYTE*)p < g_codeHi; }

static bool InData(const void* p, size_t n) {
    for (int i = 0; i < g_dataCount; ++i)
        if ((BYTE*)p >= g_data[i].lo && (BYTE*)p + n <= g_data[i].hi) return true;
    return false;
}

static BYTE* FindDword(DWORD v, BYTE* from) {
    for (int i = 0; i < g_dataCount; ++i) {
        BYTE* lo = g_data[i].lo; BYTE* hi = g_data[i].hi - 4;
        if (from > lo) { if (from >= hi) continue; lo = from; }
        for (BYTE* p = (BYTE*)(((ULONG_PTR)lo + 3) & ~3); p <= hi; p += 4)
            if (*(DWORD*)p == v) return p;
    }
    return nullptr;
}

void** RttiFindVTable(const char* mangled) {
    if (!RttiInit()) return nullptr;
    size_t n = strlen(mangled) + 1;
    for (int i = 0; i < g_dataCount; ++i) {
        for (BYTE* p = g_data[i].lo; p + n <= g_data[i].hi; ++p) {
            if (*p != '.' || memcmp(p, mangled, n) != 0) continue;
            DWORD td = (DWORD)(ULONG_PTR)(p - 8);                   // TypeDescriptor
            // CompleteObjectLocator: {sig=0, offset, cdOffset, pTypeDescriptor, pClassHierarchy}
            for (BYTE* ref = FindDword(td, nullptr); ref; ref = FindDword(td, ref + 4)) {
                DWORD* col = (DWORD*)(ref - 12);
                if (!InData(col, 20) || col[0] != 0 || col[1] != 0) continue;   // primary vtable only
                BYTE* vref = FindDword((DWORD)(ULONG_PTR)col, nullptr);
                while (vref) {
                    void** vt = (void**)(vref + 4);
                    if (InData(vt, 4) && InGameCode(vt[0])) return vt;
                    vref = FindDword((DWORD)(ULONG_PTR)col, vref + 4);
                }
            }
        }
    }
    return nullptr;
}

const char* RttiClassOf(const void* obj) {
    if (!obj || !g_base) return nullptr;
    void** vt = *(void***)obj;
    if (!InData(vt - 1, 4)) return nullptr;
    DWORD* col = (DWORD*)vt[-1];
    if (!InData(col, 20)) return nullptr;
    BYTE* td = (BYTE*)col[3];
    if (!InData(td, 12)) return nullptr;
    return (const char*)(td + 8);
}

} // namespace castlebots
