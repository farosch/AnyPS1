#pragma once

#include "lowering/MipsLowerer.h"
#include "relinker/Relinker.h"

#include <cstdint>
#include <string>

namespace anyps1 {

struct RuntimeCounters {
    bool observed = false;
    std::uint64_t frame_count = 0;
    std::uint64_t presented_frames = 0;
    std::uint64_t changed_frames = 0;
    std::uint64_t presented_frame_checksum = 0;
    std::uint64_t vblank_count = 0;
    std::uint64_t queued_audio_samples = 0;
    std::uint64_t audio_output_frames = 0;
    std::uint64_t audio_output_checksum = 0;
    std::uint32_t audio_output_peak = 0;
    std::uint64_t gpu_command_count = 0;
    std::uint64_t dma_write_count = 0;
    std::uint64_t gpu_vram_write_count = 0;
    std::uint64_t spu_write_count = 0;
    std::uint64_t cd_write_count = 0;
    std::uint64_t dma_count = 0;
    std::uint64_t irq_entries = 0;
    std::uint64_t runtime_gap_count = 0;
    std::uint64_t bios_gap_count = 0;
};

struct DiagnosticReport {
    TargetPlatform target;
    const MipsExecutablePlan& plan;
    RuntimeCounters runtime;
    bool host_loop_capable = false;
};

std::string format_diagnostic_report(
    const DiagnosticReport& report,
    const std::string& mode);
std::string get_diagnostic_mode();

}
