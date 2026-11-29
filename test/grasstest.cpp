// Wine/host test: 3 bots, 5 grass tufts. All must be cut and no two bots may claim the same tuft at once.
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
    const int layout = getenv("LAYOUT") ? atoi(getenv("LAYOUT")) : 0;
    struct G { float x, y; bool cut; int by; } g[5];
    if (layout == 1) { float xs[5] = { 300, 330, 360, 640, 660 }, ys[5] = { 300, 320, 340, 300, 330 }; for (int i = 0; i < 5; ++i) g[i] = { xs[i], ys[i], false, 0 }; }  // clusters
    else { float xs[5] = { 250, 420, 600, 720, 850 }, ys[5] = { 300, 340, 290, 330, 310 }; for (int i = 0; i < 5; ++i) g[i] = { xs[i], ys[i], false, 0 }; }
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.status[k].gamePad = k + 1; }
    float bx[3] = { 440, 460, 480 }, by[3] = { 320, 320, 320 }; int facing[3] = { 1, 1, 1 };
    if (layout == 1) { bx[0] = 500; bx[1] = 505; bx[2] = 510; }
    GameSnapshot gs; ULONGLONG now = 100000, t0 = now; VPadState prev[3];
    int conflicts = 0, cutAt = -1, maxClaims = 0;
    for (int f = 0; f < 60 * 40; ++f, now += 16) {
        DWORD el = (DWORD)(now - t0);
        if (f % 6 == 0) {
            gs = GameSnapshot(); gs.tick = (DWORD)now; gs.inLevel = true; gs.gameX = -(500 - 424); gs.screenW = 848;
            auto& h = gs.players[0]; h.present = h.alive = h.human = true; h.health = h.healthMax = 100; h.port = 1; h.num = 1; h.x = 500; h.y = 300; h.facing = 1; h.weapon = 1; h.level = 12;
            for (int k = 0; k < 3; ++k) { auto& b = gs.players[k + 1]; b.present = b.alive = true; b.health = b.healthMax = 100; b.magicMax = 100;
                b.port = k + 2; b.num = k + 2; b.x = bx[k]; b.y = by[k]; b.facing = facing[k]; b.level = 5; b.weapon = 1; }
            for (auto& t : g) if (!t.cut) { auto& o = gs.breakables[gs.breakableCount++]; o.x = t.x; o.y = t.y; o.w = 18; o.health = 1; o.kind = 2;
                o.onScreen = true; ++gs.grassCount; ++gs.grassOnScreen; ++gs.breakablesOnScreen; }
        }
        for (int k = 0; k < 3; ++k) {
            VPadState s = BotAiTick(k, k + 1, gs, now);
            bool pressX = (s.buttons & kPadX) && !(prev[k].buttons & kPadX), pressY = (s.buttons & kPadY) && !(prev[k].buttons & kPadY);
            if (s.lx > 16000) { bx[k] += 4; facing[k] = 1; } else if (s.lx < -16000) { bx[k] -= 4; facing[k] = -1; }
            if (s.ly > 16000) by[k] -= 2; else if (s.ly < -16000) by[k] += 2;
            if (pressX || pressY)
                for (auto& t : g) if (!t.cut && fabsf(t.y - by[k]) < 20) {
                    float lo = facing[k] > 0 ? bx[k] + 10 : bx[k] - 80, hi = facing[k] > 0 ? bx[k] + 80 : bx[k] - 10;
                    if (t.x + 18 > lo && t.x - 18 < hi) { t.cut = true; t.by = k + 2; printf("[sim] %5lu P%d cut the grass at (%.0f,%.0f)\n", (unsigned long)el, k + 2, t.x, t.y); break; }
                }
            prev[k] = s;
        }
        float cx[3], cy[3]; bool on[3]; int n = 0;
        for (int k = 0; k < 3; ++k) { on[k] = BotAiClaim(k, cx[k], cy[k]); n += on[k]; }
        if (n > maxClaims) maxClaims = n;
        for (int i = 0; i < 3; ++i) for (int j = i + 1; j < 3; ++j)
            if (on[i] && on[j] && fabsf(cx[i] - cx[j]) < 12 && fabsf(cy[i] - cy[j]) < 12) {
                if (conflicts++ < 5) printf("[sim] %5lu CONFLICT: P%d and P%d both on (%.0f,%.0f)\n", (unsigned long)el, i + 2, j + 2, cx[i], cy[i]); }
        bool all = true; for (auto& t : g) all = all && t.cut;
        if (all && cutAt < 0) cutAt = (int)el;
    }
    int cut = 0, byBot[5] = {}; for (auto& t : g) if (t.cut) { ++cut; ++byBot[t.by]; }
    printf("RESULT layout %d: cut %d of 5 (all by %d ms) | by P2 %d P3 %d P4 %d | bots working at once (max) %d | same-tuft conflicts %d | %s\n",
           layout, cut, cutAt, byBot[2], byBot[3], byBot[4], maxClaims, conflicts, cut == 5 && conflicts == 0 ? "PASS" : "FAIL");
    LogFlush(true);
    return 0;
}
