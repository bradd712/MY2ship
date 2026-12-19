// Glue between the engine and the engine independent core.
#include "Roguelite.h"
#include "Session.h"
#include "Collision.h"
#include "Npcs.h"
#include "core/Textures.h"
#include "core/Chest.h"
#include "core/MaskPerks.h"

#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/BenGui/Notification.h"
#include "2s2h/ShipInit.hpp"
#include <libultraship/libultraship.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <unordered_map>
#include <random>
#include <sstream>

extern "C" {
#include "global.h"
#include "functions.h"
#include "variables.h"
#include "overlays/actors/ovl_En_Bom/z_en_bom.h"
#include "overlays/actors/ovl_En_Box/z_en_box.h"
#include "overlays/actors/ovl_En_Firefly/z_en_firefly.h"
#include "overlays/actors/ovl_En_Ik/z_en_ik.h"
#include "overlays/actors/ovl_En_Slime/z_en_slime.h"
#include "overlays/gamestates/ovl_select/z_select.h"
#include "overlays/actors/ovl_En_Ik/z_en_ik.h"
#include "overlays/gamestates/ovl_title/z_title.h"
void Sram_InitNewSave(void);
void MapSelect_LoadGame(MapSelectState* mapSelectState, u32 entrance, s32 spawn);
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
int sceneLeavingFrames = 0;
bool sceneLeaving = false; // a scene change has been requested; the old scene is only fading out
bool pendingLoadout = false;
bool pendingMusic = false;
bool pendingRestart = false;
int arenaFrames = 0;      // since the real boss was beaten
int warpFrames = 0;       // since its exit appeared
int magicTimer = 0;
bool lentGoron = false;
std::unordered_map<Actor*, int> chestItems; // chest actor -> GetItemId it should hold
std::unordered_map<Actor*, int> wakeFrames; // monsters notice you at once for their first frames

// Breadcrumbs: if the game crashes, the last line says where
void Log(const std::string& line) {
    std::ofstream out(Ship::Context::GetPathRelativeToAppDirectory("roguelite.log"), std::ios::app);
    out << line << "\n";
}
u8 buttonBeforeLoan = ITEM_NONE;

bool NewGameEnabled() {
    return CVarGetInteger("gRoguelite.NewGame", 1) != 0;
}

Form CurrentForm();
void GiveLoadoutItem(PlayState* play, ItemId pickup, ItemId item);
void EquipButton(int button, ItemId item);
void NextFloor(PlayState* play);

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

// One fixed array per region and surface: the renderer caches textures by address
const u8* SurfaceTexture(Region region, Surface surface) {
    static Texture textures[2][static_cast<int>(Surface::Count)];
    static bool made = false;
    if (!made) {
        for (int r = 0; r < 2; r++) {
            for (int t = 0; t < static_cast<int>(Surface::Count); t++) {
                textures[r][t] = MakeTexture(static_cast<Surface>(t), static_cast<Region>(r));
            }
        }
        made = true;
    }
    return textures[static_cast<int>(region)][static_cast<int>(surface)].data();
}

Surface SurfaceOf(const Triangle& t) {
    if (!t.floor) {
        return Surface::Wall;
    }
    return t.type == TileType::Ice      ? Surface::Ice
           : t.type == TileType::Hazard ? Surface::Hazard
                                        : Surface::Floor;
}

// Projects a texture onto a triangle from whichever side it faces, one copy per tile
void SetTexCoords(Vtx* corners, bool floor) {
    int p[3][3];
    for (int i = 0; i < 3; i++) {
        for (int a = 0; a < 3; a++) {
            p[i][a] = corners[i].v.ob[a];
        }
    }
    int u = 0, v = 2;
    if (!floor) {
        int spanX = std::max({ p[0][0], p[1][0], p[2][0] }) - std::min({ p[0][0], p[1][0], p[2][0] });
        int spanZ = std::max({ p[0][2], p[1][2], p[2][2] }) - std::min({ p[0][2], p[1][2], p[2][2] });
        u = spanX >= spanZ ? 0 : 2;
        v = 1;
    }
    // Shift by whole tiles so the fixed point coordinates cannot overflow
    auto base = [&](int axis) {
        int low = std::min({ p[0][axis], p[1][axis], p[2][axis] });
        return static_cast<int>(std::floor(static_cast<float>(low) / kTileUnits)) * kTileUnits;
    };
    int baseU = base(u), baseV = base(v);
    for (int i = 0; i < 3; i++) {
        corners[i].v.tc[0] = static_cast<s16>((p[i][u] - baseU) * kTexSize * 32 / kTileUnits);
        int down = (p[i][v] - baseV) * kTexSize * 32 / kTileUnits;
        corners[i].v.tc[1] = static_cast<s16>(floor ? down : -down);
    }
}

void BuildRoomModel() {
    const Mesh& mesh = session.dungeon.geometry.mesh;
    size_t gates = mesh.gates.size();
    roomVtx.clear();
    roomVtx.reserve(mesh.triangles.size() * 3);
    roomDls.assign(gates + 1, {});
    roomEntries.assign(gates + 1, {});
    bool textured = CVarGetInteger("gRoguelite.Textures", 1) != 0;

    for (size_t part = 0; part <= gates; part++) {
        int gate = static_cast<int>(part) - 1; // part 0 is the static geometry
        std::vector<const Triangle*> tris;
        for (const auto& t : mesh.triangles) {
            if (t.gate == gate) {
                tris.push_back(&t);
            }
        }
        // Triangles sharing a texture are drawn together
        std::stable_sort(tris.begin(), tris.end(),
                         [](const Triangle* a, const Triangle* b) { return SurfaceOf(*a) < SurfaceOf(*b); });
        std::vector<Gfx>& dl = roomDls[part];
        dl.resize(tris.size() * 2 + 128);
        Gfx* p = dl.data();

        gDPPipeSync(p++);
        gDPSetCycleType(p++, G_CYC_2CYCLE);
        gDPSetRenderMode(p++, G_RM_FOG_SHADE_A, G_RM_AA_ZB_OPA_SURF2);
        if (textured) {
            gDPSetCombineMode(p++, G_CC_MODULATEI, G_CC_PASS2);
            gDPSetTextureFilter(p++, G_TF_BILERP);
            gDPSetTextureLUT(p++, G_TT_NONE);
            gDPSetTexturePersp(p++, G_TP_PERSP);
            gSPTexture(p++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
        } else {
            gDPSetCombineMode(p++, G_CC_SHADE, G_CC_PASS2);
            gSPTexture(p++, 0, 0, 0, G_TX_RENDERTILE, G_OFF);
        }
        gSPClearGeometryMode(p++, G_LIGHTING | G_TEXTURE_GEN | G_CULL_FRONT);
        gSPSetGeometryMode(p++, G_ZBUFFER | G_SHADE | G_CULL_BACK | G_FOG | G_SHADING_SMOOTH);

        for (size_t first = 0; first < tris.size();) {
            Surface surface = SurfaceOf(*tris[first]);
            size_t count = 1;
            while (count < static_cast<size_t>(kRoomTilesPerLoad) && first + count < tris.size() &&
                   SurfaceOf(*tris[first + count]) == surface) {
                count++;
            }
            if (textured && (first == 0 || SurfaceOf(*tris[first - 1]) != surface)) {
                gDPPipeSync(p++);
                gDPLoadTextureBlock(p++, SurfaceTexture(session.dungeon.region, surface), G_IM_FMT_I, G_IM_SIZ_8b,
                                    kTexSize, kTexSize, 0, G_TX_WRAP, G_TX_WRAP, 5, 5, G_TX_NOLOD, G_TX_NOLOD);
            }
            size_t base = roomVtx.size();
            for (size_t i = 0; i < count; i++) {
                for (int corner : tris[first + i]->v) {
                    const Vertex& src = mesh.vertices[corner];
                    // Brightened to make up for the texture's darker texels
                    auto tint = [&](int c) { return static_cast<u8>(textured ? std::min(255, c * 5 / 4) : c); };
                    Vtx v{};
                    v.v.ob[0] = src.x;
                    v.v.ob[1] = src.y;
                    v.v.ob[2] = src.z;
                    v.v.cn[0] = tint(src.r);
                    v.v.cn[1] = tint(src.g);
                    v.v.cn[2] = tint(src.b);
                    v.v.cn[3] = 255;
                    roomVtx.push_back(v);
                }
                SetTexCoords(&roomVtx[roomVtx.size() - 3], tris[first + i]->floor);
            }
            gSPVertex(p++, (uintptr_t)&roomVtx[base], count * 3, 0);
            for (size_t i = 0; i < count; i++) {
                gSP1Triangle(p++, i * 3, i * 3 + 1, i * 3 + 2, 0);
            }
            first += count;
        }
        gDPPipeSync(p++);
        gSPEndDisplayList(p++);
        assert(p <= dl.data() + dl.size());
        roomEntries[part] = { dl.data(), nullptr };
    }

    roomShape.base.type = ROOM_SHAPE_TYPE_NORMAL;
    roomShape.numEntries = static_cast<u8>(roomEntries.size());
    roomShape.entries = roomEntries.data();
    roomShape.entriesEnd = roomEntries.data() + roomEntries.size();
}

// Keeps collision and rendering of one gate or door in step
void SetGate(size_t gate, bool open) {
    session.gatesOpen[gate] = open;
    collision.SetGate(static_cast<int>(gate), open);
    roomEntries[gate + 1].opa = open ? nullptr : roomDls[gate + 1].data();
}

void SetDoors(int room, bool open) {
    const auto& gates = session.dungeon.geometry.mesh.gates;
    for (size_t g = 0; g < gates.size(); g++) {
        if (gates[g].kind == GateKind::Door && gates[g].room == room) {
            SetGate(g, open);
        }
    }
}

void OpenGates(GateKind kind) {
    const auto& gates = session.dungeon.geometry.mesh.gates;
    for (size_t g = 0; g < gates.size(); g++) {
        if (session.gatesOpen[g] || gates[g].kind != kind) {
            continue;
        }
        SetGate(g, true);
        Audio_PlaySfx(NA_SE_SY_CORRECT_CHIME);
        Notify(kind == GateKind::Key ? "The boss gate is open!" : "The cracked wall crumbles!");
    }
}

// Any explosion next to a cracked wall brings it down
void CheckCrackedWalls(PlayState* play) {
    const auto& gates = session.dungeon.geometry.mesh.gates;
    for (Actor* actor = play->actorCtx.actorLists[ACTORCAT_EXPLOSIVES].first; actor != nullptr; actor = actor->next) {
        if (actor->id != ACTOR_EN_BOM || actor->params != BOMB_TYPE_EXPLOSION) {
            continue;
        }
        for (size_t g = 0; g < gates.size(); g++) {
            const Gate& gate = gates[g];
            float dx = actor->world.pos.x - gate.x, dz = actor->world.pos.z - gate.z;
            if (gate.kind == GateKind::Secret && !session.gatesOpen[g] && dx * dx + dz * dz < 220.0f * 220.0f &&
                fabsf(actor->world.pos.y - gate.y) < 250.0f) {
                OpenGates(GateKind::Secret);
            }
        }
    }
}

// ---- run lifecycle -----------------------------------------------------------------------------

void Transition(PlayState* play, u16 entrance) {
    sceneLeaving = true;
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
        if (gSaveContext.save.saveInfo.equips.buttonItems[0][b] == item) {
            return; // already on a button
        }
    }
    for (int b = EQUIP_SLOT_C_LEFT; b <= EQUIP_SLOT_C_RIGHT; b++) {
        if (gSaveContext.save.saveInfo.equips.buttonItems[0][b] == ITEM_NONE) {
            EquipButton(b, item);
            break;
        }
    }
}

void RefreshButtons(PlayState* play) {
    for (int b = EQUIP_SLOT_B; b <= EQUIP_SLOT_C_RIGHT; b++) {
        Interface_LoadItemIconImpl(play, b);
    }
    func_80123140(play, GET_PLAYER(play)); // refresh equipment-derived player state
}

// Puts one permanent upgrade into the current run
void GrantUnlock(PlayState* play, Unlock u) {
    auto& info = gSaveContext.save.saveInfo;
    ItemId mask = u == Unlock::DekuMask    ? ITEM_MASK_DEKU
                  : u == Unlock::GoronMask ? ITEM_MASK_GORON
                  : u == Unlock::ZoraMask  ? ITEM_MASK_ZORA
                                           : ITEM_NONE;
    if (mask != ITEM_NONE) {
        INV_CONTENT(mask) = mask;
        for (int b = EQUIP_SLOT_C_LEFT; b <= EQUIP_SLOT_C_RIGHT; b++) {
            if (info.equips.buttonItems[0][b] == ITEM_NONE) {
                EquipButton(b, mask); // otherwise it can be equipped from the pause menu
                break;
            }
        }
    } else if (u == Unlock::Heart1 || u == Unlock::Heart2) {
        info.playerData.healthCapacity += 0x10;
        info.playerData.health += 0x10;
    } else if (u == Unlock::StartBow) {
        GiveLoadoutItem(play, ITEM_BOW, ITEM_BOW);
    } else if (u == Unlock::StartBombs) {
        GiveLoadoutItem(play, ITEM_BOMB_BAG_20, ITEM_BOMB);
    } else if (u == Unlock::StartFairy) {
        info.inventory.items[SLOT_BOTTLE_1] = ITEM_FAIRY;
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

    info.playerData.healthCapacity = info.playerData.health = 3 * 0x10;
    Inventory_ChangeUpgrade(UPG_WALLET, 0);
    info.playerData.isDoubleMagicAcquired = false;
    Log("ApplyLoadout: inventory, hearts and upgrades reset");
    info.playerData.rupees = 0;
    // Deku, Goron and Zora abilities all draw on magic
    info.playerData.isMagicAcquired = true;
    info.playerData.magic = MAGIC_NORMAL_METER;

    for (int i = 0; i < static_cast<int>(Unlock::Count); i++) {
        if (meta.Has(static_cast<Unlock>(i))) {
            GrantUnlock(play, static_cast<Unlock>(i));
        }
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

// The entrance pads offer whatever permanent upgrades are still to be bought
void StockCamp() {
    if (!session.dungeon.layout.rooms[0].camp) {
        return;
    }
    std::vector<Offer> pads = OffersFor(session.dungeon.layout.rooms[0]);
    std::vector<Unlock> stock = CampStock(meta, pads.size());
    pads.resize(stock.size());
    for (size_t i = 0; i < stock.size(); i++) {
        pads[i].unlock = static_cast<int>(stock[i]);
        pads[i].price = Info(stock[i]).cost;
    }
    session.dungeon.content[0].offers = pads;
    session.offerTaken[0].assign(3, false);
}

// Replaces the current floor; run upgrades and the day count carry over
bool LoadFloor(Dungeon dungeon) {
    std::string why = Validate(dungeon);
    if (!why.empty()) {
        Notify("Could not generate a dungeon: " + why);
        return false;
    }
    session.dungeon = std::move(dungeon);
    size_t roomCount = session.dungeon.layout.rooms.size();
    session.rooms.assign(roomCount, RoomState::Unvisited);
    session.rooms[0] = RoomState::Cleared;
    session.gatesOpen.assign(session.dungeon.geometry.mesh.gates.size(), false);
    session.offerTaken.assign(roomCount, std::vector<bool>(3, false));
    session.offerItem.assign(roomCount, std::vector<Upgrade>(3, Upgrade::RazorEdge));
    session.enemies.clear();
    session.pendingKills.clear();
    session.prompt.clear();
    session.fightingRoom = -1;
    session.arena = RealBoss::None;
    session.bossBeaten = false;
    victoryTimer = 0;
    hazardTimer = 0;
    pendingMusic = true;
    StockCamp();
    return true;
}

uint32_t RandomSeed() {
    return std::random_device{}() % 1000000 + 1;
}

// A new run of the standalone game, from floor 1
bool ResetNewGameRun(uint32_t seed) {
    session = Session{};
    session.newGame = true;
    session.runSeed = seed;
    if (!LoadFloor(Generate(seed, FloorRegion(0), true))) {
        return false;
    }
    session.active = true;
    meta.expeditions++;
    SaveMeta();
    return true;
}

// Undoes what the vanilla game-over sequence would have tidied up before reloading a scene, since
// the run restarts without playing the rest of it.
void ClearDeathState() {
    Rumble_StateReset();
    gSaveContext.nayrusLoveTimer = 0;
    gSaveContext.save.saveInfo.playerData.tatlTimer = 0;
    gSaveContext.save.saveInfo.playerData.health = 0x30;
    gSaveContext.save.playerForm = PLAYER_FORM_HUMAN;
    gSaveContext.save.equippedMask = PLAYER_MASK_NONE;
    gSaveContext.buttonStatus[EQUIP_SLOT_B] = BTN_ENABLED;
    gSaveContext.buttonStatus[EQUIP_SLOT_C_LEFT] = BTN_ENABLED;
    gSaveContext.buttonStatus[EQUIP_SLOT_C_DOWN] = BTN_ENABLED;
    gSaveContext.buttonStatus[EQUIP_SLOT_C_RIGHT] = BTN_ENABLED;
    gSaveContext.buttonStatus[EQUIP_SLOT_A] = BTN_ENABLED;
    gSaveContext.shipSaveContext.dpad.status[EQUIP_SLOT_D_RIGHT] = BTN_ENABLED;
    gSaveContext.shipSaveContext.dpad.status[EQUIP_SLOT_D_LEFT] = BTN_ENABLED;
    gSaveContext.shipSaveContext.dpad.status[EQUIP_SLOT_D_DOWN] = BTN_ENABLED;
    gSaveContext.shipSaveContext.dpad.status[EQUIP_SLOT_D_UP] = BTN_ENABLED;
    gSaveContext.hudVisibilityForceButtonAlphasByStatus = false;
    gSaveContext.nextHudVisibility = HUD_VISIBILITY_ALL;
    gSaveContext.hudVisibility = HUD_VISIBILITY_ALL;
    gSaveContext.hudVisibilityTimer = 0;
    gSaveContext.respawnFlag = 0;
}

void RestartNewGame(PlayState* play, uint32_t seed, const std::string& message) {
    Log("RestartNewGame begin");
    wakeFrames.clear();
    ClearDeathState();
    if (!ResetNewGameRun(seed)) {
        Log("RestartNewGame: floor generation failed");
        return;
    }
    ApplyLoadout(play);
    Log("RestartNewGame loadout done");
    play->gameOverCtx.state = GAMEOVER_INACTIVE;
    Transition(play, ENTRANCE(GROTTOS, 0));
    Notify(message + " Seed " + std::to_string(seed));
}

// Leaves the logo screen straight into floor 1, with no file select and no story
void BootNewGame() {
    LoadMeta();
    Rand_Seed(osGetTime());
    gSaveContext.seqId = NA_BGM_DISABLED;
    gSaveContext.ambienceId = AMBIENCE_ID_DISABLED;
    gSaveContext.gameMode = GAMEMODE_NORMAL;
    Sram_InitNewSave();
    gSaveContext.sceneLayer = 0;
    gSaveContext.save.time = CLOCK_TIME(12, 0);
    gSaveContext.save.day = 1;
    gSaveContext.save.cutsceneIndex = 0;
    gSaveContext.save.playerForm = PLAYER_FORM_HUMAN;
    gSaveContext.save.linkAge = 0;
    gSaveContext.save.hasTatl = true;
    memset(gSaveContext.eventInf, 0, sizeof(gSaveContext.eventInf));
    memset(gSaveContext.cycleSceneFlags, 0, sizeof(gSaveContext.cycleSceneFlags));

    // Same route the warp point tool takes: a throwaway file number, then the debug slot
    gSaveContext.fileNum = 0xFE;
    MapSelect_LoadGame(reinterpret_cast<MapSelectState*>(gGameState), ENTRANCE(GROTTOS, 0), 0);
    gSaveContext.fileNum = 0xFF;
    GameInteractor_ExecuteOnSaveInit(gSaveContext.fileNum);
    GameInteractor_ExecuteOnSaveLoad(gSaveContext.fileNum);
    gSaveContext.save.entrance = ENTRANCE(GROTTOS, 0);

    pendingRestart = false;
    pendingLoadout = ResetNewGameRun(RandomSeed());
}

// The next floor is only swapped in once the new scene starts loading, so nothing in the scene that is
// still fading out ever sees a dungeon that does not match it.
struct PendingFloor {
    bool valid = false;
    Dungeon dungeon;
    int floor = 0;
} pendingFloor;

void NextFloor(PlayState* play) {
    Log("NextFloor from floor " + std::to_string(session.floor));
    if (session.floor + 1 >= kFloorsPerRun) {
        meta.timeShards += 25;
        SaveMeta();
        RestartNewGame(play, RandomSeed(), "Run complete! +25 Time Shards. A new run begins.");
        return;
    }
    int floor = session.floor + 1;
    Dungeon next = Generate(FloorSeed(session.runSeed, floor), FloorRegion(floor));
    std::string why = Validate(next);
    if (!why.empty()) {
        Notify("Could not generate a dungeon: " + why);
        Log("NextFloor: generation failed: " + why);
        return;
    }
    pendingFloor.dungeon = std::move(next);
    pendingFloor.floor = floor;
    pendingFloor.valid = true;
    victoryTimer = 0;
    Health_ChangeBy(play, 0x140);
    Transition(play, ENTRANCE(GROTTOS, 0));
    Log("NextFloor: transition started");
}

void ApplyPendingFloor() {
    if (!pendingFloor.valid) {
        return;
    }
    pendingFloor.valid = false;
    wakeFrames.clear();
    chestItems.clear();
    if (!LoadFloor(std::move(pendingFloor.dungeon))) {
        Log("ApplyPendingFloor: LoadFloor failed");
        return;
    }
    session.floor = pendingFloor.floor;
    Log("ApplyPendingFloor: floor " + std::to_string(session.floor) + " loaded");
    Notify("Floor " + std::to_string(session.floor + 1) + " of " + std::to_string(kFloorsPerRun));
}

// The Clock Town way in, used when the standalone game is switched off
void StartRun(PlayState* play, Region region, uint32_t seed) {
    if (BlockedReason()[0] != '\0') {
        return;
    }
    session = Session{};
    session.runSeed = seed;
    if (!LoadFloor(Generate(seed, region))) {
        return;
    }
    snapshot = std::make_unique<Save>(gSaveContext.save);
    session.active = true;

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
    if (Object_GetSlot(&play->objectCtx, OBJECT_BOX) <= OBJECT_SLOT_NONE) {
        Object_SpawnPersistent(&play->objectCtx, OBJECT_BOX);
    }
    for (const auto& room : session.dungeon.content) {
        for (const auto& enemy : room.enemies) {
            s16 object = gActorOverlayTable[ActorFor(enemy.type).id].profile->objectId;
            if (Object_GetSlot(&play->objectCtx, object) <= OBJECT_SLOT_NONE) {
                Object_SpawnPersistent(&play->objectCtx, object);
            }
        }
    }
}

Form CurrentForm() {
    switch (GET_PLAYER_FORM) {
        case PLAYER_FORM_DEKU:
            return Form::Deku;
        case PLAYER_FORM_GORON:
            return Form::Goron;
        case PLAYER_FORM_ZORA:
            return Form::Zora;
        default:
            return Form::Human;
    }
}

Masks OwnedMasks() {
    return { INV_CONTENT(ITEM_MASK_DEKU) == ITEM_MASK_DEKU, INV_CONTENT(ITEM_MASK_GORON) == ITEM_MASK_GORON,
             INV_CONTENT(ITEM_MASK_ZORA) == ITEM_MASK_ZORA };
}

void ApplyUpgrade(PlayState* play, Upgrade got) {
    Log(std::string("ApplyUpgrade ") + Info(got).name);
    session.upgrades.Add(got);
    auto& data = gSaveContext.save.saveInfo.playerData;
    if (got == Upgrade::HeartContainer) {
        data.healthCapacity += 0x10;
        Health_ChangeBy(play, 0x10);
    } else if (got == Upgrade::MoonsTear) {
        data.healthCapacity += 0x30;
        Health_ChangeBy(play, 0x30);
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
    } else if (got == Upgrade::Hookshot) {
        GiveLoadoutItem(play, ITEM_HOOKSHOT, ITEM_HOOKSHOT);
    }
    if (got == Upgrade::Bow || got == Upgrade::BombBag || got == Upgrade::Hookshot) {
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_LEFT);
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_DOWN);
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_RIGHT);
    }
    Audio_PlayFanfare(NA_BGM_GET_ITEM);
    Notify(std::string("[") + RarityName(Info(got).rarity) + "] " + Info(got).name + ": " + Info(got).description);
    for (int i = 0; i < kSynergyCount; i++) {
        if (session.upgrades.SynergyActive(i) && !(session.synergiesFound & (1u << i))) {
            session.synergiesFound |= 1u << i;
            Notify(std::string("Synergy discovered: ") + SynergyAt(i).name + " - " + SynergyAt(i).description);
            if (i == 3) { // Fairy Court
                data.healthCapacity += 0x10;
                Health_ChangeBy(play, 0x10);
            }
        }
    }
    Log("ApplyUpgrade done");
}

// ---- mask perks ---------------------------------------------------------------------------------

int WornMaskIndex() {
    switch (gSaveContext.save.equippedMask) {
        case PLAYER_MASK_BUNNY: return 0;
        case PLAYER_MASK_KEATON: return 1;
        case PLAYER_MASK_GARO: return 2;
        case PLAYER_MASK_CAPTAIN: return 3;
        case PLAYER_MASK_STONE: return 4;
        case PLAYER_MASK_BLAST: return 5;
        case PLAYER_MASK_BREMEN: return 6;
        case PLAYER_MASK_TRUTH: return 7;
        case PLAYER_MASK_GREAT_FAIRY: return 8;
        case PLAYER_MASK_GIBDO: return 9;
        case PLAYER_MASK_DON_GERO: return 10;
        case PLAYER_MASK_SCENTS: return 11;
        case PLAYER_MASK_ROMANI: return 12;
        case PLAYER_MASK_POSTMAN: return 13;
        default: return -1;
    }
}

const MaskPerk& WornPerk() {
    return PerkForMask(WornMaskIndex());
}

void GrantReward(PlayState* play, int room) {
    const RoomContent& content = session.dungeon.content[room];
    switch (content.reward) {
        case Reward::None:
            break;
        case Reward::Rupees:
            Rupees_ChangeBy(content.amount + content.amount * WornPerk().rupeeRewardPct / 100);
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
            victoryTimer = 20 * (session.newGame ? 4 : 6); // seconds of game frames
            break;
        case Reward::Upgrade: {
            // Three different choices on the pads; taking one closes the others
            Rng rng = Rng::Stream(session.dungeon.seed, 4, room);
            std::vector<Upgrade> choices = session.upgrades.PickMany(rng, OwnedMasks(), 3);
            for (size_t i = 0; i < 3; i++) {
                session.offerTaken[room][i] = i >= choices.size();
                if (i < choices.size()) {
                    session.offerItem[room][i] = choices[i];
                }
            }
            if (choices.empty()) {
                Rupees_ChangeBy(50);
            } else {
                Notify("Choose one reward from the pads.");
            }
            break;
        }
    }
}

// ---- chests ------------------------------------------------------------------------------------

struct ChestMask {
    ItemId item;
    GetItemId gi;
};
const ChestMask kMaskTable[kChestMasks] = {
    { ITEM_MASK_BUNNY, GI_MASK_BUNNY },   { ITEM_MASK_KEATON, GI_MASK_KEATON },
    { ITEM_MASK_GARO, GI_MASK_GARO },     { ITEM_MASK_CAPTAIN, GI_MASK_CAPTAIN },
    { ITEM_MASK_STONE, GI_MASK_STONE },   { ITEM_MASK_BLAST, GI_MASK_BLAST },
    { ITEM_MASK_BREMEN, GI_MASK_BREMEN }, { ITEM_MASK_TRUTH, GI_MASK_TRUTH },
    { ITEM_MASK_GREAT_FAIRY, GI_MASK_GREAT_FAIRY }, { ITEM_MASK_GIBDO, GI_MASK_GIBDO },
    { ITEM_MASK_DON_GERO, GI_MASK_DON_GERO }, { ITEM_MASK_SCENTS, GI_MASK_SCENTS },
    { ITEM_MASK_ROMANI, GI_MASK_ROMANI }, { ITEM_MASK_POSTMAN, GI_MASK_POSTMAN },
};


int ChestItemFor(const ChestRoll& roll) {
    switch (roll.loot) {
        case ChestLoot::Mask:
            return kMaskTable[roll.mask].gi;
        case ChestLoot::Bombs:
            return GI_BOMBS_10;
        case ChestLoot::Bombchus:
            return GI_BOMBCHUS_10;
        case ChestLoot::Bow:
            return GI_QUIVER_30;
        case ChestLoot::Arrows:
            return GI_ARROWS_30;
        case ChestLoot::Hookshot:
            return GI_HOOKSHOT;
        case ChestLoot::Heart:
            return GI_RECOVERY_HEART;
        case ChestLoot::MagicJar:
            return GI_MAGIC_JAR_BIG;
        case ChestLoot::Nuts:
            return GI_DEKU_NUTS_10;
        case ChestLoot::Sticks:
            return GI_DEKU_STICKS_1;
    }
    return GI_RUPEE_BLUE;
}

// A won fight sometimes leaves a chest behind, at one of the spots where an enemy stood
void MaybeSpawnChest(PlayState* play, int room) {
    const RoomContent& content = session.dungeon.content[room];
    RoomKind kind = session.dungeon.layout.rooms[room].kind;
    bool elite = kind == RoomKind::Key; // elite rooms always leave a chest
    if (content.enemies.empty() || (kind != RoomKind::Combat && !elite)) {
        return;
    }
    ChestState state;
    state.hasBombBag = INV_CONTENT(ITEM_BOMB) == ITEM_BOMB && CUR_CAPACITY(UPG_BOMB_BAG) > 0;
    state.hasBow = INV_CONTENT(ITEM_BOW) == ITEM_BOW;
    state.hasHookshot = INV_CONTENT(ITEM_HOOKSHOT) == ITEM_HOOKSHOT;
    for (int i = 0; i < kChestMasks; i++) {
        if (INV_CONTENT(kMaskTable[i].item) == kMaskTable[i].item) {
            state.ownedMasks |= 1u << i;
        }
    }
    ChestRoll roll = RollChest(session.dungeon.seed, room, state, elite, WornPerk().chestBonusPct);
    if (!roll.spawn) {
        return;
    }
    const auto& at = content.enemies[content.enemies.size() / 2];
    // Chest flags are per scene; each room uses its own so a chest is never born already opened
    int flag = 1 + room % 30;
    Actor* chest = Actor_Spawn(&play->actorCtx, play, ACTOR_EN_BOX, static_cast<f32>(at.x),
                               static_cast<f32>(at.y) + 5.0f, static_cast<f32>(at.z), 0, 0, 0,
                               ENBOX_PARAMS(ENBOX_TYPE_SMALL, GI_RECOVERY_HEART, flag));
    Log("MaybeSpawnChest room " + std::to_string(room) + (chest ? " spawned" : " FAILED to spawn"));
    if (chest != nullptr) {
        int item = ChestItemFor(roll);
        if (chest->init == nullptr) {
            // The chest was set up the moment it was spawned: its contents can be changed right away
            reinterpret_cast<EnBox*>(chest)->getItemId = item;
        } else {
            chestItems[chest] = item; // set once it has initialised (see the OnActorInit hook)
        }
        Log("Chest holds item " + std::to_string(item) + (chest->init == nullptr ? " (set at once)" : " (pending)"));
        Notify("A chest appears!");
    }
}

void ClearRoom(PlayState* play, int room) {
    Log("ClearRoom " + std::to_string(room));
    session.rooms[room] = RoomState::Cleared;
    session.fightingRoom = -1;
    session.enemies.clear();
    SetDoors(room, true);
    GrantReward(play, room);
    MaybeSpawnChest(play, room);
    if (WornPerk().clearHeal) {
        Health_ChangeBy(play, WornPerk().clearHeal);
    }
    if (WornPerk().clearMagic) {
        Magic_Add(play, WornPerk().clearMagic);
    }
    if (session.dungeon.layout.rooms[room].kind == RoomKind::Key) {
        Notify("You found the boss key.");
        OpenGates(GateKind::Key);
    }
}

// ---- original boss rooms -----------------------------------------------------------------------

u16 ArenaEntrance(RealBoss boss) {
    return boss == RealBoss::Odolwa ? ENTRANCE(ODOLWAS_LAIR, 0) : ENTRANCE(GOHTS_LAIR, 0);
}

s16 ArenaScene(RealBoss boss) {
    return boss == RealBoss::Odolwa ? SCENE_MITURIN_BS : SCENE_HAKUGIN_BS;
}

// Lends whatever the fight is built around, so that no run can become unwinnable
void LendForBoss(PlayState* play, RealBoss boss) {
    auto& info = gSaveContext.save.saveInfo;
    info.playerData.magic = MAGIC_NORMAL_METER;
    lentGoron = false;
    if (boss != RealBoss::Goht) {
        return;
    }
    if (INV_CONTENT(ITEM_MASK_GORON) != ITEM_MASK_GORON) {
        lentGoron = true;
        INV_CONTENT(ITEM_MASK_GORON) = ITEM_MASK_GORON;
    }
    bool equipped = false;
    for (int b = EQUIP_SLOT_C_LEFT; b <= EQUIP_SLOT_C_RIGHT; b++) {
        equipped |= info.equips.buttonItems[0][b] == ITEM_MASK_GORON;
    }
    buttonBeforeLoan = ITEM_NONE;
    if (!equipped) {
        buttonBeforeLoan = info.equips.buttonItems[0][EQUIP_SLOT_C_LEFT];
        EquipButton(EQUIP_SLOT_C_LEFT, ITEM_MASK_GORON);
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_LEFT);
    }
    Notify("The mountain lends you the Goron Mask. Press C-Left.");
}

