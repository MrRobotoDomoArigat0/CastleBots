// Castle Bots - Dear ImGui user config (included via IMGUI_USER_CONFIG)
#pragma once
// Never abort()/crash the game on an ImGui assertion.
#define IM_ASSERT(_EXPR) ((void)0)
#define IMGUI_DISABLE_DEMO_WINDOWS
#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS   // no SHELL32 import (OpenURL not needed)
#define IMGUI_DISABLE_DEBUG_TOOLS
#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
#define IMGUI_IMPL_WIN32_DISABLE_GAMEPAD
