#include "diagnostics/DiagnosticReport.h"
#include "diagnostics/RuntimeDiagnostics.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdlib>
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
                },
                7u,
                0x80010020u,
                anyps1::DiagnosticLevel::Blocker);
        if (event.find(
                "\"schemaVersion\":1") == std::string::npos ||
            event.find("\"category\":\"irq\"") == std::string::npos ||
            event.find("\"pc\":\"0x80010000\"") == std::string::npos ||
            event.find("\"active\":1") == std::string::npos ||
            event.find("\"level\":\"blocker\"") == std::string::npos ||
            event.find("\"sequence\":7") == std::string::npos ||
            event.find("\"guest_pc\":\"0x80010020\"") == std::string::npos) {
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
        const std::filesystem::path diagnostic_path =
            std::filesystem::temp_directory_path() /
            "anyps1-runtime-diagnostics.jsonl";
#ifdef _WIN32
        _putenv_s("ANYPS1_DIAGNOSTICS", "json");
        _putenv_s(
            "ANYPS1_DIAGNOSTIC_FILE",
            diagnostic_path.string().c_str());
#else
        setenv("ANYPS1_DIAGNOSTICS", "json", 1);
        setenv(
            "ANYPS1_DIAGNOSTIC_FILE",
            diagnostic_path.string().c_str(),
            1);
#endif
        {
            anyps1::RuntimeDiagnosticState state;
            state.milestone("cd_command", 6u);
            for (unsigned repeat = 0u; repeat < 3u; ++repeat) {
                state.observe_pc(0x80010000u);
                state.observe_pc(0x80010004u);
            }
            state.shutdown(17u, "test");
        }
        std::ifstream diagnostic_input(diagnostic_path);
        const std::string diagnostics{
            std::istreambuf_iterator<char>(diagnostic_input),
            std::istreambuf_iterator<char>()};
        std::filesystem::remove(diagnostic_path);
#ifdef _WIN32
        _putenv_s("ANYPS1_DIAGNOSTICS", "");
        _putenv_s("ANYPS1_DIAGNOSTIC_FILE", "");
#else
        unsetenv("ANYPS1_DIAGNOSTICS");
        unsetenv("ANYPS1_DIAGNOSTIC_FILE");
#endif
        const bool found_milestone =
            diagnostics.find("\"event\":\"milestone\"") != std::string::npos;
        const bool found_loop =
            diagnostics.find("\"event\":\"potential_short_loop\"") !=
            std::string::npos;
        const bool found_summary =
            diagnostics.find("\"event\":\"blocker_summary_test\"") !=
            std::string::npos;
        const bool found_blocker =
            diagnostics.find("\"blocker_code\":3") != std::string::npos;
        const bool found_replay =
            diagnostics.find("\"recent_event_0\"") != std::string::npos;
        if (!found_milestone || !found_loop || !found_summary ||
            !found_blocker || !found_replay) {
            throw std::runtime_error(
                "runtime blocker diagnostics are incomplete: " +
                std::to_string(found_milestone) + "," +
                std::to_string(found_loop) + "," +
                std::to_string(found_summary) + "," +
                std::to_string(found_blocker) + "," +
                std::to_string(found_replay));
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
            json.find("\"overlays\":[]") == std::string::npos ||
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
