// v0.7.3-test3 tests: purple crystal signature, no manual potions (sim in v063/v064), sandwich decision, air juggle
// combo driver + weight classes, ini air_combos, training room archery (assignment, lane, one arrow per bot).
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gamestate.h"
#include "botconfig.h"
#include "botini.h"
#include "botai.h"
#include "bots.h"
#include "botmenu.h"
#include "menu.h"
#include "log.h"
using namespace castlebots;
namespace castlebots { extern long g_testHumanA; }

static int g_fail = 0, g_ok = 0;
static void Check(bool c, const char* what) { if (c) { ++g_ok; printf("  ok   %s\n", what); } else { ++g_fail; printf("  FAIL %s\n", what); } }
static bool Run(const char* want, const char* name) { return !want || !strcmp(want, "all") || !strcmp(want, name); }

static GameSnapshot Base(int bots) {
    GameSnapshot gs; gs.inLevel = true; gs.level = 20; gs.entrySeq = 1; gs.gameX = 0; gs.screenW = 848;
    gs.edgesKnown = true; gs.edgeL = 40; gs.edgeR = 808;
    for (int i = 0; i <= bots; ++i) { auto& p = gs.players[i];
        p.present = p.alive = true; p.health = 100; p.healthMax = 100; p.num = i + 1; p.port = i + 1; p.x = 300 + 60 * i; p.y = 300;
        p.facing = 1; p.equipped = 1; p.bow = true; p.human = true; p.magic = 100; p.magicMax = 100; p.level = 10; }
    return gs;
}
static GsThing Enemy(float x, float y) { GsThing e; e.x = x; e.y = y; e.health = 50; e.healthMax = 50; e.onScreen = true; e.hitX = x; e.hitW = 20; e.onground = true; e.weight = 0; e.tossable = 1; return e; }

