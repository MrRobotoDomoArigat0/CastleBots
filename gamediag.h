#pragma once
// Game-side input hooks (installed from the render thread once castle.exe is unpacked):
// PlatformInputPad::Sample is hooked to learn which game pad (= player port) claimed which
// controller, and to log device bindings/button changes for live diagnostics.
namespace castlebots {
void GameHooksInit();                 // call on the render thread (first EndScene); idempotent
int  GamePadForXInputIndex(int idx);  // 0..3 or -1
long GameHumanAPresses();
// v0.7.2e: does a pad press count as "the human pressed A"? Not while the F7 menu is open, nor for 300 ms after it closed.
inline bool HumanInputCounts(bool menuOpen, unsigned long now, unsigned long& blockedAt) {
    if (menuOpen) blockedAt = now ? now : 1;
    return !blockedAt || now - blockedAt >= 300;
}
// Latest PlatformInputPad::Sample result for game pad 0..3 (game button bits, stick bits).
bool GamePadSampled(int pad, unsigned short& buttons, unsigned char& stick, bool& connected, bool& isBot, bool& keyboard);             // count of A presses seen on human (non-bot) game pads
}