void ReturnLoans(PlayState* play) {
    auto& info = gSaveContext.save.saveInfo;
    if (info.equips.buttonItems[0][EQUIP_SLOT_C_LEFT] == ITEM_MASK_GORON && (lentGoron || buttonBeforeLoan != ITEM_NONE)) {
        EquipButton(EQUIP_SLOT_C_LEFT, static_cast<ItemId>(buttonBeforeLoan));
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_LEFT);
    }
    if (lentGoron) {
        INV_CONTENT(ITEM_MASK_GORON) = ITEM_NONE;
        lentGoron = false;
    }
    buttonBeforeLoan = ITEM_NONE;
    gSaveContext.save.playerForm = PLAYER_FORM_HUMAN; // takes effect when the next floor loads
    gSaveContext.save.equippedMask = PLAYER_MASK_NONE;
}

void EnterArena(PlayState* play, RealBoss boss) {
    session.arena = boss;
    session.bossBeaten = false;
    arenaFrames = warpFrames = magicTimer = 0;
    pendingMusic = false; // the boss room brings its own
    // The boss must be alive again, and its long introduction is skipped
    CLEAR_WEEKEVENTREG(WEEKEVENTREG_CLEARED_WOODFALL_TEMPLE);
    CLEAR_WEEKEVENTREG(WEEKEVENTREG_CLEARED_SNOWHEAD_TEMPLE);
    SET_EVENTINF(EVENTINF_INTRO_CS_WATCHED_ODOLWA);
    SET_EVENTINF(EVENTINF_INTRO_CS_WATCHED_GOHT);
    memset(gSaveContext.cycleSceneFlags, 0, sizeof(gSaveContext.cycleSceneFlags));
    memset(gSaveContext.save.saveInfo.permanentSceneFlags, 0,
           sizeof(gSaveContext.save.saveInfo.permanentSceneFlags));
    LendForBoss(play, boss);
    Transition(play, ArenaEntrance(boss));
}

