#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace anyps1 {

enum class DiagnosticCategory {
    Error,
    Irq,
    Timer,
    Dma,
    Cd,
    Bios,
    Gpu,
    Spu,
    Pad,
    File,
    Cfg,
    Ram,
    State,
};

const char* diagnostic_category_name(DiagnosticCategory category);
DiagnosticCategory diagnostic_category_from_prefix(std::string_view event);

struct DiagnosticField {
    std::string name;
    std::uint64_t value;
    bool hexadecimal = false;
};

struct DiagnosticConfiguration {
    bool active = false;
    bool json_lines = false;
    bool verbose = false;
    std::uint32_t max_events = 0;
    std::uint32_t sample_every = 1;
    std::uint64_t categories = UINT64_MAX;
    std::string output_path;
};

DiagnosticConfiguration load_diagnostic_configuration();
bool diagnostic_category_enabled(
    const DiagnosticConfiguration& configuration,
    DiagnosticCategory category);
std::string format_diagnostic_event(
    const DiagnosticConfiguration& configuration,
    DiagnosticCategory category,
    std::string_view event,
    const std::vector<DiagnosticField>& fields);

class RuntimeDiagnosticState {
public:
    RuntimeDiagnosticState();
    ~RuntimeDiagnosticState();

    RuntimeDiagnosticState(const RuntimeDiagnosticState&) = delete;
    RuntimeDiagnosticState& operator=(
        const RuntimeDiagnosticState&) = delete;

    bool enabled(DiagnosticCategory category);
    bool accept_event();
    void emit(
        DiagnosticCategory category,
        std::string_view event,
        std::vector<DiagnosticField> fields = {});
    void observe_pc(std::uint32_t pc);
    void record_call(
        std::uint32_t pc,
        std::uint32_t target,
        std::uint32_t return_address);
    std::vector<std::uint32_t> recent_pcs() const;
    std::vector<DiagnosticField> context_fields() const;
    void shutdown();

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}

