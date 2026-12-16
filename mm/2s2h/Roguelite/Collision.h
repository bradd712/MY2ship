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
    std::vector<int> polyGate;                 // gate index per poly, or -1
    std::vector<std::vector<int>> gateVerts;   // vertex indices per gate
    SurfaceType surfaces[2]{};
    BgCamInfo cameras[1]{};

    void Build(const Dungeon& d);
    // Drops a gate's wall far below the floor. Safe to call once per Build.
    void OpenGate(int gate);
};

constexpr int kGateDrop = 4000;

} // namespace Roguelite
