#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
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

enum class DiagnosticLevel {
    Error,
    Blocker,
    Event,
    Verbose,
};

const char* diagnostic_category_name(DiagnosticCategory category);
DiagnosticCategory diagnostic_category_from_prefix(std::string_view event);

struct DiagnosticField {
    DiagnosticField() = default;
    DiagnosticField(
        std::string field_name,
        std::uint64_t field_value,
        bool field_hexadecimal = false)
        : name(std::move(field_name)),
          value(field_value),
          hexadecimal(field_hexadecimal)
    {
    }
    DiagnosticField(
        std::string field_name,
        std::string field_text)
        : name(std::move(field_name)),
          text(std::move(field_text))
    {
    }
    DiagnosticField(
        std::string field_name,
        const char* field_text)
        : name(std::move(field_name)),
          text(field_text == nullptr ? "" : field_text)
    {
    }
    static DiagnosticField raw_json(
        std::string field_name,
        std::string field_json);

    std::string name;
    std::uint64_t value = 0u;
    bool hexadecimal = false;
    std::string text;
    bool raw_json_value = false;
};

struct DiagnosticConfiguration {
    bool active = false;
    bool json_lines = false;
    bool verbose = false;
    DiagnosticLevel minimum_level = DiagnosticLevel::Event;
    std::uint64_t categories = UINT64_MAX;
};

DiagnosticConfiguration load_diagnostic_configuration();
bool diagnostic_category_enabled(
    const DiagnosticConfiguration& configuration,
    DiagnosticCategory category);
std::string format_diagnostic_event(
    const DiagnosticConfiguration& configuration,
    DiagnosticCategory category,
    std::string_view event,
    const std::vector<DiagnosticField>& fields,
    std::uint64_t sequence = 0u,
    std::uint32_t guest_pc = 0u,
    DiagnosticLevel level = DiagnosticLevel::Event);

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
        const std::vector<DiagnosticField>& fields = {},
        DiagnosticLevel level = DiagnosticLevel::Event);
    void observe_pc(std::uint32_t pc);
    void observe_registers(const std::uint32_t* registers);
    void observe_mmio(
        DiagnosticCategory category,
        std::uint32_t pc,
        std::uint32_t address,
        std::uint32_t previous,
        std::uint32_t value,
        bool read);
    void milestone(std::string_view name, std::uint32_t value = 1u);
    void record_call(
        std::uint32_t pc,
        std::uint32_t target,
        std::uint32_t return_address);
    void record_return(
        std::uint32_t pc,
        std::uint32_t target);
    std::vector<std::uint32_t> recent_pcs() const;
    std::vector<DiagnosticField> context_fields() const;
    void summary(std::uint32_t exit_code, std::string_view reason = {});
    void shutdown(
        std::uint32_t exit_code = 0u,
        std::string_view reason = {});

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}