void OnBossDefeated() {
    if (!session.active || session.arena == RealBoss::None || session.bossBeaten) {
        return;
    }
    session.bossBeaten = true;
    int reward = session.dungeon.content[session.dungeon.layout.boss].amount;
    meta.timeShards += reward;
    meta.victories++;
    SaveMeta();
    Notify("Boss defeated! +" + std::to_string(reward) + " Time Shards");
}

void LeaveArena(PlayState* play) {
    ReturnLoans(play);
    NextFloor(play);
}

bool ExitHasAppeared(PlayState* play) {
    for (int category = 0; category < ACTORCAT_MAX; category++) {
        for (Actor* a = play->actorCtx.actorLists[category].first; a != nullptr; a = a->next) {
            if (a->id == ACTOR_DOOR_WARP1) {
                return true;
            }
        }
    }
    return false;
}

void UpdateArena(PlayState* play) {
    gSaveContext.save.time = CLOCK_TIME(12, 0);
    if (!session.bossBeaten) {
        // Keep magic obtainable so a lent mask never runs dry
        if (gSaveContext.save.saveInfo.playerData.magic < 8 && ++magicTimer >= 20 * 8) {
            magicTimer = 0;
            Item_DropCollectible(play, &GET_PLAYER(play)->actor.world.pos, ITEM00_MAGIC_JAR_BIG);
        }
        return;
    }
    // Move on a few seconds after the exit appears (time to take the heart), or after a minute
    if (ExitHasAppeared(play)) {
        warpFrames++;
    }
    if (++arenaFrames >= 20 * 60 || warpFrames >= 20 * 8) {
        LeaveArena(play);
    }
}

