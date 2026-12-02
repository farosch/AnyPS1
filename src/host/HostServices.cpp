#include "host/HostServices.h"

#include <string>
namespace anyps1 {
std::string host_exit_log(HostExitCode code)
{
    switch (code) {
    case HostExitCode::Success:
        return "host_exit=0";
    case HostExitCode::UnsupportedInstruction:
        return "host_exit=16 unsupported_native_instruction";
    case HostExitCode::UnsupportedHostService:
        return "host_exit=17 unsupported_host_service";
    case HostExitCode::HostRuntimeError:
        return "host_exit=18 host_runtime_error";
    }
    return "host_exit=18 host_runtime_error";
}

Ps1FileCallPlan map_ps1_file_call(std::uint32_t vector)
{
    const std::uint32_t vector_base = vector & 0xFFFFFF00u;
    if (vector > 0xFFu &&
        vector_base != 0x80000000u &&
        vector_base != 0xA0000000u) {
        return {Ps1FileCallKind::Unsupported, vector, -1, nullptr};
    }
    switch (vector & 0xFFu) {
    case 0x32:
        return {Ps1FileCallKind::Open, vector, 2, "CreateFileA"};
    case 0x33:
        return {Ps1FileCallKind::Seek, vector, 8, "SetFilePointer"};
    case 0x34:
        return {Ps1FileCallKind::Read, vector, 0, "ReadFile"};
    case 0x35:
        return {Ps1FileCallKind::Write, vector, 1, "WriteFile"};
    case 0x36:
        return {Ps1FileCallKind::Close, vector, 3, "CloseHandle"};
    default:
        return {Ps1FileCallKind::Unsupported, vector, -1, nullptr};
    }
}

HostServiceMapping map_host_service(HostServiceKind kind)
{
    switch (kind) {
    case HostServiceKind::Console:
        return {kind, "PS1 BIOS console", "Linux write/exit", true};
    case HostServiceKind::File:
        return {kind, "PS1 file service", "POSIX open/read/write/close", true};
    case HostServiceKind::Input:
        return {kind, "PS1 controller ports", "SDL3 keyboard/mouse/gamepad", true};
    case HostServiceKind::Audio:
        return {kind, "PS1 SPU", "SDL3 audio stream", true};
    case HostServiceKind::Video:
        return {kind, "PS1 GPU/VRAM", "SDL3 framebuffer/Vulkan surface", true};
    case HostServiceKind::VulkanFramebuffer:
        return {kind, "PS1 framebuffer", "Vulkan instance/surface/swapchain/resources", true};
    case HostServiceKind::CdRom:
        return {kind, "PS1 CD-ROM registers", "native disc/image API", true};
    case HostServiceKind::Timers:
        return {kind, "PS1 timers", "native monotonic timer or explicit unsupported exit", false};
    case HostServiceKind::Controllers:
        return {kind, "PS1 controller ports", "SDL3 input or explicit unsupported exit", true};
    case HostServiceKind::MemoryCard:
        return {kind, "PS1 memory-card ports", "native title-independent block storage", true};
    case HostServiceKind::Spu:
        return {kind, "PS1 SPU", "SDL3 audio backend", true};
    case HostServiceKind::Dma:
        return {kind, "PS1 DMA channels", "native host memory copy or explicit unsupported exit", false};
    case HostServiceKind::Interrupt:
        return {kind, "PS1 interrupt controller", "native event mapping or explicit unsupported exit", false};
    case HostServiceKind::Cache:
        return {kind, "PS1 cache state", "native section mapping or explicit unsupported exit", false};
    case HostServiceKind::Peripheral:
        return {kind, "PS1 peripheral bus", "documented native device mapping or explicit unsupported exit", false};
    }
    return {kind, "unknown PS1 host service", "unsupported", false};
}

}
