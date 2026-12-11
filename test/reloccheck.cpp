#include <windows.h>
#include <stdio.h>
int main(int c, char** v){ HMODULE m=LoadLibraryExA(v[1],0,DONT_RESOLVE_DLL_REFERENCES); BYTE* b=(BYTE*)m;
 // vtable of PlatformInputPad at rva 0x1cd664 (va 0x5cd664 for base 0x400000); first entry should be 0x4ee6b0 (+ delta)
 DWORD e=*(DWORD*)(b+0x1cd664); printf("base %p vt[0]=%08lx expected %08lx\n",b,(unsigned long)e,(unsigned long)(0x4ee6b0-0x400000+(DWORD)(ULONG_PTR)b)); return 0; }