void EnterRoom(PlayState* play, int room) {
    if (session.newGame && room == session.dungeon.layout.boss && BossForFloor(session.floor) != RealBoss::None) {
        session.rooms[room] = RoomState::Fighting;
        EnterArena(play, BossForFloor(session.floor));
        return;
    }
    // Deeper floors and later "days" add enemies to rooms that have not been visited yet
    session.dungeon.content[room] =
        GenerateRoomContent(session.dungeon, room, Escalation(session.floor, session.day));
    const RoomContent& content = session.dungeon.content[room];
    LoadObjects(play);
    session.enemies.clear();
    wakeFrames.clear();
    Log("EnterRoom " + std::to_string(room) + " enemies " + std::to_string(content.enemies.size()));
    for (const auto& enemy : content.enemies) {
        ActorChoice choice = ActorFor(enemy.type);
        Player* player = GET_PLAYER(play);
        Vec3f at = { static_cast<f32>(enemy.x), static_cast<f32>(enemy.y), static_cast<f32>(enemy.z) };
        s16 yaw = Math_Vec3f_Yaw(&at, &player->actor.world.pos);
        Actor* actor = Actor_Spawn(&play->actorCtx, play, choice.id, enemy.x, enemy.y + 10, enemy.z, 0, yaw, 0,
                                   choice.params);
        if (actor != nullptr) {
            session.enemies.insert(actor);
            wakeFrames[actor] = 0;
        }
    }
    // Shops sell an upgrade decided when you first walk in
    for (size_t i = 0; i < content.offers.size(); i++) {
        Rng rng = Rng::Stream(session.dungeon.seed, 5, room);
        if (content.offers[i].kind == OfferKind::Item) {
            session.upgrades.Pick(rng, OwnedMasks(), session.offerItem[room][i]);
        }
    }
    if (session.enemies.empty()) {
        ClearRoom(play, room);
        return;
    }
    SetDoors(room, false);
    Audio_PlaySfx(NA_SE_SY_ERROR);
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

// ---- shops and deals ---------------------------------------------------------------------------

// Describes the offer, and takes payment if the player presses A
void UseOffer(PlayState* play, int room, size_t index, bool buy) {
    const Offer& offer = session.dungeon.content[room].offers[index];
    auto& data = gSaveContext.save.saveInfo.playerData;
    Upgrade item = session.offerItem[room][index];
    std::string name;
    bool possible = true;
    switch (offer.kind) {
        case OfferKind::Heal:
            name = "Red Potion: full health";
            possible = data.health < data.healthCapacity;
            break;
        case OfferKind::Bombs:
            name = "Bombs (20)";
            break;
        case OfferKind::Item:
            possible = session.upgrades.CanTake(item);
            name = possible ? std::string(Info(item).name) + ": " + Info(item).description : "Sold out";
            break;
        case OfferKind::Pick:
            possible = session.upgrades.CanTake(item);
            name = std::string("[") + RarityName(Info(item).rarity) + "] " + Info(item).name + ": " +
                   Info(item).description;
            break;
        case OfferKind::FairyDeal:
            item = Upgrade::FairysKiss;
            possible = session.upgrades.CanTake(item);
            name = std::string("Great Fairy: ") + Info(item).name + ", " + Info(item).description;
            break;
        case OfferKind::SalesmanDeal:
            item = Upgrade::FierceEcho;
            possible = session.upgrades.CanTake(item);
            name = std::string("Happy Mask Salesman: ") + Info(item).name + ", " + Info(item).description;
            break;
        case OfferKind::Unlock: {
            const UnlockInfo& info = Info(static_cast<Unlock>(offer.unlock));
            name = std::string(info.name) + ": " + info.description;
            break;
        }
    }
    int cost = offer.kind == OfferKind::Unlock ? offer.price : DiscountedPrice(offer.price, WornPerk());
    std::string price = offer.heartPrice ? "costs 1 heart container" : std::to_string(cost) + " rupees";
    bool affordable = offer.heartPrice ? data.healthCapacity >= 0x20
                                       : data.rupees + gSaveContext.rupeeAccumulator >= cost;
    if (offer.kind == OfferKind::Pick) {
        price = "free, choose one of three";
    }
    if (offer.kind == OfferKind::Unlock) {
        price = std::to_string(offer.price) + " Time Shards, you have " + std::to_string(meta.timeShards);
        affordable = meta.CanBuy(static_cast<Unlock>(offer.unlock));
    }
    session.prompt = name + "  (" + price + ")" +
                     (!possible     ? " - not needed"
                      : !affordable ? " - you cannot afford it"
                                    : " - press A");
    if (!buy || !possible || !affordable) {
        return;
    }

    if (offer.kind == OfferKind::Unlock) {
        Unlock u = static_cast<Unlock>(offer.unlock);
        if (meta.Buy(u)) {
            SaveMeta();
            GrantUnlock(play, u);
            RefreshButtons(play);
            Audio_PlayFanfare(NA_BGM_GET_ITEM);
            Notify(std::string("Unlocked for good: ") + Info(u).name);
            StockCamp(); // replaces `offer`
        }
        return;
    }

    session.offerTaken[room][index] = true;
    if (offer.kind == OfferKind::Pick) {
        for (size_t i = 0; i < session.offerTaken[room].size(); i++) {
            session.offerTaken[room][i] = true;
        }
        ApplyUpgrade(play, item);
        return;
    }
    if (offer.heartPrice) {
        data.healthCapacity -= 0x10;
        data.health = std::min<s16>(data.health, data.healthCapacity);
    } else {
        Rupees_ChangeBy(-cost);
    }
    if (offer.kind == OfferKind::Heal) {
        Health_ChangeBy(play, 0x140);
        Audio_PlayFanfare(NA_BGM_GET_ITEM);
    } else if (offer.kind == OfferKind::Bombs) {
        GiveLoadoutItem(play, ITEM_BOMB_BAG_20, ITEM_BOMB); // bag first time, refill afterwards
        AMMO(ITEM_BOMB) = CUR_CAPACITY(UPG_BOMB_BAG);
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_LEFT);
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_DOWN);
        Interface_LoadItemIconImpl(play, EQUIP_SLOT_C_RIGHT);
        Audio_PlayFanfare(NA_BGM_GET_ITEM);
    } else {
        ApplyUpgrade(play, item);
    }
}

