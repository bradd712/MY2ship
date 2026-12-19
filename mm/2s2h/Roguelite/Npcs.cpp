#include "Npcs.h"
#include "Session.h"
#include "core/Textures.h"
#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/Enhancements/FrameInterpolation/FrameInterpolation.h"
#include <libultraship/libultraship.h>

#include <memory>
#include <vector>

extern "C" {
#include "global.h"
#include "functions.h"
#include "variables.h"
#include "objects/object_dy_obj/object_dy_obj.h"
#include "objects/object_osn/object_osn.h"
#include "objects/object_rsn/object_rsn.h"
#include "objects/object_kbt/object_kbt.h"
#include "objects/object_kgy/object_kgy.h"
#include "objects/object_trt/object_trt.h"
#include "objects/object_fsn/object_fsn.h"
}

namespace Roguelite {
namespace {

enum class Model { GreatFairy, MaskSalesman, BombShopkeeper, Zubora, Gabora, Kotake, TradingPost };

struct ModelInfo {
    const char* skeleton;
    const char* anim;
    float scale;
    int hiddenLimb; // -1 for none
};

ModelInfo InfoFor(Model m) {
    switch (m) {
        case Model::GreatFairy:
            return { gGreatFairySkel, gGreatFairyShowingItemAnim, 0.01f, -1 };
        case Model::MaskSalesman:
            return { gHappyMaskSalesmanSkel, gHappyMaskSalesmanIdleAnim, 0.01f, -1 };
        case Model::BombShopkeeper:
            return { gBombShopkeeperSkel, gBombShopkeeperWalkAnim, 0.01f, -1 };
        case Model::Zubora:
            return { object_kbt_Skel_00DEE8, object_kbt_Anim_002710, 0.01f, OBJECT_KBT_LIMB_0E };
        case Model::Gabora:
            return { object_kgy_Skel_00F910, object_kgy_Anim_004B98, 0.01f, OBJECT_KGY_LIMB_11 };
        case Model::Kotake:
            return { gKotakeSkel, gKotakeIdleAnim, 0.008f, KOTAKE_LIMB_BROOM };
        case Model::TradingPost:
            return { gFsnSkel, gFsnIdleAnim, 0.01f, FSN_LIMB_TOUPEE };
    }
    return { gFsnSkel, gFsnIdleAnim, 0.01f, -1 };
}

constexpr int kMaxLimbs = 100;

struct Npc {
    Model model;
    Vec3f pos;
    float scale;
    SkelAnime skelAnime;
    Vec3s joints[kMaxLimbs];
    Vec3s morph[kMaxLimbs];
};

std::vector<std::unique_ptr<Npc>> npcs;
std::vector<int> built; // what `npcs` was made from, to notice changes
int hiddenLimb = -1;    // for the limb callback while drawing

bool Enabled() {
    return CVarGetInteger("gRoguelite.Shopkeepers", 1) != 0;
}

struct Wanted {
    Model model;
    Vec3f pos;
    float scale;
};

// Who should be standing around on this floor right now
std::vector<Wanted> WantedNpcs() {
    const Session& s = GetSession();
    std::vector<Wanted> wanted;
    if (!Enabled() || !s.active || s.arena != RealBoss::None || gPlayState == nullptr ||
        gPlayState->sceneId != SCENE_KAKUSIANA) {
        return wanted;
    }
    for (size_t i = 0; i < s.dungeon.layout.rooms.size(); i++) {
        const Roguelite::Room& room = s.dungeon.layout.rooms[i];
        const auto& offers = s.dungeon.content[i].offers;
        // A shop keeps its item secret until you walk in
        if (s.rooms[i] == RoomState::Unvisited) {
            continue;
        }
        if (room.kind == RoomKind::Rest) { // a Great Fairy floats over every fairy fountain
            float cx = static_cast<float>(TileWorld(CentreTile(room.gx)) + kTileUnits / 2);
            float cz = static_cast<float>(TileWorld(CentreTile(room.gz)) + kTileUnits / 2);
            wanted.push_back({ Model::GreatFairy, { cx, static_cast<float>(room.height) + 150.0f, cz }, 1.1f });
            continue;
        }
        if (offers.empty()) {
            continue;
        }
        auto add = [&](Model model, float x, float z, float scale) {
            float hover = model == Model::GreatFairy ? 40.0f : 0.0f; // fairies float
            wanted.push_back({ model, { x, room.height + hover, z }, scale });
        };
        auto centreX = [](int tx) { return static_cast<float>(TileWorld(tx) + kTileUnits / 2); };
        if (room.camp) { // the starting room is the Great Fairy's fountain
            add(Model::GreatFairy, centreX(CentreTile(room.gx)), centreX(CentreTile(room.gz) - 3), 1.3f);
            continue;
        }
        for (size_t o = 0; o < offers.size(); o++) {
            // Reward pads only get their fairy once the fight is won and while the choice is open
            if (offers[o].kind == OfferKind::Pick && (s.rooms[i] != RoomState::Cleared || s.offerTaken[i][o])) {
                continue;
            }
            float x = centreX(offers[o].tx), z = centreX(offers[o].tz - 1);
            switch (KeeperFor(offers[o].kind, s.offerItem[i][o])) {
                case Keeper::GreatFairy:
                    add(Model::GreatFairy, x, z, 0.6f);
                    break;
                case Keeper::MaskSalesman:
                    add(Model::MaskSalesman, x, z, 1.0f);
                    break;
                case Keeper::BombShopkeeper:
                    add(Model::BombShopkeeper, x, z, 1.0f);
                    break;
                case Keeper::Smiths:
                    add(Model::Zubora, x - 45.0f, z, 1.0f);
                    add(Model::Gabora, x + 45.0f, z, 1.0f);
                    break;
                case Keeper::Kotake:
                    add(Model::Kotake, x, z, 1.0f);
                    break;
                case Keeper::TradingPost:
                    add(Model::TradingPost, x, z, 1.0f);
                    break;
            }
        }
    }
    return wanted;
}

void Update() {
    PlayState* play = gPlayState;
    std::vector<Wanted> wanted = WantedNpcs();
    std::vector<int> key;
    for (const Wanted& w : wanted) {
        key.insert(key.end(), { static_cast<int>(w.model), static_cast<int>(w.pos.x), static_cast<int>(w.pos.z) });
    }
    if (key != built) {
        built = key;
        npcs.clear();
        for (const Wanted& w : wanted) {
            auto npc = std::make_unique<Npc>();
            ModelInfo info = InfoFor(w.model);
            npc->model = w.model;
            npc->pos = w.pos;
            npc->scale = info.scale * w.scale;
            SkelAnime_InitFlex(play, &npc->skelAnime, (FlexSkeletonHeader*)info.skeleton,
                               (AnimationHeader*)info.anim, npc->joints, npc->morph, kMaxLimbs);
            npcs.push_back(std::move(npc));
        }
        return;
    }
    if (play != nullptr && play->pauseCtx.state == PAUSE_STATE_OFF) {
        for (auto& npc : npcs) {
            SkelAnime_Update(&npc->skelAnime);
        }
    }
}

s32 OverrideLimb(PlayState* play, s32 limbIndex, Gfx** dList, Vec3f* pos, Vec3s* rot, Actor* thisx) {
    if (limbIndex == hiddenLimb) {
        *dList = nullptr;
    }
    return false;
}

void PostLimb(PlayState* play, s32 limbIndex, Gfx** dList, Vec3s* rot, Actor* thisx) {
}

} // namespace
} // namespace Roguelite

