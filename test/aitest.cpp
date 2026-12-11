#include <stdlib.h>
// Wine/host test for the in-level AI: a tiny 2.5D simulation fed through the same snapshot struct.
#include <windows.h>
#include <stdio.h>
#include <math.h>
#include "gamestate.h"
#include "botai.h"
#include "botconfig.h"
#include "log.h"
using namespace castlebots;

struct E { float x, y, hp; bool alive; };
int main() {
    LogInit();
    g_BotConfig.slot[0].enabled = true; g_BotConfig.status[0].gamePad = 1;
    float p1x = 500, p1y = 300; bool p1alive = true; int reviveHits = 0;
    float bx = 300, by = 330, bodyY = 0; ULONGLONG airUntil = 0; int facing = 1, weapon = 1; float mp = 50;
    E en[3] = { { 700, 310, 40, false }, { 760, 290, 40, false }, { 2400, 300, 40, true } };
    struct P { float x, y; int type; bool there; } pk[2] = { { 420, 330, 37, true }, { 380, 330, 5, true } };
    float brkX = 650, brkY = 320, brkHp = 3; bool brkOn = false;
    GameSnapshot gs; ULONGLONG now = 100000, t0 = now; VPadState prev;
    int hits = 0, magics = 0, jumps = 0, shopX = 0, shopY = 0;
    const bool noPort = getenv("NOPORT") != nullptr, store = getenv("STORE") != nullptr;
    const int botLvl = getenv("LEVEL") ? atoi(getenv("LEVEL")) : 3;
    const bool grassOn = getenv("GRASS") != nullptr, foodOn = getenv("FOOD") != nullptr, humanLow = getenv("HUMANLOW") != nullptr;
    float botHp = getenv("BOTHP") ? (float)atof(getenv("BOTHP")) : 80;
    struct G { float x, y; bool cut; } grass[4] = { { 820, 300, false }, { 900, 330, false }, { 1000, 310, false }, { 3000, 300, false } };
    struct F { float x, y; int type; bool there; } items[2] = { { 450, 350, 3, true }, { 600, 280, 8, true } };   // apple, coin
    int grassCut = 0; const char* foodBy = "nobody"; int goldBot = 0;
    const bool rackOn = getenv("RACK") != nullptr;
    int rackTakes = 0, rackOverLevel = 0, rackPresses = 0; if (rackOn) { pk[0].there = pk[1].there = false; en[2].alive = false; }
    auto rackX = [](int id) { return 150.f + (id - 2) * 25.f; };
    auto rackLocked = [](int id) { return id % 5 == 0; };
    const float stX = 560, stW = 100, stY = 290;     // a shop counter on the bot's way to the enemies
    for (int f = 0; f < 60 * 40; ++f, now += 16) {
        DWORD el = (DWORD)(now - t0);
        if (!rackOn && el == 2000 - 2000 % 16) { en[0].alive = en[1].alive = true; printf("[sim] %5lu two enemies appear\n", el); }
        if (!en[0].alive && !en[1].alive && el > 3000 && !brkOn && brkHp > 0) { brkOn = true; printf("[sim] %5lu barrel appears\n", el); }
        if (!rackOn && el > 14000 && el < 14020 && p1alive) { p1alive = false; printf("[sim] %5lu P1 goes down\n", el); }
        if (!rackOn && el > 20000 && p1alive && p1x < 1700) p1x += 3;           // P1 walks right
        if (el > 21000 && el < 21020) { en[2].x = p1x + 300; }
        float gameX = -(p1x - 424);
        if (f % 6 == 0) {                                             // ~10 Hz snapshot
            gs = GameSnapshot(); gs.tick = (DWORD)now; gs.inLevel = true; gs.gameX = gameX; gs.screenW = 848;
            auto& a = gs.players[0]; a.present = true; a.alive = p1alive; a.health = p1alive ? (humanLow ? 50 : 100) : 0; a.healthMax = 100; a.port = noPort ? 0 : 1; a.num = 1; a.x = p1x; a.y = p1y; a.facing = 1; a.human = true;
            auto& b = gs.players[1]; b.present = true; b.alive = true; b.health = botHp; b.healthMax = 100; b.magic = mp; b.magicMax = 100; b.port = noPort ? 0 : 2; b.num = 2;
            b.x = bx; b.y = by; b.bodyY = bodyY; b.facing = facing; b.level = botLvl; b.weapon = weapon; b.human = true;
            if (grassOn) for (auto& g : grass) if (!g.cut) { auto& t = gs.breakables[gs.breakableCount++]; t.x = g.x; t.y = g.y; t.w = 18; t.health = 1; t.kind = 2;
                float sx = g.x + gameX; t.onScreen = sx > 0 && sx < 848; ++gs.grassCount; if (t.onScreen) { ++gs.grassOnScreen; ++gs.breakablesOnScreen; } }
            if (foodOn && el > 1000) for (auto& it : items) if (it.there) { auto& t = gs.pickups[gs.pickupCount++]; t.x = it.x; t.y = it.y; t.kind = it.type; t.onScreen = true; }
            if (rackOn) { gs.rack.present = true; gs.rack.counterX = 120; gs.rack.counterY = 300; gs.rack.n = 0;
                for (int id = 2; id <= 30; ++id) { auto& it = gs.rack.items[gs.rack.n++]; it.id = (short)id; it.locked = rackLocked(id); it.x = rackX(id); it.y = 250; } }
            if (store) { auto& S = gs.stores[gs.storeCount++]; S.x = stX; S.y = stY; S.w = stW; S.item = 8; S.gold = 19; S.mode = 2; }
            for (auto& e : en) if (e.alive) { auto& t = gs.enemies[gs.enemyCount++]; t.x = e.x; t.y = e.y; t.health = e.hp; float sx = e.x + gameX; t.onScreen = sx > 0 && sx < 848; if (t.onScreen) ++gs.enemiesOnScreen; }
            for (auto& p : pk) if (p.there) { auto& t = gs.pickups[gs.pickupCount++]; t.x = p.x; t.y = p.y; t.kind = 14; t.weaponType = p.type; t.onScreen = true; }
            if (brkOn && brkHp > 0) { auto& t = gs.breakables[gs.breakableCount++]; t.x = brkX; t.y = brkY; t.health = brkHp; t.kind = 1; t.onScreen = true; }
        }
        VPadState s = BotAiTick(0, 1, gs, now);
        bool pressX = (s.buttons & kPadX) && !(prev.buttons & kPadX), pressY = (s.buttons & kPadY) && !(prev.buttons & kPadY);
        bool pressA = (s.buttons & kPadA) && !(prev.buttons & kPadA), pressB = (s.buttons & kPadB) && !(prev.buttons & kPadB);
        if (store && bx > stX && bx < stX + stW && by > stY && by < stY + 30) { if (pressX) ++shopX; if (pressY) ++shopY; }
        if (grassOn && (pressX || pressY))
            for (auto& g : grass) if (!g.cut && fabsf(g.y - by) < 20) {
                float lo = facing > 0 ? bx + 10 : bx - 80, hi = facing > 0 ? bx + 80 : bx - 10;
                if (g.x + 18 > lo && g.x - 18 < hi) { g.cut = true; ++grassCut; printf("[sim] %5lu grass at %.0f cut\n", el, g.x); break; }
            }
        if (foodOn && el > 1000) for (auto& it : items) if (it.there) {
            if (bodyY > -30 && fabsf(it.x - bx) < 50 && fabsf(it.y - by) < 20) { it.there = false;
                if (it.type == 8) { ++goldBot; printf("[sim] %5lu bot took the coin\n", el); }
                else { foodBy = "bot"; botHp += 50; printf("[sim] %5lu bot ate the apple\n", el); } }
        }
        // physics
        if (s.lx > 16000) { bx += 4; facing = 1; } else if (s.lx < -16000) { bx -= 4; facing = -1; }
        if (s.ly > 16000) by -= 2; else if (s.ly < -16000) by += 2;
        if (pressA && now >= airUntil) { airUntil = now + 500; ++jumps; }
        bodyY = now < airUntil ? -60 : 0;
        if (bx > 1500 && bx < 1530 && bodyY == 0) bx = s.lx > 0 ? 1500 : 1530;   // a low wall
        if (pressX || pressY) {
            for (auto& e : en) if (e.alive && fabsf(e.x - bx) < 85 && fabsf(e.y - by) < 18 && (e.x - bx) * facing > 0) {
                e.hp -= pressY ? 15 : 10; ++hits; if (e.hp <= 0) { e.alive = false; printf("[sim] %5lu enemy at %.0f killed\n", el, e.x); } }
            if (brkOn && brkHp > 0 && fabsf(brkX - bx) < 80 && fabsf(brkY - by) < 18) { if (--brkHp <= 0) printf("[sim] %5lu barrel broken\n", el); }
        }
        if (pressY && s.rt < 128 && bodyY == 0 && !p1alive && fabsf(p1x - bx) < 60 && fabsf(p1y - by) < 20 && ++reviveHits >= 3) { p1alive = true; printf("[sim] %5lu P1 revived by the bot (Y)\n", el); }
        if ((s.buttons & kPadX) && bodyY == 0)
            for (auto& p : pk) if (p.there && fabsf(p.x - bx) < 50 && fabsf(p.y - by) < 20 && p.type == 37) { p.there = false; weapon = p.type; printf("[sim] %5lu bot picked up weapon %d\n", el, p.type); }
        if (rackOn && pressX && bx > 120 && by < 300) {          // f_CheckGetWeapon: nearest wall weapon within 50 px
            ++rackPresses; int best = 0; float bd = 50;
            for (int id = 2; id <= 30; ++id) { float d = fabsf(rackX(id) - bx); if (d < bd) { bd = d; best = id; } }
            int st, de, ma, ag, lv;
            if (best && !rackLocked(best) && !(getenv("RACKDENY") && best == atoi(getenv("RACKDENY"))) && WeaponStats(best, st, de, ma, ag, lv) && botLvl >= lv && best != weapon) {
                if (lv > botLvl) ++rackOverLevel;
                ++rackTakes; printf("[sim] %5lu bot took weapon %d (lvl %d) from the wall (was %d)\n", el, best, lv, weapon); weapon = best; }
        }
        if (pressB && s.rt > 128 && mp >= 25) { mp -= 25; ++magics; printf("[sim] %5lu magic projectile\n", el); for (auto& e : en) if (e.alive && fabsf(e.y - by) < 20) { e.hp -= 20; if (e.hp <= 0) { e.alive = false; printf("[sim] %5lu enemy killed by magic\n", el); } break; } }
        if (pressY && s.rt > 128) printf("[sim] %5lu magic splash\n", el);
        prev = s;
        if (f % 300 == 0) printf("[sim] %5lu bot (%.0f,%.0f) P1 (%.0f,%.0f) screen x of bot %.0f\n", el, bx, by, p1x, p1y, bx + gameX);
    }
    float gameX = -(p1x - 424);
    if (rackOn) {
        int bestId = 0; float bestSc = -1;
        for (int id = 2; id <= 30; ++id) { int st, de, ma, ag, lv; if (rackLocked(id) || !WeaponStats(id, st, de, ma, ag, lv) || lv > botLvl) continue;
            float sc = st * 4.f + de + ma + ag; if (sc > bestSc) { bestSc = sc; bestId = id; } }
        int st, de, ma, ag, lv = 0; WeaponStats(weapon, st, de, ma, ag, lv);
        printf("RACK final weapon %d (lvl %d, score %.0f) | best allowed %d (score %.0f) | takes %d presses %d over-level %d\n",
               weapon, lv, st * 4.f + de + ma + ag, bestId, bestSc, rackTakes, rackPresses, rackOverLevel);
    }
    if (store) printf("SHOP X presses at the counter %d (Y %d)\n", shopX, shopY);
    if (grassOn) printf("GRASS cut %d of 3 on-screen-able (far tuft at 3000 untouched: %s)\n", grassCut, grass[3].cut ? "NO" : "yes");
    if (foodOn) printf("FOOD apple eaten by %s, bot coins %d, bot hp %.0f\n", foodBy, goldBot, botHp);
    printf("RESULT hits %d magic %d jumps %d weapon %d barrel %s p1 %s bot x %.0f (screen %.0f) p1 x %.0f far-enemy hp %.0f\n", hits, magics, jumps, weapon,
           brkHp <= 0 ? "broken" : "intact", p1alive ? "alive" : "down", bx, bx + gameX, p1x, en[2].hp);
    LogFlush(true);
}
