#include "core/features/flight_observation.h"

#include <cmath>
#include <limits>
#include <vector>
#include "utils/windows_lean.h"
#include <winver.h>

namespace Flight {
namespace {
// Read the current process only. No cached game pointers or full PlayerIns copies.
template<class T>
bool Read(uintptr_t base, size_t offset, T& out) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!base || base > std::numeric_limits<uintptr_t>::max() - offset - sizeof(T)) return false;
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(base + offset),
        &out, sizeof(T), &copied) && copied == sizeof(T);
}

bool Valid(float3 v, float limit = 100000.f) {
    return std::abs(v.x) <= limit && std::abs(v.y) <= limit && std::abs(v.z) <= limit;
}

void ObserveCamera(Observation& s, uintptr_t camera) {
    static_assert(offsetof(GameData::Camera, matrix) + offsetof(matrix4x4, c3) == 0x40);
    static_assert(offsetof(GameData::Camera, fov) == 0x50 && offsetof(GameData::Camera, renderDistance) == 0x5C);
    matrix4x4 matrix;
    float fov{}, farPlane{};
    if (Read(camera, offsetof(GameData::Camera, matrix), matrix)) {
        const auto pos = matrix.c3.xyz();
        if (Valid(pos)) s.camera = pos;
        const auto r = matrix.c0.xyz(), u = matrix.c1.xyz(), f = matrix.c2.xyz();
        if (std::abs(r.lengthSquared() - 1) < 0.005f && std::abs(u.lengthSquared() - 1) < 0.005f &&
            std::abs(f.lengthSquared() - 1) < 0.005f && std::abs(float3::dot(u, f)) < 0.002f &&
            (float3::cross(u, f) - r).lengthSquared() < 0.000025f) {
            s.forward = f.normalized();
            s.up = float3::cross(*s.forward, r).normalized();
        }
    } else s.readFailed = true;
    if (!Read(camera, offsetof(GameData::Camera, fov), fov)) s.readFailed = true;
    else if (fov > 0 && fov < 3.141593f) s.fovRadians = fov;
    if (!Read(camera, offsetof(GameData::Camera, renderDistance), farPlane)) s.readFailed = true;
    else if (farPlane > 0 && farPlane <= 1000000.f) s.farPlane = farPlane;
}

// Broad sanity bounds around the documented small-tile grids, not a map inventory.
bool InGrid(int area, int x, int z) {
    if (area == 60) return x >= 32 && x < 64 && z >= 28 && z < 64;
    return area == 61 && x >= 40 && x < 60 && z >= 32 && z < 56;
}

MapStatus ObserveBlock(Observation& s, uintptr_t player) {
    if (!player) return MapStatus::NoPlayer;
    // Ww2720 only. PlayerIns + 0x6C0 BlockPosition, followed by current_block_id.
    struct Fields { float3 local; float yaw; uint32_t id; } b{};
    static_assert(sizeof(Fields) == 20 && offsetof(Fields, id) == 16);
    if (!Read(player, 0x6C0, b)) {
        s.readFailed = true;
        return MapStatus::ReadFailed;
    }
    const Block block{uint8_t(b.id >> 24), uint8_t(b.id >> 16), uint8_t(b.id >> 8), uint8_t(b.id)};
    if (block.area < 10 || block.area > 61 || block.x > 99 || block.z > 99 || block.variant > 99)
        return MapStatus::InvalidBlock;
    if (!Valid(b.local, 10000.f) || !(std::abs(b.yaw) <= 360.f)) return MapStatus::InvalidLocal;
    // Dungeon pilot. No field grid, floor ID, visibility mask or residency inferred.
    if (block == Block{15, 0, 0, 0}) {
        s.playerBlock = block;
        if (!s.camera || !s.player) return MapStatus::NoPose;
        s.origin = b.local - *s.player;
        return MapStatus::Haligtree;
    }
#ifdef FREECAM_DYNAMIC
    // Provisional survey data only. Filtering additionally requires the exact
    // catalogue block, a matching tagged mesh and a valid source neighborhood.
    if (DungeonFrame(block)) {
        s.playerBlock = block;
        if (!s.camera || !s.player) return MapStatus::NoPose;
        s.origin = b.local - *s.player;
        return MapStatus::Dungeon;
    }
#endif
    if ((block.area != 60 && block.area != 61) || block.variant != 0) {
        s.playerBlock = block;
        return MapStatus::OtherMap;
    }
    if (!InGrid(block.area, block.x, block.z)) return MapStatus::InvalidBlock;
    if (b.local.x < -128 || b.local.x >= 128 || b.local.z < -128 || b.local.z >= 128)
        return MapStatus::InvalidLocal;
    s.playerBlock = block;
    if (!s.camera || !s.player) return MapStatus::NoPose;
    // A same-frame translation only. Never reuse an earlier player origin.
    s.origin = b.local - *s.player;
    const auto offset = [](float local, float camera, float player) {
        return static_cast<int>(std::floor((double(local) + double(camera) - player + 128.) / 256.));
    };
    const int x = block.x + offset(b.local.x, s.camera->x, s.player->x);
    const int z = block.z + offset(b.local.z, s.camera->z, s.player->z);
    if (!InGrid(block.area, x, z)) return MapStatus::OutsideGrid;
    s.cameraTile = Block{block.area, uint8_t(x), uint8_t(z), 0};
    return MapStatus::Estimated;
}
}

bool SupportedVersion(uint32_t fileHigh, uint32_t fileLow, uint32_t productHigh, uint32_t productLow, uint16_t language) {
    return language == 0x0409 && fileHigh == 0x00020007 && fileLow == 0x00020000 &&
        productHigh == fileHigh && productLow == fileLow;
}

