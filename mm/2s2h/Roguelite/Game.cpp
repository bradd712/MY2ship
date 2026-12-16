// Glue between the engine and the engine independent core.
#include "Roguelite.h"
#include "Session.h"
#include "Collision.h"

#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/BenGui/Notification.h"
#include "2s2h/ShipInit.hpp"
#include <libultraship/libultraship.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>

extern "C" {
#include "global.h"
#include "functions.h"
#include "variables.h"
#include "overlays/actors/ovl_En_Firefly/z_en_firefly.h"
#include "overlays/actors/ovl_En_Ik/z_en_ik.h"
#include "overlays/actors/ovl_En_Slime/z_en_slime.h"
}

namespace Roguelite {
namespace {

constexpr s16 kHostScene = SCENE_KAKUSIANA;
constexpr int kRoomTilesPerLoad = 10; // triangles per vertex load (30 of 32 slots)

Session session;
Meta meta;
bool metaLoaded = false;

std::unique_ptr<Save> snapshot; // the player's save as it was before the expedition
CollisionData collision;

// Render data. Must stay put while the scene is loaded.
std::vector<Vtx> roomVtx;
std::vector<std::vector<Gfx>> roomDls;
std::vector<RoomShapeDListsEntry> roomEntries;
RoomShapeNormal roomShape;
ActorEntry entranceEntry;

struct Requests {
    std::optional<std::pair<Region, uint32_t>> start;
    std::optional<Unlock> buy;
    bool abandon = false;
    bool forceClear = false;
} requests;

int hazardTimer = 0;
int victoryTimer = 0;

void Notify(const std::string& message) {
    Notification::Emit({ .message = message, .remainingTime = 6.0f });
}

// ---- persistence -------------------------------------------------------------------------------

std::string MetaPath() {
    return Ship::Context::GetPathRelativeToAppDirectory("roguelite.json");
}

void LoadMeta() {
    if (metaLoaded) {
        return;
    }
    metaLoaded = true;
    std::ifstream in(MetaPath());
    if (!in) {
        return;
    }
    std::stringstream text;
    text << in.rdbuf();
    if (!meta.FromJson(text.str())) {
        // Keep the unreadable file for recovery instead of overwriting it
        std::error_code ec;
        std::filesystem::rename(MetaPath(), MetaPath() + ".bad", ec);
        Notify("Roguelite save was unreadable; kept as roguelite.json.bad");
    }
}

void SaveMeta() {
    std::string tmp = MetaPath() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        out << meta.ToJson();
        if (!out) {
            Notify("Could not write roguelite.json");
            return;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, MetaPath(), ec);
}

// ---- rendering ---------------------------------------------------------------------------------

void BuildRoomModel() {
    const Mesh& mesh = session.dungeon.geometry.mesh;
    size_t gates = mesh.gateLinks.size();
    roomVtx.clear();
    roomVtx.reserve(mesh.triangles.size() * 3);
    roomDls.assign(gates + 1, {});
    roomEntries.assign(gates + 1, {});

    for (size_t part = 0; part <= gates; part++) {
        int gate = static_cast<int>(part) - 1; // part 0 is the static geometry
        std::vector<const Triangle*> tris;
        for (const auto& t : mesh.triangles) {
            if (t.gate == gate) {
                tris.push_back(&t);
            }
        }
        std::vector<Gfx>& dl = roomDls[part];
        dl.resize(tris.size() * 2 + 32);
        Gfx* p = dl.data();

        gDPPipeSync(p++);
        gDPSetCycleType(p++, G_CYC_2CYCLE);
        gDPSetRenderMode(p++, G_RM_FOG_SHADE_A, G_RM_AA_ZB_OPA_SURF2);
        gDPSetCombineMode(p++, G_CC_SHADE, G_CC_PASS2);
        gSPTexture(p++, 0, 0, 0, G_TX_RENDERTILE, G_OFF);
        gSPClearGeometryMode(p++, G_LIGHTING | G_TEXTURE_GEN | G_CULL_FRONT);
        gSPSetGeometryMode(p++, G_ZBUFFER | G_SHADE | G_CULL_BACK | G_FOG | G_SHADING_SMOOTH);

        for (size_t first = 0; first < tris.size(); first += kRoomTilesPerLoad) {
            size_t count = std::min<size_t>(kRoomTilesPerLoad, tris.size() - first);
            size_t base = roomVtx.size();
            for (size_t i = 0; i < count; i++) {
                for (int corner : tris[first + i]->v) {
                    const Vertex& src = mesh.vertices[corner];
                    Vtx v{};
                    v.v.ob[0] = src.x;
                    v.v.ob[1] = src.y;
                    v.v.ob[2] = src.z;
                    v.v.cn[0] = src.r;
                    v.v.cn[1] = src.g;
                    v.v.cn[2] = src.b;
                    v.v.cn[3] = 255;
                    roomVtx.push_back(v);
                }
            }
            gSPVertex(p++, (uintptr_t)&roomVtx[base], count * 3, 0);
            for (size_t i = 0; i < count; i++) {
                gSP1Triangle(p++, i * 3, i * 3 + 1, i * 3 + 2, 0);
            }
        }
        gDPPipeSync(p++);
        gSPEndDisplayList(p++);
        roomEntries[part] = { dl.data(), nullptr };
    }

    roomShape.base.type = ROOM_SHAPE_TYPE_NORMAL;
    roomShape.numEntries = static_cast<u8>(roomEntries.size());
    roomShape.entries = roomEntries.data();
    roomShape.entriesEnd = roomEntries.data() + roomEntries.size();
}

void HideGate(size_t gate) {
    roomEntries[gate + 1].opa = nullptr;
}

void OpenGates(PlayState* play, GateKind kind) {
    const Mesh& mesh = session.dungeon.geometry.mesh;
    for (size_t g = 0; g < mesh.gateLinks.size(); g++) {
        if (session.gatesOpen[g] || session.dungeon.layout.links[mesh.gateLinks[g]].gate != kind) {
            continue;
        }
        session.gatesOpen[g] = true;
        collision.OpenGate(static_cast<int>(g));
        HideGate(g);
        Audio_PlaySfx(NA_SE_SY_CORRECT_CHIME);
        Notify(kind == GateKind::Key ? "The boss gate is open!" : "Every room cleared: a secret vault opened!");
    }
}

// ---- run lifecycle -----------------------------------------------------------------------------

void Transition(PlayState* play, u16 entrance) {
    gSaveContext.respawnFlag = 0;
    gSaveContext.nextCutsceneIndex = 0xFFEF;
    play->nextEntrance = entrance;
    play->transitionTrigger = TRANS_TRIGGER_START;
    play->transitionType = TRANS_TYPE_FADE_BLACK;
    gSaveContext.nextTransitionType = TRANS_TYPE_FADE_BLACK;
}

// Throws away everything temporary by restoring the pre-run save.
void EndRun(const std::string& message) {
    if (!session.active) {
        return;
    }
    session.active = false;
    session.enemies.clear();
    if (snapshot) {
        gSaveContext.save = *snapshot;
        snapshot.reset();
    }
    SaveMeta();
    Notify(message);
}

void ReturnToTown(PlayState* play, const std::string& message) {
    EndRun(message);
    play->gameOverCtx.state = GAMEOVER_INACTIVE;
    Transition(play, ENTRANCE(SOUTH_CLOCK_TOWN, 0));
}

void EquipButton(int button, ItemId item) {
    gSaveContext.save.saveInfo.equips.buttonItems[0][button] = item;
    gSaveContext.save.saveInfo.equips.cButtonSlots[0][button] =
        item == ITEM_NONE ? static_cast<u8>(SLOT_NONE) : SLOT(item);
}

// `pickup` is what gets granted (e.g. a bomb bag), `item` is what goes on a button (bombs).
void GiveLoadoutItem(PlayState* play, ItemId pickup, ItemId item) {
    Item_Give(play, pickup);
    for (int b = EQUIP_SLOT_C_LEFT; b <= EQUIP_SLOT_C_RIGHT; b++) {
        if (gSaveContext.save.saveInfo.equips.buttonItems[0][b] == ITEM_NONE) {
            EquipButton(b, item);
            break;
        }
    }
}

void ApplyLoadout(PlayState* play) {
    auto& info = gSaveContext.save.saveInfo;
    for (auto& item : info.inventory.items) {
        item = ITEM_NONE;
    }
    for (auto& ammo : info.inventory.ammo) {
        ammo = 0;
    }
    // Item_Give only hands out a bow or bombs when there is no quiver or bag yet
    Inventory_ChangeUpgrade(UPG_QUIVER, 0);
    Inventory_ChangeUpgrade(UPG_BOMB_BAG, 0);
    for (int b = EQUIP_SLOT_C_LEFT; b <= EQUIP_SLOT_C_RIGHT; b++) {
        EquipButton(b, ITEM_NONE);
    }
    for (int form = 0; form < 4; form++) {
        for (int d = 0; d < 4; d++) {
            gSaveContext.save.shipSaveInfo.dpadEquips.dpadItems[form][d] = ITEM_NONE;
            gSaveContext.save.shipSaveInfo.dpadEquips.dpadSlots[form][d] = SLOT_NONE;
        }
    }
    gSaveContext.save.shipSaveInfo.persistentBunnyHood = false;
    gSaveContext.save.playerForm = PLAYER_FORM_HUMAN;
    gSaveContext.save.equippedMask = PLAYER_MASK_NONE;
    gSaveContext.save.day = 1;
    gSaveContext.save.eventDayCount = 1;
    gSaveContext.save.time = CLOCK_TIME(12, 0);

    SET_EQUIP_VALUE(EQUIP_TYPE_SWORD, EQUIP_VALUE_SWORD_KOKIRI);
    SET_EQUIP_VALUE(EQUIP_TYPE_SHIELD, EQUIP_VALUE_SHIELD_HERO);
    info.equips.buttonItems[0][EQUIP_SLOT_B] = ITEM_SWORD_KOKIRI;

    int hearts = 3 + meta.Has(Unlock::Heart1) + meta.Has(Unlock::Heart2);
    info.playerData.healthCapacity = info.playerData.health = hearts * 0x10;
    info.playerData.rupees = 0;

    const std::pair<Unlock, ItemId> masks[] = { { Unlock::DekuMask, ITEM_MASK_DEKU },
                                                { Unlock::GoronMask, ITEM_MASK_GORON },
                                                { Unlock::ZoraMask, ITEM_MASK_ZORA } };
    for (int i = 0; i < 3; i++) {
        if (meta.Has(masks[i].first)) {
            INV_CONTENT(masks[i].second) = masks[i].second;
            EquipButton(EQUIP_SLOT_C_LEFT + i, masks[i].second);
        }
    }
    if (meta.Has(Unlock::StartBow)) {
        GiveLoadoutItem(play, ITEM_BOW, ITEM_BOW);
    }
    if (meta.Has(Unlock::StartBombs)) {
        GiveLoadoutItem(play, ITEM_BOMB_BAG_20, ITEM_BOMB);
    }
    if (meta.Has(Unlock::StartFairy)) {
        info.inventory.items[SLOT_BOTTLE_1] = ITEM_FAIRY;
    }
}

const char* BlockedReason() {
    if (gPlayState == nullptr) {
        return "Load a save file first.";
    }
    if (session.active) {
        return "An expedition is already running.";
    }
    if (gSaveContext.save.shipSaveInfo.saveType != SAVETYPE_VANILLA) {
        return "Use a normal (non-randomizer) save file.";
    }
    if (gSaveContext.gameMode != GAMEMODE_NORMAL || gPlayState->transitionTrigger != TRANS_TRIGGER_OFF ||
        gPlayState->csCtx.state != CS_STATE_IDLE || gPlayState->pauseCtx.state != PAUSE_STATE_OFF ||
        gPlayState->gameOverCtx.state != GAMEOVER_INACTIVE) {
        return "Unpause and wait until Link is standing freely.";
    }
    if (gPlayState->sceneId != SCENE_CLOCKTOWER) {
        return "Stand in South Clock Town to set out.";
    }
    return "";
}

void StartRun(PlayState* play, Region region, uint32_t seed) {
    if (BlockedReason()[0] != '\0') {
        return;
    }
    Dungeon dungeon = Generate(seed, region);
    std::string why = Validate(dungeon);
    if (!why.empty()) {
        Notify("Could not generate a dungeon: " + why);
        return;
    }

    session = Session{};
    session.dungeon = std::move(dungeon);
    session.rooms.assign(session.dungeon.layout.rooms.size(), RoomState::Unvisited);
    session.rooms[0] = RoomState::Cleared;
    session.gatesOpen.assign(session.dungeon.geometry.mesh.gateLinks.size(), false);
    snapshot = std::make_unique<Save>(gSaveContext.save);
    session.active = true;
    victoryTimer = 0;

    meta.expeditions++;
    SaveMeta();
    ApplyLoadout(play);
    Transition(play, ENTRANCE(GROTTOS, 0));
    Notify("Expedition begins. Seed " + std::to_string(seed));
}

// ---- rooms -------------------------------------------------------------------------------------

struct ActorChoice {
    s16 id;
    s16 params;
};

ActorChoice ActorFor(EnemyType type) {
    switch (type) {
        case EnemyType::DekuBaba:
            return { ACTOR_EN_DEKUBABA, 0 };
        case EnemyType::Keese:
            return { ACTOR_EN_FIREFLY, KEESE_NORMAL_FLY };
        case EnemyType::IceKeese:
            return { ACTOR_EN_FIREFLY, KEESE_ICE_FLY };
        case EnemyType::ChuChu:
            return { ACTOR_EN_SLIME, EN_SLIME_TYPE_GREEN };
        case EnemyType::IceChuChu:
            return { ACTOR_EN_SLIME, EN_SLIME_TYPE_BLUE };
        case EnemyType::Wolfos:
            return { ACTOR_EN_WF, static_cast<s16>(0xFF00) };
        case EnemyType::WhiteWolfos:
            return { ACTOR_EN_WF, static_cast<s16>(0xFF01) };
        case EnemyType::Dinolfos:
            return { ACTOR_EN_DINOFOS, 0 };
        case EnemyType::IronKnuckle:
            return { ACTOR_EN_IK, IK_TYPE_BLACK };
    }
    return { ACTOR_EN_FIREFLY, KEESE_NORMAL_FLY };
}

void LoadObjects(PlayState* play) {
    for (const auto& room : session.dungeon.content) {
        for (const auto& enemy : room.enemies) {
            s16 object = gActorOverlayTable[ActorFor(enemy.type).id].profile->objectId;
            if (Object_GetSlot(&play->objectCtx, object) <= OBJECT_SLOT_NONE) {
                Object_SpawnPersistent(&play->objectCtx, object);
            }
        }
    }
}

void GrantReward(PlayState* play, int room) {
    const RoomContent& content = session.dungeon.content[room];
    Player* player = GET_PLAYER(play);
    switch (content.reward) {
        case Reward::None:
            break;
        case Reward::Rupees:
            Rupees_ChangeBy(content.amount);
            break;
        case Reward::Heal:
            Health_ChangeBy(play, 0x140);
            Magic_Add(play, 96);
            Notify("A fairy spring restores you.");
            break;
        case Reward::TimeShards:
            meta.timeShards += content.amount;
            SaveMeta();
            Notify("Secret found: +" + std::to_string(content.amount) + " Time Shards");
            break;
        case Reward::Victory:
            meta.timeShards += content.amount;
            meta.victories++;
            SaveMeta();
            Audio_PlayFanfare(NA_BGM_CLEAR_EVENT);
            Notify("Boss defeated! +" + std::to_string(content.amount) + " Time Shards");
            victoryTimer = 20 * 6; // about six seconds of game frames
            break;
        case Reward::Upgrade: {
            Rng rng = Rng::Stream(session.dungeon.seed, 4, room);
            Upgrade got;
            if (!session.upgrades.Roll(rng, got)) {
                Rupees_ChangeBy(50);
                break;
            }
            auto& data = gSaveContext.save.saveInfo.playerData;
            if (got == Upgrade::HeartContainer) {
                data.healthCapacity += 0x10;
                Health_ChangeBy(play, 0x10);
            } else if (got == Upgrade::FairyBlessing) {
                for (int slot = SLOT_BOTTLE_1; slot <= SLOT_BOTTLE_6; slot++) {
                    u8& item = gSaveContext.save.saveInfo.inventory.items[slot];
                    if (item == ITEM_NONE || item == ITEM_BOTTLE) {
                        item = ITEM_FAIRY;
                        break;
                    }
                }
            } else if (got == Upgrade::Bow) {
                GiveLoadoutItem(play, ITEM_BOW, ITEM_BOW);
            } else if (got == Upgrade::BombBag) {
                GiveLoadoutItem(play, ITEM_BOMB_BAG_20, ITEM_BOMB);
            }
            Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_LEFT);
            Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_DOWN);
            Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_RIGHT);
            func_80123140(play, player); // refresh equipment-derived player state
            Audio_PlayFanfare(NA_BGM_GET_ITEM | 0x900);
            Notify(std::string(Info(got).name) + ": " + Info(got).description);
            break;
        }
    }
}

