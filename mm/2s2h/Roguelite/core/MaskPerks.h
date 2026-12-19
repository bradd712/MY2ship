#pragma once
// What the regular masks do on a run beyond what the original game gives them. Only masks that have
// no combat use of their own get a perk, so wearing one is a real choice. Engine independent.
#include "Chest.h"

namespace Roguelite {

struct MaskPerk {
    const char* description = "";
    int rupeesPerKill = 0;
    int shopDiscountPct = 0;
    int clearHeal = 0;            // health units restored whenever a room is cleared (0x10 = one heart)
    int clearMagic = 0;           // magic restored whenever a room is cleared
    int healthEverySeconds = 0;   // restores a quarter heart this often (0 = never)
    int magicEverySeconds = 0;    // restores a little magic this often
    bool revealMap = false;       // the map shows every room
    int chestBonusPct = 0;        // added to the chance a cleared room leaves a chest
    int rupeeRewardPct = 0;       // extra rupees from room rewards
    bool calmEnemies = false;     // enemies are not hurried awake
};

// Index as in the chest mask list: Bunny, Keaton, Garo, Captain, Stone, Blast, Bremen, Truth, Great Fairy,
// Gibdo, Don Gero, Scents, Romani, Postman. Masks that already do something in a fight have no perk here.
inline const MaskPerk& PerkForMask(int index) {
    static const MaskPerk none;
    static const MaskPerk perks[kChestMasks] = {
        none, // Bunny Hood: speed
        { "Keaton Mask: +3 rupees for every kill", 3 },
        { "Garo Mask: everything in shops is 25% cheaper", 0, 25 },
        { "Captain's Hat: clearing a room refills your magic", 0, 0, 0, 96 },
        { "Stone Mask: enemies are not hurried awake", 0, 0, 0, 0, 0, 0, false, 0, 0, true },
        none, // Blast Mask: bombs
        { "Bremen Mask: clearing a room restores a quarter heart", 0, 0, 4 },
        { "Mask of Truth: the map shows every room", 0, 0, 0, 0, 0, 0, true },
        { "Great Fairy's Mask: magic slowly returns", 0, 0, 0, 0, 0, 5 },
        none, // Gibdo Mask
        none, // Don Gero's Mask
        { "Mask of Scents: +15% chance of a chest after a fight", 0, 0, 0, 0, 0, 0, false, 15 },
        { "Romani's Mask: health slowly returns", 0, 0, 0, 0, 20 },
        { "Postman's Hat: room rewards pay 50% more rupees", 0, 0, 0, 0, 0, 0, false, 0, 50 },
    };
    return index >= 0 && index < kChestMasks ? perks[index] : none;
}

inline int DiscountedPrice(int price, const MaskPerk& perk) {
    return price - price * perk.shopDiscountPct / 100;
}

} // namespace Roguelite
