#pragma once
// Permanent (meta) and temporary (run) progression. Engine independent.
#include "Rng.h"
#include <string>
#include <vector>

namespace Roguelite {

enum class Unlock { DekuMask, GoronMask, ZoraMask, Heart1, Heart2, StartBow, StartBombs, StartFairy, Count };

struct UnlockInfo {
    const char* id; // stable save key, never rename
    const char* name;
    const char* description;
    int cost;
    int requires_; // Unlock index, or -1
};
const UnlockInfo& Info(Unlock u);

enum class Upgrade {
    RazorEdge,
    BunnyFavor,
    HeartContainer,
    FairyBlessing,
    Bow,
    BombBag,
    StoneSkin,
    CursedHeart,
    Count
};
enum class Rarity { Common, Uncommon, Rare };

struct UpgradeInfo {
    const char* name;
    const char* description;
    Rarity rarity;
    int maxStacks;
};
const UpgradeInfo& Info(Upgrade u);

struct Meta {
    int timeShards = 0;
    int expeditions = 0;
    int victories = 0;
    bool unlocked[static_cast<int>(Unlock::Count)] = {};

    bool Has(Unlock u) const {
        return unlocked[static_cast<int>(u)];
    }
    bool CanBuy(Unlock u) const;
    bool Buy(Unlock u);
    std::string ToJson() const;
    // False (and unchanged) if the text is not a valid save.
    bool FromJson(const std::string& text);
};

struct RunUpgrades {
    int stacks[static_cast<int>(Upgrade::Count)] = {};
    int Get(Upgrade u) const {
        return stacks[static_cast<int>(u)];
    }
    // Picks an upgrade that is not maxed and applies it. False if everything is maxed.
    bool Roll(Rng& rng, Upgrade& out);
    int DamageBonus() const {
        return Get(Upgrade::RazorEdge) + 2 * Get(Upgrade::CursedHeart);
    }
    // Takes and returns a health change as the engine does: negative is harm, 16 per heart.
    // A real hit is never reduced to nothing.
    int AdjustDamageTaken(int healthChange) const;
};

// The "three days": pressure rises with time spent but never ends the run.
constexpr int kSecondsPerDay = 6 * 60;
inline int DayForSeconds(int seconds) {
    int day = seconds / kSecondsPerDay;
    return day > 2 ? 2 : day;
}

} // namespace Roguelite