void ClearRoom(PlayState* play, int room) {
    session.rooms[room] = RoomState::Cleared;
    session.fightingRoom = -1;
    session.enemies.clear();
    GrantReward(play, room);
    if (session.dungeon.layout.rooms[room].kind == RoomKind::Key) {
        Notify("You found the boss key.");
        OpenGates(play, GateKind::Key);
    }
    bool all = true;
    for (size_t i = 0; i < session.rooms.size(); i++) {
        RoomKind k = session.dungeon.layout.rooms[i].kind;
        if (k == RoomKind::Combat || k == RoomKind::Key || k == RoomKind::Treasure) {
            all &= session.rooms[i] == RoomState::Cleared;
        }
    }
    if (all) {
        OpenGates(play, GateKind::Secret);
    }
}

void EnterRoom(PlayState* play, int room) {
    // Later "days" add enemies to rooms that have not been visited yet
    session.dungeon.content[room] = GenerateRoomContent(session.dungeon, room, session.day);
    const RoomContent& content = session.dungeon.content[room];
    LoadObjects(play);
    session.enemies.clear();
    for (const auto& enemy : content.enemies) {
        ActorChoice choice = ActorFor(enemy.type);
        Player* player = GET_PLAYER(play);
        Vec3f at = { static_cast<f32>(enemy.x), static_cast<f32>(enemy.y), static_cast<f32>(enemy.z) };
        s16 yaw = Math_Vec3f_Yaw(&at, &player->actor.world.pos);
        Actor* actor = Actor_Spawn(&play->actorCtx, play, choice.id, enemy.x, enemy.y + 10, enemy.z, 0, yaw, 0,
                                   choice.params);
        if (actor != nullptr) {
            session.enemies.insert(actor);
        }
    }
    if (session.enemies.empty()) {
        ClearRoom(play, room);
        return;
    }
    session.rooms[room] = RoomState::Fighting;
    session.fightingRoom = room;
}

