// Castle Bots - human input tracking. For every human game pad: when its buttons/stick or its
// player's state changes, log one "track:" line (at most one per 200 ms per pad) with the raw
// XInput state (if it is a real controller), the game's sampled bits and the player's position/state.
#include <windows.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "track.h"
#include "gamediag.h"
#include "xinput_virtual.h"
#include "log.h"

namespace castlebots {

namespace {
struct Seen {
    WORD gbtn = 0; BYTE gstick = 0; WORD xbtn = 0; int qlx = 0, qly = 0, lt = 0, rt = 0;
    int flags = -1, weapon = -1, alive = -1;
    ULONGLONG lastLog = 0; bool dirty = false;
};
Seen g_seen[4];

int Q(SHORT v) { int q = (int)lroundf(v / 8192.f); return q; }   // -4..4 (quarter steps)

void Names(char* o, WORD x, int lt, int rt) {
    static const struct { WORD b; const char* n; } k[] = {
        { kPadA, "A" }, { kPadB, "B" }, { kPadX, "X" }, { kPadY, "Y" }, { kPadLB, "LB" }, { kPadRB, "RB" },
        { kPadUp, "Up" }, { kPadDown, "Down" }, { kPadLeft, "Left" }, { kPadRight, "Right" },
        { kPadStart, "Start" }, { kPadBack, "Back" }, { kPadLThumb, "LS" }, { kPadRThumb, "RS" } };
    o[0] = 0;
    for (auto& e : k) if (x & e.b) { if (o[0]) strcat(o, "+"); strcat(o, e.n); }
    if (lt >= 64) { if (o[0]) strcat(o, "+"); strcat(o, "LT"); }
    if (rt >= 64) { if (o[0]) strcat(o, "+"); strcat(o, "RT"); }
    if (!o[0]) strcpy(o, "-");
}
} // namespace

void TrackTick(const GameSnapshot& gs, unsigned long long now) {
    for (int pad = 0; pad < 4; ++pad) {
        WORD gb; BYTE gst; bool conn, bot, kb;
        if (!GamePadSampled(pad, gb, gst, conn, bot, kb) || !conn || bot) continue;
        // the real XInput controller feeding this game pad, if any
        VPadState x; bool haveX = false;
        for (int xi = 0; xi < 4 && !haveX; ++xi)
            if (GamePadForXInputIndex(xi) == pad && VPadSlotForIndex(xi) < 0) haveX = XInputRealState(xi, x);
        const GsPlayer* pl = nullptr;
        for (auto& p : gs.players) if (p.present && p.port == pad + 1) pl = &p;
        if (!pl && !haveX && !gb && !gst) continue;     // idle keyboard pad with no player: nothing to say
        Seen& s = g_seen[pad];
        int flags = pl ? (pl->jumping | pl->blocking << 1 | pl->punching << 2 | pl->magicMode << 3) : 0;
        int qlx = haveX ? Q(x.lx) : 0, qly = haveX ? Q(x.ly) : 0;
        int lt = haveX ? (x.lt >= 64) : 0, rt = haveX ? (x.rt >= 64) : 0;
        WORD xb = haveX ? x.buttons : 0;
        bool changed = gb != s.gbtn || gst != s.gstick || xb != s.xbtn || qlx != s.qlx || qly != s.qly || lt != s.lt || rt != s.rt ||
                       (pl && (flags != s.flags || pl->weapon != s.weapon || (int)pl->alive != s.alive));
        if (changed) s.dirty = true;
        if (!s.dirty || now - s.lastLog < 200) continue;
        s.dirty = false; s.lastLog = now;
        s.gbtn = gb; s.gstick = gst; s.xbtn = xb; s.qlx = qlx; s.qly = qly; s.lt = lt; s.rt = rt;
        if (pl) { s.flags = flags; s.weapon = pl->weapon; s.alive = pl->alive; }
        char names[96]; Names(names, xb, haveX ? x.lt : 0, haveX ? x.rt : 0);
        char stick[40] = "";
        if (haveX) snprintf(stick, sizeof(stick), " stick %+d,%+d", (int)x.lx / 328, (int)x.ly / 328);   // percent
        if (pl)
            LogDiag("track: pad %d%s [%s]%s game 0x%04x/0x%02x | P%d (%d,%d) h %d hp %d mp %d lvl %d weapon %d face %+d%s%s%s%s%s cam %d",
                pad, kb ? " (kbd)" : "", names, stick, gb, gst, pl->num, (int)pl->x, (int)pl->y, (int)pl->bodyY, (int)pl->health,
                (int)pl->magic, pl->level, pl->weapon, pl->facing, pl->alive ? "" : " DOWN", pl->jumping ? " jumping" : "",
                pl->blocking ? " blocking" : "", pl->punching ? " punching" : "", pl->magicMode ? " magic" : "", (int)gs.gameX);
        else
            LogDiag("track: pad %d%s [%s]%s game 0x%04x/0x%02x | no player with port %d", pad, kb ? " (kbd)" : "", names, stick, gb, gst, pad + 1);
    }
}

} // namespace castlebots
