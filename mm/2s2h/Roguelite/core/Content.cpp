#include "Dungeon.h"

namespace Roguelite {
namespace {

struct Spot {
    int16_t x, y, z;
};

// Safe floor tiles of a room, away from the walls and the doorway strip
std::vector<Spot> SpawnSpots(const Dungeon& d, int room) {
    std::vector<Spot> spots;
    const Room& r = d.layout.rooms[room];
    int cx = CentreTile(r.gx), cz = CentreTile(r.gz);
    for (int dz = -r.halfD + 1; dz <= r.halfD - 1; dz++) {
        for (int dx = -r.halfW + 1; dx <= r.halfW - 1; dx++) {
            const Tile& t = d.geometry.At(cx + dx, cz + dz);
            if (t.room != room || t.type == TileType::Hazard) {
                continue;
            }
            spots.push_back({ static_cast<int16_t>(TileWorld(cx + dx) + kTileUnits / 2),
                              static_cast<int16_t>(r.height),
                              static_cast<int16_t>(TileWorld(cz + dz) + kTileUnits / 2) });
        }
    }
    return spots;
}

struct Choice {
    EnemyType type;
    int cost;
    int minDepth;
};

std::vector<Choice> Roster(Region region) {
    if (region == Region::Snowhead) {
        return { { EnemyType::IceKeese, 1, 0 }, { EnemyType::IceChuChu, 2, 0 }, { EnemyType::WhiteWolfos, 4, 3 } };
    }
    return { { EnemyType::Keese, 1, 0 }, { EnemyType::DekuBaba, 1, 0 }, { EnemyType::ChuChu, 2, 1 },
             { EnemyType::Wolfos, 4, 3 } };
}

} // namespace

std::vector<Offer> OffersFor(const Room& r) {
    int cx = CentreTile(r.gx), cz = CentreTile(r.gz) - 1;
    if (r.camp) { // what each pad sells depends on what is already owned
        return { { OfferKind::Unlock, 0, 0, cx - 2, cz },
                 { OfferKind::Unlock, 0, 0, cx, cz },
                 { OfferKind::Unlock, 0, 0, cx + 2, cz } };
    }
    if (r.kind == RoomKind::Shop) {
        return { { OfferKind::Heal, 20, 0, cx - 2, cz },
                 { OfferKind::Item, 40, 0, cx, cz },
                 { OfferKind::Bombs, 30, 0, cx + 2, cz } };
    }
    if (r.kind == RoomKind::Treasure) { // free: take one of three
        return { { OfferKind::Pick, 0, 0, cx - 2, cz }, { OfferKind::Pick, 0, 0, cx, cz },
                 { OfferKind::Pick, 0, 0, cx + 2, cz } };
    }
    if (r.kind == RoomKind::Deal) {
        return { { OfferKind::FairyDeal, 0, 1, cx - 2, cz }, { OfferKind::SalesmanDeal, 0, 1, cx + 2, cz } };
    }
    return {};
}

RoomContent GenerateRoomContent(const Dungeon& d, int room, int escalation) {
    RoomContent out;
    const Room& r = d.layout.rooms[room];
    Rng rng = Rng::Stream(d.seed, 3, static_cast<uint32_t>(room));
    std::vector<Spot> spots = SpawnSpots(d, room);

    auto place = [&](EnemyType type, bool elite) {
        if (spots.empty()) {
            return;
        }
        int i = rng.Range(0, static_cast<int>(spots.size()) - 1);
        out.enemies.push_back({ type, spots[i].x, spots[i].y, spots[i].z, elite });
        spots.erase(spots.begin() + i);
    };
    auto fill = [&](int budget) {
        std::vector<Choice> roster = Roster(d.region);
        for (int guard = 0; budget > 0 && guard < 32 && out.enemies.size() < 8; guard++) {
            const Choice& c = roster[rng.Range(0, static_cast<int>(roster.size()) - 1)];
            if (c.cost <= budget && c.minDepth <= r.depth) {
                place(c.type, false);
                budget -= c.cost;
            }
        }
    };
    int budget = 5 + r.depth / 2 + escalation * 2;

    switch (r.kind) {
        case RoomKind::Entrance:
            break;
        case RoomKind::Shop:
        case RoomKind::Deal:
            out.offers = OffersFor(r);
            break;
        case RoomKind::Combat:
            fill(budget);
            out.reward = Reward::Rupees;
            out.amount = 5 + 5 * rng.Range(0, 2) + 5 * escalation;
            break;
        case RoomKind::Key: {
            EnemyType elite = d.region == Region::Snowhead ? EnemyType::WhiteWolfos : EnemyType::Wolfos;
            place(elite, true);
            fill(budget - 2);
            break;
        }
        case RoomKind::Treasure: // no fight: three rewards on pads, take one
            out.offers = OffersFor(r);
            out.reward = Reward::Upgrade;
            break;
        case RoomKind::Rest:
            out.reward = Reward::Heal;
            break;
        case RoomKind::Secret:
            out.reward = Reward::TimeShards;
            out.amount = 5 + 2 * escalation;
            break;
        case RoomKind::Boss:
            place(d.region == Region::Snowhead ? EnemyType::IronKnuckle : EnemyType::Dinolfos, true);
            fill(escalation * 2);
            out.reward = Reward::Victory;
            out.amount = 10 + 5 * escalation;
            break;
    }
    return out;
}

} // namespace Roguelite
