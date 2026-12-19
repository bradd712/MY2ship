#include "Dungeon.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <tuple>

namespace Roguelite {
namespace {

struct Color {
    uint8_t r, g, b;
};

struct Palette {
    Color floorA, floorB, corridor, wallLow, wallHigh, hazard, ice, gate, door, bossFloor, pad;
};

Palette PaletteFor(Region region) {
    if (region == Region::Snowhead) {
        return { { 205, 215, 228 }, { 186, 198, 216 }, { 150, 160, 180 }, { 70, 90, 130 }, { 150, 180, 215 },
                 { 40, 70, 150 },   { 140, 210, 240 }, { 230, 190, 60 },  { 190, 60, 50 },   { 160, 150, 190 }, { 240, 200, 90 } };
    }
    return { { 96, 110, 62 }, { 82, 96, 54 },    { 100, 82, 56 },  { 52, 38, 28 },  { 112, 90, 60 },
             { 120, 40, 140 }, { 140, 210, 240 }, { 230, 190, 60 }, { 150, 40, 30 }, { 104, 70, 70 },  { 210, 170, 60 } };
}

// How a room is dressed. Special rooms get their own colours, a carpet along the doorways and pillars.
struct RoomStyle {
    Color floorA, floorB, carpet, wallLow, wallHigh, pillarLow, pillarHigh;
    bool carpetOn = false;
    bool pillars = false;
    bool backCornersOnly = false; // pads and keepers stand along the front wall
};

RoomStyle StyleFor(const Room& r, int index, const Palette& pal) {
    RoomStyle s{ pal.floorA, pal.floorB, pal.floorA, pal.wallLow, pal.wallHigh, pal.wallLow, pal.wallHigh };
    if (r.camp || r.kind == RoomKind::Rest) { // Great Fairy fountain: pale marble and violet stone
        s = { { 222, 190, 222 }, { 204, 170, 210 }, { 120, 205, 215 }, { 120, 70, 150 }, { 226, 180, 236 },
              { 235, 225, 245 }, { 255, 245, 255 } };
        s.carpetOn = s.pillars = true;
        return s;
    }
    switch (r.kind) {
        case RoomKind::Shop: // warm planks, a red runner, wooden posts
            s = { { 158, 108, 60 }, { 138, 92, 48 }, { 150, 40, 40 }, { 96, 58, 30 }, { 182, 128, 74 },
                  { 80, 50, 28 }, { 150, 105, 60 } };
            s.carpetOn = s.pillars = s.backCornersOnly = true;
            break;
        case RoomKind::Deal: // dark crimson and black
            s = { { 112, 30, 52 }, { 94, 24, 44 }, { 30, 20, 40 }, { 50, 14, 30 }, { 120, 44, 76 },
                  { 30, 20, 36 }, { 96, 50, 90 } };
            s.carpetOn = s.pillars = s.backCornersOnly = true;
            break;
        case RoomKind::Treasure: // gold trim
            s = { { 204, 174, 84 }, { 184, 154, 68 }, { 150, 30, 44 }, { 116, 84, 30 }, { 214, 170, 74 },
                  { 230, 200, 100 }, { 255, 235, 150 } };
            s.carpetOn = s.pillars = s.backCornersOnly = true;
            break;
        case RoomKind::Secret:
            s = { { 70, 120, 124 }, { 58, 104, 110 }, { 70, 120, 124 }, { 30, 60, 66 }, { 90, 160, 160 },
                  { 30, 60, 66 }, { 90, 160, 160 } };
            break;
        case RoomKind::Boss:
            s.pillars = true;
            break;
        case RoomKind::Combat:
        case RoomKind::Key:
            s.pillars = index % 2 == 0; // every other fight room has corner pillars
            break;
        default:
            break;
    }
    return s;
}

// Is the tile at offset (dx,dz) from the centre part of the room? The centre rows and columns
// are always kept, which guarantees every doorway connects.
bool InShape(const Room& r, int dx, int dz, int quadrant) {
    if (std::abs(dx) > r.halfW || std::abs(dz) > r.halfD) {
        return false;
    }
    if (dx == 0 || dz == 0) {
        return true;
    }
    switch (r.shape) {
        case 1:
            return !(std::abs(dx) == r.halfW && std::abs(dz) == r.halfD);
        case 2: {
            int q = (dx > 0 ? 1 : 0) | (dz > 0 ? 2 : 0);
            return q != quadrant;
        }
        case 3:
            return std::abs(dx) <= 1 || std::abs(dz) <= 1;
        case 4:
            return !(std::abs(dx) == 2 && std::abs(dz) == 2);
        default:
            return true;
    }
}

struct MeshBuilder {
    Mesh& mesh;
    std::map<std::tuple<int, int, int, int, int, int>, int> lookup;

