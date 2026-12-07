#include "lowering/windows/WindowsRuntimeSource.h"

#include "lowering/windows/WindowsRuntimeSourceInternal.h"

#include <string>
#include <vector>

namespace anyps1 {

void emit_windows_runtime_source(
    std::ostringstream& source,
    const MipsExecutablePlan& plan,
    const NativeLoweringIr& lowering_ir,
    const std::vector<unsigned char>& data,
    const std::string& diagnostics)
{
    emit_windows_runtime_prelude_and_package_media(
        source, plan, data, diagnostics);
    emit_windows_device_and_audio_services(source);
    emit_windows_file_and_bios_services(source);
    emit_windows_instruction_and_main_source(
        source, plan, lowering_ir, data);
}

}