void UpdatePads(PlayState* play, const Tile* tile) {
    session.prompt.clear();
    if (tile == nullptr || tile->room < 0) {
        return;
    }
    int room = tile->room;
    Player* player = GET_PLAYER(play);
    int tx = static_cast<int>((player->actor.world.pos.x - TileWorld(0)) / kTileUnits);
    int tz = static_cast<int>((player->actor.world.pos.z - TileWorld(0)) / kTileUnits);
    const auto& offers = session.dungeon.content[room].offers; // UseOffer may restock it
    for (size_t i = 0; i < offers.size(); i++) {
        bool ready = offers[i].kind != OfferKind::Pick || session.rooms[room] == RoomState::Cleared;
        if (ready && offers[i].tx == tx && offers[i].tz + 1 == tz && !session.offerTaken[room][i]) {
            bool buy = CHECK_BTN_ALL(play->state.input[0].press.button, BTN_A) &&
                       fabsf(player->actor.speed) < 1.0f;
            UseOffer(play, room, i, buy);
            break;
        }
    }
}

// Effects of upgrades that trigger when a monster dies
void ApplyKills(PlayState* play) {
    std::vector<Vec3> kills;
    kills.swap(session.pendingKills);
    for (const Vec3& at : kills) {
        KillEffect effect = session.upgrades.OnKill(CurrentForm());
        if (WornPerk().rupeesPerKill) {
            Rupees_ChangeBy(WornPerk().rupeesPerKill);
        }
        if (effect.heal) {
            Health_ChangeBy(play, effect.heal);
        }
        if (effect.magic) {
            Magic_Add(play, effect.magic);
        }
        if (effect.explode) {
            Player* player = GET_PLAYER(play);
            player->invincibilityTimer = -20; // your own trick does not hurt you
            Actor* bomb = Actor_Spawn(&play->actorCtx, play, ACTOR_EN_BOM, at.x, at.y + 20.0f, at.z, 0, 0, 0,
                                      BOMB_TYPE_BODY);
            if (bomb != nullptr) {
                reinterpret_cast<EnBom*>(bomb)->timer = 0;
            }
        }
    }
}

