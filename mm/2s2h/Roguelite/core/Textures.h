#pragma once
// Original dungeon surface textures, generated in code. Engine independent.
#include "Dungeon.h"
#include "Progression.h"
#include <array>

namespace Roguelite {

constexpr int kTexSize = 32; // one texture covers one tile

enum class Surface { Floor, Wall, Ice, Hazard, Count };

// Greyscale (8 bit intensity); the vertex colours of the mesh tint it
using Texture = std::array<uint8_t, kTexSize * kTexSize>;

Texture MakeTexture(Surface surface, Region region);

// Who stands behind a floor pad
enum class Keeper { GreatFairy, MaskSalesman, BombShopkeeper, Smiths, Kotake, TradingPost };
// `item` only matters for OfferKind::Item
Keeper KeeperFor(OfferKind kind, Upgrade item);

} // namespace Roguelite
