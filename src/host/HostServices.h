#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace anyps1 {

enum class HostServiceKind {
    Console,
    File,
    Input,
    Audio,
    Video,
    VulkanFramebuffer,
    CdRom,
    Timers,
    Controllers,
    MemoryCard,
    Spu,
    Dma,
    Interrupt,
    Cache,
    Peripheral
};

struct HostServiceMapping {
    HostServiceKind kind = HostServiceKind::Console;
    std::string ps1_service;
    std::string native_service;
    bool implemented = false;
};

HostServiceMapping map_host_service(HostServiceKind kind);

enum class HostExitCode : int;

std::string host_exit_log(HostExitCode code);

enum class Ps1FileCallKind {
    Unsupported,
    Open,
    Read,
    Seek,
    Write,
    Close,
};

struct Ps1FileCallPlan {
    Ps1FileCallKind kind = Ps1FileCallKind::Unsupported;
    std::uint32_t a0_vector = 0;
    int linux_syscall = -1;
    const char* windows_function = nullptr;
};

Ps1FileCallPlan map_ps1_file_call(std::uint32_t vector);

}

#include "host/BiosServices.h"
#include "host/HostStorage.h"
#include "host/NativeHostRuntime.h"
#include "host/SdlHostRuntime.h"
