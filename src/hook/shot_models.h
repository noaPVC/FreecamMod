#pragma once
#include "hook/shot_layout.h"
#include "core/game_data/world_chr_man.h"
#include "utils/windows_lean.h"
#include <algorithm>
#include <array>

namespace ShotVisibility {
enum Target : unsigned { Pickups = 1, Local = 2, Others = 4, Characters = Local | Others };
constexpr unsigned ActorLimit = 1024, GearSlots = 27, ModelLimit = 4096;
constexpr uint64_t MaxAgeMs = 500;

inline bool Pointer(uintptr_t p) {
    return p >= 0x10000 && !(p & 7) && p < 0x00007ffffffe0000ull;
}

// Only used by the worker. Validate each link independently, including while a
// level is being unloaded. Never follow pointers from the published render set.
inline bool Copy(uintptr_t base, size_t offset, void* out, size_t bytes) {
    SIZE_T got{};
    return Pointer(base) && ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(base + offset), out, bytes, &got) && got == bytes;
}
template<class T> bool Read(uintptr_t base, size_t offset, T& out) {
    return Copy(base, offset, &out, sizeof out);
}

struct PlayerContext {
    uintptr_t world{}, players{}, player{};
    bool operator==(const PlayerContext&) const = default;
};
enum class Status { Off, Ready, NoPlayer, Multiplayer, ReadFailure, Changed, Capacity };
inline const char* Describe(Status s) {
    switch (s) {
    case Status::Off: return "off";
    case Status::Ready: return "ready";
    case Status::NoPlayer: return "no_player";
    case Status::Multiplayer: return "multiple_players";
    case Status::Changed: return "world_changed";
    case Status::Capacity: return "capacity";
    default: return "read_failed";
    }
}
inline Status Context(uintptr_t slot, uintptr_t image, PlayerContext& result) {
    GameData::Players players{};
    uintptr_t type{};
    if (!Read(slot, 0, result.world) || !result.world ||
        !Read(result.world, offsetof(GameData::WorldChrMan, players), result.players) ||
        !Read(result.players, 0, players) || !players.player0)
        return Status::NoPlayer;
    if (players.player1) return Status::Multiplayer;
    result.player = uintptr_t(players.player0);
    if (!Read(result.player, 0, type) || type != image + Layout::Player) return Status::ReadFailure;
    return Status::Ready;
}

struct Models {
    struct Entry { uintptr_t display; Target group; };
    std::array<Entry, ModelLimit> entries{};
    unsigned size{}, failed{}, ignored{}, actors{};
    Status status{Status::Off};
    uint64_t stamp{};
    unsigned generation{};

    void Add(uintptr_t image, uintptr_t model, Target group) {
        if (!model) return;
        uintptr_t display{}, type{};
        if (!Read(model, 0x18, display) || !Read(display, 0, type) || type != image + Layout::Display) {
            ++failed;
            return;
        }
        if (size == ModelLimit) { status = Status::Capacity; return; }
        entries[size++] = {display, group};
    }

    void Collect(uintptr_t image, uintptr_t actor, bool assembled, Target group) {
        uintptr_t body{};
        if (Read(actor, 0x50, body)) Add(image, body, group);
        else ++failed;
        if (!assembled) return;
        // PlayerIns::chr_asm_model_ins and the exact slot span visited by
        // CSChrAsmModelIns's visibility setter. Also covers player-shaped NPCs.
        uintptr_t parts{}, type{};
        if (!Read(actor, 0x648, parts)) { ++failed; return; }
        if (!parts) return;
        std::array<uintptr_t, GearSlots> gear;
        if (!Read(parts, 0, type) || type != image + Layout::Assembly || !Read(parts, 0x28, gear)) {
            ++failed;
            return;
        }
        for (auto model : gear) Add(image, model, group);
    }

    void Scan(uintptr_t image, uintptr_t slot, unsigned request) {
        size = failed = ignored = actors = 0;
        PlayerContext context{};
        status = Context(slot, image, context);
        if (status != Status::Ready) return;
        if (request & Local) Collect(image, context.player, true, Local);
        if (request & Others) {
            struct Range {
                uintptr_t first, end;
                bool operator==(const Range&) const = default;
            } range{}, after{};
            constexpr auto offset = offsetof(GameData::WorldChrMan, begin);
            if (!Read(context.world, offset, range) || range.first > range.end ||
                ((range.first | range.end) & 7)) {
                status = Status::ReadFailure;
                return;
            }
            const auto count = (range.end - range.first) / sizeof(uintptr_t);
            if (count > ActorLimit) { status = Status::Capacity; return; }
            std::array<uintptr_t, ActorLimit> list;
            if (count && !Copy(range.first, 0, list.data(), count * sizeof(uintptr_t))) {
                status = Status::ReadFailure;
                return;
            }
            for (size_t i = 0; i < count; ++i) {
                const auto actor = list[i];
                if (!actor || actor == context.player) continue;
                uintptr_t type{};
                if (!Read(actor, 0, type)) { ++failed; continue; }
                if (type != image + Layout::Enemy && type != image + Layout::Player) { ++ignored; continue; }
                ++actors;
                Collect(image, actor, type == image + Layout::Player, Others);
                if (status == Status::Capacity) return;
            }
            if (!Read(context.world, offset, after) || range != after) { status = Status::Changed; return; }
        }
        PlayerContext after{};
        if (Context(slot, image, after) != Status::Ready || context != after) {
            status = Status::Changed;
            return;
        }
        std::sort(entries.begin(), entries.begin()+size, [](auto a, auto b) { return a.display < b.display; });
    }

    unsigned Lookup(uintptr_t display) const {
        const auto end = entries.begin()+size;
        auto it = std::lower_bound(entries.begin(), end, display,
            [](const Entry& entry, uintptr_t key) { return entry.display < key; });
        return it != end && it->display == display ? unsigned(it->group) : 0u;
    }
};
}
