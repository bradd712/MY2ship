#include "Progression.h"
#include <algorithm>
#include <nlohmann/json.hpp>

namespace Roguelite {

const UnlockInfo& Info(Unlock u) {
    static const UnlockInfo table[] = {
        { "deku_mask", "Deku Mask", "Start expeditions with the Deku Mask (C-Left).", 15, -1 },
        { "goron_mask", "Goron Mask", "Start expeditions with the Goron Mask (C-Down).", 25, -1 },
        { "zora_mask", "Zora Mask", "Start expeditions with the Zora Mask (C-Right).", 25, -1 },
        { "heart1", "Great Fairy: Vigor", "+1 starting heart.", 10, -1 },
        { "heart2", "Great Fairy: Vigor II", "+1 starting heart.", 25, static_cast<int>(Unlock::Heart1) },
        { "start_bow", "Shooting Gallery", "Start with the Hero's Bow.", 20, -1 },
        { "start_bombs", "Bomb Shop", "Start with a Bomb Bag.", 20, -1 },
        { "start_fairy", "Stock Pot Inn Blessing", "Start with a bottled fairy.", 30, -1 },
    };
    return table[static_cast<int>(u)];
}

const UpgradeInfo& Info(Upgrade u) {
    static const UpgradeInfo table[] = {
        { "Razor Edge", "+1 attack damage", Rarity::Common, 3 },
        { "Bunny's Favor", "Bunny Hood speed", Rarity::Uncommon, 1 },
        { "Heart Container", "+1 heart", Rarity::Common, 4 },
        { "Fairy's Blessing", "A bottled fairy revives you", Rarity::Uncommon, 6 },
        { "Hero's Bow", "Bow and 30 arrows", Rarity::Uncommon, 1 },
        { "Bomb Bag", "20 bombs", Rarity::Uncommon, 1 },
        { "Stone Skin", "Halves damage taken", Rarity::Rare, 1 },
        { "Cursed Heart", "+2 attack damage, +50% damage taken", Rarity::Rare, 1 },
        { "Volatile Strikes", "Defeated monsters explode", Rarity::Uncommon, 1 },
        { "Goron's Fury", "+3 attack damage as a Goron", Rarity::Uncommon, 1, Form::Goron },
        { "Deku Bloom", "Deku kills restore magic", Rarity::Uncommon, 1, Form::Deku },
        { "Zora Tide", "Zora kills restore half a heart", Rarity::Uncommon, 1, Form::Zora },
        { "Great Fairy's Kiss", "Every kill restores a quarter heart", Rarity::Rare, 1, Form::Human, true },
        { "Fierce Deity's Echo", "+3 attack damage as Link", Rarity::Rare, 1, Form::Human, true },
    };
    return table[static_cast<int>(u)];
}

bool Meta::CanBuy(Unlock u) const {
    const UnlockInfo& info = Info(u);
    if (Has(u) || timeShards < info.cost) {
        return false;
    }
    return info.requires_ < 0 || unlocked[info.requires_];
}

bool Meta::Buy(Unlock u) {
    if (!CanBuy(u)) {
        return false;
    }
    timeShards -= Info(u).cost;
    unlocked[static_cast<int>(u)] = true;
    return true;
}

std::vector<Unlock> CampStock(const Meta& meta, size_t count) {
    std::vector<Unlock> stock;
    for (int i = 0; i < static_cast<int>(Unlock::Count); i++) {
        Unlock u = static_cast<Unlock>(i);
        int needed = Info(u).requires_;
        if (!meta.Has(u) && (needed < 0 || meta.unlocked[needed])) {
            stock.push_back(u);
        }
    }
    std::stable_sort(stock.begin(), stock.end(), [](Unlock a, Unlock b) { return Info(a).cost < Info(b).cost; });
    if (stock.size() > count) {
        stock.resize(count);
    }
    return stock;
}

std::string Meta::ToJson() const {
    nlohmann::json j;
    j["version"] = 1;
    j["timeShards"] = timeShards;
    j["expeditions"] = expeditions;
    j["victories"] = victories;
    j["unlocks"] = nlohmann::json::array();
    for (int i = 0; i < static_cast<int>(Unlock::Count); i++) {
        if (unlocked[i]) {
            j["unlocks"].push_back(Info(static_cast<Unlock>(i)).id);
        }
    }
    return j.dump(2);
}

bool Meta::FromJson(const std::string& text) {
    try {
        nlohmann::json j = nlohmann::json::parse(text);
        if (j.at("version").get<int>() != 1) {
            return false;
        }
        Meta m;
        m.timeShards = j.value("timeShards", 0);
        m.expeditions = j.value("expeditions", 0);
        m.victories = j.value("victories", 0);
        for (const auto& id : j.at("unlocks")) {
            for (int i = 0; i < static_cast<int>(Unlock::Count); i++) {
                if (id.get<std::string>() == Info(static_cast<Unlock>(i)).id) {
                    m.unlocked[i] = true;
                }
            }
        }
        *this = m;
        return true;
    } catch (const nlohmann::json::exception&) { return false; }
}

bool RunUpgrades::Pick(Rng& rng, const Masks& masks, Upgrade& out) const {
    std::vector<Upgrade> pool;
    for (int i = 0; i < static_cast<int>(Upgrade::Count); i++) {
        Upgrade u = static_cast<Upgrade>(i);
        const UpgradeInfo& info = Info(u);
        if (!CanTake(u) || info.dealOnly || !masks.Has(info.form)) {
            continue;
        }
        int weight = info.rarity == Rarity::Common ? 6 : info.rarity == Rarity::Uncommon ? 3 : 1;
        pool.insert(pool.end(), weight, u);
    }
    if (pool.empty()) {
        return false;
    }
    out = pool[rng.Range(0, static_cast<int>(pool.size()) - 1)];
    return true;
}

int RunUpgrades::DamageBonus(Form form) const {
    int bonus = Get(Upgrade::RazorEdge) + 2 * Get(Upgrade::CursedHeart);
    if (form == Form::Goron) {
        bonus += 3 * Get(Upgrade::GoronFury);
    }
    if (form == Form::Human) {
        bonus += 3 * Get(Upgrade::FierceEcho);
    }
    return bonus;
}

KillEffect RunUpgrades::OnKill(Form form) const {
    KillEffect e;
    e.explode = Get(Upgrade::VolatileStrikes) > 0;
    e.heal = 4 * Get(Upgrade::FairysKiss);
    if (form == Form::Zora) {
        e.heal += 8 * Get(Upgrade::ZoraTide);
    }
    if (form == Form::Deku) {
        e.magic = 12 * Get(Upgrade::DekuBloom);
    }
    return e;
}

int RunUpgrades::AdjustDamageTaken(int healthChange) const {
    if (healthChange >= 0) {
        return healthChange;
    }
    int hurt = -healthChange;
    if (Get(Upgrade::CursedHeart)) {
        hurt += hurt / 2;
    }
    if (Get(Upgrade::StoneSkin)) {
        hurt /= 2;
    }
    return hurt > 0 ? -hurt : -1;
}

} // namespace Roguelite
