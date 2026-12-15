// Wine test: the CallMethod pass-through detour keeps thiscall args/regs intact and costs ~nothing.
#include <windows.h>
#include <stdio.h>
#include "MinHook.h"
extern "C" void CastleBots_CallMethodDetour();
extern "C" void* g_cbCallMethodOrig;
extern "C" volatile void* g_cbCtxLast;
extern "C" volatile DWORD g_cbCalls;
namespace castlebots { void LogInit(); }
__attribute__((noinline, thiscall)) int Target(void* self, void* ctx, int a, int b, int c, int d, int e) {
    asm volatile("");
    return (int)(INT_PTR)self + (int)(INT_PTR)ctx * 3 + a * 5 + b * 7 + c * 11 + d * 13 + e * 17;
}
typedef int (__attribute__((thiscall)) *PT)(void*, void*, int, int, int, int, int);
int main() {
    volatile PT f = Target;
    LARGE_INTEGER q, t0, t1; QueryPerformanceFrequency(&q);
    long long sum = 0;
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < 5000000; i++) sum += f((void*)(INT_PTR)i, (void*)0x1234, i, 2, 3, 4, 5);
    QueryPerformanceCounter(&t1);
    double base = (t1.QuadPart - t0.QuadPart) * 1e9 / q.QuadPart / 5e6;
    MH_Initialize();
    printf("create %d\n", MH_CreateHook((void*)Target, (void*)CastleBots_CallMethodDetour, &g_cbCallMethodOrig));
    printf("enable %d\n", MH_EnableHook((void*)Target));
    long long sum2 = 0;
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < 5000000; i++) sum2 += f((void*)(INT_PTR)i, (void*)0x1234, i, 2, 3, 4, 5);
    QueryPerformanceCounter(&t1);
    double hooked = (t1.QuadPart - t0.QuadPart) * 1e9 / q.QuadPart / 5e6;
    printf("results %s, calls counted %lu, ctx %p, %.2f ns/call unhooked, %.2f ns/call hooked\n",
           sum == sum2 ? "MATCH" : "DIFFER", (unsigned long)g_cbCalls, (void*)g_cbCtxLast, base, hooked);
    return sum == sum2 && g_cbCalls == 5000000 && g_cbCtxLast == (void*)0x1234 ? 0 : 1;
}
