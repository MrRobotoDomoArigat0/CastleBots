// Castle Bots - keyboard-driven, see-through settings menu.
#include <windows.h>
#include "imgui.h"
#include "botconfig.h"
#include "gamestate.h"
#include "menu.h"
#include "log.h"
#include "inputblock.h"

namespace castlebots {

// Selectable fields: for each slot, [0] = Bot ON/OFF, [1] = Character.
static const int kFieldsPerSlot = 2;
static const int kItemDiag  = kBotSlotCount * kFieldsPerSlot;   // "Diagnostics" row
static const int kItemTest  = kItemDiag + 1;                     // "Test" row (debug: only while Diagnostics is ON)
static int ItemCount() { return g_BotConfig.diagnostics ? kItemTest + 1 : kItemDiag + 1; }
static int g_selected = 0;

// ---------------------------------------------------------------- keyboard
struct KeyState { bool down = false; DWORD pressedAt = 0; DWORD lastRepeat = 0; };

static bool GameIsForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// Edge-triggered press, with optional auto-repeat while held (400 ms delay, 110 ms rate).
static bool Pressed(int vk, KeyState& ks, bool repeat) {
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    DWORD now = GetTickCount();
    bool fire = false;
    if (down && !ks.down) { fire = true; ks.pressedAt = ks.lastRepeat = now; }
    else if (down && repeat && now - ks.pressedAt > 400 && now - ks.lastRepeat > 110) { fire = true; ks.lastRepeat = now; }
    ks.down = down;
    return fire;
}

static void LogSlot(int slot, const char* why) {
    const BotSlot& s = g_BotConfig.slot[slot];
    Log("menu: P%d %s -> bot %s, character '%s'", PlayerNumberForSlot(slot), why,
        s.enabled ? "ON" : "OFF", GameRosterName(s.character));
}

static void Activate(int item, int dir, bool enter = false) {   // dir: +1 next / toggle, -1 previous
    if (item == kItemTest) {
        if (enter) {
            g_BotConfig.testRunId++;
            Log("menu: run test '%s'", kTestModeNames[g_BotConfig.testMode]);
        } else {
            g_BotConfig.testMode = (g_BotConfig.testMode + dir + kTestModeCount) % kTestModeCount;
            Log("menu: test mode -> '%s'", kTestModeNames[g_BotConfig.testMode]);
        }
        return;
    }
    if (item == kItemDiag) {
        g_BotConfig.diagnostics = !g_BotConfig.diagnostics;
        Log("menu: diagnostics %s", g_BotConfig.diagnostics ? "ON" : "OFF");
        return;
    }
    int slot = item / kFieldsPerSlot, field = item % kFieldsPerSlot;
    BotSlot& s = g_BotConfig.slot[slot];
    if (field == 0) {
        s.enabled = !s.enabled;
        LogSlot(slot, "bot toggled");
    } else {
        // Skip characters the game doesn't offer (locked), once character select has been read.
        const int total = GameRosterCount();   // 32 built-ins + the custom / downloaded characters the game offers
        if (s.character >= total) s.character = 0;
        for (int tries = 0; tries < total; ++tries) {
            s.character = (s.character + dir + total) % total;
            if (GameStateCharOffered(GameCharIdForMenuIndex(s.character))) break;
        }
        LogSlot(slot, "character changed");
    }
}

void MenuPollKeys() {
    static KeyState kF7, kUp, kDown, kLeft, kRight, kEnter;
    if (!GameIsForeground()) {
        // Keep states in sync so a key held while alt-tabbed doesn't fire on return.
        kF7.down   = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
        return;
    }
    if (Pressed(VK_F7, kF7, false)) {
        g_BotConfig.menuOpen = !g_BotConfig.menuOpen;
        Log("menu: %s (F7)", g_BotConfig.menuOpen ? "opened" : "closed");
        InputBlockOnMenuToggle(g_BotConfig.menuOpen);
        // Reset nav keys so the open press doesn't double as navigation.
        Pressed(VK_UP, kUp, false); Pressed(VK_DOWN, kDown, false);
        Pressed(VK_LEFT, kLeft, false); Pressed(VK_RIGHT, kRight, false); Pressed(VK_RETURN, kEnter, false);
        return;
    }
    if (!g_BotConfig.menuOpen) return;

    if (g_selected >= ItemCount()) g_selected = ItemCount() - 1;
    if (Pressed(VK_UP, kUp, true))      g_selected = (g_selected + ItemCount() - 1) % ItemCount();
    if (Pressed(VK_DOWN, kDown, true))  g_selected = (g_selected + 1) % ItemCount();
    if (Pressed(VK_LEFT, kLeft, true))  Activate(g_selected, -1);
    if (Pressed(VK_RIGHT, kRight, true)) Activate(g_selected, +1);
    if (Pressed(VK_RETURN, kEnter, false)) Activate(g_selected, +1, true);
}

// ---------------------------------------------------------------- drawing
static const ImVec4 kGold  = ImVec4(1.00f, 0.80f, 0.25f, 1.0f);
static const ImVec4 kOn    = ImVec4(0.35f, 0.95f, 0.35f, 1.0f);
static const ImVec4 kOff   = ImVec4(1.00f, 0.42f, 0.42f, 1.0f);
static const ImVec4 kDim   = ImVec4(0.75f, 0.75f, 0.75f, 1.0f);

void MenuDraw() {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float base = style.FontSizeBase;

    ImGui::SetNextWindowPos(ImVec2(30, 30), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.6f);   // see-through
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoNav;
    if (!ImGui::Begin("Castle Bots", nullptr, flags)) { ImGui::End(); return; }

    // Title + byline directly under it
    ImGui::PushFont(nullptr, 34.0f);            // title (was 26px)
    ImGui::TextColored(kGold, "Castle Bots");
    ImGui::PopFont();
    ImGui::PushFont(nullptr, 15.0f);            // byline
    ImGui::TextColored(kDim, "by MrRobotoDomoArigato");
    ImGui::PopFont();
    ImGui::Separator();
    ImGui::Spacing();

    // Column/row widths from the actual text so long names ("Open-Faced Gray Knight") fit.
    static float maxName = 0.0f; static int s_rosterN = 0;
    const int rosterN = GameRosterCount();
    if (maxName == 0.0f || rosterN != s_rosterN) {
        s_rosterN = rosterN; maxName = 0.0f;
        for (int i = 0; i < rosterN; ++i)
            { float w = ImGui::CalcTextSize(GameRosterName(i)).x; if (w > maxName) maxName = w; }
    }
    const float labelCol = ImGui::CalcTextSize("> Diagnostics:").x + base * 1.2f;
    const float rowW = labelCol + maxName + ImGui::CalcTextSize("< >  32/32").x + base * 1.5f;
    for (int slot = 0; slot < kBotSlotCount; ++slot) {
        BotSlot& s = g_BotConfig.slot[slot];
        ImGui::PushID(slot);
        ImGui::TextColored(kGold, "Player %d", PlayerNumberForSlot(slot));
        ImGui::Indent(base * 0.8f);

        for (int field = 0; field < kFieldsPerSlot; ++field) {
            int item = slot * kFieldsPerSlot + field;
            bool sel = (item == g_selected);
            float x0 = ImGui::GetCursorPosX();
            ImGui::PushID(field);
            if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_AllowOverlap, ImVec2(rowW, 0))) {
                g_selected = item;          // mouse click also works when the menu has the cursor
                Activate(item, +1);
            }
            ImGui::PopID();
            ImGui::SameLine(x0 + 6.0f);
            ImGui::TextUnformatted(sel ? ">" : " ");
            ImGui::SameLine();
            if (field == 0) {
                ImGui::TextUnformatted("Bot:");
                ImGui::SameLine(x0 + labelCol);
                ImGui::TextColored(s.enabled ? kOn : kOff, s.enabled ? "ON" : "OFF");
            } else {
                ImGui::TextUnformatted("Character:");
                ImGui::SameLine(x0 + labelCol);
                if (s.character >= rosterN) s.character = 0;
                ImGui::Text("< %s >", GameRosterName(s.character));
                ImGui::SameLine();
                ImGui::TextColored(kDim, "%d/%d", s.character + 1, rosterN);
            }
        }
        {   // live controller status (small)
            const BotStatus& st = g_BotConfig.status[slot];
            ImGui::PushFont(nullptr, 14.0f);
            if (!s.enabled && st.xinputIndex < 0) ImGui::TextColored(kDim, "     controller: unplugged");
            else if (st.connected)
                ImGui::TextColored(kDim, "     controller: XInput #%d  %s", st.xinputIndex,
                                   st.gamePad >= 0 ? (st.gamePad == 0 ? "-> game port 1" : st.gamePad == 1 ? "-> game port 2" :
                                                      st.gamePad == 2 ? "-> game port 3" : "-> game port 4")
                                                   : "(waiting for game)");
            else ImGui::TextColored(kDim, "     controller: unplugged (XInput #%d reserved)", st.xinputIndex);
            ImGui::PopFont();
        }
        ImGui::Unindent(base * 0.8f);
        ImGui::Spacing();
        ImGui::PopID();
    }

    ImGui::Separator();
    ImGui::Indent(base * 0.8f);
    for (int item = kItemDiag; item < ItemCount(); ++item) {
        bool sel = (item == g_selected);
        float x0 = ImGui::GetCursorPosX();
        ImGui::PushID(100 + item);
        if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_AllowOverlap, ImVec2(rowW, 0))) {
            g_selected = item;
            Activate(item, +1, item == kItemTest);
        }
        ImGui::PopID();
        ImGui::SameLine(x0 + 6.0f);
        ImGui::TextUnformatted(sel ? ">" : " ");
        ImGui::SameLine();
        if (item == kItemTest) {
            ImGui::TextUnformatted("Test:");
            ImGui::SameLine(x0 + labelCol);
            ImGui::Text("< %s >", kTestModeNames[g_BotConfig.testMode]);
            ImGui::SameLine();
            ImGui::TextColored(kDim, "debug, Enter = run");
        } else {
            ImGui::TextUnformatted("Diagnostics:");
            ImGui::SameLine(x0 + labelCol);
            ImGui::TextColored(g_BotConfig.diagnostics ? kOn : kOff, g_BotConfig.diagnostics ? "ON" : "OFF");
        }
    }
    ImGui::Unindent(base * 0.8f);

    ImGui::Separator();
    ImGui::PushFont(nullptr, 15.0f);            // footer
    ImGui::TextColored(kDim, "F7: close  Arrows: navigate  Enter: toggle");
    ImGui::PopFont();
    ImGui::End();
}

} // namespace castlebots
