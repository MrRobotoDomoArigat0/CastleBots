// Wine/host test: 3 bots at the Blacksmith weapon wall must end with 3 different weapons, none a downgrade.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "gamestate.h"
#include "botai.h"
#include "botconfig.h"
#include "log.h"
using namespace castlebots;

static float Sc(int id, int& lv, int& net) { int s, d, m, a; lv = 0; net = 0; if (!WeaponStats(id, s, d, m, a, lv)) return 0; net = s + d + m + a; return s * 4.f + d + m + a; }

int main() {
    LogInit();
    const int seed = getenv("SEED") ? atoi(getenv("SEED")) : 1;
    int lvl[3] = { 12, 12, 12 }, start[3] = { 1, 1, 1 };
    if (getenv("LEVELS")) sscanf(getenv("LEVELS"), "%d,%d,%d", &lvl[0], &lvl[1], &lvl[2]);
    if (getenv("START")) sscanf(getenv("START"), "%d,%d,%d", &start[0], &start[1], &start[2]);
    const int lastId = getenv("LASTID") ? atoi(getenv("LASTID")) : 30;   // wall holds ids 2..lastId
    auto rackX = [](int id) { return 150.f + (id - 2) * 25.f; };
    auto locked = [](int id) { return id % 5 == 0; };
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.status[k].gamePad = k + 1; }
    float bx[3] = { 300, 340, 380 }, by[3] = { 330, 340, 320 }; int weapon[3] = { start[0], start[1], start[2] };
    int takes[3] = {}, history[3][8] = {};
    GameSnapshot gs; ULONGLONG now = 100000 + seed * 7919, t0 = now; VPadState prev[3];
    for (int f = 0; f < 60 * 60; ++f, now += 16) {
        if (f % 6 == 0) {
            gs = GameSnapshot(); gs.tick = (DWORD)now; gs.inLevel = true; gs.gameX = -(500 - 424); gs.screenW = 848;
            auto& h = gs.players[0]; h.present = h.alive = h.human = true; h.health = h.healthMax = 100; h.port = 1; h.num = 1; h.x = 500; h.y = 300; h.facing = 1; h.weapon = 1; h.level = 12;
            for (int k = 0; k < 3; ++k) { auto& b = gs.players[k + 1]; b.present = b.alive = true; b.health = b.healthMax = 100; b.magicMax = 100;
                b.port = k + 2; b.num = k + 2; b.x = bx[k]; b.y = by[k]; b.facing = 1; b.level = lvl[k]; b.weapon = weapon[k]; }
            gs.rack.present = true; gs.rack.counterX = 120; gs.rack.counterY = 300;
            for (int id = 2; id <= lastId; ++id) { auto& it = gs.rack.items[gs.rack.n++]; it.id = (short)id; it.locked = locked(id); it.x = rackX(id); it.y = 250; }
        }
        for (int k = 0; k < 3; ++k) {
            VPadState s = BotAiTick(k, k + 1, gs, now);
            bool pressX = (s.buttons & kPadX) && !(prev[k].buttons & kPadX);
            if (s.lx > 16000) bx[k] += 4; else if (s.lx < -16000) bx[k] -= 4;
            if (s.ly > 16000) by[k] -= 2; else if (s.ly < -16000) by[k] += 2;
            if (pressX && getenv("TRACE")) printf("[trace] %5lu P%d X at x %.0f y %.0f mode %d\n", (unsigned long)(now - t0), k + 2, bx[k], by[k], BotAiMode(k));
            if (pressX && bx[k] > 120 && by[k] < 300) {       // f_CheckGetWeapon: nearest wall weapon within 50 px
                int best = 0; float bd = 50;
                for (int id = 2; id <= lastId; ++id) { float d = fabsf(rackX(id) - bx[k]); if (d < bd) { bd = d; best = id; } }
                int lv, net;
                if (best && !locked(best) && (Sc(best, lv, net), lv <= lvl[k]) && best != weapon[k]) {
                    printf("[sim] %5lu P%d took weapon %d from the wall (was %d)\n", (unsigned long)(now - t0), k + 2, best, weapon[k]);
                    if (takes[k] < 8) history[k][takes[k]] = best; ++takes[k]; weapon[k] = best; }
            }
            prev[k] = s;
        }
    }
    bool distinct = weapon[0] != weapon[1] && weapon[0] != weapon[2] && weapon[1] != weapon[2];
    bool ok = true;
    for (int k = 0; k < 3; ++k) {
        int l0, n0, l1, n1; float s0 = Sc(start[k], l0, n0), s1 = Sc(weapon[k], l1, n1);
        bool down = s1 < s0 || n1 < n0, overLvl = l1 > lvl[k], loop = takes[k] > 1;
        printf("BOT P%d lvl %d: weapon %d (score %.0f net %d) -> %d (score %.0f net %d, lvl %d) takes %d%s%s%s\n", k + 2, lvl[k], start[k], s0, n0, weapon[k], s1, n1, l1, takes[k],
               down ? " DOWNGRADE" : "", overLvl ? " OVER-LEVEL" : "", loop ? " SWAPPED-AGAIN" : "");
        if (down || overLvl || loop) ok = false;
    }
    printf("RESULT seed %d weapons %d %d %d distinct %s | %s\n", seed, weapon[0], weapon[1], weapon[2], distinct ? "yes" : "NO", ok && distinct ? "PASS" : "FAIL");
    LogFlush(true);
    return 0;
}
