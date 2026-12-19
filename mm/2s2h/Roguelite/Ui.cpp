// Menu page (Enhancements > Roguelite) and the in-dungeon status window.
#include "Ui.h"
#include "Session.h"
#include "Roguelite.h"
#include "core/MaskPerks.h"
#include "2s2h/BenGui/BenMenu.h"
#include "2s2h/ShipInit.hpp"
#include <imgui.h>
#include <random>

namespace BenGui {
extern std::shared_ptr<BenMenu> mBenMenu;
}

namespace Roguelite {
namespace {

void DrawMap(const Session& s, float cell) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 origin = ImGui::GetCursorScreenPos();
    auto centre = [&](const Roguelite::Room& r) {
        return ImVec2(origin.x + (r.gx + 0.5f) * cell, origin.y + (r.gz + 0.5f) * cell);
    };
    // Rooms appear once visited, plus their neighbours
    std::vector<bool> known(s.rooms.size(), false);
    for (const auto& l : s.dungeon.layout.links) {
        if (s.rooms[l.a] != RoomState::Unvisited) {
            known[l.a] = known[l.b] = true;
        }
        if (s.rooms[l.b] != RoomState::Unvisited) {
            known[l.a] = known[l.b] = true;
        }
    }
    for (const auto& l : s.dungeon.layout.links) {
        if (known[l.a] && known[l.b] && l.gate != GateKind::Secret) {
            draw->AddLine(centre(s.dungeon.layout.rooms[l.a]), centre(s.dungeon.layout.rooms[l.b]),
                          IM_COL32(150, 150, 150, 255), 3.0f);
        }
    }
    const MaskPerk& worn = PerkForMask(Roguelite_WornMask());
    bool lens = s.upgrades.Get(Upgrade::LensOfTruth) > 0 || worn.revealMap;
    for (size_t i = 0; lens && i < s.rooms.size(); i++) {
        known[i] = true; // the Lens of Truth shows every room
    }
    for (size_t i = 0; i < s.rooms.size(); i++) {
        // A secret stays off the map until its wall is broken (or you hold the Lens of Truth)
        bool hidden = !lens && s.dungeon.layout.rooms[i].kind == RoomKind::Secret;
        for (size_t g = 0; !lens && g < s.gatesOpen.size(); g++) {
            if (s.dungeon.geometry.mesh.gates[g].kind == GateKind::Secret && s.gatesOpen[g]) {
                hidden = false;
            }
        }
        if (!known[i] || hidden) {
            continue;
        }
        const Roguelite::Room& r = s.dungeon.layout.rooms[i];
        ImVec2 c = centre(r);
        float h = cell * 0.32f;
        ImU32 color = s.rooms[i] == RoomState::Cleared ? IM_COL32(70, 140, 80, 255) : IM_COL32(80, 80, 90, 255);
        if (s.rooms[i] == RoomState::Fighting) {
            color = IM_COL32(190, 80, 60, 255);
        }
        draw->AddRectFilled(ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), color, 3.0f);
        const char* label = r.kind == RoomKind::Boss       ? "B"
                            : r.kind == RoomKind::Key      ? "K"
                            : r.kind == RoomKind::Treasure ? "T"
                            : r.kind == RoomKind::Secret   ? "?"
                            : r.kind == RoomKind::Rest     ? "+"
                            : r.kind == RoomKind::Shop     ? "$"
                            : r.kind == RoomKind::Deal     ? "!"
                            : r.kind == RoomKind::Entrance ? "S"
                                                           : "";
        draw->AddText(ImVec2(c.x - 4, c.y - 7), IM_COL32_WHITE, label);
    }
    ImGui::Dummy(ImVec2(cell * kGridSize, cell * kGridSize));
    ImGui::TextDisabled("K elite: always drops a chest   T treasure: pick 1 of 3");
    ImGui::TextDisabled("$ shop   ! deal   + fairy   ? secret   B boss");
}