const Tile* TileUnder(const Vec3f& pos) {
    int tx = static_cast<int>((pos.x - TileWorld(0)) / kTileUnits);
    int tz = static_cast<int>((pos.z - TileWorld(0)) / kTileUnits);
    if (tx < 0 || tz < 0 || tx >= kMapTiles || tz >= kMapTiles) {
        return nullptr;
    }
    return &session.dungeon.geometry.At(tx, tz);
}

// ---- per frame ---------------------------------------------------------------------------------

void UpdateDungeon(PlayState* play) {
    Player* player = GET_PLAYER(play);
    session.frames++;
    gSaveContext.save.time = CLOCK_TIME(12, 0); // the moon waits; expedition pressure is our own

    int day = DayForSeconds(session.frames / 20);
    if (day != session.day) {
        session.day = day;
        Audio_PlaySfx(NA_SE_SY_WARNING_COUNT_E);
        Notify(day == 1 ? "Dawn of the Second Day: monsters grow restless."
                        : "Dawn of the Final Day: the hordes are at their worst.");
    }

    if (victoryTimer > 0) {
        if (--victoryTimer == 0) {
            ReturnToTown(play, "Expedition complete.");
        }
        return;
    }

    const Tile* tile = TileUnder(player->actor.world.pos);
    bool grounded = player->actor.bgCheckFlags & BGCHECKFLAG_GROUND;
    if (tile != nullptr && tile->room >= 0 && session.fightingRoom < 0 &&
        session.rooms[tile->room] == RoomState::Unvisited) {
        EnterRoom(play, tile->room);
    }

    // Poison pools. Deku Link is at home in the swamp.
    if (tile != nullptr && tile->type == TileType::Hazard && grounded && GET_PLAYER_FORM != PLAYER_FORM_DEKU) {
        if (hazardTimer-- <= 0) {
            hazardTimer = 20;
            Health_ChangeBy(play, -4);
            Audio_PlaySfx(NA_SE_SY_ERROR);
        }
    } else {
        hazardTimer = 0;
    }
}

