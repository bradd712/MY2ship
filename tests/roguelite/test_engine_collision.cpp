// Feeds generated dungeons to the game's own z_bgcheck.c and probes them the way actors do.
// Built by run_engine_test.sh against the object files of a normal 2S2H build.
#include "Collision.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

extern "C" {
#include "global.h"
// The settings store is not linked: every setting reads as its default
int32_t CVarGetInteger(const char* name, int32_t fallback) {
    return fallback;
}
void THA_Init(TwoHeadArena* tha, void* start, size_t size);
void Fault_AddHungupAndCrash(const char* file, s32 line) {
    std::printf("engine fault %s:%d\n", file, line);
    std::exit(2);
}
}

using namespace Roguelite;

static PlayState play;
static char heap[16 * 1024 * 1024];
static int failures = 0;
static long probes = 0;

#define EXPECT(cond, ...)                         \
    do {                                          \
        probes++;                                 \
        if (!(cond) && failures++ < 20) {         \
            std::printf("FAIL " __VA_ARGS__);     \
            std::printf("\n");                    \
        }                                         \
    } while (0)

static bool LineBlocked(Vec3f a, Vec3f b) {
    Vec3f hit;
    CollisionPoly* poly = nullptr;
    s32 bgId;
    return BgCheck_EntityLineTest1(&play.colCtx, &a, &b, &hit, &poly, true, false, false, true, &bgId);
}

static Vec3f Centre(const Dungeon& d, int tx, int tz, float up) {
    const Tile& t = d.geometry.At(tx, tz);
    float y = (t.h[0] + t.h[1] + t.h[2] + t.h[3]) / 4.0f;
    return { TileWorld(tx) + kTileUnits / 2.0f, y + up, TileWorld(tz) + kTileUnits / 2.0f };
}

// Is this tile edge crossed by a gate triangle of the given gate?
static int GateOnEdge(const Dungeon& d, int tx, int tz, bool east) {
    for (const auto& tri : d.geometry.mesh.triangles) {
        if (tri.gate < 0 || !tri.solid || d.geometry.mesh.gates[tri.gate].kind == GateKind::Door) {
            continue;
        }
        const Vertex &a = d.geometry.mesh.vertices[tri.v[0]], &b = d.geometry.mesh.vertices[tri.v[1]];
        if (east && a.x == b.x && a.x == TileWorld(tx + 1) && std::min(a.z, b.z) <= TileWorld(tz) &&
            std::max(a.z, b.z) >= TileWorld(tz + 1)) {
            return tri.gate;
        }
        if (!east && a.z == b.z && a.z == TileWorld(tz + 1) && std::min(a.x, b.x) <= TileWorld(tx) &&
            std::max(a.x, b.x) >= TileWorld(tx + 1)) {
            return tri.gate;
        }
    }
    return -1;
}