// Some monsters stay around after they are beaten: ChuChus reform from their puddle, and a cut
// Deku Baba lies there as a stick to pick up. Neither may hold the doors shut.
void SweepBeaten() {
    for (Actor* actor : session.enemies) {
        if (actor->init != nullptr || actor->update == nullptr || actor->colChkInfo.health != 0) {
            continue;
        }
        if (actor->id == ACTOR_EN_SLIME) {
            // Hidden means the death animation and item drop are done and it is waiting to reform
            if (actor->draw == nullptr) {
                Actor_Kill(actor); // counted as a kill when it is destroyed
            }
        } else if (actor->category != ACTORCAT_ENEMY) {
            // Leave the leftovers in the world, but stop counting them
            session.pendingKills.push_back({ actor->world.pos.x, actor->world.pos.y, actor->world.pos.z });
            session.enemies.erase(actor);
            return; // the set changed; the rest are checked next frame
        }
    }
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
            if (session.newGame) {
                NextFloor(play);
            } else {
                ReturnToTown(play, "Expedition complete.");
            }
        }
        return;
    }

    const Tile* tile = TileUnder(player->actor.world.pos);
    bool grounded = player->actor.bgCheckFlags & BGCHECKFLAG_GROUND;
    if (tile != nullptr && tile->room >= 0 && session.fightingRoom < 0 &&
        session.rooms[tile->room] == RoomState::Unvisited) {
        EnterRoom(play, tile->room);
    }

    CheckCrackedWalls(play);
    UpdatePads(play, tile);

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
    if (requests.start && !(session.active && session.newGame)) {
        StartRun(play, requests.start->first, requests.start->second);
        requests.start.reset();
    }
    if (!session.active) {
        requests.abandon = requests.forceClear = false;
        return;
    }
    if (requests.abandon) {
        requests.abandon = false;
        if (session.newGame) {
            pendingRestart = true;
        } else {
            ReturnToTown(play, "Expedition abandoned.");
            return;
        }
    }
    // Once a scene change is under way the old scene only fades out: run no more game logic in it,
    // or it would fight, warp or restart again on every one of those frames
    if (sceneLeaving) {
        // Safety net: a scene change that never reached a new scene must not freeze the run logic for good
        if (++sceneLeavingFrames > 600) {
            Log("sceneLeaving watchdog released");
            sceneLeaving = false;
        }
        return;
    }
    sceneLeavingFrames = 0;
    // Death: end the run once Link has fallen. A bottled fairy revives him first, as usual.
    // Every state from the fade-out up to the fairy revival counts: the game moves on from the fade-out
    // as soon as the jingle is over, and by then the vanilla reload of this floor would already be on its way.
    if (play->gameOverCtx.state >= GAMEOVER_DEATH_FADE_OUT && play->gameOverCtx.state < GAMEOVER_REVIVE_START) {
        // Like vanilla, let the game-over jingle finish first
        if (play->gameOverCtx.state == GAMEOVER_DEATH_FADE_OUT &&
            AudioSeq_GetActiveSeqId(SEQ_PLAYER_FANFARE) == NA_BGM_GAME_OVER) {
            return;
        }
        Log("Death detected, game over state " + std::to_string(play->gameOverCtx.state) + " floor " +
            std::to_string(session.floor));
        if (session.newGame) {
            RestartNewGame(play, RandomSeed(), "You fell. A new run begins.");
        } else {
            ReturnToTown(play, "You fell. Time Shards and unlocks are safe.");
        }
        return;
    }
    if (play->transitionTrigger != TRANS_TRIGGER_OFF) {
        // The boss room's blue warp would lead into the story: send it to the next floor instead
        if (session.arena != RealBoss::None && session.bossBeaten && play->sceneId == ArenaScene(session.arena) &&
            play->nextEntrance != ENTRANCE(GROTTOS, 0)) {
            LeaveArena(play);
        }
        return;
    }
    if (session.newGame) {
        uint32_t chosen = requests.start ? requests.start->second : 0;
        requests.start.reset();
        if (chosen || pendingRestart) {
            pendingRestart = false;
            RestartNewGame(play, chosen ? chosen : RandomSeed(), "A new run begins.");
            return;
        }
    }
    if (session.arena != RealBoss::None && play->sceneId == ArenaScene(session.arena)) {
        if (requests.forceClear) { // escape hatch: skip a boss that misbehaves
            requests.forceClear = false;
            LeaveArena(play);
        } else if (play->pauseCtx.state == PAUSE_STATE_OFF && play->gameOverCtx.state == GAMEOVER_INACTIVE) {
            UpdateArena(play);
        }
        return;
    }
    if (play->sceneId != kHostScene) {
        return;
    }
    if (pendingLoadout) {
        pendingLoadout = false;
        ApplyLoadout(play);
        RefreshButtons(play);
        Notify("Seed " + std::to_string(session.runSeed) + ". Spend Time Shards on the gold pads.");
    }
    if (pendingMusic && play->transitionMode == TRANS_MODE_OFF) {
        pendingMusic = false;
        SEQCMD_PLAY_SEQUENCE(SEQ_PLAYER_BGM_MAIN, 0,
                             session.dungeon.region == Region::Woodfall ? NA_BGM_WOODFALL_TEMPLE
                                                                        : NA_BGM_SNOWHEAD_TEMPLE);
    }
    if (requests.forceClear) {
        requests.forceClear = false;
        if (session.fightingRoom >= 0) {
            for (Actor* actor : std::set<Actor*>(session.enemies)) {
                session.enemies.erase(actor); // skipped monsters do not count as kills
                Actor_Kill(actor);
            }
            ClearRoom(play, session.fightingRoom);
        }
    }
    if (play->pauseCtx.state != PAUSE_STATE_OFF || play->gameOverCtx.state != GAMEOVER_INACTIVE) {
        return;
    }
    SweepBeaten();
    ApplyKills(play);
    // Slow regeneration from some masks
    static int perkTicks = 0;
    if (++perkTicks >= 60) {
        perkTicks = 0;
        static int seconds = 0;
        seconds++;
        const MaskPerk& perk = WornPerk();
        if (perk.healthEverySeconds && seconds % perk.healthEverySeconds == 0) {
            Health_ChangeBy(play, 4);
        }
        if (perk.magicEverySeconds && seconds % perk.magicEverySeconds == 0) {
            Magic_Add(play, 6);
        }
    }
    UpdateDungeon(play);
    if (session.active && session.fightingRoom >= 0 && session.enemies.empty()) {
        ClearRoom(play, session.fightingRoom);
    }
}

