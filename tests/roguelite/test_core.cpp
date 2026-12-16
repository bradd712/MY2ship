#include "Dungeon.h"
#include "Progression.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

using namespace Roguelite;

static int failures = 0;
#define CHECK(x)                                                    \
    do {                                                            \
        if (!(x)) {                                                 \
            if (failures++ < 20)                                    \
                std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
        }                                                           \
    } while (0)

int main(int argc, char** argv) {
    int seeds = argc > 1 ? std::atoi(argv[1]) : 5000;
    size_t maxV = 0, maxT = 0;
    std::set<size_t> roomCounts;
    for (Region region : { Region::Woodfall, Region::Snowhead }) {
        for (int s = 0; s < seeds; s++) {
            Dungeon d = Generate(s, region);
            std::string why = Validate(d);
            if (!why.empty()) {
                std::printf("seed %d region %d: %s\n", s, (int)region, why.c_str());
                failures++;
                continue;
            }
            roomCounts.insert(d.layout.rooms.size());
            const Mesh& m = d.geometry.mesh;
            maxV = std::max(maxV, m.vertices.size());
            maxT = std::max(maxT, m.triangles.size());
            for (const auto& t : m.triangles) {
                const Vertex &a = m.vertices[t.v[0]], &b = m.vertices[t.v[1]], &c = m.vertices[t.v[2]];
                double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z, vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
                double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
                CHECK(nx * nx + ny * ny + nz * nz > 0);          // no degenerate triangles
                CHECK(t.floor ? ny > 0 : ny == 0);               // floors face up, walls are vertical
                CHECK(std::abs(a.x) < 32000 && std::abs(a.y) < 32000);
            }
            for (size_t i = 0; i < d.layout.rooms.size(); i++) {
                RoomKind k = d.layout.rooms[i].kind;
                for (int day = 0; day < 3; day++) {
                    RoomContent c = GenerateRoomContent(d, (int)i, day);
                    if (k == RoomKind::Combat || k == RoomKind::Key || k == RoomKind::Boss)
                        CHECK(!c.enemies.empty());
                    CHECK(c.enemies.size() <= 7);
                }
            }
            if (s < 200) { // determinism
                Dungeon e = Generate(s, region);
                CHECK(e.geometry.mesh.vertices.size() == m.vertices.size());
                CHECK(e.geometry.mesh.triangles.size() == m.triangles.size());
                for (size_t i = 0; i < m.vertices.size(); i++)
                    CHECK(e.geometry.mesh.vertices[i].x == m.vertices[i].x &&
                          e.geometry.mesh.vertices[i].y == m.vertices[i].y);
                CHECK(e.content[e.layout.boss].enemies.size() == d.content[d.layout.boss].enemies.size());
            }
        }
    }

    // Progression
    Meta meta;
    CHECK(!meta.Buy(Unlock::DekuMask));
    meta.timeShards = 100;
    CHECK(!meta.CanBuy(Unlock::Heart2)); // needs Heart1
    CHECK(meta.Buy(Unlock::DekuMask) && meta.timeShards == 85);
    CHECK(!meta.Buy(Unlock::DekuMask));
    Meta loaded;
    CHECK(loaded.FromJson(meta.ToJson()));
    CHECK(loaded.Has(Unlock::DekuMask) && !loaded.Has(Unlock::GoronMask) && loaded.timeShards == 85);
    CHECK(!loaded.FromJson("garbage") && loaded.timeShards == 85);
    CHECK(!loaded.FromJson("{\"version\":1,\"timeShards\":\"x\",\"unlocks\":[]}"));
    RunUpgrades run;
    Rng rng(7);
    Upgrade u;
    int rolls = 0;
    while (run.Roll(rng, u))
        rolls++;
    CHECK(rolls == 3 + 1 + 4 + 6 + 1 + 1 + 1 + 1);
    RunUpgrades none, skin, cursed;
    skin.stacks[(int)Upgrade::StoneSkin] = 1;
    cursed.stacks[(int)Upgrade::CursedHeart] = 1;
    CHECK(none.AdjustDamageTaken(-16) == -16);
    CHECK(skin.AdjustDamageTaken(-16) == -8 && skin.AdjustDamageTaken(-1) == -1);
    CHECK(cursed.AdjustDamageTaken(-16) == -24);
    CHECK(skin.AdjustDamageTaken(0) == 0 && cursed.AdjustDamageTaken(8) == 8); // healing untouched
    CHECK(DayForSeconds(0) == 0 && DayForSeconds(100000) == 2);

    std::printf("%d seeds x 2 regions: max %zu vertices, %zu triangles, %zu distinct room counts, %d failures\n",
                seeds, maxV, maxT, roomCounts.size(), failures);
    return failures != 0;
}
