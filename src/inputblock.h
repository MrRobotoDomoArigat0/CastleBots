#pragma once
#include <windows.h>
namespace castlebots {
// While the Castle Bots menu is open (plus a short grace after it closes) the game gets no keyboard input.
bool InputBlockActive();
void InputBlockOnMenuToggle(bool open);
// Called from the subclassed WndProc. Returns true if the message must NOT reach the game.
bool InputBlockFilterMessage(UINT msg, WPARAM wParam, LPARAM lParam);
// Hooks PlatformInputKeyboard::Update (game code; call after the exe is unpacked, with RTTI ready).
void InputBlockInstallGameHooks();
}
