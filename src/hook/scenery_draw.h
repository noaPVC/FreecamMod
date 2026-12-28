#pragma once
#include "hook/dx12hook.h"
#include <filesystem>

namespace SceneryGate {
void Configure(const std::filesystem::path& dir);
bool Attach(ID3D12Device* device);
void Detach();
}