void OnFrame() {
    LoadMeta();
    if (requests.buy) {
        if (!session.active && meta.Buy(*requests.buy)) {
            SaveMeta();
        }
        requests.buy.reset();
    }
    PlayState* play = gPlayState;
    if (play == nullptr) {
        return;
    }
    if (requests.start) {
        StartRun(play, requests.start->first, requests.start->second);
        requests.start.reset();
    }
    if (!session.active) {
        requests.abandon = requests.forceClear = false;
        return;
    }
    if (requests.abandon) {
        requests.abandon = false;
        ReturnToTown(play, "Expedition abandoned.");
        return;
    }
    // Death: end the run once Link has fallen. A bottled fairy revives him first, as usual.
    if (play->gameOverCtx.state == GAMEOVER_DEATH_FADE_OUT) {
        ReturnToTown(play, "You fell. Time Shards and unlocks are safe.");
        return;
    }
    if (play->sceneId != kHostScene || play->transitionTrigger != TRANS_TRIGGER_OFF) {
        return;
    }
    if (requests.forceClear) {
        requests.forceClear = false;
        if (session.fightingRoom >= 0) {
            for (Actor* actor : std::set<Actor*>(session.enemies)) {
                Actor_Kill(actor);
            }
            ClearRoom(play, session.fightingRoom);
        }
    }
    if (play->pauseCtx.state != PAUSE_STATE_OFF || play->gameOverCtx.state != GAMEOVER_INACTIVE) {
        return;
    }
    UpdateDungeon(play);
    if (session.active && session.fightingRoom >= 0 && session.enemies.empty()) {
        ClearRoom(play, session.fightingRoom);
    }
}

