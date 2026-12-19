#pragma once
// Chests that sometimes appear when a fight is won. Engine independent: this only decides what is
// inside, the engine maps it to an item.
#include "Rng.h"

namespace Roguelite {

constexpr int kChestPercent = 25;

enum class ChestLoot {
    Mask,
    Bombs,
    Bombchus,
    Bow,
    Arrows,
    Hookshot,
    Heart,
    MagicJar,
    Nuts,
    Sticks,
};

// Regular masks that can be found, as bit indexes into the owned-mask bit set
constexpr int kChestMasks = 14;

struct ChestRoll {
    bool spawn = false;
    ChestLoot loot = ChestLoot::Heart;
    int mask = 0; // 0..kChestMasks-1 when loot is Mask
};

struct ChestState {
    bool hasBombBag = false;
    bool hasBow = false;
    bool hasHookshot = false;
    unsigned ownedMasks = 0; // bit i set when chest mask i is already owned
};

// Deterministic per (seed, room): the same dungeon always has chests in the same rooms.
// `guaranteed` (elite rooms) always leaves a chest and favours masks and weapons.
inline ChestRoll RollChest(unsigned seed, int room, const ChestState& s, bool guaranteed = false, int bonusPct = 0) {
    ChestRoll r;
    Rng rng = Rng::Stream(seed, 6, static_cast<unsigned>(room));
    if (!rng.Chance(kChestPercent + bonusPct) && !guaranteed) {
        return r;
    }
    r.spawn = true;
    // Weighted: consumables are common, masks and weapons less so
    int pick = rng.Range(1, 100);
    if (guaranteed) {
        pick = (pick + 1) / 2 + (pick > 50 ? 0 : 0); // squeezed towards the mask and weapon end
    }
    if (pick <= 20) {
        int free[kChestMasks];
        int n = 0;
        for (int i = 0; i < kChestMasks; i++) {
            if (!(s.ownedMasks & (1u << i))) {
                free[n++] = i;
            }
        }
        if (n > 0) {
            r.loot = ChestLoot::Mask;
            r.mask = free[rng.Range(0, n - 1)];
            return r;
        }
        pick = 90; // owns every mask: fall through to a consumable
    }
    if (pick <= 35) { // bombs or bombchus
        r.loot = (s.hasBombBag && rng.Chance(60)) ? ChestLoot::Bombs : ChestLoot::Bombchus;
    } else if (pick <= 50) { // weapons
        r.loot = !s.hasBow ? ChestLoot::Bow : (!s.hasHookshot && rng.Chance(40)) ? ChestLoot::Hookshot : ChestLoot::Arrows;
    } else {
        static const ChestLoot consumables[] = { ChestLoot::Heart,  ChestLoot::Heart, ChestLoot::Heart,
                                                 ChestLoot::MagicJar, ChestLoot::MagicJar, ChestLoot::Nuts,
                                                 ChestLoot::Nuts,     ChestLoot::Sticks };
        r.loot = consumables[rng.Range(0, 7)];
    }
    return r;
}

} // namespace Roguelite
