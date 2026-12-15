// Wine/host test: room entry. Party appears at the entry door; bots must not walk back through it.
// Door model (from the scripts): walking on the doorway floor (here x < -140 near the door) or inside an
// exit zone changes rooms. SCEN=1 portal door on the left (the video), SCEN=2 human then stands facing the
// door, SCEN=3 exit zone right of the human, SCEN=4 human walks out through the door (bots may follow).
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "gamestate.h"
#include "botai.h"
#include "botconfig.h"
#include "log.h"
using namespace castlebots;

int main() {
    LogInit();
    const int scen = getenv("SCEN") ? atoi(getenv("SCEN")) : 1;
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.status[k].gamePad = k + 1; }
    const float doorX = -117, doorY = -349;
    float hx = doorX, hy = doorY; int hface = 1;
    float bx[3] = { -100, -90, -80 }, by[3] = { -349, -340, -355 };
    if (scen == 3) { hx = 820; hy = -300; hface = -1; for (int k = 0; k < 3; ++k) { bx[k] = 760 - 30 * k; by[k] = -300 + 10 * k; } }
    GameSnapshot gs; ULONGLONG now = 100000, t0 = now; VPadState prev[3];
    int botTrigger = 0, earlyInput = 0, humanThrough = 0; float maxBehind = 0;
    for (int f = 0; f < 60 * 14; ++f, now += 16) {
        DWORD el = (DWORD)(now - t0);
        // the human
        if (scen == 1 && el > 3000 && hx < 300) { hx += 2; hface = 1; }
        if (scen == 2) { if (el > 3000 && el < 5000) { hx += 2; hface = 1; } else if (el >= 5000 && el < 6200) { hx -= 2; hface = -1; } else if (el >= 6200) hface = 1; }
        if (scen == 4) { if (el > 3000 && el < 4500) { hx += 2; hface = 1; } else if (el >= 6000) { hx -= 3; hface = -1; } }
        if (scen == 3 && el > 2000 && hx > 730) { hx -= 2; hface = -1; }
        if (scen == 4 && hx < -140 && !humanThrough) { humanThrough = (int)el; printf("[sim] %5lu P1 walks through the door\n", (unsigned long)el); }
        if (f % 6 == 0) {
            gs = GameSnapshot(); gs.tick = (DWORD)now; gs.inLevel = true; gs.entrySeq = 1; gs.gameX = -(hx - 424); gs.screenW = 848;
            auto& h = gs.players[0]; h.present = h.alive = h.human = true; h.health = h.healthMax = 100; h.port = 1; h.num = 1;
            h.x = hx; h.y = hy; h.facing = hface; h.level = 5; h.weapon = 1; h.ground = (scen != 3 && hx < -140) ? 400 : 0;
            for (int k = 0; k < 3; ++k) { auto& b = gs.players[k + 1]; b.present = b.alive = true; b.health = b.healthMax = 100;
                b.port = k + 2; b.num = k + 2; b.x = bx[k]; b.y = by[k]; b.facing = 1; b.level = 5; b.weapon = 1;
                b.ground = (scen != 3 && bx[k] < -140 && fabsf(by[k] - doorY) < 80) ? 400 : 0; }
            gs.portalsActive = true; gs.spawnPortal = 1; gs.startKnown = true; gs.startX = -30; gs.startY = doorY;
            if (scen == 3) { GsDoor& e = gs.doors[gs.doorCount++]; e.kind = 2; e.num = 1; e.x = 900; e.y = -300; e.w = 40; e.h = 60; e.open = true;
                             gs.startX = 500;
                             if (getenv("BAIT")) { auto& g = gs.breakables[gs.breakableCount++]; g.x = 930; g.y = -300; g.w = 18; g.health = 1; g.kind = 2; g.onScreen = true; ++gs.grassCount; ++gs.grassOnScreen; ++gs.breakablesOnScreen; } }
            else { GsDoor& d = gs.doors[gs.doorCount++]; d.kind = 1; d.num = 1; d.x = doorX; d.y = doorY; d.open = true; }
        }
        for (int k = 0; k < 3; ++k) {
            VPadState s = BotAiTick(k, k + 1, gs, now);
            bool any = s.buttons || s.lx || s.ly;
            if (el < 1500 && any) ++earlyInput;
            bool wasIn = scen == 3 ? (fabsf(bx[k] - 900) <= 40 && fabsf(by[k] + 300) <= 60) : (bx[k] < -140 && fabsf(by[k] - doorY) < 80);
            if (s.lx > 16000) bx[k] += 4; else if (s.lx < -16000) bx[k] -= 4;
            if (s.ly > 16000) by[k] -= 2; else if (s.ly < -16000) by[k] += 2;
            bool isIn = scen == 3 ? (fabsf(bx[k] - 900) <= 40 && fabsf(by[k] + 300) <= 60) : (bx[k] < -140 && fabsf(by[k] - doorY) < 80);
            if ((wasIn && (s.lx || s.ly)) || (!wasIn && isIn)) {
                if (scen == 4 && humanThrough) {}
                else { ++botTrigger; if (botTrigger < 4) printf("[sim] %5lu ROOM CHANGE caused by P%d at (%.0f,%.0f)\n", (unsigned long)el, k + 2, bx[k], by[k]); }
            }
            if (scen != 3) { float behind = doorX - bx[k]; if (behind > maxBehind) maxBehind = behind; }
            prev[k] = s;
        }
        if (f % 120 == 0) printf("[sim] %5lu P1 (%.0f,%.0f) bots x %.0f %.0f %.0f\n", (unsigned long)el, hx, hy, bx[0], bx[1], bx[2]);
    }
    printf("RESULT scen %d: bot input in first 1.5 s %d | room changes caused by bots %d | P1 x %.0f, bots x %.0f %.0f %.0f | %s\n", scen, earlyInput, botTrigger,
           hx, bx[0], bx[1], bx[2], earlyInput == 0 && botTrigger == 0 ? "PASS" : "FAIL");
    LogFlush(true);
    return 0;
}
