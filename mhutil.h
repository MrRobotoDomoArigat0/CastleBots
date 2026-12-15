#pragma once
// Thread-safe MinHook helpers shared by every hook in Castle Bots.
namespace castlebots {
bool EnsureMinHook();   // MH_Initialize once (any thread); false if MinHook can't start
// Create + enable one hook; logs the result. Never throws, never crashes on failure.
bool InstallHook(const char* name, void* target, void* detour, void** original);
}
