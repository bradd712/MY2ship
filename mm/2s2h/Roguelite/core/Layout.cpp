#include "Dungeon.h"
#include <cstdlib>

namespace Roguelite {
namespace {

int FindRoom(const Layout& l, int gx, int gz) {
    for (size_t i = 0; i < l.rooms.size(); i++) {
        if (l.rooms[i].gx == gx && l.rooms[i].gz == gz) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// Adds a room next to `from`, returns its index or -1 if boxed in.
int Grow(Layout& l, Rng& rng, int from, RoomKind kind) {
    static const int dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    int start = rng.Range(0, 3);
    for (int i = 0; i < 4; i++) {
        const int* d = dirs[(start + i) % 4];
        int gx = l.rooms[from].gx + d[0];
        int gz = l.rooms[from].gz + d[1];
        if (gx < 0 || gz < 0 || gx >= kGridSize || gz >= kGridSize || FindRoom(l, gx, gz) >= 0) {
            continue;
        }
        Room r;
        r.kind = kind;
        r.gx = gx;
        r.gz = gz;
        r.depth = l.rooms[from].depth + 1;
        l.rooms.push_back(r);
        int idx = static_cast<int>(l.rooms.size()) - 1;
        l.links.push_back({ from, idx, GateKind::None });
        return idx;
    }
    return -1;
}

} // namespace

Layout GenerateLayout(uint32_t seed, Region region) {
    Rng rng = Rng::Stream(seed, 1, static_cast<uint32_t>(region));

    for (int attempt = 0; attempt < 64; attempt++) {
        Layout l;
        Room entrance;
        entrance.kind = RoomKind::Entrance;
        entrance.gx = rng.Range(0, kGridSize - 1);
        entrance.gz = rng.Range(0, kGridSize - 1);
        l.rooms.push_back(entrance);

        // Critical path: a self-avoiding walk ending in the boss room
        std::vector<int> path = { 0 };
        int length = rng.Range(4, 6);
        for (int i = 1; i <= length; i++) {
            int next = Grow(l, rng, path.back(), i == length ? RoomKind::Boss : RoomKind::Combat);
            if (next < 0) {
                break;
            }
            path.push_back(next);
        }
        if (static_cast<int>(path.size()) != length + 1) {
            continue;
        }
        l.boss = path.back();

        // Optional branches. None may hang off the boss room.
        auto branch = [&](RoomKind kind) {
            for (int tries = 0; tries < 12; tries++) {
                int from = path[rng.Range(1, static_cast<int>(path.size()) - 2)];
                if (rng.Chance(40)) {
                    int mid = Grow(l, rng, from, RoomKind::Combat);
                    if (mid >= 0) {
                        int leaf = Grow(l, rng, mid, kind);
                        if (leaf >= 0) {
                            return leaf;
                        }
                        l.rooms[mid].kind = kind; // boxed in: the stub itself becomes the reward room
                        return mid;
                    }
                }
                int leaf = Grow(l, rng, from, kind);
                if (leaf >= 0) {
                    return leaf;
                }
            }
            return -1;
        };

        l.key = branch(RoomKind::Key);
        int treasure = branch(RoomKind::Treasure);
        int secret = branch(RoomKind::Secret);
        int shop = branch(RoomKind::Shop);
        if (l.key < 0 || treasure < 0 || secret < 0 || shop < 0) {
            continue;
        }
        if (rng.Chance(60)) {
            branch(RoomKind::Rest);
        }
        if (rng.Chance(40)) {
            branch(RoomKind::Treasure);
        }
        if (rng.Chance(60)) {
            branch(RoomKind::Deal);
        }

        for (auto& link : l.links) {
            if (link.b == l.boss) {
                link.gate = GateKind::Key;
            }
            if (link.b == secret) {
                link.gate = GateKind::Secret;
            }
        }

        // Shapes, sizes and elevation
        for (size_t i = 0; i < l.rooms.size(); i++) {
            Room& r = l.rooms[i];
            bool big = r.kind == RoomKind::Boss;
            // Link walks slowly, so rooms are compact: mostly 5x5 tiles, sometimes a little longer
            r.halfW = big ? 3 : (rng.Chance(25) ? 3 : 2);
            r.halfD = big ? 3 : (rng.Chance(25) ? 3 : 2);
            r.shape = big ? 1 : rng.Range(0, 4);
            if (r.kind == RoomKind::Shop || r.kind == RoomKind::Deal) {
                r.halfW = r.halfD = 2; // snug: exactly wide enough for the three pads
                r.shape = 0;
            }
            if (r.kind == RoomKind::Rest) {
                r.halfW = r.halfD = 2; // a mini fountain room
                r.shape = 0;
            }
            if (r.kind == RoomKind::Treasure) {
                r.halfW = 3; // room for the pads
                r.shape = 0;
            }
            if (r.kind == RoomKind::Entrance) {
                r.halfW = r.halfD = 3;
                r.shape = 0;
            }
        }
        // Links are created parent-first, so parents already have their height. Corridors are at
        // least 2 tiles (400 units) long, which keeps a 180 unit climb walkable.
        int step = region == Region::Snowhead ? 180 : 120;
        for (const auto& link : l.links) {
            int delta = rng.Range(-1, 1) * step;
            if (region == Region::Snowhead && delta == 0 && rng.Chance(60)) {
                delta = step; // Snowhead climbs
            }
            int h = l.rooms[link.a].height + delta;
            l.rooms[link.b].height = std::max(-720, std::min(1080, h));
        }
        return l;
    }
    return Layout{}; // Validate() rejects this; Generate() retries with another seed
}

} // namespace Roguelite