void OnSceneInit(s8 sceneId, s8 spawnNum) {
    if (!session.active) {
        return;
    }
    if (sceneId != kHostScene) {
        EndRun("You left the dungeon; the expedition is over.");
        return;
    }
    RespawnData& respawn = gSaveContext.respawn[RESPAWN_MODE_DOWN];
    respawn.entrance = ENTRANCE(GROTTOS, 0);
    respawn.pos = { static_cast<f32>(entranceEntry.pos.x), static_cast<f32>(entranceEntry.pos.y),
                    static_cast<f32>(entranceEntry.pos.z) };
    respawn.roomIndex = gPlayState->roomCtx.curRoom.num;
    respawn.playerParams = entranceEntry.params;
    gSaveContext.respawn[RESPAWN_MODE_TOP] = respawn;
}

// The host scene's own contents are replaced once its room has loaded.
void OnRoomLoaded(s8 sceneId, s8 roomNum) {
    if (!session.active || sceneId != kHostScene) {
        return;
    }
    PlayState* play = gPlayState;
    play->roomCtx.curRoom.roomShape = reinterpret_cast<RoomShape*>(&roomShape);
    play->roomCtx.curRoom.lensMode = 0;
    play->numSetupActors = 0;
    play->actorCtx.sceneFlags.clearedRoom = 0;
    play->actorCtx.sceneFlags.clearedRoomTemp = 0;
    // Reloading the scene (e.g. after a void out) restarts any unfinished fight
    session.enemies.clear();
    if (session.fightingRoom >= 0) {
        session.rooms[session.fightingRoom] = RoomState::Unvisited;
        session.fightingRoom = -1;
    }
    LoadObjects(play);
}

