#pragma once

#include <filesystem>
#include <vector>

namespace anyps1 {

void split_linux_leader_assembly(
    const std::filesystem::path& assembly,
    const std::filesystem::path& output,
    std::vector<std::filesystem::path>& chunk_assemblies);

}
