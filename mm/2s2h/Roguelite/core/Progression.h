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
    VolatileStrikes,
    GoronFury,
    DekuBloom,
    ZoraTide,
    FairysKiss, // deal only
    FierceEcho, // deal only
    GildedEdge,
    HerosGuard,
    LensOfTruth, // the map shows every room, secret ones included
    Hookshot,    // hands you the hookshot
    GiantsMight, // legendary
    MoonsTear,   // legendary
    Count
};
enum class Rarity { Common, Uncommon, Rare, Legendary };
const char* RarityName(Rarity r);
enum class Form { Human, Deku, Goron, Zora };

// Which transformation masks the run has
struct Masks {
    bool deku = false, goron = false, zora = false;
    bool Has(Form f) const {
        return f == Form::Human || (f == Form::Deku && deku) || (f == Form::Goron && goron) ||
               (f == Form::Zora && zora);
    }
};

struct KillEffect {
    bool explode = false;
    int heal = 0; // health units, 16 per heart
    int magic = 0;
};

struct UpgradeInfo {
    const char* name;
    const char* description;
    Rarity rarity;
    int maxStacks;
    Form form = Form::Human; // only offered if the run has this mask
    bool dealOnly = false;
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

// Up to `count` permanent upgrades that could be bought next, cheapest first
std::vector<Unlock> CampStock(const Meta& meta, size_t count);

// Bonuses for holding particular upgrades together. Secret ones are not listed until found.
struct SynergyInfo {
    const char* name;
    const char* description;
    Upgrade a, b;
    bool secret;
};
constexpr int kSynergyCount = 4;
const SynergyInfo& SynergyAt(int i);

struct RunUpgrades {
    int stacks[static_cast<int>(Upgrade::Count)] = {};
    int poorStreak = 0; // reward sets in a row that held nothing above Uncommon
    int Get(Upgrade u) const {
        return stacks[static_cast<int>(u)];
    }
    // Picks a random upgrade that can still be taken. False if there is none.
    bool Pick(Rng& rng, const Masks& masks, Upgrade& out) const;
    // Up to `count` different upgrades, rarity weighted (50/30/15/5), with luck protection after two
    // poor sets in a row. Updates poorStreak. Fewer than `count` are returned if little is left.
    std::vector<Upgrade> PickMany(Rng& rng, const Masks& masks, int count);
    bool SynergyActive(int i) const {
        const SynergyInfo& s = SynergyAt(i);
        return Get(s.a) > 0 && Get(s.b) > 0;
    }
    bool CanTake(Upgrade u) const {
        return Get(u) < Info(u).maxStacks;
    }
    void Add(Upgrade u) {
        stacks[static_cast<int>(u)]++;
    }
    int DamageBonus(Form form) const;
    KillEffect OnKill(Form form) const;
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
