#include "Collision.h"
#include <algorithm>
#include <cmath>

namespace Roguelite {

void CollisionData::Build(const Dungeon& d) {
    const Mesh& mesh = d.geometry.mesh;
    vertices.clear();
    polys.clear();
    gateVerts.assign(mesh.gates.size(), {});
    gateOpen.assign(mesh.gates.size(), false);

    int minX = 32767, minY = 32767, minZ = 32767, maxX = -32768, maxY = -32768, maxZ = -32768;
    for (const auto& v : mesh.vertices) {
        vertices.push_back({ v.x, v.y, v.z });
        minX = std::min<int>(minX, v.x), maxX = std::max<int>(maxX, v.x);
        minY = std::min<int>(minY, v.y), maxY = std::max<int>(maxY, v.y);
        minZ = std::min<int>(minZ, v.z), maxZ = std::max<int>(maxZ, v.z);
    }

    // [0] stone/earth, [1] slippery ice
    surfaces[0] = {};
    surfaces[0].data[1] = d.region == Region::Snowhead ? SURFACE_MATERIAL_SNOW : SURFACE_MATERIAL_DIRT;
    surfaces[1] = {};
    surfaces[1].data[0] = static_cast<u32>(FLOOR_TYPE_5) << 13;
    surfaces[1].data[1] = SURFACE_MATERIAL_ICE;
    cameras[0] = {};
    cameras[0].setting = CAM_SET_DUNGEON0;

    for (const auto& tri : mesh.triangles) {
        if (!tri.solid) {
            continue;
        }
        const Vertex& a = mesh.vertices[tri.v[0]];
        const Vertex& b = mesh.vertices[tri.v[1]];
        const Vertex& c = mesh.vertices[tri.v[2]];
        double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        double len = std::sqrt(nx * nx + ny * ny + nz * nz);
        nx /= len, ny /= len, nz /= len;

        CollisionPoly poly{};
        poly.type = tri.floor && tri.type == TileType::Ice ? 1 : 0;
        poly.flags_vIA = COLPOLY_VTX(tri.v[0], 0);
        poly.flags_vIB = COLPOLY_VTX(tri.v[1], 0);
        poly.vIC = tri.v[2];
        poly.normal = { static_cast<s16>(COLPOLY_SNORMAL(nx)), static_cast<s16>(COLPOLY_SNORMAL(ny)),
                          static_cast<s16>(COLPOLY_SNORMAL(nz)) };
        poly.dist = static_cast<s16>(std::lround(-(nx * a.x + ny * a.y + nz * a.z)));
        polys.push_back(poly);
        if (tri.gate >= 0) {
            auto& list = gateVerts[tri.gate];
            for (int v : tri.v) {
                if (std::find(list.begin(), list.end(), v) == list.end()) {
                    list.push_back(v);
                }
            }
        }
    }

    header = {};
    header.minBounds = { static_cast<s16>(minX - 100), static_cast<s16>(minY - 500),
                           static_cast<s16>(minZ - 100) };
    header.maxBounds = { static_cast<s16>(maxX + 100), static_cast<s16>(maxY + 500),
                           static_cast<s16>(maxZ + 100) };
    header.numVertices = static_cast<u16>(vertices.size());
    header.vtxList = vertices.data();
    header.numPolygons = static_cast<u16>(polys.size());
    header.polyList = polys.data();
    header.surfaceTypeList = surfaces;
    header.bgCamList = cameras;
}

void CollisionData::SetGate(int gate, bool open) {
    if (gateOpen[gate] == open) {
        return;
    }
    gateOpen[gate] = open;
    for (int v : gateVerts[gate]) {
        vertices[v].y += open ? -kGateDrop : kGateDrop;
    }
}

} // namespace Roguelite
