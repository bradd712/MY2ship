#include "Textures.h"
#include "Dungeon.h"
#include "Progression.h"
#include "Chest.h"
#include "MaskPerks.h"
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
            int shops = 0;
            size_t doorCount = 0;
            for (const auto& gate : m.gates)
                doorCount += gate.kind == GateKind::Door;
            CHECK(doorCount == 2 * d.layout.links.size()); // every doorway can lock
            for (size_t i = 0; i < d.layout.rooms.size(); i++) {
                shops += d.layout.rooms[i].kind == RoomKind::Shop;
                for (const Offer& o : OffersFor(d.layout.rooms[i])) {
                    const Tile& tile = d.geometry.At(o.tx, o.tz);
                    CHECK(tile.room == (int)i && tile.type == TileType::Floor);
                }
                RoomKind k = d.layout.rooms[i].kind;
                for (int day = 0; day < 3; day++) {
                    RoomContent c = GenerateRoomContent(d, (int)i, day);
                    if (k == RoomKind::Combat || k == RoomKind::Key || k == RoomKind::Boss)
                        CHECK(!c.enemies.empty());
                    CHECK(c.enemies.size() <= 9);
                }
            }
            CHECK(shops == 1);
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
    while (run.Pick(rng, Masks{}, u)) { // no masks: nothing mask linked or deal only
        CHECK(Info(u).form == Form::Human && !Info(u).dealOnly);
        run.Add(u);
        rolls++;
    }
    CHECK(rolls == 3 + 1 + 4 + 6 + 1 + 1 + 1 + 1 + 1 + 2 + 2 + 1 + 1 + 1 + 1);
    while (run.Pick(rng, Masks{ true, true, true }, u)) {
        CHECK(!Info(u).dealOnly);
        run.Add(u);
        rolls++;
    }
    CHECK(rolls == 27 + 3);
    CHECK(run.DamageBonus(Form::Goron) == run.DamageBonus(Form::Zora) + 3);
    CHECK(run.OnKill(Form::Deku).magic > 0 && run.OnKill(Form::Human).magic == 0);
    CHECK(run.OnKill(Form::Zora).heal == 12 && /* 8 + Chain Reaction */ run.OnKill(Form::Human).explode);
    RunUpgrades none, skin, cursed;
    skin.stacks[(int)Upgrade::StoneSkin] = 1;
    cursed.stacks[(int)Upgrade::CursedHeart] = 1;
    CHECK(none.AdjustDamageTaken(-16) == -16);
    CHECK(skin.AdjustDamageTaken(-16) == -8 && skin.AdjustDamageTaken(-1) == -1);
    CHECK(cursed.AdjustDamageTaken(-16) == -24);
    CHECK(skin.AdjustDamageTaken(0) == 0 && cursed.AdjustDamageTaken(8) == 8); // healing untouched
    CHECK(DayForSeconds(0) == 0 && DayForSeconds(100000) == 2);

    // Standalone runs: floors, camp pads and what they sell
    CHECK(FloorRegion(0) == Region::Woodfall && FloorRegion(kFloorsPerRun - 1) == Region::Snowhead);
    CHECK(Escalation(0, 0) == 0 && Escalation(3, 0) == 1 && Escalation(3, 2) == 2);
    for (uint32_t s = 1; s <= 500; s++) {
        for (int floor = 0; floor < kFloorsPerRun; floor++) {
            Dungeon d = Generate(FloorSeed(s, floor), FloorRegion(floor), floor == 0);
            CHECK(Validate(d).empty());
            auto pads = OffersFor(d.layout.rooms[0]);
            CHECK(pads.size() == (floor == 0 ? 3u : 0u));
            for (const auto& p : pads) {
                CHECK(d.geometry.At(p.tx, p.tz).room == 0);
                CHECK(d.geometry.At(p.tx, p.tz).type == TileType::Floor);
            }
        }
    }
    CHECK(BossForFloor(0) == RealBoss::None && BossForFloor(1) == RealBoss::Odolwa);
    CHECK(BossForFloor(2) == RealBoss::None && BossForFloor(3) == RealBoss::Goht);
    for (int r = 0; r < 2; r++) {
        for (int t = 0; t < static_cast<int>(Surface::Count); t++) {
            Texture tex = MakeTexture(static_cast<Surface>(t), static_cast<Region>(r));
            CHECK(tex == MakeTexture(static_cast<Surface>(t), static_cast<Region>(r)));
        }
    }
    CHECK(KeeperFor(OfferKind::Item, Upgrade::RazorEdge) == Keeper::Smiths);
    CHECK(KeeperFor(OfferKind::Item, Upgrade::BombBag) == Keeper::BombShopkeeper);
    CHECK(KeeperFor(OfferKind::Unlock, Upgrade::Bow) == Keeper::GreatFairy);
    Meta shop;
    auto stock = CampStock(shop, 3);
    CHECK(stock.size() == 3 && stock[0] == Unlock::Heart1);
    for (Unlock item : stock) {
        CHECK(item != Unlock::Heart2);
    }
    for (bool& owned : shop.unlocked) {
        owned = true;
    }
    CHECK(CampStock(shop, 3).empty());

    // Rarity weights, distinct choices, luck protection, synergies
    {
        RunUpgrades fresh;
        Masks all{ true, true, true };
        int counts[4] = {}, n = 40000;
        Rng rng(1234);
        for (int i = 0; i < n; i++) {
            Upgrade u;
            CHECK(fresh.Pick(rng, all, u));
            counts[static_cast<int>(Info(u).rarity)]++;
        }
        CHECK(counts[0] > n * 45 / 100 && counts[0] < n * 55 / 100);
        CHECK(counts[1] > n * 26 / 100 && counts[1] < n * 34 / 100);
        CHECK(counts[2] > n * 12 / 100 && counts[2] < n * 18 / 100);
        CHECK(counts[3] > n * 3 / 100 && counts[3] < n * 7 / 100);
        std::printf("rarity: %d %d %d %d of %d\n", counts[0], counts[1], counts[2], counts[3], n);
        for (int i = 0; i < 2000; i++) {
            RunUpgrades run;
            Rng r(i);
            auto three = run.PickMany(r, Masks{}, 3);
            CHECK(three.size() == 3);
            CHECK(three[0] != three[1] && three[1] != three[2] && three[0] != three[2]);
            for (Upgrade u : three) {
                CHECK(run.CanTake(u) && !Info(u).dealOnly && Info(u).form == Form::Human);
            }
        }
        // Luck protection: after two poor sets the odds of a rare or better set go up
        int rich = 0, richProtected = 0;
        for (int i = 0; i < 20000; i++) {
            RunUpgrades a, b;
            b.poorStreak = 2;
            Rng ra(i), rb(i);
            a.PickMany(ra, Masks{}, 3);
            b.PickMany(rb, Masks{}, 3);
            rich += a.poorStreak == 0;
            richProtected += b.poorStreak == 0;
        }
        CHECK(richProtected > rich);
        std::printf("luck protection: good sets %d -> %d of 20000\n", rich, richProtected);
        // Nothing left to offer: an empty set, not a crash
        RunUpgrades spent;
        for (int i = 0; i < static_cast<int>(Upgrade::Count); i++) {
            spent.stacks[i] = 99;
        }
        Rng e(1);
        CHECK(spent.PickMany(e, all, 3).empty());
        // Synergies
        RunUpgrades syn;
        CHECK(!syn.SynergyActive(0));
        syn.Add(Upgrade::RazorEdge);
        int before = syn.DamageBonus(Form::Human);
        syn.Add(Upgrade::BunnyFavor);
        CHECK(syn.SynergyActive(0) && syn.DamageBonus(Form::Human) == before + 2);
        // damage is never reduced to nothing, whatever is stacked
        RunUpgrades tank;
        tank.stacks[static_cast<int>(Upgrade::StoneSkin)] = 1;
        tank.stacks[static_cast<int>(Upgrade::HerosGuard)] = 2;
        tank.stacks[static_cast<int>(Upgrade::HeartContainer)] = 4;
        for (int h = 1; h < 200; h++) {
            CHECK(tank.AdjustDamageTaken(-h) <= -1);
        }
    }

    // Treasure rooms have no monsters and three pads; elite chests always appear
    for (int sd = 0; sd < 300; sd++) {
        Dungeon d = Generate(sd, Region::Woodfall);
        for (size_t i = 0; i < d.layout.rooms.size(); i++) {
            if (d.layout.rooms[i].kind == RoomKind::Treasure) {
                CHECK(d.content[i].enemies.empty() && d.content[i].offers.size() == 3);
                CHECK(d.content[i].reward == Reward::Upgrade);
            }
        }
        CHECK(RollChest(sd, 3, ChestState{}, true).spawn);
    }

    // Counters: every offer is used from the floor tile in front of it, and shops and fountains are compact
    for (int sd = 0; sd < 300; sd++) {
        Dungeon d = Generate(sd, Region::Snowhead);
        for (size_t i = 0; i < d.layout.rooms.size(); i++) {
            const Room& r = d.layout.rooms[i];
            if (r.kind == RoomKind::Shop || r.kind == RoomKind::Deal || r.kind == RoomKind::Rest) {
                CHECK(r.halfW == 2 && r.halfD == 2);
            }
            for (const Offer& o : d.content[i].offers) {
                const Tile& front = d.geometry.At(o.tx, o.tz + 1);
                CHECK(front.room == static_cast<int16_t>(i) && front.type == TileType::Floor && !front.pillar);
                CHECK(d.geometry.At(o.tx, o.tz).pillar);
            }
            if (r.kind == RoomKind::Rest && !r.camp) {
                CHECK(d.geometry.At(CentreTile(r.gx), CentreTile(r.gz)).pillar); // the basin
            }
        }
    }

    // Mask perks and a chest pool without rupees
    {
        int withPerk = 0;
        for (int m = 0; m < kChestMasks; m++) {
            withPerk += PerkForMask(m).description[0] != 0;
        }
        CHECK(withPerk == 10);
        CHECK(PerkForMask(1).rupeesPerKill == 3 && DiscountedPrice(40, PerkForMask(2)) == 30);
        CHECK(PerkForMask(-1).description[0] == 0 && PerkForMask(99).description[0] == 0);
        ChestState none;
        int bonusHits = 0;
        for (int room = 0; room < 20000; room++) {
            bonusHits += RollChest(5, room, none, false, 15).spawn;
        }
        CHECK(bonusHits > 20000 * 37 / 100 && bonusHits < 20000 * 43 / 100); // 25% + 15%
    }

    // Chests: roughly 25% of rooms, deterministic, never hand out unusable or duplicate items
    {
        int spawned = 0, total = 20000, masks = 0;
        ChestState none;
        for (int room = 0; room < total; room++) {
            ChestRoll a = RollChest(77, room, none), b = RollChest(77, room, none);
            CHECK(a.spawn == b.spawn && a.loot == b.loot && a.mask == b.mask);
            if (!a.spawn) {
                continue;
            }
            spawned++;
            CHECK(a.loot != ChestLoot::Bombs && a.loot != ChestLoot::Arrows && a.loot != ChestLoot::Hookshot);
            if (a.loot == ChestLoot::Mask) {
                masks++;
                CHECK(a.mask >= 0 && a.mask < kChestMasks);
            }
            ChestState full;
            full.hasBombBag = full.hasBow = full.hasHookshot = true;
            full.ownedMasks = (1u << kChestMasks) - 1;
            ChestRoll f = RollChest(77, room, full);
            CHECK(f.loot != ChestLoot::Mask && f.loot != ChestLoot::Bow);
            ChestState some;
            some.ownedMasks = 0x1;
            ChestRoll m = RollChest(77, room, some);
            CHECK(!(m.loot == ChestLoot::Mask && m.mask == 0));
        }
        CHECK(spawned > total * 22 / 100 && spawned < total * 28 / 100);
        CHECK(masks > 0);
        std::printf("chests: %d of %d rooms (%d masks)\n", spawned, total, masks);
    }

    std::printf("%d seeds x 2 regions: max %zu vertices, %zu triangles, %zu distinct room counts, %d failures\n",
                seeds, maxV, maxT, roomCounts.size(), failures);
    return failures != 0;
}
