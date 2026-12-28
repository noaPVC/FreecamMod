#pragma once
#include <cstdint>
#include <optional>
#include "core/game_data/game_data.h"
#include "core/features/scene_sample.h"

namespace Flight {
enum class Build { Unsupported, Ww2720 };
enum class MapStatus { Unsupported, NoPlayer, ReadFailed, InvalidBlock, InvalidLocal, OtherMap, NoPose, OutsideGrid, Estimated, Haligtree, Dungeon };

struct Block {
    uint8_t area, x, z, variant;
    bool operator==(const Block&) const = default;
};

// Single dungeon frame candidate only. No small-tile extrapolation.
inline bool DungeonFrame(Block block) {
    return block.area >= 10 && block.area < 60 && block.z == 0 && block.variant == 0;
}

struct Observation {
    std::optional<float3> camera, player, forward, up;
    std::optional<float> fovRadians, farPlane, horizontal, distance;
    std::optional<float> aspect, nearPlane;
    std::optional<Actors> actors;
    bool actorReadFailed{};
    std::optional<Block> playerBlock, cameraTile;
    std::optional<float3> origin;
    MapStatus mapStatus = MapStatus::Unsupported;
    bool readFailed = false;

    // The camera is expressed in the player's block frame, even outside that block.
    std::optional<float3> CameraInPlayerBlock() const {
        if (!camera || !origin) return {};
        return *camera + *origin;
    }
    struct TileOffset { int x, z; };
    std::optional<TileOffset> CameraTileOffset() const {
        if (!playerBlock || !cameraTile || playerBlock->area != cameraTile->area) return {};
        return TileOffset{cameraTile->x - playerBlock->x, cameraTile->z - playerBlock->z};
    }
};

Build DetectBuild();
bool SupportedVersion(uint32_t fileHigh, uint32_t fileLow, uint32_t productHigh, uint32_t productLow, uint16_t language);
const char* StatusName(MapStatus status);
Observation Observe(Build build, const GameData::Camera* camera, const GameData::ChrIns* player, uintptr_t worldPointer);
}