// OPEN_DISPS declares functions where it is used, so anything using it has to be at global scope
using namespace Roguelite;

// The eyes, mouths and colours that each model expects to find in the RSP segments
static void SetFace(PlayState* play, Model model) {
    OPEN_DISPS(play->state.gfxCtx);
    auto segment = [&](int number, const char* texture) {
        gSPSegment(POLY_OPA_DISP++, number, (uintptr_t)Lib_SegmentedToVirtual((void*)texture));
    };
    switch (model) {
        case Model::GreatFairy:
            AnimatedMat_DrawStepOpa(play, (AnimatedMaterial*)Lib_SegmentedToVirtual((void*)gGreatFairyAppearenceTexAnim),
                                    0);
            segment(0x09, gGreatFairyMouthClosedTex);
            break;
        case Model::MaskSalesman:
            segment(0x08, gHappyMaskSalesmanEyeClosedHappyTex);
            segment(0x09, gHappyMaskSalesmanSmileTex);
            gDPSetEnvColor(POLY_OPA_DISP++, 255, 255, 255, 255);
            Scene_SetRenderModeXlu(play, 0, 1);
            break;
        case Model::BombShopkeeper:
            segment(0x08, gBombShopkeeperEyeTex);
            break;
        case Model::Zubora:
            segment(0x08, object_kbt_Tex_00B5B8);
            segment(0x09, object_kbt_Tex_00A5B8);
            break;
        case Model::Gabora:
            AnimatedMat_Draw(play, (AnimatedMaterial*)Lib_SegmentedToVirtual((void*)object_kgy_Matanimheader_00EE58));
            break;
        case Model::Kotake:
            segment(0x08, gKotakeEyeOpenTex);
            segment(0x09, gKotakeEyeOpenTex);
            break;
        case Model::TradingPost:
            segment(0x08, gFsnEyeOpenTex);
            segment(0x09, gFsnEyeOpenTex);
            break;
    }
    CLOSE_DISPS(play->state.gfxCtx);
}

