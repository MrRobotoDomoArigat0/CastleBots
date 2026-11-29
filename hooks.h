#pragma once
namespace castlebots {
bool InstallD3D9Hooks();   // called from the worker thread
void RemoveD3D9Hooks();
}
