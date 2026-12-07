#pragma once

#include <sstream>
#include <string>
#include <vector>

namespace anyps1 {

struct MipsExecutablePlan;
struct NativeLoweringIr;

void emit_windows_runtime_prelude_and_package_media(
    std::ostringstream& source,
    const MipsExecutablePlan& plan,
    const std::vector<unsigned char>& data,
    const std::string& diagnostics);

void emit_windows_device_and_audio_services(
    std::ostringstream& source);

void emit_windows_file_and_bios_services(
    std::ostringstream& source);

void emit_windows_instruction_and_main_source(
    std::ostringstream& source,
    const MipsExecutablePlan& plan,
    const NativeLoweringIr& lowering_ir,
    const std::vector<unsigned char>& data);

}
