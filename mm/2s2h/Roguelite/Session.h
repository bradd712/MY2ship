#pragma once
// State of the current expedition plus the requests the UI can make.
#include "core/Dungeon.h"
#include "core/Progression.h"
#include <set>
#include <string>
#include <vector>

struct Actor;

namespace Roguelite {

enum class RoomState { Unvisited, Fighting, Cleared };

struct Vec3 {
    float x, y, z;
};

struct Session {
    bool active = false;
    bool newGame = false; // booted straight into runs; there is no save to return to
    int floor = 0;
    uint32_t runSeed = 0;
    RealBoss arena = RealBoss::None; // set while in an original boss room
    bool bossBeaten = false;
    Dungeon dungeon;
    RunUpgrades upgrades;
    std::vector<RoomState> rooms;
    std::set<Actor*> enemies; // alive enemies of the room being fought
    std::vector<bool> gatesOpen;
    std::vector<std::vector<bool>> offerTaken;   // [room][offer]
    std::vector<std::vector<Upgrade>> offerItem; // what an Item offer sells
    std::vector<Vec3> pendingKills;
    std::string prompt; // shown while standing on a pad
    int fightingRoom = -1;
    unsigned synergiesFound = 0; // bit per SynergyAt index
    int frames = 0;
    int day = 0;
};

const Session& GetSession();
const Meta& GetMeta();

// Queued and applied on the next game frame.
void RequestStart(Region region, uint32_t seed);
void RequestAbandon();
void RequestForceClear(); // escape hatch if an enemy gets stuck
void RequestBuy(Unlock u);
// Empty when an expedition can be started right now.
const char* StartBlockedReason();

} // namespace Roguelite
