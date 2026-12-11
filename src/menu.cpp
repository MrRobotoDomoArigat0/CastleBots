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
// v0.7.3-test3: the Diagnostics toggle is gone (logging is left as the ini sets it); the last row is "Close menu".
// The debug Test row still shows while diagnostics are on (ini).
static const int kItemFirstExtra = kBotSlotCount * kFieldsPerSlot;
static int ItemTest()  { return g_BotConfig.diagnostics ? kItemFirstExtra : -1; }
static int ItemClose() { return g_BotConfig.diagnostics ? kItemFirstExtra + 1 : kItemFirstExtra; }
static int ItemCount() { return ItemClose() + 1; }
static bool g_closePending = false;   // Enter on "Close menu": close when Enter is released (the game never sees it)
static void CloseMenu(const char* why) {
    g_closePending = false;
    if (!g_BotConfig.menuOpen) return;
    g_BotConfig.menuOpen = false;
    Log("menu: closed (%s)", why);
    InputBlockOnMenuToggle(false);
}
static int g_selected = 0;

// v0.7.3-test8: ordered unlock + lock-down. Bots turn on in order: P3 only once P2 is ON, P4 only once P3 is ON. A bot that is ON
// stays ON (locked) until the game is back at the main / title menu, which switches every bot off (BotsMainMenuCheck).
int MenuBotToggleState(int slot) {
    if (slot < 0 || slot >= kBotSlotCount) return kBotToggleLocked;
    if (g_BotConfig.slot[slot].enabled) return kBotToggleLocked;
    if (slot > 0 && !g_BotConfig.slot[slot - 1].enabled) return kBotToggleGreyed;
    return kBotToggleReady;
}
static bool ItemGreyed(int item) {
    return item >= 0 && item < kItemFirstExtra && item % kFieldsPerSlot == 0 && MenuBotToggleState(item / kFieldsPerSlot) == kBotToggleGreyed;
}
// navigation skips greyed Bot rows (they can't be selected or changed)
static void MoveSelection(int dir) {
    int n = ItemCount();
    for (int i = 0; i < n; ++i) {
        g_selected = (g_selected + dir + n) % n;
        if (!ItemGreyed(g_selected)) return;
    }
}
static void Activate(int item, int dir, bool enter);
bool MenuTestActivate(int item, int dir, bool enter) { Activate(item, dir, enter); return true; }
void MenuTestMove(int dir) { MoveSelection(dir); }
int  MenuTestSelected() { return g_selected; }
void MenuTestSelect(int item) { g_selected = item; }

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
    if (item >= 0 && item == ItemTest()) {
        if (enter) {
            g_BotConfig.testRunId++;
            Log("menu: run test '%s'", kTestModeNames[g_BotConfig.testMode]);
        } else {
            g_BotConfig.testMode = (g_BotConfig.testMode + dir + kTestModeCount) % kTestModeCount;
            Log("menu: test mode -> '%s'", kTestModeNames[g_BotConfig.testMode]);
        }
        return;
    }
    if (item == ItemClose()) {           // Left/Right do nothing here; Enter (or a click) closes
        if (enter) g_closePending = true;
        return;
    }
    int slot = item / kFieldsPerSlot, field = item % kFieldsPerSlot;
    BotSlot& s = g_BotConfig.slot[slot];
    if (field == 0) {
        int st = MenuBotToggleState(slot);          // v0.7.3-test8
        if (st == kBotToggleLocked) { Log("menu: P%d is ON and locked until the main menu; not switched off", slot + 2); return; }
        if (st == kBotToggleGreyed) { Log("menu: P%d can't be switched on until P%d is ON", slot + 2, slot + 1); return; }
        s.enabled = true;
        LogSlot(slot, "bot switched on (locked until the main menu)");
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
    if (g_closePending) {                // waiting for Enter to come up before closing
        if (!(GetAsyncKeyState(VK_RETURN) & 0x8000)) { CloseMenu("Close menu"); kEnter.down = false; }
        return;
    }
    if (Pressed(VK_F7, kF7, false)) {
        g_closePending = false;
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
    if (ItemGreyed(g_selected)) MoveSelection(+1);   // v0.7.3-test8: e.g. after the main menu reset greyed P3/P4 again
    if (Pressed(VK_UP, kUp, true))      MoveSelection(-1);
    if (Pressed(VK_DOWN, kDown, true))  MoveSelection(+1);
    if (Pressed(VK_LEFT, kLeft, true))  Activate(g_selected, -1);
    if (Pressed(VK_RIGHT, kRight, true)) Activate(g_selected, +1);
    if (Pressed(VK_RETURN, kEnter, false)) Activate(g_selected, +1, true);
}

// ---------------------------------------------------------------- drawing
static const ImVec4 kGold  = ImVec4(1.00f, 0.80f, 0.25f, 1.0f);
static const ImVec4 kOn    = ImVec4(0.35f, 0.95f, 0.35f, 1.0f);
static const ImVec4 kOff   = ImVec4(1.00f, 0.42f, 0.42f, 1.0f);
static const ImVec4 kDim   = ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
static const ImVec4 kGrey  = ImVec4(0.50f, 0.50f, 0.50f, 1.0f);   // v0.7.3-test8: a Bot row that can't be switched on yet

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
    const float labelCol = ImGui::CalcTextSize("> Character:").x + base * 1.2f;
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
            bool greyed = ItemGreyed(item);   // v0.7.3-test8
            if (ImGui::Selectable("##row", sel && !greyed, ImGuiSelectableFlags_AllowOverlap, ImVec2(rowW, 0)) && !greyed) {
                g_selected = item;          // mouse click also works when the menu has the cursor
                Activate(item, +1);
            }
            ImGui::PopID();
            ImGui::SameLine(x0 + 6.0f);
            ImGui::TextUnformatted(sel && !greyed ? ">" : " ");
            ImGui::SameLine();
            if (field == 0) {
                ImGui::TextColored(greyed ? kGrey : ImVec4(1, 1, 1, 1), "Bot:");
                ImGui::SameLine(x0 + labelCol);
                int bst = MenuBotToggleState(slot);
                if (bst == kBotToggleLocked)      ImGui::TextColored(kOn, "ON (locked)");
                else if (bst == kBotToggleGreyed) ImGui::TextColored(kGrey, "OFF (turn on P%d first)", slot + 1);
                else                              ImGui::TextColored(kOff, "OFF");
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
    for (int item = kItemFirstExtra; item < ItemCount(); ++item) {
        bool sel = (item == g_selected);
        float x0 = ImGui::GetCursorPosX();
        ImGui::PushID(100 + item);
        bool clicked = ImGui::Selectable("##row", sel, ImGuiSelectableFlags_AllowOverlap, ImVec2(rowW, 0));
        ImGui::PopID();
        ImGui::SameLine(x0 + 6.0f);
        ImGui::TextUnformatted(sel ? ">" : " ");
        ImGui::SameLine();
        if (item == ItemTest()) {
            ImGui::TextUnformatted("Test:");
            ImGui::SameLine(x0 + labelCol);
            ImGui::Text("< %s >", kTestModeNames[g_BotConfig.testMode]);
            ImGui::SameLine();
            ImGui::TextColored(kDim, "debug, Enter = run");
        } else {
            ImGui::TextUnformatted("Close menu");
        }
        if (clicked) {
            g_selected = item;
            if (item == ItemClose()) CloseMenu("Close menu, click");
            else Activate(item, +1, true);
        }
    }
    ImGui::Unindent(base * 0.8f);

    ImGui::Separator();
    ImGui::PushFont(nullptr, 15.0f);            // footer
    ImGui::TextColored(kDim, "F7: close  Arrows: navigate  Enter: toggle / close");
    ImGui::TextColored(kDim, "Bots turn on in order (P2, P3, P4) and stay on until you return to the main menu.");   // v0.7.3-test8
    ImGui::PopFont();
    ImGui::End();
}

} // namespace castlebots