void OnSceneInit(s8 sceneId, s8 spawnNum) {
    sceneLeaving = false;
    wakeFrames.clear();
    chestItems.clear();
    if (!session.active) {
        return;
    }
    if (session.arena != RealBoss::None && sceneId == ArenaScene(session.arena)) {
        return;
    }
    if (sceneId != kHostScene) {
        if (session.newGame) {
            pendingRestart = true; // there is nowhere else to be
        } else {
            EndRun("You left the dungeon; the expedition is over.");
        }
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
    play->actorCtx.sceneFlags.chest = 0;
    chestItems.clear();
    // Reloading the scene (e.g. after a void out) restarts any unfinished fight
    session.enemies.clear();
    if (session.fightingRoom >= 0) {
        session.rooms[session.fightingRoom] = RoomState::Unvisited;
        session.fightingRoom = -1;
    }
    session.pendingKills.clear();
    // Collision is allocated with everything raised; now lower the doors and reopen opened gates
    const auto& gates = session.dungeon.geometry.mesh.gates;
    for (size_t g = 0; g < gates.size(); g++) {
        SetGate(g, gates[g].kind == GateKind::Door || session.gatesOpen[g]);
    }
    LoadObjects(play);
}

void RegisterRoguelite() {
    auto* gi = GameInteractor::Instance;
    RegisterNpcs();
    gi->RegisterGameHook<GameInteractor::OnGameStateUpdate>(OnFrame);
    gi->RegisterGameHook<GameInteractor::OnSceneInit>(OnSceneInit);
    // The chest's item field is too small for masks, so set the real contents once it has initialised
    gi->RegisterGameHook<GameInteractor::OnActorInit>([](Actor* actor) {
        auto it = chestItems.find(actor);
        if (it != chestItems.end() && actor->id == ACTOR_EN_BOX) {
            reinterpret_cast<EnBox*>(actor)->getItemId = it->second;
        }
    });
    gi->RegisterGameHook<GameInteractor::OnActorDestroy>([](Actor* actor) { chestItems.erase(actor); });
    // Runs after the distance to Link is worked out and just before a monster acts: for its first
    // few frames pretend Link is close, so it starts hunting instead of waiting to be approached
    gi->RegisterGameHook<GameInteractor::ShouldActorUpdate>([](Actor* actor, bool* should) {
        auto it = wakeFrames.find(actor);
        if (it == wakeFrames.end() || actor->init != nullptr) {
            return;
        }
        if (++it->second > 3) {
            wakeFrames.erase(it);
            return;
        }
        if (!WornPerk().calmEnemies && actor->xzDistToPlayer > 90.0f) {
            actor->xzDistToPlayer = 90.0f;
            actor->xyzDistToPlayerSq = SQ(actor->xzDistToPlayer) + SQ(actor->playerHeightRel);
        }
        if (actor->id == ACTOR_EN_IK) { // Iron Knuckles only wake when struck
            reinterpret_cast<EnIk*>(actor)->colliderCylinder.base.acFlags |= AC_HIT;
        }
    });
    gi->RegisterGameHook<GameInteractor::OnBossDefeated>([](s16 actorId) { OnBossDefeated(); });
    gi->RegisterGameHook<GameInteractor::AfterRoomSceneCommands>(OnRoomLoaded);
    gi->RegisterGameHook<GameInteractor::OnActorDestroy>([](Actor* actor) {
        if (session.enemies.erase(actor) && session.active && gPlayState != nullptr &&
            gPlayState->transitionTrigger == TRANS_TRIGGER_OFF &&
            gPlayState->transitionMode == TRANS_MODE_OFF) { // not merely unloading the scene
            session.pendingKills.push_back({ actor->world.pos.x, actor->world.pos.y, actor->world.pos.z });
        }
    });
    // Song of Time or a save reload during a run would persist temporary items: end the run first
    gi->RegisterGameHook<GameInteractor::BeforeEndOfCycleSave>([]() {
        if (session.newGame) {
            pendingRestart = true;
        } else {
            EndRun("Time rewound; expedition lost.");
        }
    });
    gi->RegisterGameHook<GameInteractor::OnConsoleLogoUpdate>([]() {
        if (NewGameEnabled() && reinterpret_cast<ConsoleLogoState*>(gGameState)->exit) {
            BootNewGame();
        }
    });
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
                *damage += session.upgrades.DamageBonus(CurrentForm());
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
    ApplyPendingFloor();
    Log("OverrideCollision: building floor " + std::to_string(session.floor));
    collision.Build(session.dungeon);
    BuildRoomModel();
    Log("OverrideCollision: built");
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

extern "C" int Roguelite_WornMask(void) {
    return Roguelite::WornMaskIndex();
}

extern "C" int Roguelite_IsRunActive(void) {
    return session.active;
}
