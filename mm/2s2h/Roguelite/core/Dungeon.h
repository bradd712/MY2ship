#pragma once
// Engine-independent dungeon model. Nothing in core/ may include game headers.
#include "Rng.h"
#include <array>
#include <string>
#include <vector>

namespace Roguelite {

enum class Region { Woodfall, Snowhead };
enum class RoomKind { Entrance, Combat, Key, Treasure, Rest, Secret, Boss, Shop, Deal };
// Key: boss gate. Secret: cracked wall, opened by an explosion. Door: rises to lock a fight in.
enum class GateKind { None, Key, Secret, Door };

constexpr int kGridSize = 5;      // macro cells per side
constexpr int kCellTiles = 11;    // tiles per macro cell
constexpr int kTileUnits = 200;   // world units per tile
constexpr int kMapTiles = kGridSize * kCellTiles;
constexpr int kWallHeight = 320;

struct Room {
    RoomKind kind = RoomKind::Combat;
    int gx = 0, gz = 0;     // macro cell
    int depth = 0;          // distance from entrance
    int halfW = 3, halfD = 3; // room spans [-half, +half] tiles around its centre
    int shape = 0;          // 0 rect, 1 cut corners, 2 L, 3 cross, 4 pillared
    int height = 0;         // floor height in world units
    bool camp = false;      // entrance with pads for permanent upgrades
};

struct Link {
    int a = 0, b = 0;
    GateKind gate = GateKind::None;
};

struct Layout {
    std::vector<Room> rooms; // rooms[0] is the entrance
    std::vector<Link> links;
    int boss = 0;
    int key = 0;
};

enum class TileType : uint8_t { Void, Floor, Ice, Hazard };

struct Tile {
    TileType type = TileType::Void;
    int16_t room = -1;                    // -1 for corridors
    std::array<int16_t, 4> h{ 0, 0, 0, 0 }; // corners: (x0,z0) (x1,z0) (x1,z1) (x0,z1)
    bool pillar = false;                    // a decorative pillar stands here, so it is not a way through
};

struct Vertex {
    int16_t x, y, z;
    uint8_t r, g, b;
};

// One triangle. Wound counter-clockwise seen from the side the normal points to.
struct Triangle {
    int v[3];
    bool floor = false;
    TileType type = TileType::Floor;
    int gate = -1;     // index into Mesh::gates, or -1
    bool solid = true; // false: drawn only (cracks)
};

struct Gate {
    int link = 0;
    GateKind kind = GateKind::Key;
    int room = -1;      // for doors, the room it locks
    int x = 0, y = 0, z = 0; // centre of its base
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<Gate> gates;
};

struct Geometry {
    std::vector<Tile> tiles; // kMapTiles * kMapTiles
    Mesh mesh;
    const Tile& At(int tx, int tz) const {
        return tiles[tz * kMapTiles + tx];
    }
    Tile& At(int tx, int tz) {
        return tiles[tz * kMapTiles + tx];
    }
};

enum class EnemyType { DekuBaba, Keese, IceKeese, ChuChu, IceChuChu, Wolfos, WhiteWolfos, Dinolfos, IronKnuckle };

struct EnemySpawn {
    EnemyType type;
    int16_t x, y, z;
    bool elite = false;
};

enum class Reward { None, Upgrade, Heal, Rupees, TimeShards, Victory };

enum class OfferKind { Heal, Bombs, Item, FairyDeal, SalesmanDeal, Unlock, Pick };

// Something on a floor pad that the player can pay for
struct Offer {
    OfferKind kind;
    int price;      // rupees
    int heartPrice; // heart containers
    int tx, tz;     // pad tile
    int unlock = -1; // for OfferKind::Unlock, priced in Time Shards
};

struct RoomContent {
    std::vector<Offer> offers;
    std::vector<EnemySpawn> enemies;
    Reward reward = Reward::None;
    int amount = 0;
};

struct Dungeon {
    uint32_t seed = 0;
    Region region = Region::Woodfall;
    Layout layout;
    Geometry geometry;
    std::vector<RoomContent> content; // parallel to layout.rooms
};

// A run is several floors, two per region, each with its own boss
constexpr int kFloorsPerRun = 4;
inline Region FloorRegion(int floor) {
    return floor < kFloorsPerRun / 2 ? Region::Woodfall : Region::Snowhead;
}
inline uint32_t FloorSeed(uint32_t runSeed, int floor) {
    return runSeed + static_cast<uint32_t>(floor) * 0x632BE59Bu;
}
// Deeper floors and later "days" both add monsters
inline int Escalation(int floor, int day) {
    int e = day + floor / 2;
    return e > 2 ? 2 : e;
}

// The last floor of each region ends in that temple's own boss, fought in its original room
enum class RealBoss { None, Odolwa, Goht };
inline RealBoss BossForFloor(int floor) {
    return floor == kFloorsPerRun / 2 - 1 ? RealBoss::Odolwa
           : floor == kFloorsPerRun - 1   ? RealBoss::Goht
                                          : RealBoss::None;
}

// Tile coordinate of a room's centre
inline int CentreTile(int g) {
    return g * kCellTiles + kCellTiles / 2;
}
// World coordinate of a tile's low edge; the map is centred on the origin
inline int TileWorld(int t) {
    return (t * kTileUnits) - (kMapTiles * kTileUnits) / 2;
}

// The floor pads of a shop or deal room (tiles and prices)
std::vector<Offer> OffersFor(const Room& room);

Layout GenerateLayout(uint32_t seed, Region region);
Geometry GenerateGeometry(const Layout& layout, uint32_t seed, Region region);
// `escalation` is 0..2 (the in-run "day"); it only ever adds enemies.
RoomContent GenerateRoomContent(const Dungeon& d, int room, int escalation);
// Empty string when the dungeon is completable, otherwise the reason it is not.
std::string Validate(const Dungeon& d);
// Retries with derived seeds until Validate passes. Deterministic for (seed, region).
Dungeon Generate(uint32_t seed, Region region, bool camp = false);

} // namespace Roguelite
