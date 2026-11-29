#pragma once
namespace castlebots {
void MenuPollKeys();   // edge-detected keyboard polling (F7 + navigation), call once per frame
void MenuDraw();       // ImGui drawing, call between ImGui::NewFrame and ImGui::Render
}