void RegisterRoguelite() {
    auto* gi = GameInteractor::Instance;
    gi->RegisterGameHook<GameInteractor::OnGameStateUpdate>(OnFrame);
    gi->RegisterGameHook<GameInteractor::OnSceneInit>(OnSceneInit);
    gi->RegisterGameHook<GameInteractor::AfterRoomSceneCommands>(OnRoomLoaded);
    gi->RegisterGameHook<GameInteractor::OnActorDestroy>([](Actor* actor) { session.enemies.erase(actor); });
    // Song of Time or a save reload during a run would persist temporary items: end the run first
    gi->RegisterGameHook<GameInteractor::BeforeEndOfCycleSave>([]() { EndRun("Time rewound; expedition lost."); });
    gi->RegisterGameHook<GameInteractor::OnSaveLoad>([](s16 fileNum) {
        session.active = false;
        snapshot.reset();
    });

    // Damage taken
    gi->RegisterGameHookForID<GameInteractor::ShouldVanillaBehavior>(
        VB_MULTIPLY_INFLICTED_DMG, [](GIVanillaBehavior _, bool* should, va_list originalArgs) {
            if (!session.active) {
                return;
            }
            va_list args;
            va_copy(args, originalArgs);
            s32* damage = va_arg(args, s32*);
            *damage = session.upgrades.AdjustDamageTaken(*damage);
            va_end(args);
        });
    // Damage dealt
    gi->RegisterGameHookForID<GameInteractor::ShouldVanillaBehavior>(
        VB_DAMAGE_MULTIPLIER, [](GIVanillaBehavior _, bool* should, va_list originalArgs) {
            if (!session.active) {
                return;
            }
            va_list args;
            va_copy(args, originalArgs);
            va_arg(args, s32);
            va_arg(args, DamageTable*);
            f32* damage = va_arg(args, f32*);
            if (*damage > 0.0f) {
                *damage += session.upgrades.DamageBonus();
            }
            va_end(args);
        });
    gi->RegisterGameHookForID<GameInteractor::ShouldVanillaBehavior>(
        VB_CONSIDER_BUNNY_HOOD_EQUIPPED, [](GIVanillaBehavior _, bool* should, va_list originalArgs) {
            if (session.active && session.upgrades.Get(Upgrade::BunnyFavor)) {
                *should = true;
            }
        });
}