Build DetectBuild() {
    // Called on capture start, never on a camera update.
    wchar_t path[MAX_PATH]{};
    const auto n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return Build::Unsupported;
    const auto* name = std::wcsrchr(path, L'\\');
    if (!name || _wcsicmp(name + 1, L"eldenring.exe")) return Build::Unsupported;
    DWORD unused{};
    auto size = GetFileVersionInfoSizeW(path, &unused);
    if (!size || size > 1024 * 1024) return Build::Unsupported;
    std::vector<std::byte> data(size);
    if (!GetFileVersionInfoW(path, 0, size, data.data())) return Build::Unsupported;
    void* fixed{};
    void* translations{};
    UINT bytes{};
    if (!VerQueryValueW(data.data(), L"\\", &fixed, &bytes) || !fixed || bytes < sizeof(VS_FIXEDFILEINFO))
        return Build::Unsupported;
    const auto& v = *static_cast<const VS_FIXEDFILEINFO*>(fixed);
    if (v.dwSignature != VS_FFI_SIGNATURE ||
        !VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &translations, &bytes) ||
        !translations || bytes != 4) return Build::Unsupported;
    const auto lang = *static_cast<const WORD*>(translations);
    return SupportedVersion(v.dwFileVersionMS, v.dwFileVersionLS, v.dwProductVersionMS, v.dwProductVersionLS, lang)
        ? Build::Ww2720 : Build::Unsupported;
}

const char* StatusName(MapStatus status) {
    switch (status) {
        case MapStatus::Unsupported: return "unsupported_build";
        case MapStatus::NoPlayer: return "no_player";
        case MapStatus::ReadFailed: return "read_failed";
        case MapStatus::InvalidBlock: return "invalid_block";
        case MapStatus::InvalidLocal: return "invalid_local";
        case MapStatus::Haligtree: return "haligtree_estimate";
        case MapStatus::Dungeon: return "dungeon_estimate";
        case MapStatus::OtherMap: return "other_map_or_variant";
        case MapStatus::NoPose: return "no_pose";
        case MapStatus::OutsideGrid: return "outside_grid";
        case MapStatus::Estimated: return "estimated";
    }
    return "unknown";
}

static const GameData::ChrIns* FindPlayer(uintptr_t worldPointer, bool& failed, uintptr_t& world) {
    uintptr_t entries{}, player{};
    if (!worldPointer) return nullptr;
    if (!Read(worldPointer, 0, world) ||
        (world && !Read(world, offsetof(GameData::WorldChrMan, players), entries)) ||
        (entries && !Read(entries, offsetof(GameData::Players, player0), player))) {
        failed = true;
        return nullptr;
    }
    return reinterpret_cast<const GameData::ChrIns*>(player);
}

static void ObserveContext(Observation& s, uintptr_t camera, uintptr_t world) {
    // Ww2720 CSCam. Ignore a contradictory projection rather than infer a clipping plane.
    struct Projection { float aspect, nearPlane; } projection{};
    if (camera && Read(camera, 0x54, projection)) {
        if (projection.aspect >= .1f && projection.aspect <= 16.f) s.aspect = projection.aspect;
        if (s.farPlane && projection.nearPlane > 0 && projection.nearPlane < *s.farPlane)
            s.nearPlane = projection.nearPlane;
    }
    if (!world) return;
    // WorldChrMan's update-priority DLVector has an allocator before its three pointers.
    // Observe the header and the two adjacent update budgets. Never walk actor pointers.
    struct Header { uintptr_t begin, end, limit; uint32_t nearBudget, farBudget; } h{};
    static_assert(offsetof(Header, nearBudget) == 0x18 && sizeof(Header) == 0x20);
    if (!Read(world, 0x1F218, h) || !h.begin || ((h.begin | h.end | h.limit) & 7) ||
        h.end < h.begin || h.limit < h.end || h.limit - h.begin > 65536 * sizeof(uintptr_t) ||
        h.nearBudget > 65536 || h.farBudget > 65536) {
        s.actorReadFailed = true;
        return;
    }
    s.actors = Actors{unsigned((h.end - h.begin) / sizeof(uintptr_t)), h.nearBudget, h.farBudget};
}

Observation Observe(Build build, const GameData::Camera* camera, const GameData::ChrIns* player, uintptr_t worldPointer) {
    Observation s{};
    uintptr_t world{};
    if (!player && worldPointer) player = FindPlayer(worldPointer, s.readFailed, world);
    if (camera) ObserveCamera(s, reinterpret_cast<uintptr_t>(camera));
    const auto address = reinterpret_cast<uintptr_t>(player);
    uintptr_t modules{}, physics{};
    float3 position;
    if (address) {
        if (!Read(address, offsetof(GameData::ChrIns, chrModules), modules) ||
            (modules && !Read(modules, offsetof(GameData::ChrModules, chrPhysics), physics)) ||
            (physics && !Read(physics, offsetof(GameData::ChrPhysics, localPos), position))) s.readFailed = true;
        else if (physics && Valid(position)) s.player = position;
    }
    if (s.camera && s.player) {
        const auto delta = *s.camera - *s.player;
        s.horizontal = std::hypot(delta.x, delta.z);
        s.distance = delta.length();
    }
    if (build == Build::Ww2720) {
        ObserveContext(s, reinterpret_cast<uintptr_t>(camera), world);
        s.mapStatus = s.readFailed ? MapStatus::ReadFailed : ObserveBlock(s, address);
    }
    return s;
}
}