    int Vert(int x, int y, int z, Color c) {
        auto key = std::make_tuple(x, y, z, c.r, c.g, c.b);
        auto it = lookup.find(key);
        if (it != lookup.end()) {
            return it->second;
        }
        mesh.vertices.push_back({ static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(z), c.r,
                                  c.g, c.b });
        int idx = static_cast<int>(mesh.vertices.size()) - 1;
        lookup[key] = idx;
        return idx;
    }

    void Quad(int a, int b, int c, int d, bool floor, TileType type, int gate = -1, bool solid = true) {
        mesh.triangles.push_back({ { a, b, c }, floor, type, gate, solid });
        mesh.triangles.push_back({ { a, c, d }, floor, type, gate, solid });
    }

    // Dark zigzags just in front of a wall running x0,z0 -> x1,z1, drawn but not solid
    void Cracks(int x0, int y, int z0, int x1, int z1, int gate) {
        double dx = x1 - x0, dz = z1 - z0, len = std::sqrt(dx * dx + dz * dz);
        double ox = -dz / len * 3.0, oz = dx / len * 3.0; // out of the wall's front face
        static const double segs[][4] = { // u0, height0, u1, height1
            { 0.50, 0, 0.42, 70 },  { 0.42, 70, 0.55, 140 }, { 0.55, 140, 0.47, 230 },
            { 0.42, 70, 0.22, 110 }, { 0.55, 140, 0.76, 185 } };
        const Color dark{ 12, 8, 6 };
        for (const auto& s : segs) {
            auto v = [&](double u, double h) {
                mesh.vertices.push_back({ static_cast<int16_t>(std::lround(x0 + dx * u + ox)),
                                          static_cast<int16_t>(std::lround(y + h)),
                                          static_cast<int16_t>(std::lround(z0 + dz * u + oz)), dark.r, dark.g,
                                          dark.b });
                return static_cast<int>(mesh.vertices.size()) - 1;
            };
            int a = v(s[0], s[1]), b = v(s[0] + 0.04, s[1]), c = v(s[2] + 0.04, s[3]), d = v(s[2], s[3]);
            Quad(a, b, c, d, false, TileType::Floor, gate, false);
        }
    }