int main() {
    DeleteFileA("v073test.log"); LogTestSetPath("v073test.log"); LogInit();
    const char* scen = getenv("SCEN");
    for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = true; g_BotConfig.status[k].gamePad = k + 1; }

    if (Run(scen, "crystal")) {
        printf("== purple crystal signature (f_SetGenerator: has_shadow false, weight 2, uniquehit, closed)\n");
        Check(GsGeneratorSignature(53, 80, 80, false, 2, true, true, -1, false), "level 53 crystal");
        Check(GsGeneratorSignature(55, 40, 40, false, 2, true, true, 0, false), "level 55 crystal");
        Check(GsGeneratorSignature(56, 12, 80, false, 2, true, true, -1, false), "level 56 damaged crystal");
        float nan = NAN;
        Check(GsGeneratorSignature(53, nan, nan, false, 2, true, true, -1, false), "NaN health (room without health_max) still a crystal");
        Check(!GsGeneratorSignature(20, 80, 80, false, 2, true, true, -1, false), "not outside the generator rooms");
        Check(!GsGeneratorSignature(55, 4, 4, true, 2, false, false, -1, false), "training dummy (has_shadow) is not a crystal");
        Check(!GsGeneratorSignature(55, 4, 4, false, 0, false, false, -1, false), "statue / prop (weight 0) is not a crystal");
        Check(!GsGeneratorSignature(55, 80, 80, false, 2, true, true, 30, false), "gate with n_health is not a crystal");
        Check(!GsGeneratorSignature(55, 80, 80, false, 2, true, true, -1, true), "locked chest is not a crystal");
        Check(!GsGeneratorSignature(55, 0, 80, false, 2, true, true, -1, false), "broken crystal (health 0) is skipped");
    }
    if (Run(scen, "weight")) {
        printf("== enemy weight classes (toss data)\n");
        GsThing e = Enemy(0, 0);
        Check(EnemyWeightClass(e) == kWtLight, "weight 0, no weightplus -> light");
        e.weightPlus = -1; Check(EnemyWeightClass(e) == kWtLight, "weightplus unset (most f_SpawnEnemy spawns) -> light");
        e.weightPlus = 1; Check(EnemyWeightClass(e) == kWtMedium, "weightplus 1 (fire demon, cultist) -> medium");
        e = Enemy(0, 0); e.weight = -1; Check(EnemyWeightClass(e) == kWtMedium, "weight unreadable -> medium (conservative)");
        e = Enemy(0, 0); e.weight = 6; Check(EnemyWeightClass(e) == kWtHeavy, "evil knight weight 6 -> heavy");
        e = Enemy(0, 0); e.weight = 4; Check(EnemyWeightClass(e) == kWtBeefy, "beefy weight 4 -> beefy");
        e = Enemy(0, 0); e.eType = 14; Check(EnemyWeightClass(e) == kWtBeefy, "brute e_type 14 -> beefy");
        e = Enemy(0, 0); e.beefy = true; Check(EnemyWeightClass(e) == kWtBeefy, "enemy.beefy -> beefy");
        e = Enemy(0, 0); e.weight = 15; e.tossable = 0; Check(EnemyWeightClass(e) == kWtUnjuggleable, "big troll (weight 15, tossable false) -> unjuggleable");
        e = Enemy(0, 0); e.eType = 18; Check(EnemyWeightClass(e) == kWtUnjuggleable, "stove face -> unjuggleable");
        e = Enemy(0, 0); e.boss = true; Check(EnemyWeightClass(e) == kWtUnjuggleable, "boss -> left to the boss logic");
        e = Enemy(0, 0); e.flying = true; Check(EnemyWeightClass(e) == kWtUnjuggleable, "flier -> unjuggleable");
    }
    if (Run(scen, "combo")) {
        // v0.8.0-test1 sim: the bot's jump is airborne 60..800 ms after A (body arc to -100); the target is launched by a
        // hit while it's in reach (X: 450 ms of air, Y: 700 ms; body falls linearly from -60), unless relaunch is off
        struct R { int presses; char seq[96]; int n; int minGapX, minGapY, maxGapH; bool yFloat, xToward; int jumps, maxLx; ULONGLONG dur;
                   const char* why; int strings; float myBodyAtFirstY; ULONGLONG airMs; int firstHitMs; int minGapXX; };
        struct Opt { bool foeStays = true; int launches = 999; bool spin = false; bool low = false; bool knockAway = false; bool foeHigh = false; bool pvp = false; };
        auto sim = [](int cls, Opt op) {
            R r = {}; r.minGapX = r.minGapY = r.minGapXX = 99999; r.yFloat = r.xToward = true; r.myBodyAtFirstY = 1; r.firstHitMs = -1; WORD prevHit = 0; ULONGLONG firstJump = 0;
            AirCombo c; ULONGLONG now = 1000000, t0 = now; AirComboStart(c, cls, 1, now, op.spin, op.low, op.pvp);
            ULONGLONG jumpAt = 0, punchUntil = 0, lastPress = 0, foeUp = 0, foeUpLen = 1; WORD prev = 0; WORD lastBtn = 0; int launches = 0;
            for (int f = 0; f < 400; ++f, now += 16) {
                bool air = jumpAt && now - jumpAt > 60 && now - jumpAt < 800;
                float t = jumpAt ? (now - jumpAt) / 800.f : 0, myBody = air ? -400.f * t * (1 - t) : 0.f;
                float foeBody = now < foeUp ? (op.foeHigh ? -60.f : -60.f * (float)(foeUp - now) / (float)foeUpLen) : 0.f;
                bool away = op.knockAway && launches >= op.launches && now >= foeUp;
                VPadState o;
                if (!AirComboStep(c, air, now < punchUntil, away ? 150.f : 40.f, 0, op.foeStays || now - t0 < 600, now, o, foeBody, myBody)) break;
                WORD b = o.buttons & ~prev; prev = o.buttons;
                if (b && getenv("V073DBG")) printf("    %d ms: %s%s%s air %d stage %d aIdx %d rej %d foeBy %.0f\n", (int)(now - t0), (b & kPadA) ? "A" : "", (b & kPadX) ? "X" : "", (b & kPadY) ? "Y" : "", air, c.stage, c.aIdx, c.rejumps, foeBody);
                if (b & kPadA) { if (!air) { jumpAt = now; ++r.jumps; lastPress = 0; if (!firstJump) firstJump = now; } if (r.n < 95) r.seq[r.n++] = 'A'; }   // gaps are measured within one jump
                if (b & (kPadX | kPadY)) {
                    if (lastPress) { int gap = (int)(now - lastPress); if (lastBtn == kPadX && gap < r.minGapX) r.minGapX = gap; if (lastBtn == kPadY && gap < r.minGapY) r.minGapY = gap;
                                     if (gap > r.maxGapH) r.maxGapH = gap; }
                    if ((b & kPadY) && r.myBodyAtFirstY > 0) r.myBodyAtFirstY = myBody;
                    if (r.firstHitMs < 0 && firstJump) r.firstHitMs = (int)(now - firstJump);
                    if ((b & kPadX) && prevHit == kPadX && lastPress && (int)(now - lastPress) < r.minGapXX) r.minGapXX = (int)(now - lastPress);
                    prevHit = (b & kPadY) ? kPadY : kPadX;
                    lastPress = now; lastBtn = (b & kPadY) ? kPadY : kPadX; punchUntil = now + ((b & kPadY) ? 300 : 200);
                    ++r.presses; if (r.n < 95) r.seq[r.n++] = (b & kPadY) ? 'Y' : 'X';
                    if (launches < op.launches && !away) { ++launches; foeUpLen = (b & kPadY) ? 700 : 450; foeUp = now + foeUpLen; }
                }
                if (air && lastPress) {
                    bool yPh = lastBtn == kPadY && now - lastPress < 160;
                    if (yPh && o.lx != 0) r.yFloat = false;
                    if (!yPh && lastBtn == kPadX && o.lx <= 0 && cls != kWtHeavy) r.xToward = false;
                }
                if (abs(o.lx) > r.maxLx) r.maxLx = abs(o.lx);
                r.dur = now - t0;
            }
            r.why = c.endReason; r.strings = c.strings; r.airMs = c.airMs;
            r.seq[r.n] = 0; return r;
        };
        auto hitsOf = [](const R& r, char* h) { int n = 0; for (int i = 0; r.seq[i]; ++i) if (r.seq[i] != 'A') h[n++] = r.seq[i]; h[n] = 0; return n; };
        printf("== air juggle driver (v0.8.0-test1)\n");
        Opt d;
        R l = sim(kWtLight, d);
        printf("  light: %s (%d presses, %d jumps, %llu ms, min gaps X %d Y %d, end %s, airtime %llu)\n", l.seq, l.presses, l.jumps, l.dur, l.minGapX, l.minGapY, l.why, l.airMs);
        { char h[96]; int n = hitsOf(l, h);
          Check(l.seq[0] == 'A' && n >= 10 && !strncmp(h, "XXXYYXXXYY", 10), "v0.8.0-test3 light: jump, then X X X Y Y repeated in the air (as play-tested)"); }
        Check(l.firstHitMs >= 300 && l.firstHitMs <= 450, "v0.8.0-test3 light: first hit at the top of the jump (300-450 ms after A; play-tested median 422)");
        Check(l.minGapXX >= 125 && l.minGapXX <= 160, "v0.8.0-test3 light: X X X fast (~130 ms apart, play-tested median 132)");
        Check(l.jumps >= 2 && l.jumps <= 5, "light: re-jumps while the enemy is still in reach (max 4)");
        Check(l.xToward, "light: holds toward the enemy on X presses");
        Check(l.yFloat, "light: lets go of the stick on Y presses (floats in place)");
        Check(l.minGapX >= 125 && l.minGapY >= 135, "light: never faster than the play-tested gaps (X >= 125 ms, Y >= 135 ms)");
        Check(l.dur <= 6100, "light: ends within the 6 s cap (the human stayed up ~6 s)");
        Check(l.airMs > 0, "air time of the target is tracked");
        Opt ld; ld.launches = 2; ld.knockAway = true;
        R l2 = sim(kWtLight, ld);
        printf("  light, target lands out of reach: %s (end %s, %d jumps)\n", l2.seq, l2.why, l2.jumps);
        Check((!strcmp(l2.why, "landed") || !strcmp(l2.why, "done")) && l2.jumps <= 2 && l2.dur < 2500, "light: target down and knocked out of reach -> the juggle ends (one follow-up jump at most while it was still up)");
        Opt mh; mh.foeHigh = true;
        R m = sim(kWtMedium, mh);
        printf("  medium: %s (min gaps X %d Y %d, strings %d, end %s)\n", m.seq, m.minGapX, m.minGapY, m.strings, m.why);
        { char h[96]; hitsOf(m, h);
          Check(m.seq[0] == 'A' && !strncmp(h, "XYYXYY", 6), "medium: launch jump, then X Y Y rounds in the air"); }
        Check(m.minGapX >= 330 && m.minGapY >= 330, "medium: spaced presses (~3 per second, >= 330 ms)");
        Check(m.strings <= 4 && m.jumps >= 1 && m.jumps <= 3, "medium: at most 4 rounds; re-jumps (max 2) only while the target is still up");
        Opt md; md.launches = 3;
        R m2 = sim(kWtMedium, md);
        printf("  medium, target dropping: %s (end %s)\n", m2.seq, m2.why);
        Check(strstr(m2.seq, "XYXA") != nullptr, "medium: X Y X A salvage when the target drops low");
        Check(!strcmp(m2.why, "done") || !strcmp(m2.why, "landed"), "medium: ends after the salvage");
        R h = sim(kWtHeavy, d);
        printf("  heavy (no spin): %s (body at first Y %.0f, min gaps X %d Y %d, end %s)\n", h.seq, h.myBodyAtFirstY, h.minGapX, h.minGapY, h.why);
        Check(!strncmp(h.seq, "AYYXX", 5), "heavy without the spin: a single jump, then Y Y X X");
        Check(h.myBodyAtFirstY > -35.f, "heavy: Y Y X X starts low, just before landing");
        Check(h.minGapX >= 170 && h.minGapY >= 170 && h.minGapY <= 220, "heavy: fast presses (~5-6 per second)");
        Opt hs; hs.spin = true;
        R h2 = sim(kWtHeavy, hs);
        printf("  heavy (spin): %s\n", h2.seq);
        Check(!strncmp(h2.seq, "AAYYXX", 6), "heavy with the spin unlocked: A A spin start, then Y Y X X");
        R b = sim(kWtBeefy, d);
        printf("  beefy: %s\n", b.seq);
        Check(!strncmp(b.seq, "XXXYAXXY", 8), "beefy: launcher X X X Y, then jump + air X X Y ... (unchanged)");
        R u = sim(kWtUnjuggleable, d);
        Check(u.presses == 0 && u.jumps == 0, "unjuggleable: no combo (normal logic)");
        Opt g; g.foeStays = false;
        R gl = sim(kWtLight, g);
        Check(gl.dur < 700 && !strcmp(gl.why, "lost"), "target lost -> juggle stops ('lost')");
        Opt lo; lo.low = true;
        R al = sim(kWtLight, lo);
        printf("  arena mob (light, kept low): %s (%d jumps, max stick %d)\n", al.seq, al.jumps, al.maxLx);
        Check(al.jumps <= 3 && al.maxLx <= 16000 && al.presses >= 4, "arena mob: light juggle kept lower (half push, at most 2 re-jumps)");
        GsThing pe = Enemy(0, 0); pe.player = true; pe.weight = 0; pe.weightPlus = 1;
        Check(EnemyWeightClass(pe) == kWtMedium, "a player target -> medium");
        // v0.8.0-test3: arena vs a player = the play-tested arena string
        Opt pv; pv.pvp = true; pv.spin = true;
        R p1 = sim(kWtMedium, pv);
        printf("  vs player (spin): %s (first hit %d ms, min X>X %d, end %s)\n", p1.seq, p1.firstHitMs, p1.minGapXX, p1.why);
        Check(!strncmp(p1.seq, "AXXXXA", 6), "v0.8.0-test3 vs player: jump, X X X X, then an air A (spin) - as play-tested in the arena");
        Check(p1.firstHitMs >= 200 && p1.firstHitMs <= 330 && p1.minGapXX >= 120 && p1.minGapXX <= 150, "v0.8.0-test3 vs player: first hit ~230 ms after A, X X X X ~125 ms apart");
        Opt pn2; pn2.pvp = true;
        R p2 = sim(kWtMedium, pn2);
        printf("  vs player (no spin): %s\n", p2.seq);
        { char h[96]; hitsOf(p2, h); Check(p2.seq[0] == 'A' && !strncmp(h, "XXXXYY", 6), "v0.8.0-test3 vs player without the spin: X X X X Y Y"); }
        R mm = sim(kWtMedium, mh);
        { char h[96]; hitsOf(mm, h); Check(!strncmp(h, "XYYXYY", 6) && mm.minGapX >= 330, "v0.8.0-test3 medium enemy: X Y Y string and spacing unchanged (no medium enemy in the play-tests)"); }
        {   // steering: the target crosses under the bot -> it turns; depth offset -> the stick follows it
            AirCombo c; ULONGLONG now = 2000000; AirComboStart(c, kWtLight, 1, now); VPadState o; bool air = false; ULONGLONG ja = 0; WORD pv2 = 0;
            int lxNeg = 0, lyNeg = 0;
            for (int f = 0; f < 60; ++f, now += 16) {
                air = ja && now - ja > 60 && now - ja < 800;
                float t = ja ? (now - ja) / 800.f : 0, by = air ? -400.f * t * (1 - t) : 0.f;
                bool late = f > 30;
                if (!AirComboStep(c, air, false, late ? -40.f : 40.f, late ? 20.f : 0.f, true, now, o, -40.f, by)) break;
                WORD b = o.buttons & ~pv2; pv2 = o.buttons; if ((b & kPadA) && !air) ja = now;
                if (late && o.lx < 0) ++lxNeg;
                if (late && o.ly < 0) ++lyNeg;
            }
            Check(lxNeg > 0, "v0.8.0-test3: turns with a target that crossed under it (stick toward the new side)");
            Check(lyNeg > 0, "v0.8.0-test3: follows the target's depth in the air (stick down for a target lower on screen)");
            AirCombo s2; ULONGLONG t2 = 3000000; AirComboStart(s2, kWtLight, 1, t2); VPadState o2;
            AirComboStep(s2, false, false, 40, 0, true, t2, o2, 0, 0);
            Check(!AirComboStep(s2, false, false, 40, 0, true, t2 + 5000, o2, 0, 0) && !strcmp(s2.endReason, "stale"), "v0.8.0-test3: a juggle not stepped for seconds (level change) ends as 'stale'");
        }
    }
    if (Run(scen, "boss081")) {
        printf("== v0.8.1 boss detection (party-size / Insane health scaling must not make regular enemies bosses) + refused-juggle log\n");
        // (hitW, health_max, nofight, e_type)
        Check(!GsIsBossEnemy(20, 190 * 1.6f, false, 16), "Saracen at 4 players (health 304, e_type 16): not a boss");
        Check(!GsIsBossEnemy(20, 190 * 1.6f, false, 9), "fencer at 4 players (304): not a boss");
        Check(!GsIsBossEnemy(20, 220 * 1.6f, false, 17), "chainmail knight at 4 players (352): not a boss");
        Check(!GsIsBossEnemy(20, 220 * 1.6f, false, 11), "industrialist at 4 players (352): not a boss");
        Check(!GsIsBossEnemy(20, 250 * 1.6f, false, 14), "brute at 4 players (400): not a boss");
        Check(!GsIsBossEnemy(20, 190 * 10.f, false, 16), "Saracen in Insane (1900): not a boss");
        Check(!GsIsBossEnemy(40, 80.f, false, 7), "barbarian: not a boss");
        Check(GsIsBossEnemy(130, 350, true, 0), "war machine (w 130, nofight): boss");
        Check(GsIsBossEnemy(20, 100, true, 0), "any nofight enemy (the real boss flag): boss");
        Check(GsIsBossEnemy(70, 250, true, 7), "barbarian boss (w 70, helmet 7, nofight): boss");
        Check(GsIsBossEnemy(20, 330 * 1.6f, false, 18), "Stove Face (e_type 18): still a boss (boss tactics)");
        Check(GsIsBossEnemy(80, 1500, false, 0), "wide boss (w >= 60): boss");
        Check(GsIsBossEnemy(20, 400, false, 0), "type-less enemy with health >= 300 and no w (the groom / finale crab): still a boss");
        // the weight class follows: a not-boss Saracen is juggleable, a boss and Stove Face never
        GsThing sar = Enemy(400, 300); sar.eType = 16; sar.healthMax = sar.health = 304; sar.boss = GsIsBossEnemy(sar.hitW, sar.healthMax, sar.nofight, sar.eType);
        Check(!sar.boss && EnemyWeightClass(sar) == kWtLight, "Saracen (4 players): light, juggleable");
        GsThing sf = Enemy(400, 300); sf.eType = 18; sf.healthMax = sf.health = 528; sf.weightPlus = 1; sf.boss = GsIsBossEnemy(sf.hitW, sf.healthMax, sf.nofight, sf.eType);
        Check(sf.boss && EnemyWeightClass(sf) == kWtUnjuggleable, "Stove Face: boss and never juggled");
        GsThing wm = Enemy(400, 300); wm.hitW = 130; wm.nofight = true; wm.healthMax = wm.health = 650; wm.boss = GsIsBossEnemy(wm.hitW, wm.healthMax, wm.nofight, wm.eType);
        Check(wm.boss && EnemyWeightClass(wm) == kWtUnjuggleable, "boss: never juggled");
        // in a fight: the Saracen gets juggled (start line in the log); a real boss is refused, with one rate-limited reason line
        auto fightVs = [&](GsThing proto, int secs) {
            g_Ini = BotIni(); g_Ini.airCombos = true; BotAiTestNoEntryGrace(true);
            for (int k = 0; k < 3; ++k) BotAiReset(k);
            g_BotConfig.slot[0].enabled = true; g_BotConfig.slot[1].enabled = false; g_BotConfig.slot[2].enabled = false;
            ULONGLONG now = 9000000 + (ULONGLONG)secs * 1000 * 7; float px = 360; ULONGLONG jumpAt = 0; WORD prev = 0; int jumps = 0;
            for (ULONGLONG t0 = now; now - t0 < (ULONGLONG)secs * 1000; now += 16) {
                GameSnapshot gs = Base(1); gs.entrySeq = 7; gs.players[1].x = px; gs.players[1].level = 2; gs.players[1].magic = 0;
                bool air = jumpAt && now - jumpAt < 650; gs.players[1].jumping = air; gs.players[1].bodyY = air ? -60.f : 0.f;
                GsThing e = proto; e.x = px + 40; e.hitX = e.x; gs.enemies[gs.enemyCount++] = e; gs.enemiesOnScreen = 1;
                VPadState v = BotAiTick(0, 1, gs, now);
                WORD b = v.buttons & ~prev; prev = v.buttons;
                if ((b & kPadA) && !air) { jumpAt = now; ++jumps; }
            }
            return jumps;
        };
        auto slurp = [&](char* buf, size_t n) { LogFlush(); memset(buf, 0, n); FILE* fp = fopen("v073test.log", "rb"); size_t r = fp ? fread(buf, 1, n - 1, fp) : 0; (void)r; if (fp) fclose(fp); };
        static char lg[1 << 18];
        int j1 = fightVs(sar, 20);
        slurp(lg, sizeof(lg));
        Check(strstr(lg, "juggle P2 eType=16 weight=0") != nullptr && j1 >= 1, "regular late-level enemy (Saracen, health 304) is juggled: start line + jump");
        const char* mark = lg + strlen(lg);
        int j2 = fightVs(wm, 100);
        slurp(lg, sizeof(lg));
        const char* after = strstr(lg, "juggle refused");
        int lines = 0; for (const char* q = lg; (q = strstr(q, "juggle refused")) != nullptr; ++q) ++lines;
        Check(after != nullptr && strstr(after, "boss ") != nullptr && strstr(after, "nofight=1") != nullptr && strstr(after, "hitW=130") != nullptr, "boss in reach: a 'juggle refused' line names the reason (boss), health_max, hitW, nofight");
        Check(lines >= 1 && lines <= 4, "refused-juggle lines are rate-limited (100 s of a boss fight -> a few lines, not one per frame)");
        (void)mark; (void)j2;
    }
    if (Run(scen, "sandwich")) {
        printf("== sandwich decision\n");
        GameSnapshot gs = Base(1); gs.players[1].beefies = 1; gs.players[1].health = 25;
        gs.enemies[gs.enemyCount++] = Enemy(420, 300);
        bool res = false;
        Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 1, "25% hp, enemy close -> eat");
        gs.players[1].health = 34; Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 0, "34% hp -> keep (threshold 33%)");
        gs.players[1].health = 25; gs.enemies[0].beefy = true; Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 1, "v0.7.3-test4: enemy beefy near, low hp -> still eats");
        gs.enemies[0].beefy = false; gs.enemies[0].eType = 14; Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 1, "v0.7.3-test4: brute (e_type 14) near, low hp -> still eats");
        gs.players[1].health = 80; gs.enemies[0].beefy = true; Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 0, "enemy beefy near but hp fine -> keeps it (low hp is the trigger)");
        gs.players[1].health = 25; gs.enemies[0].beefy = false;
        gs.enemies[0].eType = 0; gs.enemies[0].x = 900; Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 0, "no enemy near -> keep");
        gs.enemies[0].x = 420; gs.players[1].health = 90; gs.bossFight = true;
        Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 0, "boss fight flag + 90% hp -> keep (old bug: any enemy counted)");
        gs.bossFight = false; gs.players[1].health = 25;
        gs.ripoffs[gs.ripoffCount++] = { 900, 300, 60, 30, true, true, false };
        Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 0 && res, "only sandwich + ripoff door ahead -> keep it");
        gs.players[2].present = gs.players[2].alive = true; gs.players[2].num = 3; gs.players[2].beefies = 1; gs.players[2].healthMax = 100; gs.players[2].health = 100;
        Check(BotSandwichWanted(gs, 1, &gs.players[0], &res) == 1, "two sandwiches + door: the lower-number bot may eat");
        GameSnapshot v = Base(1); v.level = 30; v.bossFight = true; v.players[1].beefies = 1;
        GsThing bs = Enemy(450, 300); bs.boss = true; v.enemies[v.enemyCount++] = bs;
        Check(BotSandwichWanted(v, 1, &v.players[0], &res) == 2, "volcano boss in reach at full hp -> eat (unchanged v0.7.0 rule)");
        v.enemies[0].x = 800; Check(BotSandwichWanted(v, 1, &v.players[0], &res) == 0, "volcano boss far -> keep");
    }
    if (Run(scen, "ini")) {
        printf("== ini air_combos\n");
        BotIni o; char prob[1024];
        const char* t1 = "aggression = 50\n"; BotIniParse(t1, (int)strlen(t1), o, prob, sizeof(prob));
        Check(o.airCombos && !strstr(prob, "air_combos"), "missing (older ini) -> on, not reported (appended at load)");
        BotIni o2; const char* t2 = "air_combos = 0\n"; BotIniParse(t2, (int)strlen(t2), o2, prob, sizeof(prob));
        Check(!o2.airCombos, "air_combos = 0 -> off");
        BotIni o3; const char* t3 = "air_combos = maybe\n"; BotIniParse(t3, (int)strlen(t3), o3, prob, sizeof(prob));
        Check(o3.airCombos && strstr(prob, "air_combos"), "bad value -> on and reported");
    }
    if (Run(scen, "aircombo")) {
        printf("== air combos in a fight (BotAiTick): on -> jump strings on a light enemy; off -> old behaviour (no A from the combo)\n");
        auto fight = [&](bool on, int& aPress, int& yPress, int& xPress) {
            g_Ini = BotIni(); g_Ini.airCombos = on; BotAiTestNoEntryGrace(true);
            for (int k = 0; k < 3; ++k) BotAiReset(k);
            g_BotConfig.slot[0].enabled = true; g_BotConfig.slot[1].enabled = false; g_BotConfig.slot[2].enabled = false;
            ULONGLONG now = 5000000; float px = 360, pyBody = 0; ULONGLONG jumpAt = 0; WORD prev = 0;
            aPress = yPress = xPress = 0;
            for (int f = 0; f < 400; ++f, now += 16) {
                GameSnapshot gs = Base(1); gs.entrySeq = 7; gs.players[1].x = px; gs.players[1].level = 2;
                bool air = jumpAt && now - jumpAt < 650; gs.players[1].jumping = air; gs.players[1].bodyY = air ? -60.f : 0.f;
                gs.players[1].magic = 0;
                GsThing e = Enemy(px + 40, 300); gs.enemies[gs.enemyCount++] = e; gs.enemiesOnScreen = 1;
                VPadState v = BotAiTick(0, 1, gs, now);
                WORD b = v.buttons & ~prev; prev = v.buttons;
                if ((b & kPadA) && !air) { jumpAt = now; ++aPress; }
                if (b & kPadY) ++yPress; if (b & kPadX) ++xPress;
                if (getenv("V073DBG") && b) printf("   %d ms: %s%s%s%s lx %d air %d\n", (int)(f * 16), (b & kPadA) ? "A" : "", (b & kPadX) ? "X" : "", (b & kPadY) ? "Y" : "", (b & kPadB) ? "B" : "", v.lx, air);
                (void)pyBody;
            }
        };
        int a1, y1, x1, a0, y0, x0;
        fight(true, a1, y1, x1); fight(false, a0, y0, x0);
        printf("  on: A %d, X %d, Y %d | off: A %d, X %d, Y %d\n", a1, x1, y1, a0, x0, y0);
        Check(a1 >= 2 && y1 >= 2, "air_combos = 1: jump + X X Y Y strings on a light enemy");
        Check(x0 >= 4, "air_combos = 0: still fights with the old X combos");
        Check(a1 > a0, "air_combos = 0: fewer jumps (the combo driver is off)");
        g_Ini = BotIni();
    }
    if (Run(scen, "arenajuggle")) {
        printf("== v0.8.0-test1: juggles in the arena against a player (medium), and on arena mobs\n");
        auto fight = [&](bool on, int& aPress, int& yPress) {
            g_Ini = BotIni(); g_Ini.airCombos = on; BotAiTestNoEntryGrace(true);
            for (int k = 0; k < 3; ++k) BotAiReset(k);
            g_BotConfig.slot[0].enabled = true; g_BotConfig.slot[1].enabled = false; g_BotConfig.slot[2].enabled = false;
            ULONGLONG now = 7000000; float px = 360; ULONGLONG jumpAt = 0; WORD prev = 0;
            aPress = yPress = 0;
            for (int f = 0; f < 500; ++f, now += 16) {
                GameSnapshot gs = Base(1); gs.entrySeq = 7; gs.level = 46; gs.arenaBattle = true; gs.arenaMode = 0; gs.vsFight = true;
                gs.players[1].x = px; gs.players[1].level = 2; gs.players[1].magic = 0;
                gs.players[0].x = px + 40; gs.players[0].facing = -1;
                bool air = jumpAt && now - jumpAt < 650; gs.players[1].jumping = air; gs.players[1].bodyY = air ? -60.f : 0.f;
                VPadState v = BotAiTick(0, 1, gs, now);
                WORD b = v.buttons & ~prev; prev = v.buttons;
                if ((b & kPadA) && !air) { jumpAt = now; ++aPress; }
                if (b & kPadY) ++yPress;
            }
        };
        int a1, y1, a0, y0;
        fight(true, a1, y1); fight(false, a0, y0);
        printf("  vs player: on A %d Y %d | off A %d Y %d\n", a1, y1, a0, y0);
        Check(a1 >= 1 && y1 >= 2 && a1 > a0, "arena vs a player: the bot juggles (jump + X Y Y)");
        LogFlush();
        char buf[1 << 16] = {}; FILE* fp = fopen("v073test.log", "rb");
        if (fp) { fread(buf, 1, sizeof(buf) - 1, fp); fclose(fp); }
        Check(strstr(buf, "class=medium") && strstr(buf, "target=player"), "player target logged as class=medium (target=player)");
        // arena mob, weight 2 (arena level weights 1-3): light juggle kept low
        g_Ini = BotIni(); g_Ini.airCombos = true; BotAiTestNoEntryGrace(true);
        for (int k = 0; k < 3; ++k) BotAiReset(k);
        g_BotConfig.slot[0].enabled = true; g_BotConfig.slot[1].enabled = false; g_BotConfig.slot[2].enabled = false;
        ULONGLONG now = 9000000; ULONGLONG jumpAt = 0; WORD prev = 0; int am = 0;
        for (int f = 0; f < 400; ++f, now += 16) {
            GameSnapshot gs = Base(1); gs.entrySeq = 7; gs.level = 20; gs.arenaBattle = true; gs.arenaMode = 0;
            gs.players[1].x = 360; gs.players[1].level = 2; gs.players[1].magic = 0;
            bool air = jumpAt && now - jumpAt < 650; gs.players[1].jumping = air; gs.players[1].bodyY = air ? -60.f : 0.f;
            GsThing e = Enemy(400, 300); e.weight = 2; e.weightPlus = 0; e.id = 0x5151; gs.enemies[gs.enemyCount++] = e; gs.enemiesOnScreen = 1;
            VPadState v = BotAiTick(0, 1, gs, now);
            WORD b = v.buttons & ~prev; prev = v.buttons;
            if ((b & kPadA) && !air) { jumpAt = now; ++am; }
        }
        LogFlush();
        memset(buf, 0, sizeof(buf)); fp = fopen("v073test.log", "rb");
        if (fp) { fread(buf, 1, sizeof(buf) - 1, fp); fclose(fp); }
        printf("  arena mob: %d jumps\n", am);
        Check(am >= 1 && strstr(buf, "class=light(arena-low)"), "arena mob (weight 2): light juggle, kept low");
        Check(strstr(buf, "juggle end P2: reason=") != nullptr, "juggle end line logged");
        g_Ini = BotIni();
    }
    if (Run(scen, "archery")) {
        printf("== training room archery: targets top/middle/bottom, one arrow per bot\n");
        GameSnapshot gs = Base(3); gs.level = 2;
        // bullseye1 middle, bullseye2 bottom, bullseye3 raised (top); zones match the f_ProjectileHitWallH checks
        GsBullseye b1; b1.num = 1; b1.x = 700; b1.y = 280; b1.zoneY = 280; b1.zoneH = 12; b1.hitY = 250; b1.hitH = 15; b1.hitL = 690; b1.hitR = 710;
        GsBullseye b2 = b1; b2.num = 2; b2.y = b2.zoneY = 340; b2.hitY = 310;
        GsBullseye b3 = b1; b3.num = 3; b3.y = b3.zoneY = 220; b3.hitY = 190 - 80;   // LEVEL2: bullseye3 hitzone.y -= 80
        gs.bullseyes[0] = b1; gs.bullseyes[1] = b2; gs.bullseyes[2] = b3; gs.bullseyeCount = 3;
        bool isBot[4] = { false, true, true, true };
        Check(ArcheryTargetFor(gs, 1, isBot) == 2, "P2 -> top target (bullseye3)");
        Check(ArcheryTargetFor(gs, 2, isBot) == 0, "P3 -> middle target");
        Check(ArcheryTargetFor(gs, 3, isBot) == 1, "P4 -> bottom target");
        bool two[4] = { false, false, true, true }; gs.players[1].present = true;
        Check(ArcheryTargetFor(gs, 2, two) == 2 && ArcheryTargetFor(gs, 3, two) == 0, "fewer bots: the first targets (top, then middle)");
        float ly = ArcheryLaneY(b1);
        Check(ly - 30 >= b1.hitY - b1.hitH && ly - 30 <= b1.hitY + b1.hitH && ly >= b1.zoneY - b1.zoneH && ly <= b1.zoneY + b1.zoneH, "lane y puts the arrow in the hit zone and the depth band");
        Check(ArcheryJumpBodyY(b1, ly) == 0, "middle target: standing shot");
        float ly3 = ArcheryLaneY(b3);
        Check(ArcheryJumpBodyY(b3, ly3) < -40, "raised top target: needs a jump shot");

        // full run: 3 bots walk to their stands, select the bow, face right, fire once each
        g_Ini = BotIni(); BotAiTestNoEntryGrace(true);
        for (int k = 0; k < 3; ++k) { BotAiReset(k); g_BotConfig.slot[k].enabled = true; }
        struct Pp { float x, y; int item, facing; ULONGLONG jumpAt; int shots; float shotY, shotBody, shotX; int shotFacing; } P[4] = {};
        for (int i = 1; i <= 3; ++i) { P[i].x = 200 + 40 * i; P[i].y = 300; P[i].item = 4; P[i].facing = -1; }
        P[0].x = 150; P[0].y = 300; P[0].item = 1;
        ULONGLONG now = 9000000; WORD prev[3] = {};
        for (int f = 0; f < 1500; ++f, now += 16) {
            GameSnapshot g = gs; g.entrySeq = 11; g.enemyCount = 0; g.enemiesOnScreen = 0;
            for (int i = 0; i <= 3; ++i) { auto& p = g.players[i]; p.present = p.alive = true; p.x = P[i].x; p.y = P[i].y; p.equipped = P[i].item; p.facing = P[i].facing;
                bool air = P[i].jumpAt && now - P[i].jumpAt < 600; p.jumping = air;
                p.bodyY = air ? -(float)(sin((now - P[i].jumpAt) / 600.0 * 3.14159) * 110.0) : 0.f; }
            for (int k = 0; k < 3; ++k) {
                VPadState v = BotAiTick(k, k + 1, g, now);
                Pp& b = P[k + 1]; WORD e = v.buttons & ~prev[k]; prev[k] = v.buttons;
                if (v.lx > 8000) { b.x += 3; b.facing = 1; } else if (v.lx < -8000) { b.x -= 3; b.facing = -1; }
                if (v.ly > 8000) b.y -= 2; else if (v.ly < -8000) b.y += 2;
                if (e & (kPadRB | kPadLB)) b.item = 1;
                if ((e & kPadA) && !(b.jumpAt && now - b.jumpAt < 600)) b.jumpAt = now;
                if ((e & kPadB) && b.item == 1) { ++b.shots; b.shotY = b.y; b.shotBody = g.players[k + 1].bodyY; b.shotX = b.x; b.shotFacing = b.facing; }
            }
        }
        for (int i = 1; i <= 3; ++i) printf("  P%d at (%d,%d) shots %d (ground y %d, body %d)\n", i + 1, (int)P[i].x, (int)P[i].y, P[i].shots, (int)P[i].shotY, (int)P[i].shotBody);
        Check(P[1].shots == 1 && P[2].shots == 1 && P[3].shots == 1, "each bot fired exactly one arrow");
        auto hits = [&](const Pp& p, const GsBullseye& t) { float ay = p.shotY - 30 + p.shotBody;
            return p.shotY >= t.zoneY - t.zoneH && p.shotY <= t.zoneY + t.zoneH && ay >= t.hitY - t.hitH - 4 && ay <= t.hitY + t.hitH + 4; };
        Check(hits(P[2], b1), "P3's arrow lines up with the middle target");
        Check(hits(P[3], b2), "P4's arrow lines up with the bottom target");
        Check(P[1].shotY >= b3.zoneY - b3.zoneH && P[1].shotY <= b3.zoneY + b3.zoneH && P[1].shotBody < -40, "P2 jump-shoots in the top target's lane");
        Check(P[1].shotX < b3.hitL && P[2].shotX < b1.hitL && P[3].shotX < b2.hitL && P[1].shotFacing == 1 && P[2].shotFacing == 1 && P[3].shotFacing == 1, "all shot from the left of the targets, facing them");
        // a second visit (new entrySeq) shoots again, the same visit does not
        int before = P[1].shots;
        for (int f = 0; f < 200; ++f, now += 16) { GameSnapshot g = gs; g.entrySeq = 11; for (int i = 0; i <= 3; ++i) { g.players[i].x = P[i].x; g.players[i].y = P[i].y; g.players[i].equipped = 1; }
            VPadState v = BotAiTick(0, 1, g, now); if (v.buttons & kPadB) { ++P[1].shots; break; } }
        Check(P[1].shots == before, "no second arrow in the same visit");
    }
    if (Run(scen, "join")) {
        printf("== join sequence: three bots toggled ~1 s apart from the F7 menu on character select (the user's 13:49 session)\n");
        // P2 on at 0 s, P3 at 1.3 s, P4 at 2.4 s. The F7 menu stays open. P4 (pad 3, the keyboard pad) has an unreadable portrait for 6 s
        // after its join tap and its own portrait reads "selected" meanwhile. The human has not locked in until later.
        BotsTestLobbyReset(); BotAiTestNoEntryGrace(true);
        for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = false; g_BotConfig.slot[k].character = k + 1; g_BotConfig.status[k].gamePad = k + 1; }
        int want[3]; for (int k = 0; k < 3; ++k) want[k] = GameCharIdForMenuIndex(k + 1);
        g_BotConfig.menuOpen = true; g_testHumanA = 0;
        ULONGLONG now = 20000000, t0 = now; bool humanSel = false, echoOnTap = true; bool botSel[3] = {};
        ULONGLONG tapAt[3] = {}, confAt[3] = {}; bool prevA[3] = {}; bool conf[3] = {};
        ULONGLONG toggleAt[3] = { 0, 1300, 2400 };
        auto tick = [&]() {
            for (int b = 0; b < 3; ++b) {
                if (!g_BotConfig.slot[b].enabled && now - t0 >= toggleAt[b]) g_BotConfig.slot[b].enabled = true;
                if (!g_BotConfig.slot[b].enabled) continue;
                GameSnapshot g; g.inLobby = true;
                for (int k = 0; k < 4; ++k) {
                    GsLobbySlot& L = g.lobby[k]; L.numChars = 5; L.charIndex = 3; L.playerType = 1;
                    for (int c = 1; c <= 5; ++c) L.chars[c] = (unsigned char)c;
                    L.lobbyPlayerRead = true; L.active = k == 0; L.local = true; L.localPort = k; L.overlayVisible = 1; L.selected = false;
                }
                g.lobby[0].selected = humanSel;
                for (int q = 0; q < 3; ++q) {
                    GsLobbySlot& L = g.lobby[q + 1];
                    L.selected = botSel[q];
                    ULONGLONG since = tapAt[q] ? now - tapAt[q] : 0;
                    L.active = tapAt[q] != 0;
                    if (q == 2) {                                           // P4: unreadable for 6 s after its tap, flagged "selected" meanwhile
                        if (tapAt[q] && since < 6000) { L.numChars = 0; L.playerType = 0; L.selected = true; }
                        else if (!tapAt[q]) { L.numChars = 0; L.playerType = 0; }
                    }
                    if (L.numChars > 0) { L.playerType = want[q]; L.chars[3] = (unsigned char)want[q]; }
                }
                VPadState o = BotsTestLobbyAuto(b, g, now);
                bool a = (o.buttons & kPadA) != 0;
                bool j, c; int pt; BotsTestLobbyState(b, &j, &c, &pt);
                if (a && !prevA[b] && !c && !tapAt[b]) { tapAt[b] = now; if (b == 2 && echoOnTap) ++g_testHumanA; }   // the join tap (P4's pad 3 = keyboard pad: counted as a human A)
                if (c && !conf[b]) { conf[b] = true; confAt[b] = now; }
                if (c && a) botSel[b] = true;
                prevA[b] = a;
            }
        };
        auto run = [&](ULONGLONG until) { for (; now - t0 < until; now += 16) tick(); };
        run(14000);
        printf("  join taps at %llu / %llu / %llu ms; confirmed: %d %d %d\n", tapAt[0] ? tapAt[0] - t0 : 0, tapAt[1] ? tapAt[1] - t0 : 0, tapAt[2] ? tapAt[2] - t0 : 0, conf[0], conf[1], conf[2]);
        Check(tapAt[0] && tapAt[1] && tapAt[2], "all three bots tapped A to join");
        Check(!conf[0] && !conf[1] && !conf[2], "menu open, human not locked in, P4's portrait flagged selected: nobody confirmed in 14 s");
        humanSel = true; run(24000);
        Check(!conf[0] && !conf[1] && !conf[2], "human locked in but the F7 menu is still open: still waiting");
        g_BotConfig.menuOpen = false; ULONGLONG closeAt = now; run(40000 + 24000);
        printf("  menu closed at %llu ms; confirmed at %llu / %llu / %llu\n", closeAt - t0, confAt[0] ? confAt[0] - t0 : 0, confAt[1] ? confAt[1] - t0 : 0, confAt[2] ? confAt[2] - t0 : 0);
        Check(conf[0] && conf[1] && conf[2], "menu closed: all three bots lock in, including the late joiner P4");
        Check(confAt[0] > tapAt[2] && confAt[1] > tapAt[2], "P2 and P3 only locked in after P4 had joined");
        // the same sequence with the menu closed and the human never locking in: still nobody confirms
        BotsTestLobbyReset(); BotAiTestNoEntryGrace(true);
        for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = false; botSel[k] = false; tapAt[k] = confAt[k] = 0; conf[k] = prevA[k] = false; }
        humanSel = false; g_BotConfig.menuOpen = false; t0 = now;
        run(15000);
        Check(!conf[0] && !conf[1] && !conf[2] && tapAt[2], "menu closed, human not locked in, P4 flagged selected: still nobody confirms");
        // a real human A (long after any bot's own tap) still counts when the lobby state can't be read
        BotsTestLobbyReset(); BotAiTestNoEntryGrace(true);
        for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = false; botSel[k] = false; tapAt[k] = confAt[k] = 0; conf[k] = prevA[k] = false; }
        humanSel = false; t0 = now; run(15000);
        Check(!conf[0] && !conf[1] && !conf[2], "P4's tap counted as a human A (echo): still nobody confirms");
        ++g_testHumanA; run(30000);
        Check(conf[0] && conf[1] && conf[2], "a real human A 12 s after the taps counts: all three confirm");
        // a human lock-in on the human's own portrait is still honoured, and joining finishes first
        BotsTestLobbyReset(); BotAiTestNoEntryGrace(true);
        for (int k = 0; k < 3; ++k) { g_BotConfig.slot[k].enabled = false; botSel[k] = false; tapAt[k] = confAt[k] = 0; conf[k] = prevA[k] = false; }
        humanSel = false; t0 = now; run(10000);
        Check(!conf[0] && !conf[1] && !conf[2], "(before the lock-in) nobody confirmed");
        humanSel = true; run(40000);
        Check(conf[0] && conf[1] && conf[2], "human locks in on the lobby state: all three confirm");
        g_BotConfig.menuOpen = false;
    }
    if (Run(scen, "chicken")) {
        printf("== arena beefy (level 46, specialmode 3): chickens first, only reachable ones; no pushing into the wall\n");
        // P1 human beefy at the left; bots P2..P4 non-beefy clumped at the right edge. A chicken sits off the right wall (a respawn
        // point outside the edges), one is hidden, one is valid at x 300, one at x 600. Edges 40..808.
        auto mk = [&](GsPlayer* bp[3]) {
            GameSnapshot gs = Base(3); gs.level = 46; gs.arenaBattle = true; gs.arenaMode = 3; gs.vsFight = true;
            for (int i = 0; i < 4; ++i) { gs.players[i].flag = i + 2; gs.players[i].port = i + 1; gs.players[i].human = false; gs.players[i].beefy = i == 0; }
            gs.players[0].x = 100; gs.players[0].y = 380; gs.players[0].human = true;
            for (int k = 0; k < 3; ++k) { gs.players[k + 1].x = 780; gs.players[k + 1].y = 340 + 25 * k; bp[k] = &gs.players[k + 1]; }
            return gs;
        };
        float bx[3] = { 780, 780, 780 }, by[3] = { 340, 365, 390 };
        for (int k = 0; k < 3; ++k) BotAiReset(k);
        BotAiTestNoEntryGrace(true);
        ULONGLONG now = 40000000;
        int ate[3] = {}; float closestToChicken[3] = { 1e9f, 1e9f, 1e9f }; float maxX[3] = { 0, 0, 0 }; int xTaps[3] = {};
        float chx[4] = { 900, 0, 300, 600 }, chy[4] = { 380, 380, 380, 440 };    // chicken 1 off the wall, chicken 2 hidden, 3 and 4 valid
        bool alive4 = true, alive3 = true;
        for (int f = 0; f < 60 * 25; ++f, now += 16) {
            GsPlayer* bp[3]; GameSnapshot gs = mk(bp); gs.tick = (DWORD)now;
            for (int k = 0; k < 3; ++k) { bp[k]->x = bx[k]; bp[k]->y = by[k]; }
            gs.chickenCount = 0;
            auto add = [&](int num, float x, float y, bool shown) { auto& c = gs.chickens[gs.chickenCount++]; c.x = x; c.y = y; c.active = true; c.num = num; c.shown = shown; };
            add(1, chx[0], chy[0], true); add(2, 400, 380, false);
            if (alive3) add(3, chx[2], chy[2], true);
            if (alive4) add(4, chx[3], chy[3], true);
            for (int k = 0; k < 3; ++k) {
                VPadState o = BotAiTick(k, k + 1, gs, now);
                bx[k] += o.lx / 32000.f * 6; by[k] += -o.ly / 32000.f * 4;
                if (bx[k] > 808) bx[k] = 808; if (bx[k] < 40) bx[k] = 40;
                if (bx[k] > maxX[k]) maxX[k] = bx[k];
                if (o.buttons & kPadX) ++xTaps[k];
                // a chicken within reach in front of a bot that swings is eaten
                if ((o.buttons & kPadX) && alive3 && fabsf(chy[2] - by[k]) < 18 && fabsf(chx[2] - bx[k]) < 70) { alive3 = false; ++ate[k]; }
                if ((o.buttons & kPadX) && alive4 && fabsf(chy[3] - by[k]) < 18 && fabsf(chx[3] - bx[k]) < 70) { alive4 = false; ++ate[k]; }
            }
        }
        printf("  ate %d %d %d, X taps %d %d %d, final x %.0f %.0f %.0f\n", ate[0], ate[1], ate[2], xTaps[0], xTaps[1], xTaps[2], bx[0], bx[1], bx[2]);
        Check(!alive3 && !alive4, "both reachable chickens were eaten (the off-wall and hidden chickens were ignored)");
        // no chicken at all (all off the walls / hidden): normal PvP, never a lock on an invalid target
        for (int k = 0; k < 3; ++k) BotAiReset(k);
        float bx2 = 780, by2 = 340; int walls = 0; ULONGLONG t2 = now + 100000;
        for (int f = 0; f < 60 * 4; ++f, t2 += 16) {
            GsPlayer* bp[3]; GameSnapshot gs = mk(bp); gs.tick = (DWORD)t2; bp[0]->x = bx2; bp[0]->y = by2; gs.players[2].present = gs.players[3].present = false;
            auto& c = gs.chickens[gs.chickenCount++]; c.x = 1200; c.y = 380; c.active = true; c.num = 1; c.shown = true;
            VPadState o = BotAiTick(0, 1, gs, t2);
            bx2 += o.lx / 32000.f * 6; by2 += -o.ly / 32000.f * 4; if (bx2 > 808) bx2 = 808;
            if (bx2 >= 806) ++walls;
        }
        printf("  only an off-wall chicken: bot x %.0f, frames at the wall %d\n", bx2, walls);
        Check(bx2 < 700, "an off-wall chicken is not a target: the bot goes for the opponent instead of the wall");
    }
    if (Run(scen, "chickenedges")) {
        printf("== arena beefy with stale screen edges (players and chickens far outside 40..808): chickens are still chased\n");
        GameSnapshot gs = Base(3); gs.level = 46; gs.arenaBattle = true; gs.arenaMode = 3; gs.vsFight = true;
        for (int i = 0; i < 4; ++i) { gs.players[i].flag = i + 2; gs.players[i].port = i + 1; gs.players[i].human = i == 0; gs.players[i].beefy = i == 0; }
        float bx[3] = { 100, 60, 130 }, by[3] = { -200, -160, -120 };
        gs.players[0].x = -900; gs.players[0].y = -150;
        for (int k = 0; k < 3; ++k) BotAiReset(k);
        BotAiTestNoEntryGrace(true);
        ULONGLONG now = 60000000; bool ate = false; int taps = 0; bool movedLeft = false; float minX[3] = { 1e9f, 1e9f, 1e9f };
        for (int f = 0; f < 60 * 15; ++f, now += 16) {
            gs.tick = (DWORD)now; gs.chickenCount = 0; gs.chickenTotal = 1; gs.chickenProbed = 1;
            auto& c = gs.chickens[gs.chickenCount++]; c.x = -300; c.y = -150; c.active = c.actFlag = true; c.num = 1; c.shown = true; c.vis = 1; c.px = -300; c.py = -150;
            if (ate) gs.chickenCount = 0;
            for (int k = 0; k < 3; ++k) { gs.players[k + 1].x = bx[k]; gs.players[k + 1].y = by[k]; }
            for (int k = 0; k < 3; ++k) {
                VPadState o = BotAiTick(k, k + 1, gs, now);
                bx[k] += o.lx / 32000.f * 6; by[k] += -o.ly / 32000.f * 4;
                if (o.lx < -8000) movedLeft = true;
                if (bx[k] < minX[k]) minX[k] = bx[k];
                if (getenv("V073DBG") && k == 0 && f % 60 == 0) printf("   t %d s: bot0 (%.0f,%.0f) lx %d ate %d\n", f / 60, bx[0], by[0], o.lx, ate);
                if (o.buttons & kPadX) { ++taps; if (!ate && fabsf(-150 - by[k]) < 18 && fabsf(-300 - bx[k]) < 70) ate = true; }
            }
        }
        printf("  ate %d, walked left %d, X taps %d, final x %.0f %.0f %.0f\n", ate, movedLeft, taps, bx[0], bx[1], bx[2]);
        Check(movedLeft && ate, "stale edges (outside players) are ignored: the chicken at x -300 is chased and eaten");
        Check(minX[0] < -200 && minX[1] < -200 && minX[2] < -200, "every bot walked to the chicken area (the stale walls did not pin it at its start)");
    }
    if (Run(scen, "bob")) {
        printf("== back off barbarian: constant hopping, per-round reset, seat/pad mismatch (bot switched off and on)\n");
        auto board = [&]() {
            GameSnapshot gs; gs.bob = true; gs.bobStarted = true; gs.bobMinX = 0; gs.bobMinY = 0; gs.bobW = 9; gs.bobH = 9;
            for (int y = 0; y < 9; ++y) for (int x = 0; x < 9; ++x) { int i = x + y * 9; gs.bobBlocked[i] = 0; gs.bobButton[i] = (unsigned char)((x + 2 * y) % 4); }
            return gs; };
        auto sim = [&](GameSnapshot& gs, int slot, int pad, int portOnBoard, ULONGLONG& now, int ms, bool withEnemy, int& hops, int& maxGapMs) {
            static const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
            GameSnapshot::BobActor* P = nullptr;
            for (int i = 0; i < gs.bobActorCount; ++i) if (gs.bobActors[i].player && gs.bobActors[i].port == portOnBoard) P = &gs.bobActors[i];
            WORD prevB = 0; ULONGLONG lastHop = now; hops = 0; maxGapMs = 0;
            for (int e = 0; e < ms; e += 16, now += 16) {
                gs.tick = (DWORD)now;
                VPadState s; BotMenuDrive(slot, pad, gs, now, s);
                WORD face = s.buttons & (kPadA | kPadB | kPadX | kPadY);
                if (face && !(prevB & (kPadA | kPadB | kPadX | kPadY))) {
                    ++hops; int gap = (int)(now - lastHop); if (gap > maxGapMs) maxGapMs = gap; lastHop = now;
                    int btn = (s.buttons & kPadY) ? 0 : (s.buttons & kPadB) ? 1 : (s.buttons & kPadA) ? 2 : 3;
                    if (P) for (int d = 0; d < 4; ++d) { int nx = P->tx + dx[d], ny = P->ty + dy[d];
                        if (nx < 0 || ny < 0 || nx > 8 || ny > 8) continue;
                        if (gs.bobButton[nx + ny * 9] == btn) { P->tx = nx; P->ty = ny; break; } }
                }
                prevB = s.buttons;
                (void)withEnemy;
            }
            int gap = (int)(now - lastHop); if (gap > maxGapMs) maxGapMs = gap;
        };
        g_Ini.bobHopDelayMs = 1000;
        for (int k = 0; k < 3; ++k) g_BotConfig.slot[k].enabled = true;
        // 1. an open board, no barbarians: the bot keeps hopping (never idle for long)
        {
            g_BotConfig.status[1].gamePad = 2;
            GameSnapshot gs = board(); auto& P = gs.bobActors[gs.bobActorCount++]; P.used = P.player = true; P.port = 2; P.tx = 4; P.ty = 4;
            ULONGLONG now = 50000000; int hops, gap; sim(gs, 1, 2, 2, now, 20000, false, hops, gap);
            printf("  open board: %d hops in 20 s, longest gap %d ms\n", hops, gap);
            Check(hops >= 8 && gap <= 4500, "keeps hopping on an open board (longest idle <= 4.5 s)");
        }
        // 2. a second round after the first: state from the old round does not freeze it
        {
            GameSnapshot gs = board(); auto& P = gs.bobActors[gs.bobActorCount++]; P.used = P.player = true; P.port = 2; P.tx = 4; P.ty = 4;
            ULONGLONG now = 51000000; int hops, gap; sim(gs, 1, 2, 2, now, 8000, false, hops, gap);
            GameSnapshot lobby = board(); lobby.bobStarted = false; lobby.tick = (DWORD)now;
            for (int e = 0; e < 3000; e += 16, now += 16) { lobby.tick = (DWORD)now; VPadState s; BotMenuDrive(1, 2, lobby, now, s); }
            GameSnapshot g2 = board(); auto& P2 = g2.bobActors[g2.bobActorCount++]; P2.used = P2.player = true; P2.port = 2; P2.tx = 2; P2.ty = 6;
            sim(g2, 1, 2, 2, now, 12000, false, hops, gap);
            printf("  second round: %d hops in 12 s, longest gap %d ms\n", hops, gap);
            Check(hops >= 5 && gap <= 4500, "the next round hops just the same");
        }
        // 3. the bot was switched off and on: its pad is 2 but the game seated it on port 3 (P4 took the earlier seat)
        {
            g_BotConfig.status[1].gamePad = 2; g_BotConfig.status[2].gamePad = 1;      // P3 pad 2, P4 pad 1 (as logged)
            GameSnapshot gs = board();
            auto& A = gs.bobActors[gs.bobActorCount++]; A.used = A.player = true; A.port = 0; A.tx = 1; A.ty = 1;          // the human
            auto& B = gs.bobActors[gs.bobActorCount++]; B.used = B.player = true; B.port = 1; B.tx = 7; B.ty = 1;          // P4 (pad 1)
            auto& C = gs.bobActors[gs.bobActorCount++]; C.used = C.player = true; C.port = 3; C.tx = 4; C.ty = 6;          // P3 sits on port 3
            g_BotConfig.slot[0].enabled = false;                                                                           // (P2 is off)
            ULONGLONG now = 52000000; int hops, gap; sim(gs, 1, 2, 3, now, 12000, false, hops, gap);
            printf("  seat/pad mismatch: %d hops in 12 s\n", hops);
            Check(hops >= 4, "a bot whose pad is not on the board still plays (takes the one free player actor)");
            g_BotConfig.slot[0].enabled = true;
        }
        // 4. two bots have no known pad at all (-1, as logged after a toggle): each takes its own free actor, in slot order
        {
            g_BotConfig.status[0].gamePad = -1; g_BotConfig.status[1].gamePad = -1; g_BotConfig.status[2].gamePad = 3;
            GameSnapshot gs = board();
            for (int pt = 0; pt < 4; ++pt) { auto& A = gs.bobActors[gs.bobActorCount++]; A.used = A.player = true; A.port = pt; A.tx = 1 + 2 * pt; A.ty = 1 + pt; }
            ULONGLONG now = 53000000; int h2 = 0, h3 = 0, gap;
            // drive P2 and P3 interleaved on the same board
            WORD pb2 = 0, pb3 = 0;
            for (int e = 0; e < 10000; e += 16, now += 16) {
                gs.tick = (DWORD)now; VPadState a, b;
                BotMenuDrive(0, -1, gs, now, a); BotMenuDrive(1, -1, gs, now, b);
                const WORD F = kPadA | kPadB | kPadX | kPadY;
                if ((a.buttons & F) && !(pb2 & F)) ++h2; if ((b.buttons & F) && !(pb3 & F)) ++h3; pb2 = a.buttons; pb3 = b.buttons;
            }
            (void)gap; printf("  two unknown pads: P2 %d hops, P3 %d hops in 10 s\n", h2, h3);
            Check(h2 >= 3 && h3 >= 3, "both bots with an unknown pad still hop (each on its own actor)");
        }
        // 5. v0.7.9-fix1: boards wider/bigger than the old 20x20 limit (levels are 22x11 and 28x16 in the game; the old clamp put every tile of a
        //    22-wide level on the wrong index, so bots standing in it saw walls everywhere and never hopped). Bots must hop all over them.
        for (int variant = 0; variant < 2; ++variant) {
            const int W = variant ? 28 : 22, H = variant ? 16 : 11, MX = variant ? -13 : -10, MY = variant ? -8 : -5;
            GameSnapshot gs; gs.bob = true; gs.bobStarted = true; gs.bobMinX = MX; gs.bobMinY = MY; gs.bobW = W; gs.bobH = H;
            for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { int i = x + y * W; gs.bobBlocked[i] = 0; gs.bobButton[i] = (unsigned char)((x + 2 * y) % 4); }
            g_BotConfig.status[1].gamePad = 2;
            auto& P = gs.bobActors[gs.bobActorCount++]; P.used = P.player = true; P.port = 2; P.tx = variant ? 14 : 8; P.ty = variant ? 7 : 4;   // the far (right/bottom) edge: index >= 400 on the 28x16 board
            static const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
            ULONGLONG now = 54000000 + variant * 1000000; WORD prevB = 0; int hops = 0, maxIdx = 0, minX2 = 999, maxX2 = -999, maxY2 = -999;
            for (int e = 0; e < 40000; e += 16, now += 16) {
                gs.tick = (DWORD)now; VPadState s; BotMenuDrive(1, 2, gs, now, s);
                WORD face = s.buttons & (kPadA | kPadB | kPadX | kPadY);
                if (face && !(prevB & (kPadA | kPadB | kPadX | kPadY))) {
                    ++hops; int btn = (s.buttons & kPadY) ? 0 : (s.buttons & kPadB) ? 1 : (s.buttons & kPadA) ? 2 : 3;
                    for (int d = 0; d < 4; ++d) { int nx = P.tx + dx[d], ny = P.ty + dy[d];
                        int ix = nx - MX, iy = ny - MY; if (ix < 0 || iy < 0 || ix >= W || iy >= H) continue;
                        if (gs.bobButton[ix + iy * W] == btn) { P.tx = nx; P.ty = ny; break; } }
                }
                prevB = s.buttons;
                int ii = (P.tx - MX) + (P.ty - MY) * W; if (ii > maxIdx) maxIdx = ii;
                if (P.tx < minX2) minX2 = P.tx; if (P.tx > maxX2) maxX2 = P.tx; if (P.ty > maxY2) maxY2 = P.ty;
            }
            printf("  %dx%d board: %d hops in 40 s, x %d..%d, deepest y %d, highest tile index %d\n", W, H, hops, minX2, maxX2, maxY2, maxIdx);
            Check(hops >= 20, variant ? "a 28x16 board (448 tiles): the bot keeps hopping" : "a 22x11 board: the bot keeps hopping");
            Check(maxX2 - minX2 >= 3, variant ? "28x16: it roams across the board, not just in one corner" : "22x11: it roams across the board, not just in one corner");
        }
        g_BotConfig.status[1].gamePad = 2;
    }
    if (Run(scen, "lock")) {
        printf("== F7 menu: bots turn on in order (P2, P3, P4) and stay on until the main menu\n");
        auto allOff = [&]() { for (int k = 0; k < 3; ++k) g_BotConfig.slot[k].enabled = false; };
        auto on = [&](int k) { return g_BotConfig.slot[k].enabled; };
        const int P2 = 0, P3 = 2, P4 = 4;            // Bot rows are items 0, 2, 4
        allOff();
        Check(MenuBotToggleState(0) == kBotToggleReady && MenuBotToggleState(1) == kBotToggleGreyed && MenuBotToggleState(2) == kBotToggleGreyed,
              "start: P2 can be switched on, P3 and P4 are greyed");
        MenuTestActivate(P3, +1, true); MenuTestActivate(P4, +1, false); MenuTestActivate(P3, -1, false);
        Check(!on(1) && !on(2), "P3 and P4 are blocked while P2 is off (Enter and Left/Right do nothing)");
        MenuTestSelect(1); MenuTestMove(+1);
        Check(MenuTestSelected() != P3 && MenuTestSelected() != P4, "Down from P2's character skips the greyed P3 Bot row");
        int sel1 = MenuTestSelected(); MenuTestMove(-1);
        printf("  nav: down -> item %d, up -> item %d\n", sel1, MenuTestSelected());
        MenuTestActivate(P2, +1, true);
        Check(on(0) && MenuBotToggleState(0) == kBotToggleLocked && MenuBotToggleState(1) == kBotToggleReady && MenuBotToggleState(2) == kBotToggleGreyed,
              "P2 ON: P2 locked, P3 unlocked, P4 still greyed");
        MenuTestActivate(P4, +1, true);
        Check(!on(2), "P4 is still blocked while P3 is off");
        MenuTestActivate(P3, +1, true);
        Check(on(1) && MenuBotToggleState(1) == kBotToggleLocked && MenuBotToggleState(2) == kBotToggleReady, "P3 ON: P3 locked, P4 unlocked");
        MenuTestActivate(P4, +1, false);
        Check(on(2) && MenuBotToggleState(2) == kBotToggleLocked, "P4 ON: P4 locked (unlock goes in sequence)");
        MenuTestActivate(P2, +1, true); MenuTestActivate(P3, -1, false); MenuTestActivate(P4, +1, false); MenuTestActivate(P2, -1, true);
        Check(on(0) && on(1) && on(2), "an ON bot can't be turned off");
        {   // character pickers still work on locked bots
            int c0 = g_BotConfig.slot[1].character; MenuTestActivate(P3 + 1, +1, false);
            Check(g_BotConfig.slot[1].character != c0 && on(1), "character picker stays usable on a locked bot"); }
        // back at the main menu: g_bExitGame 0 -> 1
        BotsTestResetMainMenu();
        BotsMainMenuCheck(0);
        Check(on(0) && on(1) && on(2), "flag 0: still on");
        BotsMainMenuCheck(1);
        Check(!on(0) && !on(1) && !on(2), "main menu: all bots OFF");
        Check(MenuBotToggleState(0) == kBotToggleReady && MenuBotToggleState(1) == kBotToggleGreyed && MenuBotToggleState(2) == kBotToggleGreyed,
              "main menu: everything unlocked, P3 and P4 greyed again");
        MenuTestSelect(P4); MenuTestMove(+1);
        Check(MenuTestSelected() != 2 && MenuTestSelected() != 4, "selection left on a now-greyed row moves on");
    }
    printf("%s: %d ok, %d failed\n", g_fail ? "V073TEST FAIL" : "V073TEST PASS", g_ok, g_fail);
    return g_fail ? 1 : 0;
}

// link stubs (the EX link leaves out gamediag / xinput_virtual / hooks)
#include "gamediag.h"
#include "xinput_virtual.h"
namespace castlebots {
long g_testHumanA = 0;
long GameHumanAPresses() { return g_testHumanA; }
void VPadSetConnected(int, bool) {}
void VPadSetState(int, const VPadState&) {}
int VPadIndexForSlot(int slot) { return slot + 1; }
int VPadSlotForIndex(int i) { return i - 1; }
bool XInputRealState(int, VPadState& o) { o = VPadState(); return false; }
bool GamePadSampled(int, unsigned short& b, unsigned char& st, bool& conn, bool& bot, bool& kb) { b = 0; st = 0; conn = false; bot = false; kb = false; return true; }
int GamePadForXInputIndex(int i) { return i; }
}