static void Probe(Region region, uint32_t seed) {
    Dungeon d = Generate(seed, region);
    CollisionData col;
    col.Build(d);
    play = PlayState{};
    play.sceneId = SCENE_KAKUSIANA; // the host scene decides the engine's memory budget
    THA_Init(&play.state.tha, heap, sizeof(heap));
    BgCheck_Allocate(&play.colCtx, &play, &col.header);

    const auto& gates = d.geometry.mesh.gates;
    auto doors = [&](bool open) {
        for (size_t g = 0; g < gates.size(); g++) {
            if (gates[g].kind == GateKind::Door) {
                col.SetGate(static_cast<int>(g), open);
            }
        }
    };
    doors(true); // as the game does once the room has loaded

    auto walkable = [&](int x, int z) {
        return x >= 0 && z >= 0 && x < kMapTiles && z < kMapTiles && d.geometry.At(x, z).type != TileType::Void && !d.geometry.At(x, z).pillar;
    };
    for (int tz = 0; tz < kMapTiles; tz++) {
        for (int tx = 0; tx < kMapTiles; tx++) {
            if (!walkable(tx, tz)) {
                continue;
            }
            // Floor is where the generator says it is
            Vec3f above = Centre(d, tx, tz, 80.0f);
            above.x += 13.0f, above.z -= 7.0f;
            const Tile& t = d.geometry.At(tx, tz);
            float fx = (above.x - TileWorld(tx)) / kTileUnits, fz = (above.z - TileWorld(tz)) / kTileUnits;
            float expect = (t.h[0] * (1 - fx) + t.h[1] * fx) * (1 - fz) + (t.h[3] * (1 - fx) + t.h[2] * fx) * fz;
            CollisionPoly* poly = nullptr;
            float y = BgCheck_EntityRaycastFloor1(&play.colCtx, &poly, &above);
            EXPECT(poly != nullptr && std::fabs(y - expect) < 3.0f, "seed %u floor %d,%d got %f want %f", seed, tx, tz,
                   y, expect);
            if (poly != nullptr) {
                FloorType type = SurfaceType_GetFloorType(&play.colCtx, poly, BGCHECK_SCENE);
                EXPECT((type == FLOOR_TYPE_5) == (t.type == TileType::Ice), "seed %u ice flag %d,%d", seed, tx, tz);
            }
            // Walls exist exactly where the floor ends
            const int step[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int s = 0; s < 4; s++) {
                int nx = tx + step[s][0], nz = tz + step[s][1];
                Vec3f from = Centre(d, tx, tz, 40.0f);
                Vec3f to = { from.x + step[s][0] * kTileUnits, from.y, from.z + step[s][1] * kTileUnits };
                if (!walkable(nx, nz)) {
                    EXPECT(LineBlocked(from, to), "seed %u missing wall %d,%d dir %d", seed, tx, tz, s);
                } else if (s == 0 || s == 2) {
                    to = Centre(d, nx, nz, 70.0f);
                    from = Centre(d, tx, tz, 70.0f);
                    int gate = GateOnEdge(d, tx, tz, s == 0);
                    EXPECT(LineBlocked(from, to) == (gate >= 0), "seed %u edge %d,%d dir %d gate %d", seed, tx, tz, s,
                           gate);
                    EXPECT(LineBlocked(to, from) == (gate >= 0), "seed %u reverse edge %d,%d", seed, tx, tz);
                }
            }
        }
    }

    // A walking body cannot pass a closed gate, and can once it opens
    for (size_t g = 0; g < gates.size(); g++) {
        if (gates[g].kind == GateKind::Door) {
            continue;
        }
        for (int pass = 0; pass < 2; pass++) {
            for (int tz = 0; tz < kMapTiles - 1; tz++) {
                for (int tx = 0; tx < kMapTiles - 1; tx++) {
                    for (int east = 0; east < 2; east++) {
                        int nx = tx + east, nz = tz + !east;
                        if (!walkable(tx, tz) || !walkable(nx, nz) ||
                            GateOnEdge(d, tx, tz, east) != static_cast<int>(g)) {
                            continue;
                        }
                        Vec3f prev = Centre(d, tx, tz, 0), next = Centre(d, nx, nz, 0), result;
                        float gy = d.geometry.At(nx, nz).h[0];
                        prev.y = next.y = gy;
                        Vec3f mid = prev;
                        mid.x += east ? kTileUnits / 2.0f - 10 : 0;
                        mid.z += east ? 0 : kTileUnits / 2.0f - 10;
                        Vec3f past = mid;
                        past.x += east ? 20 : 0;
                        past.z += east ? 0 : 20;
                        CollisionPoly* poly = nullptr;
                        bool hit = BgCheck_EntitySphVsWall1(&play.colCtx, &result, &past, &mid, 18.0f, &poly, 26.0f);
                        EXPECT(hit == (pass == 0), "seed %u gate %zu body pass %d", seed, g, pass);
                        if (pass == 1) {
                            Vec3f a = Centre(d, tx, tz, 70), b = Centre(d, nx, nz, 70);
                            EXPECT(!LineBlocked(a, b), "seed %u gate %zu still blocks", seed, g);
                        }
                    }
                }
            }
            if (pass == 0) {
                col.SetGate(static_cast<int>(g), true);
            }
        }
    }

    // Combat doors: lowered at load, raised for a fight, lowered again, twice over
    for (int cycle = 0; cycle < 4; cycle++) {
        bool raised = cycle % 2 == 1;
        doors(!raised);
        for (size_t g = 0; g < gates.size(); g++) {
            if (gates[g].kind != GateKind::Door) {
                continue;
            }
            const Gate& gate = gates[g];
            bool alongX = d.layout.rooms[d.layout.links[gate.link].a].gz ==
                          d.layout.rooms[d.layout.links[gate.link].b].gz;
            for (int lane = -1; lane <= 1; lane += 2) { // both tiles of the corridor
                Vec3f a = { (float)gate.x, gate.y + 70.0f, (float)gate.z }, b = a;
                (alongX ? a.z : a.x) += lane * 100.0f;
                (alongX ? b.z : b.x) += lane * 100.0f;
                (alongX ? a.x : a.z) -= 40.0f;
                (alongX ? b.x : b.z) += 40.0f;
                EXPECT(LineBlocked(a, b) == raised && LineBlocked(b, a) == raised, "seed %u door %zu cycle %d", seed,
                       g, cycle);
            }
        }
    }
}

int main(int argc, char** argv) {
    int seeds = argc > 1 ? std::atoi(argv[1]) : 200;
    for (int s = 1; s <= seeds; s++) {
        Probe(Region::Woodfall, s);
        Probe(Region::Snowhead, s);
    }
    std::printf("%d seeds x 2 regions, %ld engine collision probes, %d failures\n", seeds, probes, failures);
    return failures != 0;
}