RegisterShipInitFunc initFunc(RegisterRoguelite);

} // namespace

const Session& GetSession() {
    return session;
}
const Meta& GetMeta() {
    LoadMeta();
    return meta;
}
void RequestStart(Region region, uint32_t seed) {
    requests.start = { region, seed };
}
void RequestAbandon() {
    requests.abandon = true;
}
void RequestForceClear() {
    requests.forceClear = true;
}
void RequestBuy(Unlock u) {
    requests.buy = u;
}
const char* StartBlockedReason() {
    return BlockedReason();
}

} // namespace Roguelite

using namespace Roguelite;

extern "C" CollisionHeader* Roguelite_OverrideCollision(PlayState* play, CollisionHeader* original) {
    if (!session.active || play->sceneId != kHostScene) {
        return original;
    }
    collision.Build(session.dungeon);
    BuildRoomModel();
    for (size_t g = 0; g < session.gatesOpen.size(); g++) {
        if (session.gatesOpen[g]) {
            collision.OpenGate(static_cast<int>(g));
            HideGate(g);
        }
    }
    return &collision.header;
}

extern "C" void Roguelite_OverrideSceneSetup(PlayState* play) {
    if (!session.active || play->sceneId != kHostScene) {
        return;
    }
    const Roguelite::Room& start = session.dungeon.layout.rooms[0];
    entranceEntry = {};
    entranceEntry.id = ACTOR_PLAYER;
    entranceEntry.pos = { static_cast<s16>(TileWorld(CentreTile(start.gx)) + kTileUnits / 2),
                            static_cast<s16>(start.height),
                            static_cast<s16>(TileWorld(CentreTile(start.gz)) + kTileUnits / 2) };
    // Start mode "idle", default background camera
    entranceEntry.params = PLAYER_PARAMS(0xFF, PLAYER_START_MODE_D);
    play->linkActorEntry = &entranceEntry;
    play->transitionActors.count = 0;
}

extern "C" int Roguelite_IsRunActive(void) {
    return session.active;
}
