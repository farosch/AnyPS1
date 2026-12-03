#include "diagnostics/DiagnosticReport.h"
#include "diagnostics/RuntimeDiagnostics.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <sstream>

int main()
{
    try {
        anyps1::MipsExecutablePlan plan;
        plan.load_address = 0x80010000u;
        plan.initial_pc = 0x80010000u;
        plan.initial_gp = 0u;
        plan.initial_sp = 0x801FF000u;
        plan.file_size = 1024u;
        plan.reachable_count = 200u;
        plan.supported_count = 200u;
        plan.call_edges = 12u;
        plan.unsupported_count = 1u;
        plan.first_unsupported_address = 0x80010010u;
        plan.first_unsupported_word = 0x42081FBAu;
        plan.first_unsupported_name = "cop0_break";
        plan.native_host_loop_required = true;
        plan.leaders.insert(0x80010000u);
        plan.leader_chunks.push_back({0x80010000u});

        anyps1::DiagnosticConfiguration trace_configuration;
        trace_configuration.active = true;
        trace_configuration.json_lines = true;
        trace_configuration.categories =
            UINT64_MAX;
        const std::string event =
            anyps1::format_diagnostic_event(
                trace_configuration,
                anyps1::DiagnosticCategory::Irq,
                "dispatch",
                {
                    {"pc", 0x80010000u, true},
                    {"active", 1u, false},
                });
        if (event.find(
                "\"schemaVersion\":1") == std::string::npos ||
            event.find("\"category\":\"irq\"") == std::string::npos ||
            event.find("\"pc\":\"0x80010000\"") == std::string::npos ||
            event.find("\"active\":1") == std::string::npos) {
            throw std::runtime_error(
                "structured runtime diagnostic format is incomplete");
        }
        if (anyps1::diagnostic_category_from_prefix(
                "runtime_timer_read") !=
                anyps1::DiagnosticCategory::Timer ||
            anyps1::diagnostic_category_from_prefix(
                "runtime_bios_gap") !=
                anyps1::DiagnosticCategory::Bios ||
            !anyps1::diagnostic_category_enabled(
                trace_configuration,
                anyps1::DiagnosticCategory::Dma)) {
            throw std::runtime_error(
                "runtime diagnostic category mapping failed");
        }

        anyps1::DiagnosticReport report{
            anyps1::TargetPlatform::Windows,
            plan,
            {true, 60u, 60u, 60u, 44100u, 2u, 44100u,
             10u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u},
            true,
        };
        const std::string summary =
            anyps1::format_diagnostic_report(report, "summary");
        if (summary.find("AnyPS1 Native Executable") == std::string::npos ||
            summary.find("Coverage") == std::string::npos ||
            summary.find("Blocking instruction gap") == std::string::npos ||
            summary.find("0x80010010") == std::string::npos ||
            summary.find("cop0_break") == std::string::npos) {
            throw std::runtime_error("summary diagnostic format is incomplete");
        }
        const std::string verbose =
            anyps1::format_diagnostic_report(report, "verbose");
        if (verbose.find("Frames") == std::string::npos ||
            verbose.find("Audio samples") == std::string::npos ||
            verbose.find("Runtime gaps") == std::string::npos ||
            verbose.find("0x80010010") == std::string::npos) {
            throw std::runtime_error("verbose diagnostic format is incomplete");
        }
        const std::string json =
            anyps1::format_diagnostic_report(report, "json");
        if (json.find("\"target\":\"windows\"") == std::string::npos ||
            json.find("\"schemaVersion\":1") == std::string::npos ||
            json.find("\"observed\":true") == std::string::npos ||
            json.find("\"frames\":60") == std::string::npos ||
            json.find("\"firstUnsupportedAddress\":\"0x80010010\"") == std::string::npos ||
            json[0] != '{' || json.back() != '}') {
            throw std::runtime_error("JSON diagnostic format is invalid");
        }
        const std::string unknown_mode =
            anyps1::format_diagnostic_report(report, "unknown");
        if (unknown_mode.find("AnyPS1 Native Executable") == std::string::npos ||
            unknown_mode.find("\"schemaVersion\"") != std::string::npos) {
            throw std::runtime_error("unknown diagnostic mode normalization failed");
        }
        plan.unsupported_count = 0u;
        plan.first_unsupported_address = 0u;
        plan.first_unsupported_word = 0u;
        plan.first_unsupported_name.clear();
        const std::string no_gap =
            anyps1::format_diagnostic_report(report, "summary");
        if (no_gap.find("No blocking instruction gap") == std::string::npos ||
            no_gap.find("Next blocker") == std::string::npos) {
            throw std::runtime_error("no-gap diagnostic result failed");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Diagnostic report test failed: "
                  << error.what() << "\n";
        return 1;
    }
}
