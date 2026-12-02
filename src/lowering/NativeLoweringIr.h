#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "lowering/MipsLoweringSupport.h"
#include "relinker/Relinker.h"

namespace anyps1 {

struct MipsExecutablePlan;

struct NativeLoweringIr {
    TargetPlatform target = TargetPlatform::Linux;
    std::string entry_symbol = "main";
    std::vector<std::string> chunks;
    std::map<std::uint32_t, MipsNativeBlockIr> blocks;
    std::string diagnostics;
    std::uint32_t exit_status = 0;
};

NativeLoweringIr build_native_lowering_ir(
    TargetPlatform target,
    const MipsExecutablePlan& plan,
    const std::vector<unsigned char>& data);

const MipsInstructionIr* find_native_instruction(
    const NativeLoweringIr& ir,
    std::uint32_t address);

}
