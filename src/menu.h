#pragma once
namespace castlebots {
void MenuPollKeys();   // edge-detected keyboard polling (F7 + navigation), call once per frame
void MenuDraw();       // ImGui drawing, call between ImGui::NewFrame and ImGui::Render
// v0.7.3-test8: ordered unlock + lock-down of the Bot rows
enum { kBotToggleReady = 0, kBotToggleGreyed = 1, kBotToggleLocked = 2 };
int  MenuBotToggleState(int slot);                       // slot 0..2 = P2..P4
bool MenuTestActivate(int item, int dir, bool enter);    // tests: Enter / Left / Right on an item
void MenuTestMove(int dir);                              // tests: Up (-1) / Down (+1), skipping greyed rows
int  MenuTestSelected();
void MenuTestSelect(int item);
}
