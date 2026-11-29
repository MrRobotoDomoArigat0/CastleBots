#pragma once
// Runtime MSVC RTTI lookup inside castle.exe: survives ASLR and most game updates because it
// keys on class names (".?AVPlatformInputPad@@") instead of hard-coded addresses.
#include <windows.h>
namespace castlebots {
bool   RttiInit();
bool   RttiInitModule(HMODULE m);                    // testing: use another loaded image                                  // parse castle.exe sections (call after unpack)
void** RttiFindVTable(const char* mangledName);      // e.g. ".?AVPlatformInputPad@@" -> vtable or null
const char* RttiClassOf(const void* object);         // mangled class name of a polymorphic object or null
bool   InGameCode(const void* p);                    // inside castle.exe's code section
}
