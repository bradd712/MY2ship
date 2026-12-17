#include "Dungeon.h"
#include <cstdlib>
#include <utility>

namespace Roguelite {
namespace {

// Tile flood fill from the entrance. `blocked` lists tile edges closed by gates.
std::vector<bool> Flood(const Dungeon& d, const std::vector<std::pair<int, int>>& blocked) {
    std::vector<bool> seen(kMapTiles * kMapTiles, false);
    const Room& start = d.layout.rooms[0];
    std::vector<int> queue = { CentreTile(start.gz) * kMapTiles + CentreTile(start.gx) };
    seen[queue[0]] = true;
    for (size_t head = 0; head < queue.size(); head++) {
        int at = queue[head];
        int tx = at % kMapTiles, tz = at / kMapTiles;
        const int next[4] = { tx > 0 ? at - 1 : -1, tx < kMapTiles - 1 ? at + 1 : -1, tz > 0 ? at - kMapTiles : -1,
                              tz < kMapTiles - 1 ? at + kMapTiles : -1 };
        for (int n : next) {
            if (n < 0 || seen[n] || d.geometry.tiles[n].type == TileType::Void) {
                continue;
            }
            bool closed = false;
            for (const auto& edge : blocked) {
                closed |= (edge.first == at && edge.second == n) || (edge.first == n && edge.second == at);
            }
            if (!closed) {
                seen[n] = true;
                queue.push_back(n);
            }
        }
    }
    return seen;
}

// Tile edges a gate wall lies on, derived from the built mesh
std::vector<std::pair<int, int>> GateEdges(const Dungeon& d, int gate) {
    std::vector<std::pair<int, int>> edges;
    const Mesh& m = d.geometry.mesh;
    const int origin = TileWorld(0);
    for (const auto& tri : m.triangles) {
        if (tri.gate != gate || !tri.solid) {
            continue;
        }
        const Vertex &a = m.vertices[tri.v[0]], &b = m.vertices[tri.v[1]];
        if (a.x == b.x && a.z != b.z) {
            int tx = (a.x - origin) / kTileUnits;
            for (int z = std::min(a.z, b.z); z < std::max(a.z, b.z); z += kTileUnits) {
                int tz = (z - origin) / kTileUnits;
                edges.push_back({ tz * kMapTiles + tx - 1, tz * kMapTiles + tx });
            }
        } else if (a.z == b.z && a.x != b.x) {
            int tz = (a.z - origin) / kTileUnits;
            for (int x = std::min(a.x, b.x); x < std::max(a.x, b.x); x += kTileUnits) {
                int tx = (x - origin) / kTileUnits;
                edges.push_back({ (tz - 1) * kMapTiles + tx, tz * kMapTiles + tx });
            }
        }
    }
    return edges;
}

bool Reached(const Dungeon& d, const std::vector<bool>& seen, int room) {
    const Room& r = d.layout.rooms[room];
    return seen[CentreTile(r.gz) * kMapTiles + CentreTile(r.gx)];
}

} // namespace

std::string Validate(const Dungeon& d) {
    const Layout& l = d.layout;
    if (l.rooms.size() < 5) {
        return "layout failed";
    }
    if (d.geometry.mesh.vertices.size() > 0x1FFF) {
        return "too many vertices for collision indices";
    }
    if (d.geometry.mesh.triangles.size() > 6000) {
        return "too many polygons";
    }

    std::vector<std::pair<int, int>> keyEdges, secretEdges;
    for (size_t g = 0; g < d.geometry.mesh.gates.size(); g++) {
        GateKind kind = d.geometry.mesh.gates[g].kind;
        if (kind == GateKind::Door) {
            continue; // only raised during a fight, lowered again when it ends
        }
        auto edges = GateEdges(d, static_cast<int>(g));
        auto& into = kind == GateKind::Key ? keyEdges : secretEdges;
        into.insert(into.end(), edges.begin(), edges.end());
    }
    std::vector<std::pair<int, int>> all = keyEdges;
    all.insert(all.end(), secretEdges.begin(), secretEdges.end());

    // Before the key: everything but the boss and the secret vault
    std::vector<bool> before = Flood(d, all);
    for (size_t i = 0; i < l.rooms.size(); i++) {
        bool locked = l.rooms[i].kind == RoomKind::Boss || l.rooms[i].kind == RoomKind::Secret;
        if (Reached(d, before, static_cast<int>(i)) == locked) {
            return locked ? "gated room reachable early" : "room unreachable before key";
        }
    }
    if (!Reached(d, Flood(d, secretEdges), l.boss)) {
        return "boss unreachable with key";
    }
    // Slopes must stay walkable
    for (const auto& t : d.geometry.tiles) {
        if (t.type == TileType::Void) {
            continue;
        }
        for (int i = 0; i < 4; i++) {
            if (std::abs(t.h[i] - t.h[(i + 1) % 4]) > kTileUnits / 2) {
                return "slope too steep";
            }
        }
    }
    return "";
}

Dungeon Generate(uint32_t seed, Region region, bool camp) {
    Dungeon d;
    for (uint32_t attempt = 0; attempt < 32; attempt++) {
        uint32_t derived = seed + attempt * 0x9E3779B9u;
        d.seed = derived;
        d.region = region;
        d.layout = GenerateLayout(derived, region);
        if (d.layout.rooms.empty()) {
            continue;
        }
        d.layout.rooms[0].camp = camp;
        d.geometry = GenerateGeometry(d.layout, derived, region);
        if (Validate(d).empty()) {
            break;
        }
    }
    d.content.clear();
    for (size_t i = 0; i < d.layout.rooms.size(); i++) {
        d.content.push_back(GenerateRoomContent(d, static_cast<int>(i), 0));
    }
    return d;
}

} // namespace Roguelite
