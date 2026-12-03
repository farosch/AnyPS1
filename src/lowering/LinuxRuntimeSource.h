#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <vector>

namespace anyps1 {

struct MipsExecutablePlan;
struct NativeLoweringIr;
struct WatchedRamRange;

void emit_linux_runtime_prelude(
    std::ostream& source,
    const MipsExecutablePlan& plan,
    const std::filesystem::path& payload);

void emit_linux_instruction_body(
    std::ostream& source,
    const MipsExecutablePlan& plan,
    const NativeLoweringIr& lowering_ir,
    std::uint32_t address,
    std::uint32_t instruction,
    const std::vector<WatchedRamRange>& trace_ram_ranges);

}
