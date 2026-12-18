#include "Textures.h"
#include <algorithm>

namespace Roguelite {
namespace {

// Smooth value noise that repeats every kTexSize texels, so textures tile without seams
int Noise(uint32_t seed, int x, int y, int cell) {
    auto at = [&](int cx, int cy) {
        int period = kTexSize / cell;
        uint32_t h = seed ^ (static_cast<uint32_t>(cx % period) * 374761393u) ^
                     (static_cast<uint32_t>(cy % period) * 668265263u);
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<int>((h ^ (h >> 16)) & 0xFF);
    };
    int cx = x / cell, cy = y / cell, fx = x % cell, fy = y % cell;
    int top = at(cx, cy) * (cell - fx) + at(cx + 1, cy) * fx;
    int bottom = at(cx, cy + 1) * (cell - fx) + at(cx + 1, cy + 1) * fx;
    return (top * (cell - fy) + bottom * fy) / (cell * cell);
}

} // namespace

Keeper KeeperFor(OfferKind kind, Upgrade item) {
    switch (kind) {
        case OfferKind::Heal:
            return Keeper::Kotake;
        case OfferKind::Bombs:
            return Keeper::BombShopkeeper;
        case OfferKind::SalesmanDeal:
            return Keeper::MaskSalesman;
        case OfferKind::FairyDeal:
        case OfferKind::Unlock:
        case OfferKind::Pick:
            return Keeper::GreatFairy;
        case OfferKind::Item:
            break;
    }
    switch (item) {
        case Upgrade::RazorEdge:
            return Keeper::Smiths;
        case Upgrade::BombBag:
        case Upgrade::VolatileStrikes:
            return Keeper::BombShopkeeper;
        case Upgrade::BunnyFavor:
        case Upgrade::GoronFury:
        case Upgrade::DekuBloom:
        case Upgrade::ZoraTide:
        case Upgrade::FierceEcho:
            return Keeper::MaskSalesman;
        case Upgrade::HeartContainer:
        case Upgrade::FairyBlessing:
        case Upgrade::FairysKiss:
            return Keeper::GreatFairy;
        default: // bow, skins and curses
            return Keeper::TradingPost;
    }
}

Texture MakeTexture(Surface surface, Region region) {
    Texture out{};
    bool snow = region == Region::Snowhead;
    uint32_t seed = static_cast<uint32_t>(surface) * 101u + (snow ? 7u : 3u);
    for (int y = 0; y < kTexSize; y++) {
        for (int x = 0; x < kTexSize; x++) {
            int grain = (Noise(seed, x, y, 2) - 128) / 7 + (Noise(seed + 1, x, y, 8) - 128) / 5;
            int v = 215;
            switch (surface) {
                case Surface::Floor: {
                    // Swamp: small uneven flagstones. Mountain: large slabs.
                    int size = snow ? 32 : 16;
                    int shift = (!snow && (y / size) % 2) ? 7 : 0;
                    int lx = (x + shift) % size, ly = y % size;
                    bool joint = lx == 0 || ly == 0;
                    bool edge = lx == 1 || ly == 1;
                    v = joint ? 120 : (edge ? 240 : 212);
                    if (!joint && !snow && Noise(seed + 2, x, y, 4) > 165) {
                        v -= 38; // moss
                    }
                    break;
                }
                case Surface::Wall: {
                    int row = y / 8;
                    int lx = (x + (row % 2) * 8) % 16, ly = y % 8;
                    v = (lx == 0 || ly == 0) ? 105 : (ly == 1 ? 245 : (ly == 7 ? 175 : 210));
                    break;
                }
                case Surface::Ice: {
                    int streak = (x + y * 2) % 16;
                    v = 225 + (streak < 2 ? 30 : 0) - (streak == 8 ? 25 : 0);
                    grain /= 3;
                    break;
                }
                case Surface::Hazard: {
                    int ripple = Noise(seed + 3, x, y, 8);
                    v = 170 + (ripple > 140 && ripple < 160 ? 80 : 0) + (Noise(seed + 4, x, y, 4) > 200 ? 60 : 0);
                    break;
                }
                default:
                    break;
            }
            out[y * kTexSize + x] = static_cast<uint8_t>(std::clamp(v + grain, 0, 255));
        }
    }
    return out;
}

} // namespace Roguelite
