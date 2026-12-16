#pragma once
// State of the current expedition plus the requests the UI can make.
#include "core/Dungeon.h"
#include "core/Progression.h"
#include <set>
#include <vector>

struct Actor;

namespace Roguelite {

enum class RoomState { Unvisited, Fighting, Cleared };

struct Session {
    bool active = false;
    Dungeon dungeon;
    RunUpgrades upgrades;
    std::vector<RoomState> rooms;
    std::set<Actor*> enemies; // alive enemies of the room being fought
    std::vector<bool> gatesOpen;
    int fightingRoom = -1;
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