void DrawPage() {
    const Meta& meta = GetMeta();
    const Session& session = GetSession();
    ImGui::Text("Time Shards: %d   Expeditions: %d   Bosses beaten: %d", meta.timeShards, meta.expeditions,
                meta.victories);
    ImGui::Separator();

    bool newGame = CVarGetInteger("gRoguelite.NewGame", 1) != 0;
    if (ImGui::Checkbox("New game mode: start straight into runs (applies after restarting)", &newGame)) {
        CVarSetInteger("gRoguelite.NewGame", newGame);
        CVarSave();
    }

    // Safety switches in case the new artwork misbehaves
    for (auto [label, cvar] : { std::pair{ "Textured walls and floors", "gRoguelite.Textures" },
                                std::pair{ "Shopkeepers", "gRoguelite.Shopkeepers" } }) {
        bool on = CVarGetInteger(cvar, 1) != 0;
        if (ImGui::Checkbox(label, &on)) {
            CVarSetInteger(cvar, on);
            CVarSave();
        }
    }

    if (session.active && session.newGame) {
        static int chosen = 0;
        ImGui::Text("Floor %d of %d. Run seed %u", session.floor + 1, kFloorsPerRun, session.runSeed);
        DrawMap(session, 36.0f);
        if (ImGui::Button("Give up and start a new run")) {
            RequestAbandon();
        }
        if (ImGui::Button("Clear stuck room")) {
            RequestForceClear();
        }
        ImGui::InputInt("Seed", &chosen);
        if (ImGui::Button("Start this seed") && chosen > 0) {
            RequestStart(Region::Woodfall, static_cast<uint32_t>(chosen));
        }
        return;
    }

    if (session.active) {
        ImGui::Text("Expedition in progress. Seed %u", session.dungeon.seed);
        DrawMap(session, 36.0f);
        if (ImGui::Button("Abandon expedition")) {
            RequestAbandon();
        }
        if (ImGui::Button("Clear stuck room")) {
            RequestForceClear();
        }
        return;
    }

    static int region = 0;
    static int seed = 0;
    ImGui::Text("Expedition");
    ImGui::RadioButton("Woodfall", &region, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Snowhead", &region, 1);
    ImGui::InputInt("Seed (0 = random)", &seed);
    const char* blocked = StartBlockedReason();
    ImGui::BeginDisabled(blocked[0] != '\0');
    if (ImGui::Button("Set out")) {
        uint32_t use = static_cast<uint32_t>(seed);
        if (use == 0) {
            use = std::random_device{}() % 1000000 + 1;
        }
        RequestStart(static_cast<Region>(region), use);
    }
    ImGui::EndDisabled();
    if (blocked[0] != '\0') {
        ImGui::TextDisabled("%s", blocked);
    }

    ImGui::Separator();
    ImGui::Text("Clock Town upgrades (permanent)");
    for (int i = 0; i < static_cast<int>(Unlock::Count); i++) {
        Unlock u = static_cast<Unlock>(i);
        const UnlockInfo& info = Info(u);
        ImGui::PushID(i);
        if (meta.Has(u)) {
            ImGui::TextDisabled("Owned: %s", info.name);
        } else {
            ImGui::BeginDisabled(!meta.CanBuy(u));
            if (ImGui::Button("Buy")) {
                RequestBuy(u);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text("%s (%d) - %s", info.name, info.cost, info.description);
        }
        ImGui::PopID();
    }
}

void RegisterMenu() {
    BenGui::mBenMenu->AddSidebarEntry("Enhancements", "Roguelite", 1);
    WidgetPath path = { "Enhancements", "Roguelite", SECTION_COLUMN_1 };
    BenGui::mBenMenu->AddWidget(path, "Roguelite", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) { DrawPage(); })
        .HideInSearch(true);
}

RegisterMenuInitFunc menuInitFunc(RegisterMenu);

} // namespace

void HudWindow::Draw() {
    const Session& s = GetSession();
    if (!s.active) {
        return;
    }
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(view->WorkPos.x + view->WorkSize.x - 10, view->WorkPos.y + 60),
                            ImGuiCond_Always, ImVec2(1, 0));
    ImGui::SetNextWindowBgAlpha(0.45f);
    if (ImGui::Begin("##RogueliteHud", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing)) {
        static const char* days[] = { "First Day", "Second Day", "Final Day" };
        if (s.newGame) {
            ImGui::Text("Floor %d/%d  %s", s.floor + 1, kFloorsPerRun,
                        s.dungeon.region == Region::Woodfall ? "Woodfall" : "Snowhead");
            ImGui::Text("Time Shards: %d", GetMeta().timeShards);
        }
        ImGui::Text("%s", days[s.day]);
        if (const MaskPerk& perk = PerkForMask(Roguelite_WornMask()); perk.description[0]) {
            ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "%s", perk.description);
        }
        for (int i = 0; i < kSynergyCount; i++) {
            if (s.synergiesFound & (1u << i)) {
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "Synergy: %s", SynergyAt(i).name);
            }
        }
        DrawMap(s, 26.0f);
    }
    ImGui::End();

    if (!s.prompt.empty()) {
        ImGui::SetNextWindowPos(ImVec2(view->WorkPos.x + view->WorkSize.x / 2, view->WorkPos.y + view->WorkSize.y * 0.72f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowBgAlpha(0.75f);
        if (ImGui::Begin("##RoguelitePrompt", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                             ImGuiWindowFlags_NoFocusOnAppearing)) {
            ImGui::TextUnformatted(s.prompt.c_str());
        }
        ImGui::End();
    }
}

} // namespace Roguelite