    // Vertical quad along the edge p0->p1, facing to the right of that direction when seen from
    // above with +x east and +z south. Gate walls get private vertices so they can be moved.
    void Wall(int x0, int y0, int z0, int x1, int y1, int z1, int height, Color low, Color high, int gate = -1) {
        auto v = [&](int x, int y, int z, Color c) {
            if (gate < 0) {
                return Vert(x, y, z, c);
            }
            mesh.vertices.push_back({ static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(z),
                                      c.r, c.g, c.b });
            return static_cast<int>(mesh.vertices.size()) - 1;
        };
        int a = v(x0, y0, z0, low);
        int b = v(x1, y1, z1, low);
        int c = v(x1, y1 + height, z1, high);
        int d = v(x0, y0 + height, z0, high);
        Quad(a, b, c, d, false, TileType::Floor, gate);
    }
};

} // namespace

Geometry GenerateGeometry(const Layout& layout, uint32_t seed, Region region) {
    Geometry g;
    g.tiles.assign(kMapTiles * kMapTiles, Tile{});
    Rng rng = Rng::Stream(seed, 2, static_cast<uint32_t>(region));
    const Palette pal = PaletteFor(region);

    // Rooms
    for (size_t i = 0; i < layout.rooms.size(); i++) {
        const Room& r = layout.rooms[i];
        int cx = CentreTile(r.gx), cz = CentreTile(r.gz);
        int quadrant = rng.Range(0, 3);
        for (int dz = -r.halfD; dz <= r.halfD; dz++) {
            for (int dx = -r.halfW; dx <= r.halfW; dx++) {
                if (!InShape(r, dx, dz, quadrant)) {
                    continue;
                }
                Tile& t = g.At(cx + dx, cz + dz);
                t.type = TileType::Floor;
                t.room = static_cast<int16_t>(i);
                t.h.fill(static_cast<int16_t>(r.height));
                bool safe = dx == 0 || dz == 0 || r.kind == RoomKind::Entrance || r.kind == RoomKind::Rest ||
                            r.kind == RoomKind::Shop || r.kind == RoomKind::Deal || r.kind == RoomKind::Treasure;
                if (region == Region::Snowhead && !safe && rng.Chance(35)) {
                    t.type = TileType::Ice;
                } else if (region == Region::Woodfall && !safe && r.kind != RoomKind::Boss && rng.Chance(14)) {
                    t.type = TileType::Hazard;
                }
            }
        }
    }

    // Corridors: two tiles wide, ramping between the two room edges
    struct GateSpot {
        int link;
        GateKind kind;
        int room;
        bool alongX;
        int tx, tz; // first tile after the gate line
    };
    std::vector<GateSpot> gates;
    for (size_t li = 0; li < layout.links.size(); li++) {
        const Link& link = layout.links[li];
        const Room* a = &layout.rooms[link.a];
        const Room* b = &layout.rooms[link.b];
        bool alongX = a->gz == b->gz;
        if ((alongX && a->gx > b->gx) || (!alongX && a->gz > b->gz)) {
            std::swap(a, b);
        }
        int from = alongX ? CentreTile(a->gx) + a->halfW + 1 : CentreTile(a->gz) + a->halfD + 1;
        int to = alongX ? CentreTile(b->gx) - b->halfW : CentreTile(b->gz) - b->halfD; // exclusive
        int length = to - from;
        int side = alongX ? CentreTile(a->gz) : CentreTile(a->gx);
        auto heightAt = [&](int step) { return a->height + (b->height - a->height) * step / length; };
        for (int s = 0; s < length; s++) {
            for (int w = 0; w < 2; w++) {
                int tx = alongX ? from + s : side + w;
                int tz = alongX ? side + w : from + s;
                Tile& t = g.At(tx, tz);
                t.type = TileType::Floor;
                t.room = -1;
                int16_t h0 = static_cast<int16_t>(heightAt(s)), h1 = static_cast<int16_t>(heightAt(s + 1));
                if (alongX) {
                    t.h = { h0, h1, h1, h0 };
                } else {
                    t.h = { h0, h0, h1, h1 };
                }
            }
        }
        auto spot = [&](GateKind kind, int room, int at) {
            gates.push_back(
                { static_cast<int>(li), kind, room, alongX, alongX ? at : side, alongX ? side : at });
        };
        if (link.gate != GateKind::None) {
            spot(link.gate, -1, from + length / 2);
        }
        // Doors sit one tile into the corridor so they never close on someone just inside a room
        spot(GateKind::Door, static_cast<int>(a - layout.rooms.data()), from + 1);
        spot(GateKind::Door, static_cast<int>(b - layout.rooms.data()), to - 1);
    }

    // Mesh
    MeshBuilder mb{ g.mesh, {} };
    auto walkable = [&](int tx, int tz) {
        return tx >= 0 && tz >= 0 && tx < kMapTiles && tz < kMapTiles && g.At(tx, tz).type != TileType::Void;
    };
    for (int tz = 0; tz < kMapTiles; tz++) {
        for (int tx = 0; tx < kMapTiles; tx++) {
            if (!walkable(tx, tz)) {
                continue;
            }
            const Tile& t = g.At(tx, tz);
            int x0 = TileWorld(tx), x1 = TileWorld(tx + 1), z0 = TileWorld(tz), z1 = TileWorld(tz + 1);
            Color c = ((tx + tz) & 1) ? pal.floorA : pal.floorB;
            RoomStyle style{ pal.floorA, pal.floorB, pal.floorA, pal.wallLow, pal.wallHigh, pal.wallLow, pal.wallHigh };
            if (t.room < 0) {
                c = pal.corridor;
            } else {
                const Room& room = layout.rooms[t.room];
                style = StyleFor(room, t.room, pal);
                c = ((tx + tz) & 1) ? style.floorA : style.floorB;
                if (room.kind == RoomKind::Boss) {
                    c = pal.bossFloor;
                } else if (style.carpetOn && (tx == CentreTile(room.gx) || tz == CentreTile(room.gz))) {
                    c = style.carpet; // a runner from doorway to doorway
                }
            }
            if (t.type == TileType::Ice) {
                c = pal.ice;
            } else if (t.type == TileType::Hazard) {
                c = pal.hazard;
            }
            if (t.room >= 0) {
                for (const Offer& offer : OffersFor(layout.rooms[t.room])) {
                    if (offer.tx == tx && offer.tz + 1 == tz) { // the mat in front of the counter
                        c = pal.pad;
                    }
                }
            }
            // Counter-clockwise from above, so the normal points up
            mb.Quad(mb.Vert(x0, t.h[0], z0, c), mb.Vert(x0, t.h[3], z1, c), mb.Vert(x1, t.h[2], z1, c),
                    mb.Vert(x1, t.h[1], z0, c), true, t.type);

            // Walls face back into this tile
            if (!walkable(tx, tz - 1)) { // north edge, faces +z
                mb.Wall(x0, t.h[0], z0, x1, t.h[1], z0, kWallHeight, style.wallLow, style.wallHigh);
            }
            if (!walkable(tx, tz + 1)) { // south edge, faces -z
                mb.Wall(x1, t.h[2], z1, x0, t.h[3], z1, kWallHeight, style.wallLow, style.wallHigh);
            }
            if (!walkable(tx - 1, tz)) { // west edge, faces +x
                mb.Wall(x0, t.h[3], z1, x0, t.h[0], z0, kWallHeight, style.wallLow, style.wallHigh);
            }
            if (!walkable(tx + 1, tz)) { // east edge, faces -x
                mb.Wall(x1, t.h[1], z0, x1, t.h[2], z1, kWallHeight, style.wallLow, style.wallHigh);
            }
        }
    }

    // An upright box standing on a tile, `inset` units in from the tile edges
    auto box = [&](int tx, int tz, int inset, int y, int h, Color low, Color high, Color top) {
        int bx0 = TileWorld(tx) + inset, bx1 = TileWorld(tx + 1) - inset;
        int bz0 = TileWorld(tz) + inset, bz1 = TileWorld(tz + 1) - inset;
        mb.Wall(bx1, y, bz0, bx0, y, bz0, h, low, high); // faces -z
        mb.Wall(bx0, y, bz1, bx1, y, bz1, h, low, high); // faces +z
        mb.Wall(bx0, y, bz0, bx0, y, bz1, h, low, high); // faces -x
        mb.Wall(bx1, y, bz1, bx1, y, bz0, h, low, high); // faces +x
        int yt = y + h;
        mb.Quad(mb.Vert(bx0, yt, bz0, top), mb.Vert(bx0, yt, bz1, top), mb.Vert(bx1, yt, bz1, top),
                mb.Vert(bx1, yt, bz0, top), true, TileType::Floor);
    };

    // Pillars in the corners of dressed rooms. They only ever stand on plain floor in a corner tile, which
    // is never a doorway, a pad, a keeper or an enemy spot.
    for (size_t i = 0; i < layout.rooms.size(); i++) {
        const Room& r = layout.rooms[i];
        RoomStyle style = StyleFor(r, static_cast<int>(i), pal);
        if (!style.pillars) {
            continue;
        }
        int cx = CentreTile(r.gx), cz = CentreTile(r.gz);
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sz = -1; sz <= 1; sz += 2) {
                if (style.backCornersOnly && sz < 0) {
                    continue;
                }
                int tx = cx + sx * r.halfW, tz = cz + sz * r.halfD;
                Tile& t = g.At(tx, tz);
                if (t.room != static_cast<int16_t>(i) || t.type != TileType::Floor) {
                    continue;
                }
                t.pillar = true;
                box(tx, tz, 40, t.h[0], kWallHeight - 40, style.pillarLow, style.pillarHigh, style.pillarHigh);
            }
        }
    }

    // Shop counters with their wares on top: one at every offer. The offer is used from the tile in front.
    for (size_t i = 0; i < layout.rooms.size(); i++) {
        const Room& r = layout.rooms[i];
        RoomStyle style = StyleFor(r, static_cast<int>(i), pal);
        for (const Offer& offer : OffersFor(r)) {
            Tile& t = g.At(offer.tx, offer.tz);
            if (t.room != static_cast<int16_t>(i) || t.type != TileType::Floor) {
                continue;
            }
            t.pillar = true;
            Color ware{ 220, 190, 60 };
            switch (offer.kind) {
                case OfferKind::Heal:
                    ware = { 210, 40, 50 };
                    break;
                case OfferKind::Bombs:
                    ware = { 60, 60, 70 };
                    break;
                case OfferKind::Pick:
                    ware = { 90, 210, 230 };
                    break;
                case OfferKind::Unlock:
                    ware = { 170, 100, 230 };
                    break;
                case OfferKind::FairyDeal:
                    ware = { 240, 140, 200 };
                    break;
                case OfferKind::SalesmanDeal:
                    ware = { 230, 170, 30 };
                    break;
                default:
                    break;
            }
            int counterH = 70;
            box(offer.tx, offer.tz, 24, t.h[0], counterH, style.pillarLow, style.pillarHigh, style.carpet);
            box(offer.tx, offer.tz, 62, t.h[0] + counterH, 44, ware, ware, ware);
        }
    }

    // The fountain in a fairy room: a stone basin of water in the middle
    for (size_t i = 0; i < layout.rooms.size(); i++) {
        const Room& r = layout.rooms[i];
        if (r.kind != RoomKind::Rest || r.camp) {
            continue;
        }
        int tx = CentreTile(r.gx), tz = CentreTile(r.gz);
        Tile& t = g.At(tx, tz);
        if (t.room != static_cast<int16_t>(i) || t.type != TileType::Floor) {
            continue;
        }
        t.pillar = true;
        box(tx, tz, 20, t.h[0], 60, { 190, 180, 205 }, { 235, 230, 245 }, { 70, 170, 235 });
    }

    // Gates and doors: a double sided wall across the corridor
    for (const auto& spot : gates) {
        int gate = static_cast<int>(g.mesh.gates.size());
        const Tile& t = g.At(spot.tx, spot.tz);
        int x0 = TileWorld(spot.tx), z0 = TileWorld(spot.tz), y = t.h[0];
        int x1 = spot.alongX ? x0 : x0 + 2 * kTileUnits;
        int z1 = spot.alongX ? z0 + 2 * kTileUnits : z0;
        g.mesh.gates.push_back({ spot.link, spot.kind, spot.room, (x0 + x1) / 2, y, (z0 + z1) / 2 });

        Color low = spot.kind == GateKind::Key ? pal.gate : spot.kind == GateKind::Door ? pal.door : pal.wallLow;
        Color high = spot.kind == GateKind::Secret
                         ? pal.wallHigh
                         : Color{ static_cast<uint8_t>(low.r / 2), static_cast<uint8_t>(low.g / 2),
                                  static_cast<uint8_t>(low.b / 2) };
        mb.Wall(x0, y, z0, x1, y, z1, kWallHeight, low, high, gate);
        mb.Wall(x1, y, z1, x0, y, z0, kWallHeight, low, high, gate);
        if (spot.kind == GateKind::Secret) {
            mb.Cracks(x0, y, z0, x1, z1, gate);
            mb.Cracks(x1, y, z1, x0, z0, gate);
        }
    }
    return g;
}

} // namespace Roguelite
