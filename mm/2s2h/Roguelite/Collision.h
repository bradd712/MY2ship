#pragma once
// Converts a generated mesh into the engine's collision structures.
#include "core/Dungeon.h"
#include <vector>

extern "C" {
#include "z64.h"
}

namespace Roguelite {

struct CollisionData {
    CollisionHeader header{};
    std::vector<Vec3s> vertices;
    std::vector<CollisionPoly> polys;
    std::vector<std::vector<int>> gateVerts;   // vertex indices per gate
    SurfaceType surfaces[2]{};
    BgCamInfo cameras[1]{};

    std::vector<bool> gateOpen;

    // Builds with every gate raised, so the engine's lookup knows where each one stands.
    void Build(const Dungeon& d);
    // Opening drops the wall far below the floor; closing puts it back. Only after BgCheck_Allocate.
    void SetGate(int gate, bool open);
};

constexpr int kGateDrop = 4000;

} // namespace Roguelite
