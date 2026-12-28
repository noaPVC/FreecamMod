#pragma once
#include "core/timeline/timeline.h"
#include <filesystem>

// Render-thread commands only. Never called by the camera hook.
class SequenceLibrary {
    struct Identity {
        DWORD volume{}, high{}, low{};
        bool operator==(const Identity&) const = default;
    };
    Timeline& timeline;
    std::filesystem::path directory;
    std::vector<std::string> files;
    std::string current, original, status;
    Identity identity;
    uint64_t clean = 0;
    bool ok = true;
    std::chrono::steady_clock::time_point started;
    bool Finish(const char* action, bool success, std::string message, DWORD error = 0);
    bool Write(std::string name, bool replace);
    bool Read(const std::filesystem::path& path, std::string& data, Identity& id, HANDLE& handle, bool replacing);
    bool Scan();

public:
    static constexpr size_t Capacity = 256;
    explicit SequenceLibrary(Timeline& target) : timeline(target) {}
    void SetDirectory(const std::filesystem::path& config) { if (!config.empty()) directory = config / "Sequences"; }
    bool Refresh();
    bool New(bool discard = false);
    bool Load(std::string name, bool discard = false);
    bool SaveAs(std::string name) { return Write(std::move(name), false); }
    bool Save() { return Write(current, true); }
    bool Dirty() const { return timeline.Revision() != clean; }
    const auto& Files() const { return files; }
    const auto& Name() const { return current; }
    const auto& Status() const { return status; }
    bool Success() const { return ok; }
};
