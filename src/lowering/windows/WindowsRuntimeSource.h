#pragma once

#include <iosfwd>
#include <sstream>
#include <string>
#include <vector>

namespace anyps1 {

struct MipsExecutablePlan;
struct MipsInstructionIr;
struct NativeLoweringIr;

void emit_windows_instruction_ir(
    std::ostream& output,
    const MipsInstructionIr& instruction);

void emit_windows_runtime_source(
    std::ostringstream& source,
    const MipsExecutablePlan& plan,
    const NativeLoweringIr& lowering_ir,
    const std::vector<unsigned char>& data,
    const std::string& diagnostics);

}
