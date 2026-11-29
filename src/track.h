#pragma once
#include "gamestate.h"
namespace castlebots {
// Logs what the human players press next to what their character does ("track:" lines), so the
// controls can be learned from someone playing. Call every frame while in a level.
void TrackTick(const GameSnapshot& gs, unsigned long long now);
}
