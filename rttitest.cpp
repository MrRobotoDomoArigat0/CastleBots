// Wine test: map the unpacked castle.exe as an image and check the runtime RTTI resolver.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "rtti.h"
#include "log.h"
using namespace castlebots;
int main(int argc, char** argv) {
    LogInit();
    HMODULE m = LoadLibraryExA(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    printf("mapped %s at %p\n", argv[1], (void*)m);
    {   // loader skipped relocations for DONT_RESOLVE_DLL_REFERENCES: apply them like the real loader does
        BYTE* b = (BYTE*)m;
        auto nt = (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
        DWORD delta = (DWORD)(ULONG_PTR)b - nt->OptionalHeader.ImageBase;
        auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        BYTE* r = b + dir.VirtualAddress; BYTE* end = r + dir.Size; int n = 0;
        while (r < end) {
            auto blk = (IMAGE_BASE_RELOCATION*)r; if (!blk->SizeOfBlock) break;
            WORD* e = (WORD*)(blk + 1); int cnt = (blk->SizeOfBlock - 8) / 2;
            for (int i = 0; i < cnt; i++) if ((e[i] >> 12) == IMAGE_REL_BASED_HIGHLOW) {
                DWORD* p = (DWORD*)(b + blk->VirtualAddress + (e[i] & 0xfff)); DWORD old;
                VirtualProtect(p, 4, PAGE_READWRITE, &old); *p += delta; VirtualProtect(p, 4, old, &old); n++; }
            r += blk->SizeOfBlock;
        }
        printf("applied %d relocations (delta %08lx)\n", n, (unsigned long)delta);
    }
    if (!m || !RttiInitModule(m)) return 1;
    const char* names[] = { ".?AVPlatformInputPad@@", ".?AVPlatformInputPadDriverXInput@@", ".?AVPlatformInputKeyboard@@", ".?AVInputManager@@", ".?AVGameManager@@", ".?AVMovieClip@@" };
    for (const char* n : names) {
        void** vt = RttiFindVTable(n);
        printf("%-40s vtable rva %08lx  vt[2] rva %08lx  class-of-check %s\n", n,
               vt ? (unsigned long)((BYTE*)vt - (BYTE*)m) : 0UL, vt ? (unsigned long)((BYTE*)vt[2] - (BYTE*)m) : 0UL,
               vt ? RttiClassOf(&vt) : "-");
        if (vt && strcmp(n, ".?AVPlatformInputPad@@") == 0) {
            BYTE* f = (BYTE*)vt[2];
            printf("   Sample bytes: "); for (int i = 0; i < 12; i++) printf("%02X ", f[i]); printf("\n");
        }
        if (vt && strcmp(n, ".?AVMovieClip@@") == 0) {
            BYTE* f = (BYTE*)vt[5];
            printf("   vt[5] rva %08lx bytes: ", (unsigned long)(f - (BYTE*)m)); for (int i = 0; i < 20; i++) printf("%02X ", f[i]); printf("\n");
        }
    }
    return 0;
}
