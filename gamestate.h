#pragma once
// Read-only bridge into castle.exe's ActionScript world (players, enemies, pickups, breakables,
// camera, character-select screen). Filled on the game's script thread, read by the bots.
#include <windows.h>

namespace castlebots {

struct GsPlayer {
    bool  present = false, alive = false, human = false, npc = false;
    int   num = 0;          // player number 1..4 (p1..p4)
    int   port = 0;         // 1..4 (zone.port; pad index + 1)
    int   charId = 0;       // p_type: 1 Green .. 32 Paint Junior
    float x = 0, y = 0, bodyY = 0;   // ground position (y = depth) and height above ground (<0 = in air)
    float health = 0, healthMax = 0, magic = 0, magicMax = 0;
    int   level = 0, weapon = 0, weaponStrength = 0, strength = 0;
    int   facing = 0;       // +1 right, -1 left, 0 unknown
    bool  jumping = false, blocking = false, punching = false, magicMode = false;
    int   ground = 0;           // n_groundtype (400 = standing in a doorway/portal floor: any move there changes rooms)
    // v0.6.0
    bool  buried = false;       // "burried": smashed into the ground; frames 30..37 of the player clip advance only on
                                // alternating right/left stick (R,L,R,L,R,L,R,L), then burried/nohit clear
    bool  nohit = false;
    bool  hudActive = true;     // hud_pt.active (revive needs it)
    int   gold = 0;             // player.gold (shops: X buys when gold >= store.gold)
    int   equipped = 0;         // equippeditem: what B uses (1 bow, 8 bombs, 9 potion)
    int   potions = 0, bombs = 0, beefies = 0;   // healthpots, bombs, sandwiches (equipped item 11)
    bool  bow = false;          // hud_pt.item_unlocks[1] (bow unlocked: unlimited arrows)
    int   airSpin = -1;         // combo_unlocks[1]: A,A in the air = top spin (1 yes, 0 no, -1 unknown)
    // v0.6.2
    DWORD horsePtr = 0;         // player.horse (mount clip being ridden; 0 = on foot). f_HorseWaitCheck / f_LoseHorse
    float horseH = 0;           // horse.h (rider height: 56 horse, 44 mount2/3 (deer), 75 mount4)
    int   horseType = 0;        // horse.mount_type (1 horse, 2/4 Y = the mount bites, 3 deer)
    bool  hasPet = false;       // player.pet (animal orb companion)
    unsigned animalUnlocks = 0; // hud_pt.animal_unlocks[1..31] as bits (bit t = type t unlocked)
    bool  animalUnlocksKnown = false;
    bool  dashing = false;      // player.dashing (sprinting; f_Walk)
    bool  horseChase = false;   // v0.6.3: horse.chasejump (river rafts, deer): A jumps without getting off
    int   clipFrame = 0;        // v0.6.3: player clip _currentframe (189 = "bathead": a bat is chewing on it)
    bool  batHead = false;      // v0.6.3: clipFrame == 189 (escape = any button press edge, f_AnyButtonPressed)
    bool  beefy = false;        // v0.6.4: player.beefy (the sandwich's beefy form: the only thing that breaks "ripoff" doors)
    bool  ripping = false;      // beefy && hostage set && not blobbed: in the door X-mash (PLAYER "ripoff" clip)
    bool  blobbed = false;      // v0.6.4: clipFrame 187 "blobbed" / 188 "beefy_blobbed" (a cave slime engulfed it,
                                // f_SlimeAttack: player.hostage = slime). Escape = the frame's sub-clip advances one step per
                                // game frame only on alternating stick R,L,R,L,R,L,R,L (Key.isDown(button_right/left)),
                                // then f_HitSlime frees it. It takes 2-4 damage every 5 frames meanwhile.
    bool  onCatapult = false;   // v0.6.5: player.oncatapult (standing in a LEVEL28 catapult as it fires)
    bool  catapulted = false;   // v0.6.5: player.catapulted or catapulted2 (already fired over the castle wall)
    int   magicPow = 0, punchPow = 0;   // magic_pow (f_SetMagic: 0.1*lvl + 2*magic) / punch_pow_low (light hit: 3+0.1*lvl+str+weapon)
    // v0.6.8 shovel / dig. Shovel = equippeditem 2, unlocked on hud_pt.item_unlocks[2]
    // (LEVEL41 f_GetShovel from p_game.shovel1..4). Player clip 118 = "dig", 119 = "dig2".
    // digMash = dig2 and body._currentframe 34..38: the red B prompt, f_ShovelMash.
    bool  shovel = false;
    int   bodyFrame = 0;
    bool  digging = false, digMash = false;
    // v0.6.8 sand worm / antlion grab (t187u). Player clip 163 = "antlion".
    // f_Antlion sets player.captor and player.nohit, gotoAndStop("antlion").
    // DefineSprite_1671 (PLAYER_NEW 1894) plays frames 1-5, then stops at 6 if human.
    // Frames 6,8,10,12 advance on Key.isDown(button_right) and shove the captor (speed_x=8);
    // 7,9,11,13 need button_left (speed_x=-8). Frame 14 jumps free and sets captor.shot_timer=90.
    // A hold in one direction only advances a single frame. The yellow arrow prompt flips
    // with those frames (even = right, odd = left). 5 melee dmg every 15 frames meanwhile.
    // Other L/R Key.isDown escapes already have handlers (blob 187/188, burried 173).
    // captor on a player is unique to the antlion among grab-escapes (beefy/ripoff/bat
    // put captor on the other object).
    bool  antlion = false;
    bool  captor = false;
    float captorX = 0, captorY = 0;
    // v0.7.0
    bool  boomerang = false;    // hud_pt.item_unlocks[3] (boomerang, equippeditem 3)
    bool  horn = false;         // hud_pt.item_unlocks[6] (horn, equippeditem 6)
    bool  frozen = false;       // player clip 84 "freeze" / 85 "freeze_beefy": body frames 8..16 advance only on alternating
                                // stick R,L,R,L (Key.isDown), like the antlion; frame 17 f_EndFrozen
    int   flag = 0;             // player.flag (arena team colour, AMENU Y cycles it 2..6)
    bool  boomOut = false;      // player.boomeranged: its boomerang is in flight (can't throw another)
    bool  grappling = false;    // v0.7.2 player.grappler set: beefy-vs-beefy grapple (PLAYER frame 154, f_GrappleMash: mash any button)
    float arrowSpeed = 0;       // v0.7.2 player.arrow_speed_x (21 + 1.15*agility): px/frame of its bow arrows (flight ~19 frames)
};

// v0.6.2 mounts: game["horse"+i] / ["mount2".."mount4"+i] (f_MakeHorse / f_MakeMount2..4). Ridden when some player's (or
// enemy's) horse points at it. Mounting = jump while |dx| < 50, |dy| < 20 of it (f_HorseWaitCheck); a jump while riding
// dismounts (f_JumpAction) unless the mount has chasejump; AutoRun (the deer chase, level 22): A makes the deer jump.
struct GsMount { DWORD ptr = 0; float x = 0, y = 0, h = 0; int type = 0; bool ridden = false, enemyRider = false; bool onScreen = false; };
enum { kGsMaxMounts = 12 };
// v0.6.2 animal orbs: game["animal"+i] (1.._root.total_animals). A free one floats in state 150 (f_PlaceAnimal /
// f_UnAttachAnimal) and attaches to the closest player within |dx| < 50, |dy| < 20 if `unlock` or that player has
// hud_pt.animal_unlocks[animal_type] (else it gets angry); ignore_timer > 0 = not yet.
struct GsAnimal { float x = 0, y = 0; int type = 0; bool unlock = false; bool onScreen = false; };
enum { kGsMaxAnimals = 8 };
enum { kGsMaxProjs = 12 };
// v0.6.2 deer chase (LEVEL22): rolling logs p_game.log1..log3 move 18 px/frame left; a rider is slammed when
// f_DiagonalCollision(log, p, 0, 50) hits and it isn't jumping (logs with top/bottom: when outside that depth gap).
struct GsLog { bool present = false; float x = 0, y = 0; int frame = 0; bool hz = false; float hzX = 0, hzY = 0, hzW = 0, hzH = 0;
               bool gap = false; float topY = 0, bottomY = 0; };

struct GsThing {            // enemy, pickup or breakable
    float x = 0, y = 0, bodyY = 0;
    float health = 0;
    int   kind = 0;         // pickups: item_type; breakables: 1 prop (barrel/round table/chair), 2 grass, 3 gate (log/wood/stone door), 4 dummy, 5 boss chest, 6 small chest (v0.6.2), 7 statue (f_SetGeneral hp<=9 / f_SetTombstone); enemies: 0
    float w = 0;            // grass: half width (hit if attack box overlaps x-w..x+w)
    int   weaponType = 0;   // pickups with item_type 10/14 (weapon)
    int   gem = 0;          // v0.7.2d: pickups with item_type 9: gem_type 1..13 (gold value 5 + gem_type; 12/13 = 1)
    bool  onScreen = false;
    // v0.6.0 hit geometry (MAIN f_MeleeCheckHit / f_PunchHit object loop)
    float hitX = 0, hitW = 0;   // enemies: x + zone._x*(_xscale/100), half width w; objects: hitzone.x / hitzone.w
    float zoneY = 0, zoneH = 0; // depth band for the "object" y check (zone.y +- zone.h); 0 = none
    bool  objCheck = false;     // enemy uses f_ObjectCheckYSpace (large bosses): attacker y must be in zoneY+-zoneH
    float angle = 0;            // objects: slanted hit box, x shifts by (zone.y - attacker y)*angle*0.5
    float healthMax = 0;
    int   facing = 0;           // enemies: +1 right, -1 left
    bool  grab = false, beefy = false, onground = false, nohit = false, punching = false;
    bool  boss = false;         // a real boss / big unit (GsIsBossEnemy: nofight flag, Stove Face, w >= 60, or a type-less enemy with health_max >= 300)
    bool  nofight = false;      // v0.8.1: enemy.nofight (f_UnresponsiveDefaults: set by every large boss spawn)
    bool  flying = false;       // enemy.flying (bees; f_SpawnBee / f_BeeWalk). Bats/birds may not set this.
    int   stun = 0;             // enemy.stun_timer if present (0 if the clip has none)
    bool  blocking = false;     // enemy.blocking (shield up)
    // v0.6.7 boss state (read for boss-sized enemies only). mode = the level's f_Boss state machine
    // (LEVEL3 snake/medusa: 5-7 eye laser facing left; LEVEL36/55 cyclopes: 3 chase + punch1_1, 5 charge
    // across the screen; LEVEL21 Pipistrello: 4 landed and walking). Corn (LEVEL10): digging / spinning /
    // slapping (slap = f_PlayersToSide(zone, +-230, 20): a player in its lane within 230 px). stunned =
    // zone.stunned (LEVEL29 groom at the organ, MAIN grab victims).
    int   mode = 0;
    bool  stunned = false, digging = false, spinning = false, slapping = false;
    // v0.6.8: enemy.e_type (for e_human spawns this is the helmet id). f_SpawnBrute sets
    // helmet/e_type = 14 and resists[DMG_MELEE] = 80, which is why magic hits them so hard.
    int   eType = 0;
    bool  holding = false;      // v0.6.8: enemy.hostage is set (antlion holding a player)
    // v0.7.3-test3 air combos: toss physics from the spawn functions (MAIN). weight = gravity added each frame while
    // tossed (f_SpawnEnemy 0, f_MakeEnemyBeefy 4, f_SpawnEvilKnight 6, big troll / barbarian boss 15); weightplus = extra
    // gravity that grows during a toss (fire demon, snakey, stove face, cultist: 1); tossable = false for the big troll
    // and fish. -1 = not read.
    float weight = -1, weightPlus = -1;
    int   tossable = -1;        // 1 / 0 / -1 unknown
    bool  player = false;       // v0.8.0-test1: a player stood in as the target of an arena / brawl fight
    DWORD id = 0;               // v0.8.0-test1: the enemy clip's address (stable while it lives; for once-per-enemy logs)
};

// v0.8.1: which enemies count as bosses (boss tactics, never juggled). The old rule was `w >= 60 || health_max >= 300`, but the game scales
// enemy health by party size (x1.2 / 1.4 / 1.6 for 2 / 3 / 4 players, x10 in Insane), so with a full party Saracens, fencers, chainmail
// knights and industrialists (190-220 base) passed 300 and were treated as bosses. Now:
//  * nofight: every large boss spawn calls f_UnresponsiveDefaults (nofight = true) - the real boss flag;
//  * Stove Face (e_type 18, 330 base health) stays a boss;
//  * hit width w >= 60 (only bosses, bats, the big troll, fish and beetle set a w that big; regular knights default to 20-40);
//  * health_max >= 300 only for enemies with no e_type / helmet (the few bosses with no w and no nofight, like the groom and the
//    finale crab); every regular human enemy has a helmet id (e_type), so party / Insane health scaling cannot flag them.
inline bool GsIsBossEnemy(float hitW, float healthMax, bool nofight, int eType) {
    if (nofight || eType == 18) return true;
    if (hitW >= 60.f) return true;
    return eType == 0 && healthMax >= 300.f;
}
// v0.7.3-test3: home castle training room (LEVEL2 / LEVEL59) archery targets p_game.bullseye1..3 (f_AddObject'ed
// objects with arrowhit_function = f_ArrowHitBullseye). An arrow sticks when its ground y is inside zone.y +- zone.h and
// its height (y + body._y) inside hitzone.y +- hitzone.h, crossing hitzone.left from the left (f_ProjectileHitWallH).
struct GsBullseye { float x = 0, y = 0, zoneY = 0, zoneH = 0, hitY = 0, hitH = 0, hitL = 0, hitR = 0; int num = 0; };



// v0.6.9: the game's character ids run 1..save_data_info.num_characters (72). 1..32 are the built-ins; 33..42
// (num_characters_safe) are the add-on / Character Creator ("pbp") slots; the lobby lists the unlocked ones.
enum { kGsMaxChars = 80 };
struct GsLobbySlot {
    bool active = false, local = false, selected = false, canSelect = false;
    int  localPort = -1;    // game pad index 0..3
    int  playerType = 0;    // portrait's current character id (1-based)
    int  numChars = 0;      // characters offered to this player
    int  charIndex = 0;     // 1..numChars (0 = not set up)
    int  overlayVisible = -1; // selectscreen.overlayN._visible: 1 = this player is picking a character, -1 unknown
    bool lobbyPlayerRead = false; // active/local/localPort came from lobby_player
    unsigned char chars[80] = {}; // characters[1..numChars] (game ids; kGsMaxChars)
};

struct GsHud {               // _root.hudN (in-level player HUD; empty ones show "press start" on PC)
    bool present = false;
    int  port = 0;           // 1-based port that owns it (0 = free)
    bool hasPlayer = false;  // player_pt set
    int  frame = 0;          // _currentframe
    int  profile = 0;        // profile._currentframe while selecting (1..4 = Green/Red/Blue/Orange)
    bool active = false;     // v0.7.0: _root.hudN.active (joined), for the world map / arena menu
};

// End-of-stage level-up stat screen (MAP / MAP_NEW f_InitStatScreen / f_StatScreen): one player at a time
// (_root.loader.stronger_player); the clip is a child of _root.loader with stat1..stat4 (oldstat/newstat),
// pos (1..4 highlighted row), player (= _root.hudN: xpgained = points left, port), areyousure, statscreen_ready.
// Up/down move pos, right adds a point (xpgained > 0 and stat < 25), A (button_jump) accepts (asks
// "are you sure" first while points are left).
struct GsStatScreen {
    bool active = false;        // clip found, statscreen_ready false
    bool ready = false;
    int  playerNum = 0, port = 0;   // hud number and its port (1-based)
    int  pos = 0;                // 1 Strength, 2 Magic, 3 Defense, 4 Agility
    int  points = 0;             // hudN.xpgained
    int  stat[4] = {};           // oldstat + newstat
    bool areYouSure = false;
    int  highlightVisible = -1;  // highlight._visible (1/0, -1 unknown)
};

struct GsStore {             // loader.game.game.storeN (shop counters; X buys)
    float x = 0, y = 0, w = 0;   // _x, _y, _width (player inside x..x+w, y..y+30 => at the counter)
    int item = 0, gold = 0, mode = 0;
    int locked = 0;              // player number (1..4) the counter is serving, 0 = free (LEVEL f_Store)
    int num = 0;                 // N of storeN
};
// Table tops/edges from the level's BSP (_root.a_BSP, 8 numbers per node: 0,x1,y1,x2,y2,n_type,front,back).
// n_type 1000 = table top, 1001 = its blocking side: a character only gets over it in the air (body_y < -20).
struct GsSeg { float x1 = 0, y1 = 0, x2 = 0, y2 = 0; int type = 0; };
enum { kGsMaxSegs = 96 };

enum { kGsMaxStores = 8 };

// Blacksmith weapon wall (LEVEL15_NEW f_CheckGetWeapon): loader.game.game["w"+id], id 2..86. A player
// right of counter._x and above counter._y (smaller y) within 50 px of a weapon's _x gets it offered
// (n_weapon); light attack equips it if unlocked for that player and level >= its weapon_level.
struct GsRackItem { short id = 0; bool locked = true; float x = 0, y = 0; };
enum { kGsMaxRack = 86 };
struct GsRack {
    bool present = false;
    float counterX = 0, counterY = 0;
    int n = 0;
    GsRackItem items[kGsMaxRack];
};
// Room doors. Two mechanisms (MAIN f_XBPortalThing / f_MoveCharH):
//  kind 1 portal door: loader.game.game["door"+n] (n <= _root.num_portals); a player moving while on BSP ground
//         type 400 goes through the nearest door if _root["portal"+n].open and _root.main.portals_active.
//  kind 2 exit zone: _root.exits["s"+n] (n <= exits_total), x,y,w,h half-sizes; any player (human, not npc)
//         moving inside |dx|<=w, |dy|<=h leaves the room (unless main.leash_right_x is set).
struct GsDoor { int kind = 0; float x = 0, y = 0, w = 0, h = 0; bool open = false; int num = 0; };
enum { kGsMaxDoors = 8 };
enum { kGsMaxDigs = 16 };
enum { kGsMaxEnemies = 48, kGsMaxPickups = 64, kGsMaxBreakables = 96 };

struct GameSnapshot {
    DWORD tick = 0;              // GetTickCount when taken (0 = never)
    bool  inLevel = false;       // loader.game.game found with players
    bool  inLobby = false;       // character-select portraits found
    int   level = 0;
    float gameX = 0, gameY = 0;  // screen x = world x + gameX
    float screenW = 848, screenH = 480;
    GsPlayer players[4];
    int   enemyCount = 0, enemiesOnScreen = 0;
    GsThing enemies[kGsMaxEnemies];
    int   pickupCount = 0;
    GsThing pickups[kGsMaxPickups];
    int   breakableCount = 0;
    GsThing breakables[kGsMaxBreakables];
    int   grassCount = 0, grassOnScreen = 0, breakablesOnScreen = 0;   // grass is in breakables[] with kind 2
    GsLobbySlot lobby[4];
    GsHud hud[4];
    int   storeCount = 0;
    GsStore stores[kGsMaxStores];
    bool  portsFromHud = false;  // player ports filled from hudN.port
    GsRack rack;
    int   doorCount = 0;
    GsDoor doors[kGsMaxDoors];
    bool  portalsActive = false;
    int   spawnPortal = 0;       // _root.spawn_portal_num (door we came in through)
    float startX = 0, startY = 0; bool startKnown = false;   // P1's walk-in spot (p1_start / p1_start<n>)
    int   entrySeq = 0;          // +1 every time a level/room is entered
    // v0.6.0
    bool  edgesKnown = false;    // _root.main.left/right/safe_screen_size/scale_mod (f_SZ_PlayerWithinSafeScreen)
    float edgeL = 0, edgeR = 0;  // where players really stop: left + safe*scale_mod .. right - safe*scale_mod
    int   segCount = 0;
    GsSeg segs[kGsMaxSegs];      // table segments (1000/1001)
    int   objectIndex = 0;       // _root.object_index (objects read from game.objectN)
    // v0.6.1
    GsStatScreen stat;           // level-up stat screen (map, not in a level)
    bool  vsFight = false;       // _root.vs_fight: the princess brawl (players fight each other; KO = out, no revive)
    bool  princessKnown = false; float princessX = 0, princessY = 0;   // the kiss princess (clip with "achievement")
    // v0.6.2
    bool  autoRun = false;       // _root.AutoRun (deer chase: riding is forced, A = deer jump)
    int   mountCount = 0; GsMount mounts[kGsMaxMounts];
    int   animalCount = 0; GsAnimal animals[kGsMaxAnimals];   // free orbs only
    GsLog logs[3];
    bool  monsterKnown = false; float monsterX = 0;            // p_game.monster (the troll behind the deer)
    // v0.6.3 river (LEVEL23): p_game.log1..4 = floating rafts (ride by jumping on: f_LogWaitCheck |dx|<50 |dy|<20 rising;
    // chasejump so A doesn't dismount; drift x-4/frame while free); p_game.rock1..4 = rocks (move x-12/frame; hit a player
    // on the ground (body_y > -20) with rock.x-100 < x < rock.x and |dy| < 10: 5 damage + knocked off the raft).
    int   raftCount = 0; struct { DWORD ptr; float x, y; bool ridden, onScreen; } rafts[4] = {};
    int   rockCount = 0; struct { float x, y, vx; bool onScreen; } rocks[4] = {};
    bool  river = false;      // v0.6.3: LEVEL23 (the level sets _root.level = 102 when the Catfish spawns; kingboat tells them apart)
    // v0.6.3 Catfish (LEVEL23 f_Boss / f_HitCatFish): p_game.boss. Hits only do full damage while stun_timer > 0 (else 25 %,
    // "impact_block" - his guard). mode 4 = chase prey (x = prey.x + 200, y = prey.y) and jab (punch1_3); mode 2 -> punch2_1
    // (the bear slap); mode 5/6 (hp < 50 %) -> punch2_2 = the charge (20 px/frame along his lane, hits |dx|<200 |dy|<15, slams
    // the boat if |boat.y - y| < 15). mode 1 -> punch1_1 = cough a hairball (p_game.punch1_1, spawns at boss.x - 250, drifts
    // x-3/frame to the boat; one hit breaks it). The boat crew then fires p_game.punch1_2; the cannonball stuns him (120 frames)
    // if |y - boss.y| < 25 and |x - boss.x| < 100 - so he has to be in the boat's lane.
    bool  catKnown = false, catBusy = false; float catX = 0, catY = 0, catHp = 0, catHpMax = 1, catDefY = 0; int catMode = 0, catStun = 0, catMoveDir = 0;
    bool  boatKnown = false; float boatX = 0, boatY = 0;
    bool  hairOn = false; float hairX = 0, hairY = 0;
    // v0.6.4 enemy projectiles: game.fx1..fx<total_fx> clips (f_FX pool) that f_Shoot (arrows, daggers, wizard bullets,
    // general_projectile magic bolts, cyclops fire, poison...) set up with an owner and speed_x and a shadow
    // (shadow_pt.active while flying; f_RemoveShadow on hit/offscreen). Only enemy-owned (owner.human false, not npc),
    // blockable (unblockable false, not splashattack) ones. A player blocks one when blocking and facing it
    // (f_ProjectileHit: speed_x <= 0 and _xscale > 0, or speed_x >= 0 and _xscale < 0); it hits when |y - p.y| < 10 and
    // |x - p.x| < width/2. vx = px per second (measured between snapshots; first sighting speed_x * 30).
    int   projCount = 0; struct { float x, y, vx, w; int type; bool poison; int owner; } projs[kGsMaxProjs] = {};   // owner: player_num of a player's arrow (arena), 0 otherwise
    // LEVEL58 factory hazards (also used if the clips appear on another level).
    // industrial_poison: f_Shoot(..., "industrial_poison", 40-90, ±12, 0, 0) from pipe emitters
    // (LEVEL58 DefineSprite_258, f_AddNeutral, shoots left at -12, 60/90 dmg) and from Industrialists
    // (sprite 460). Blobs travel horizontally in a depth lane; LT blocks them (user-approved guard).
    int   poisonCount = 0;   // how many industrial_poison blobs are currently in the proj list
    // Spiked crushers: p_game.spike1..spike6 (DefineSprite_377). Smash on frame ~5: |dx|<70, |dy|<20,
    // 60 melee + juggle. active + clip frame / body_y tell us a drop is coming. The walkway is the
    // narrow depth band around the spikes; off that band in their x-span is the acid pool (no-go).
    int   spikeCount = 0; struct { float x, y, bodyY; int frame; bool active; } spikes[8] = {};
    bool  acidRoom = false; float acidX0 = 0, acidX1 = 0, walkY = 0;
    // v0.6.4 catapults (LEVEL28 sprite 260: object clips with a local f_Shoot; labels stand 2, walkto 3, shoot_rock 4,
    // wait 5, shoot_knight 6). In "wait" (frame 5) a non-npc catapult loads the first player with |dx| < 30, |dy| < 10,
    // body_y > -20, NOT on a mount (player.horse) and not beefy, and fires them over the castle wall.
    // Only the non-npc one (catapult2, the one with the green arrow) takes players 1..active_players; the npc one
    // (catapult1) only loads the King's knights. A launched player who lands while any alive player is still left of
    // castle_ledge is stopped (f_PlayerStop) and the camera goes back ("goback"), which puts catapult2 in "wait" again:
    // the level does not go on until EVERY alive player has been fired over. Frames 4..6 = the launch phase.
    // v0.6.5: read p_game.catapult1 / catapult2 by name (the v0.6.4 objectN + RawCell("f_Shoot") scan never found them
    // live: "f_Shoot" often isn't interned, and the clips aren't in the room-entry object list). ready also treats
    // frame 0 (unread) + active==false as "wait" — the wait-frame script sets active = false and plays the green arrow.
    int   catapultCount = 0; struct { float x, y; int frame; bool npc, ready; } catapults[6] = {};
    // v0.6.4 "ripoff" doors (_root.ripoffs.s1..sN, f_RegisterRipoff; e.g. LEVEL6's "you aren't beefy enough to break this
    // door!"): normal hits only play f_BlockSound. A beefy player's punch (f_PunchSet200) inside ripoff.x/y +- w/h, facing
    // it, starts the mash: player gotoAndStop("ripoff"), door "pull", busy=true, hostage=door. Then f_AnyButtonPressed
    // (a fresh punch/jump/projectile press edge, not a hold) does nextFrame + door.speed_x++. 9 edges take the clip
    // from frame 1 to 10, which plays s_BeefyDoorRip and gotoAndPlay("die") on the door. ready = active && !busy.
    int   ripoffCount = 0; struct { float x, y, w, h; bool ready, active, busy; } ripoffs[4] = {};
    // Dig spots: _root.shovelspots.s1..sN (f_RegisterShovelSpot; dug, x, y). The X mark is a
    // faint clip, so we read the registry, not pixels. Shovel pickups: p_game.shovel1..4
    // (LEVEL41, idle until f_GetShovel sends the clip to "blank").
    int   digCount = 0; struct { float x, y; bool dug, onScreen; } digs[kGsMaxDigs] = {};
    int   shovelItemCount = 0; struct { float x, y; bool onScreen; } shovelItems[4] = {};
    // Parade (LEVEL35) carriage chase with the Giant Troll (p_game.monster, sprite 203). Laser is
    // monster.body.body.body.laser / laser2. Charge = frames 2..60 (f_HitBoss, or a living human
    // falling off, interrupts if frame <= 60: gotoAndPlay("hit"), s_TrollLazer.stop). The beam is
    // frames 61..121 (clip active): 30 lightning + juggle if body_y > -100 and x is in the beam;
    // blocked only with LT while facing left (_xscale < 0). Deck is topl/bottoml/topr/bottomr;
    // f_CarriageFallOff launches a living player back. Coneheads toss projectile_type 22 bombs
    // (shadow_pt is the landing spot). After the troll dies, events play "die" and the carriage
    // crashes at the cave (portal 2 -> LEVEL37).
    bool  parade = false;
    bool  paradeTroll = false;
    float paradeTrollX = 0, paradeTrollY = 0, paradeTrollHp = 0, paradeTrollHpMax = 1;
    int   paradeLaser = 0;
    bool  paradeCharge = false, paradeBeam = false, paradeDeck = false;
    float paradeTopY = 0, paradeBotY = 0, paradeLeftX = 0, paradeRightX = 0;
    int   bombLandCount = 0; struct { float x, y; } bombLands[8] = {};
    // v0.6.7: _root.boss_fight (set by every level's boss waypoint). bombLands is also filled in boss
    // fights on any level: enemy lobs with a landing shadow, and cannonballs with a crosshair (LEVEL11
    // war machine / LEVEL29 groom organ: fx.crosshair = the "bomb_crosshair" red X where it lands).
    bool  bossFight = false;
    // Lava geysers (LEVEL30 sprite 479, LEVEL47 sprite 129): f_AddNeutral does not register them.
    // Clips with geyser=true on p_game. Erupting when the fire child named "zone" is placed
    // (enterFrame: f_FireBurn(_parent)): |dy|<10 and |dx|<zone._width/2, 5 dmg + juggle + fire_timer.
    int   geyserCount = 0; struct { float x, y, halfW; int frame; bool erupting; } geysers[24] = {};
    // v0.7.0 world map (MAP / MAP_NEW): the shared map cursor "zone" (a grandchild of _root.loader.map) has `goal`
    // (the node it is heading to / standing on) and c1..c4 icons. f_Guy: when f_Goal (cursor _x/_y == goal _x/_y) and
    // zone.action, each active hud's accept (PC: button_jump = A) on a fresh edge toggles zone["c"+hud].insane on the
    // node named "insane" (node103); when every active hud's icon is insane -> zone.selected. A second press toggles OFF,
    // and A on any other node selects that level, so bots press exactly once and only on the insane node.
    bool  mapKnown = false;     // world map cursor found
    bool  mapAtGoal = false;    // cursor is standing on its goal node (f_Goal)
    bool  mapAction = false;    // zone.action (accept presses are read)
    bool  mapGoalInsane = false;// cursor's goal is the Insane node (node103: clip identity, ntext 374, or name "insane")
    int   mapInsaneHow = 0;     // v0.7.2b: 1 node103 clip, 2 ntext 374, 3 name string, 0 not on it
    int   mapGoalText = -1, mapGoalLevel = -1;   // goal.ntext / goal.level (diagnostics)
    bool  mapSelected = false;  // zone.selected
    bool  mapIconInsane[4] = {};// zone["c"+hud].insane for hud 1..4
    // v0.7.0 arena select menu (AMENU): _root.loader.stats1["hud"+n].currentslot (1..player_arenas = 5), up/down move,
    // button_accept toggles hud.arenaselected / hud.finished. Slot k -> arena_mode k-1: 1 melee, 2 quickdraw,
    // 3 treasure, 4 beefy, 5 = exit to the lobby.
    bool  arenaMenu = false;
    int   arenaSlot[4] = {};    // per hud 1..4
    bool  arenaSel[4] = {};     // hud.arenaselected
    // v0.7.0 arena battles (LEVEL24/46/47/48/49, _root.arenabattle). p_game.specialmode: 0 melee, 1 quickdraw,
    // 2 treasure, 3 beefy.
    int   mapScan = 0;          // v0.7.2 world map reading: 0 not tried, 1 no loader.map, 2 map clip but no cursor, 3 cursor without goal, 4 ok
    int   mapNodes = 0;         // clips scanned looking for the cursor
    bool  arenaBattle = false;
    int   arenaMode = -1;       // -1 unknown
    int   chickenCount = 0; struct { float x, y; bool active; int num; bool shown; float px, py, vis; bool actFlag; } chickens[6] = {}; int chickenTotal = -1, chickenProbed = 0;   // test9: px/py = _x/_y, vis = raw _visible (-1 unreadable), actFlag = the game's own active flag, chickenTotal = total_chickens, chickenProbed = clips looked at   // v0.7.3-test7: num = chicken<N>, shown = _visible
    // v0.7.0 horn spots: p_game.mud (LEVEL20 Hawkster hut, LEVEL31 top of Snow World) and p_game.bossdoor1 (LEVEL45
    // Flooded Temple entrance; opened by the horn on frame 37 of PLAYER "horn").
    bool  mudKnown = false; float mudX = 0, mudY = 0, mudW = 0, mudH = 0;
    bool  bossDoorKnown = false; bool bossDoorClosed = false; float bossDoorX = 0, bossDoorY = 0;
    int   hawksterFound = -1;   // p_game.hawksterfound (LEVEL31): 1 found, 0 not, -1 unknown
    int   bullseyeCount = 0; GsBullseye bullseyes[3];   // v0.7.3-test3 training room targets
    // v0.7.0 Back Off Barbarian (separate movie backoffb.cok6, _root.o_game).
    bool  bob = false;
    int   bobState = -1;        // o_game.n_gameState
    bool  bobStarted = false, bobOver = false;
    int   bobMinX = 0, bobMinY = 0, bobW = 0, bobH = 0;
    // v0.7.9-fix1: the biggest Back Off Barbarian level is 28x16 (448 tiles), 20x22 and 18x19 exist too; the board used to be clamped to
    // 20x20, which put every tile of the wider levels (22 and 28 wide) on the wrong index.
    static const int kBobMaxW = 32, kBobMaxH = 24;
    static const int kBobMaxTiles = kBobMaxW * kBobMaxH;
    unsigned char bobBlocked[kBobMaxTiles] = {};   // 1 = no tile or b_hasCollision
    unsigned char bobButton[kBobMaxTiles] = {};    // tile.n_button (0..3): which button hops there (Y, B, A, X)
    unsigned char bobLava[kBobMaxTiles] = {};      // tile graphic frame 7 = lava
    struct BobActor { bool used = false, player = false, enemy = false, moving = false; int port = -1; int tx = 0, ty = 0; int ptx = 0, pty = 0; bool prev = false; };
    BobActor bobActors[32];
    int   bobActorCount = 0;
    bool  bobPotion = false; int bobPotionX = 0, bobPotionY = 0;   // extra-life potion on the board
    bool  bobPotionOk = false;  // v0.7.2: the potion's tile could be read (pickup is the only item in Back Off Barbarian)
    float bobPotionLife = -1;   // seconds left on the potion (f_lifeTimer), -1 unknown
};

// Install the script-thread hook (call from the first EndScene, after RTTI init).
void GameStateInstall();
// Read the game state if due (call once per frame from EndScene, the game's main thread).
void GameStateTick();
void GameStateRelock(const char* why);   // v0.7.2e: forget the cached game movie / names index and find it again (next tick)
void GameStateTestRelock(const char* why);
unsigned long GameStateNamesDone();
bool GameStateCharOffered(int gameId);   // true if offered at character select (or not known yet)
bool GameStateOfferedKnown();
bool GameStateDisabled();           // reading switched off (hook missing or circuit breaker tripped)
void GameStateTestInit(void* ctx);   // tests only
// Copy of the latest snapshot (thread-safe). Returns false if none yet.
bool GameStateGet(GameSnapshot& out);
// Game UI state read every frame from the engine (pause, menus, loading). Returns true when bots
// must send neutral input; why (if not null) gets a short reason.
bool GameUiBlocked(bool inLevel, const char** why);
void GameStateTestSetApp(void* app);   // tests only: fake engine app object
// Pad index (0..3) that opened the pause menu (GameManager+0x118), or -1 when not paused / unknown.
int  GameUiPauseOwnerPad();
int  GameUiExitFlag();   // v0.7.2c: native g_bExitGame (app+0x814 key 0x113): 1 after quitting to the title menu, -1 unreadable
// v0.7.1
int  GameUiMapFlag();                   // v0.7.2 native g_bMap: 1 world map / character select, 0 not, -1 unknown
int  GameUiMenuFlag();                  // v0.7.2 native g_bMenu
void GameStateTestSetMapFlags(int map, int menu);
int  GameUiLobbyFlag();                 // native g_bInLobby: 1 character select, 0 not, -1 unknown
void GameStateTestSetLobbyFlag(int v);  // tests only
int  PrimaryPadFix(int cur, const bool connected[4], const bool isBot[4]);   // pad to switch to, -1 = leave it
void GuardPrimaryPad();                 // game thread: keep the menus' primary pad on a human controller
void GameStateTestSetPrimaryMgr(void* mgr);   // tests only
void GameStateTestSetMgr(void* mgr);   // tests only: fake GameManager
// Weapon stats from the game's f_WeaponStats table (weapon id 1..86). Returns false if unknown.
bool WeaponStats(int weaponId, int& strength, int& defense, int& magic, int& agility, int& minLevel);
// Game character id for a menu roster index. Index 0..31 are the 32 built-ins (kCharacterNames order); 32.. are the
// custom / downloaded Character Creator characters the game offers (ids 33+), sorted by id.
int  GameCharIdForMenuIndex(int menuIndex);
// v0.6.9 roster (built-ins + custom). Count is the real total shown in the menu (32 + customs).
int  GameRosterCount();
const char* GameRosterName(int menuIndex);    // never null; custom names come from the Character Creator files
// Re-reads ccpbp_config.dat / pbp.xml / workshop item names and rebuilds the roster (called on lobby changes).
void GameRosterRefresh();
// tests only: point the file scan at a fake game folder / Steam root, then force a refresh.
void GameRosterTestSetPaths(const char* gameDir, const char* steamRoot);
void GameStateTestSetOffered(const bool* offered80, bool known);
// v0.7.3-test3: f_SetGenerator field signature (purple crystals) used when _root function ids can't be read.
bool GsGeneratorSignature(int level, float hp, float hmax, bool hasShadow, float weight, bool uniquehit, bool closed, float nhMax, bool locked);

} // namespace castlebots