static void DrawNpcs() {
    PlayState* play = gPlayState;
    if (play == nullptr || npcs.empty() || !Enabled() || play->sceneId != SCENE_KAKUSIANA) {
        return;
    }
    Vec3f player = GET_PLAYER(play)->actor.world.pos;
    for (auto& npc : npcs) {
        FrameInterpolation_RecordOpenChild(npc.get(), 0);
        OPEN_DISPS(play->state.gfxCtx);
        Gfx_SetupDL25_Opa(play->state.gfxCtx);
        Lights* lights = LightContext_NewLights(&play->lightCtx, play->state.gfxCtx);
        Lights_BindAll(lights, play->lightCtx.listHead, &npc->pos, play);
        Lights_Draw(lights, play->state.gfxCtx);
        CLOSE_DISPS(play->state.gfxCtx);

        SetFace(play, npc->model);
        // Everyone turns to face the customer
        Matrix_Translate(npc->pos.x, npc->pos.y, npc->pos.z, MTXMODE_NEW);
        Matrix_RotateYS(Math_Vec3f_Yaw(&npc->pos, &player), MTXMODE_APPLY);
        Matrix_Scale(npc->scale, npc->scale, npc->scale, MTXMODE_APPLY);
        hiddenLimb = InfoFor(npc->model).hiddenLimb;
        SkelAnime_DrawFlexOpa(play, npc->skelAnime.skeleton, npc->skelAnime.jointTable, npc->skelAnime.dListCount,
                              OverrideLimb, PostLimb, nullptr);
        FrameInterpolation_RecordCloseChild();
    }
}

namespace Roguelite {

void RegisterNpcs() {
    auto* gi = GameInteractor::Instance;
    gi->RegisterGameHook<GameInteractor::OnGameStateUpdate>(Update);
    gi->RegisterGameHook<GameInteractor::OnPlayDrawWorldEnd>(::DrawNpcs);
    gi->RegisterGameHook<GameInteractor::OnSceneInit>([](s8 sceneId, s8 spawnNum) {
        npcs.clear(); // skeletons must be set up again in the new scene
        built.clear();
    });
}

} // namespace Roguelite
