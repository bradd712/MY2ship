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
        { "Gilded Edge", "+2 attack damage", Rarity::Rare, 2 },
        { "Hero's Guard", "25% less damage taken", Rarity::Uncommon, 2 },
        { "Lens of Truth", "The map reveals every room, even secret ones", Rarity::Uncommon, 1 },
        { "Hookshot", "Grants the hookshot", Rarity::Uncommon, 1 },
        { "Giant's Might", "+4 attack damage", Rarity::Legendary, 1 },
        { "Moon's Tear", "+3 hearts", Rarity::Legendary, 1 },
    };
    return table[static_cast<int>(u)];
}

const char* RarityName(Rarity r) {
    switch (r) {
        case Rarity::Common:
            return "Common";
        case Rarity::Uncommon:
            return "Uncommon";
        case Rarity::Rare:
            return "Rare";
        case Rarity::Legendary:
            return "Legendary";
    }
    return "";
}

const SynergyInfo& SynergyAt(int i) {
    static const SynergyInfo table[kSynergyCount] = {
        { "Quick Cuts", "Razor Edge + Bunny's Favor: +2 attack damage", Upgrade::RazorEdge, Upgrade::BunnyFavor, false },
        { "Chain Reaction", "Bomb Bag + Volatile Strikes: kills restore a quarter heart", Upgrade::BombBag,
          Upgrade::VolatileStrikes, false },
        { "Iron Heart", "Stone Skin + Heart Container: a further 25% less damage taken", Upgrade::StoneSkin,
          Upgrade::HeartContainer, false },
        { "Fairy Court", "Fairy's Blessing + Hero's Guard: +1 heart", Upgrade::FairyBlessing, Upgrade::HerosGuard,
          true },
    };
    return table[i];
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
    RunUpgrades copy = *this; // a single pick (e.g. a shop) does not touch the luck counter
    std::vector<Upgrade> one = copy.PickMany(rng, masks, 1);
    if (one.empty()) {
        return false;
    }
    out = one[0];
    return true;
}

std::vector<Upgrade> RunUpgrades::PickMany(Rng& rng, const Masks& masks, int count) {
    // Weights for Common, Uncommon, Rare, Legendary
    int w[4] = { 50, 30, 15, 5 };
    if (poorStreak >= 2) {
        w[0] = 35, w[1] = 30, w[2] = 25, w[3] = 10;
    }
    std::vector<Upgrade> chosen;
    for (int n = 0; n < count; n++) {
        std::vector<Upgrade> tier[4];
        for (int i = 0; i < static_cast<int>(Upgrade::Count); i++) {
            Upgrade u = static_cast<Upgrade>(i);
            const UpgradeInfo& info = Info(u);
            if (!CanTake(u) || info.dealOnly || !masks.Has(info.form) ||
                std::find(chosen.begin(), chosen.end(), u) != chosen.end()) {
                continue;
            }
            tier[static_cast<int>(info.rarity)].push_back(u);
        }
        int total = 0;
        for (int t = 0; t < 4; t++) {
            total += tier[t].empty() ? 0 : w[t];
        }
        if (total == 0) {
            break;
        }
        int roll = rng.Range(1, total);
        for (int t = 0; t < 4; t++) {
            if (tier[t].empty()) {
                continue;
            }
            if (roll <= w[t]) {
                chosen.push_back(tier[t][rng.Range(0, static_cast<int>(tier[t].size()) - 1)]);
                break;
            }
            roll -= w[t];
        }
    }
    bool good = false;
    for (Upgrade u : chosen) {
        good |= Info(u).rarity >= Rarity::Rare;
    }
    poorStreak = good ? 0 : poorStreak + 1;
    return chosen;
}

int RunUpgrades::DamageBonus(Form form) const {
    int bonus = Get(Upgrade::RazorEdge) + 2 * Get(Upgrade::CursedHeart) + 2 * Get(Upgrade::GildedEdge) +
                4 * Get(Upgrade::GiantsMight);
    if (SynergyActive(0)) {
        bonus += 2;
    }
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
    if (SynergyActive(1)) {
        e.heal += 4;
    }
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
    hurt -= hurt / 4 * Get(Upgrade::HerosGuard);
    if (SynergyActive(2)) {
        hurt -= hurt / 4;
    }
    return hurt > 0 ? -hurt : -1;
}

} // namespace Roguelite
