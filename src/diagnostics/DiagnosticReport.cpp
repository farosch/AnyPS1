#include "DiagnosticReport.h"

#include <iomanip>
#include <sstream>
#include <string>

#ifndef ANYPS1_VERSION
#define ANYPS1_VERSION "unknown"
#endif

namespace anyps1 {

std::string get_diagnostic_mode()
{
    return "summary";
}

namespace {

std::string normalize_diagnostic_mode(const std::string& mode)
{
    if (mode == "json" || mode == "verbose") return mode;
    if (mode == "summary") return mode;
    return "summary";
}

std::string json_string(const std::string& value)
{
    std::ostringstream escaped;
    escaped << '"';
    for (unsigned char character : value) {
        switch (character) {
        case '"': escaped << "\\\""; break;
        case '\\': escaped << "\\\\"; break;
        case '\b': escaped << "\\b"; break;
        case '\f': escaped << "\\f"; break;
        case '\n': escaped << "\\n"; break;
        case '\r': escaped << "\\r"; break;
        case '\t': escaped << "\\t"; break;
        default:
            if (character < 0x20u) {
                escaped << "\\u"
                        << std::hex << std::uppercase << std::setw(4)
                        << std::setfill('0') << static_cast<unsigned>(character);
                escaped << std::dec << std::nouppercase;
            } else {
                escaped << static_cast<char>(character);
            }
        }
    }
    escaped << '"';
    return escaped.str();
}

std::string hex32(std::uint32_t value)
{
    std::ostringstream output;
    output << "0x" << std::hex << std::uppercase
           << std::setw(8) << std::setfill('0') << value;
    return output.str();
}

}

std::string format_diagnostic_report(
    const DiagnosticReport& report,
    const std::string& mode)
{
    const std::string normalized_mode = normalize_diagnostic_mode(mode);
    const MipsExecutablePlan& plan = report.plan;
    const std::uint64_t coverage =
        plan.reachable_count == 0
            ? 0
            : static_cast<std::uint64_t>(
                  (static_cast<std::uint64_t>(plan.supported_count) * 1000u)
                  / plan.reachable_count);
    const std::string target =
        report.target == TargetPlatform::Windows ? "windows" : "linux";
    const std::string result =
        plan.unsupported_count == 0
            ? "No blocking instruction gap detected"
            : "Blocking instruction gap detected";
    const std::string next_blocker =
        plan.unsupported_count != 0
            ? "unsupported-instruction"
            : plan.native_host_loop_required
                ? "host-device-state"
                : "none";

    if (normalized_mode == "json") {
        std::ostringstream json;
        json << "{"
             << "\"schemaVersion\":1,"
             << "\"tool\":\"anyps1\","
             << "\"toolVersion\":" << json_string(ANYPS1_VERSION) << ","
             << "\"target\":" << json_string(target) << ","
             << "\"static\":{"
             << "\"loadAddress\":" << json_string(hex32(plan.load_address)) << ","
             << "\"entryPoint\":" << json_string(hex32(plan.initial_pc)) << ","
             << "\"initialGp\":" << json_string(hex32(plan.initial_gp)) << ","
             << "\"initialSp\":" << json_string(hex32(plan.initial_sp)) << ","
             << "\"payloadSize\":" << plan.file_size << ","
             << "\"reachableWords\":" << plan.reachable_count << ","
             << "\"supportedWords\":" << plan.supported_count << ","
             << "\"unsupportedInstructions\":" << plan.unsupported_count << ","
             << "\"embeddedDataWords\":" << plan.embedded_data_count << ","
             << "\"unknownRegionWords\":" << plan.unknown_region_count << ","
             << "\"callEdges\":" << plan.call_edges << ","
             << "\"unresolvedTransfers\":" << plan.unresolved_indirect_transfers << ","
             << "\"leaders\":" << plan.leaders.size() << ","
             << "\"chunks\":" << plan.leader_chunks.size() << ","
             << "\"coveragePermille\":" << coverage << ","
             << "\"firstUnsupportedAddress\":\""
             << hex32(plan.first_unsupported_address) << "\","
             << "\"firstUnsupportedWord\":\""
             << hex32(plan.first_unsupported_word) << "\","
             << "\"firstUnsupportedName\":"
             << json_string(plan.first_unsupported_name) << ","
             << "\"nativeHostLoopRequired\":"
             << (plan.native_host_loop_required ? "true" : "false") << ","
             << "\"hostLoopCapable\":"
             << (report.host_loop_capable ? "true" : "false")
             << ",\"unsupportedFamilies\":[";
        bool first_unsupported_family = true;
        for (const std::string& family : plan.unsupported_family_names) {
            if (!first_unsupported_family) json << ',';
            first_unsupported_family = false;
            json << json_string(family);
        }
        json << "]},"
             << "\"overlays\":[";
        bool first_overlay = true;
        for (const MipsExecutableOverlay& overlay : plan.overlays) {
            if (!first_overlay) json << ',';
            first_overlay = false;
            const std::uint64_t overlay_coverage =
                overlay.cfg.reachable_count == 0u
                    ? 0u
                    : (static_cast<std::uint64_t>(
                           overlay.cfg.supported_count) *
                       1000u) /
                        overlay.cfg.reachable_count;
            json << "{"
                 << "\"source\":" << json_string(overlay.source_path) << ","
                 << "\"loadAddress\":" << json_string(hex32(
                     overlay.load_address)) << ","
                 << "\"entryPoint\":" << json_string(hex32(
                     overlay.entry_point)) << ","
                 << "\"size\":" << overlay.data.size() << ","
                 << "\"rawRelocated\":"
                 << (overlay.raw_relocated ? "true" : "false") << ","
                 << "\"cfg\":{"
                 << "\"reachableWords\":" << overlay.cfg.reachable_count << ","
                 << "\"supportedWords\":" << overlay.cfg.supported_count << ","
                 << "\"unsupportedInstructions\":"
                 << overlay.cfg.unsupported_count << ","
                 << "\"embeddedDataWords\":"
                 << overlay.cfg.embedded_data_count << ","
                 << "\"unknownRegionWords\":"
                 << overlay.cfg.unknown_region_count << ","
                 << "\"callEdges\":" << overlay.cfg.call_edges << ","
                 << "\"unresolvedTransfers\":"
                 << overlay.cfg.unresolved_indirect_transfers << ","
                 << "\"leaders\":" << overlay.cfg.leaders.size() << ","
                 << "\"emittableLeaders\":"
                 << overlay.cfg.emittable_leaders.size() << ","
                 << "\"coveragePermille\":" << overlay_coverage
                 << "}}";
        }
        json << "],"
             << "\"runtime\":{"
             << "\"observed\":" << (report.runtime.observed ? "true" : "false") << ","
             << "\"frames\":" << report.runtime.frame_count << ","
             << "\"presentedFrames\":" << report.runtime.presented_frames << ","
             << "\"changedFrames\":" << report.runtime.changed_frames << ","
             << "\"presentedFrameChecksum\":" << report.runtime.presented_frame_checksum << ","
             << "\"vblanks\":" << report.runtime.vblank_count << ","
             << "\"queuedAudioSamples\":" << report.runtime.queued_audio_samples << ","
             << "\"audioOutputFrames\":" << report.runtime.audio_output_frames << ","
             << "\"audioOutputChecksum\":" << report.runtime.audio_output_checksum << ","
             << "\"audioOutputPeak\":" << report.runtime.audio_output_peak << ","
             << "\"gpuCommandCount\":" << report.runtime.gpu_command_count << ","
             << "\"dmaWriteCount\":" << report.runtime.dma_write_count << ","
             << "\"gpuVramWriteCount\":" << report.runtime.gpu_vram_write_count << ","
             << "\"spuWriteCount\":" << report.runtime.spu_write_count << ","
             << "\"cdWriteCount\":" << report.runtime.cd_write_count << ","
             << "\"dmaCount\":" << report.runtime.dma_count << ","
             << "\"irqEntries\":" << report.runtime.irq_entries << ","
             << "\"runtimeGapCount\":" << report.runtime.runtime_gap_count << ","
             << "\"biosGapCount\":" << report.runtime.bios_gap_count
             << "},"
             << "\"nextBlocker\":" << json_string(next_blocker) << ","
             << "\"result\":" << json_string(result) << "}";
        return json.str();
    }

    std::ostringstream text;
    text << "AnyPS1 Native Executable\n"
         << "========================\n"
         << "Target          " << target << "/amd64\n"
         << "Load address    0x" << std::hex << std::uppercase
         << std::setfill('0') << std::setw(8) << plan.load_address << "\n"
         << "Entry point     0x" << std::setw(8) << plan.initial_pc << "\n"
         << "Initial GP/SP   0x" << std::setw(8) << plan.initial_gp
         << " / 0x" << std::setw(8) << plan.initial_sp << "\n"
         << "\nLowering\n"
         << "--------\n"
         << "Payload         " << std::dec << plan.file_size << " bytes\n"
         << "Reachable       " << plan.reachable_count << " words\n"
         << "Supported       " << plan.supported_count << " words\n"
         << "Unsupported     " << plan.unsupported_count << "\n"
         << "First gap       " << hex32(plan.first_unsupported_address)
         << " " << hex32(plan.first_unsupported_word)
         << (plan.first_unsupported_name.empty()
                 ? std::string{}
                 : " " + plan.first_unsupported_name)
         << "\n"
         << "Embedded data   " << plan.embedded_data_count << " words\n"
         << "Unknown regions " << plan.unknown_region_count << " words\n"
         << "Coverage        " << std::fixed << std::setprecision(1)
         << (coverage / 10.0) << "%\n"
         << "Leaders/chunks  " << plan.leaders.size() << " / "
         << plan.leader_chunks.size() << "\n"
         << "Call edges      " << plan.call_edges << "\n"
         << "Unresolved      " << plan.unresolved_indirect_transfers << "\n"
         << "Host loop       "
         << (plan.native_host_loop_required ? "required" : "not required")
         << "\n"
         << "Host loop state "
         << (report.host_loop_capable ? "capable" : "not available")
         << "\n";
    if (!plan.unsupported_family_names.empty()) {
        text << "Unsupported families ";
        bool first_family = true;
        for (const std::string& family : plan.unsupported_family_names) {
            if (!first_family) text << ", ";
            first_family = false;
            text << family;
        }
        text << "\n";
    }

    if (normalized_mode == "verbose") {
        text << "\nRuntime\n"
             << "-------\n"
             << "Observed        " << (report.runtime.observed ? "yes" : "no") << "\n"
             << "Frames          " << report.runtime.frame_count << "\n"
             << "Presented       " << report.runtime.presented_frames << "\n"
             << "Changed frames   " << report.runtime.changed_frames << "\n"
             << "Frame checksum  " << hex32(
                 static_cast<std::uint32_t>(report.runtime.presented_frame_checksum))
             << "\n"
             << "VBlanks         " << report.runtime.vblank_count << "\n"
             << "Audio samples   " << report.runtime.queued_audio_samples << "\n"
             << "Audio frames    " << report.runtime.audio_output_frames << "\n"
             << "Audio checksum  " << hex32(
                 static_cast<std::uint32_t>(report.runtime.audio_output_checksum))
             << "\n"
             << "Audio peak      " << report.runtime.audio_output_peak << "\n"
             << "GPU commands    " << report.runtime.gpu_command_count << "\n"
             << "DMA register writes " << report.runtime.dma_write_count << "\n"
             << "GPU VRAM writes " << report.runtime.gpu_vram_write_count << "\n"
             << "SPU writes      " << report.runtime.spu_write_count << "\n"
             << "CD writes       " << report.runtime.cd_write_count << "\n"
             << "DMA operations  " << report.runtime.dma_count << "\n"
             << "IRQ entries     " << report.runtime.irq_entries << "\n"
             << "Runtime gaps    " << report.runtime.runtime_gap_count << "\n"
             << "BIOS gaps       " << report.runtime.bios_gap_count << "\n";
    }

    text << "\nResult\n"
         << "------\n"
         << "Next blocker    " << next_blocker << "\n"
         << result << "\n";
    return text.str();
}

}
