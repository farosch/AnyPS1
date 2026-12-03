#include "RuntimeDiagnostics.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>

namespace anyps1 {
namespace {

constexpr std::uint64_t category_bit(DiagnosticCategory category)
{
    return std::uint64_t{1} << static_cast<unsigned>(category);
}

std::string lower(std::string value)
{
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return value;
}

std::string escape_json(std::string_view value)
{
    std::ostringstream output;
    for (const unsigned char character : value) {
        switch (character) {
        case '"': output << "\\\""; break;
        case '\\': output << "\\\\"; break;
        case '\b': output << "\\b"; break;
        case '\f': output << "\\f"; break;
        case '\n': output << "\\n"; break;
        case '\r': output << "\\r"; break;
        case '\t': output << "\\t"; break;
        default:
            if (character < 0x20u) {
                output << "\\u" << std::hex << std::setw(4)
                       << std::setfill('0')
                       << static_cast<unsigned>(character) << std::dec;
            } else {
                output << static_cast<char>(character);
            }
        }
    }
    return output.str();
}

std::string hex(std::uint64_t value, std::size_t width = 8u)
{
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(static_cast<int>(width))
           << std::setfill('0') << value;
    return output.str();
}

}

const char* diagnostic_category_name(DiagnosticCategory category)
{
    switch (category) {
    case DiagnosticCategory::Error: return "error";
    case DiagnosticCategory::Irq: return "irq";
    case DiagnosticCategory::Timer: return "timer";
    case DiagnosticCategory::Dma: return "dma";
    case DiagnosticCategory::Cd: return "cd";
    case DiagnosticCategory::Bios: return "bios";
    case DiagnosticCategory::Gpu: return "gpu";
    case DiagnosticCategory::Spu: return "spu";
    case DiagnosticCategory::Pad: return "pad";
    case DiagnosticCategory::File: return "file";
    case DiagnosticCategory::Cfg: return "cfg";
    case DiagnosticCategory::Ram: return "ram";
    case DiagnosticCategory::State: return "state";
    }
    return "state";
}

DiagnosticCategory diagnostic_category_from_prefix(std::string_view event)
{
    const std::string value = lower(std::string(event));
    if (value.find("irq") != std::string::npos) return DiagnosticCategory::Irq;
    if (value.find("timer") != std::string::npos) return DiagnosticCategory::Timer;
    if (value.find("dma") != std::string::npos) return DiagnosticCategory::Dma;
    if (value.find("cd") != std::string::npos) return DiagnosticCategory::Cd;
    if (value.find("bios") != std::string::npos) return DiagnosticCategory::Bios;
    if (value.find("gpu") != std::string::npos ||
        value.find("vram") != std::string::npos) {
        return DiagnosticCategory::Gpu;
    }
    if (value.find("spu") != std::string::npos ||
        value.find("audio") != std::string::npos) {
        return DiagnosticCategory::Spu;
    }
    if (value.find("pad") != std::string::npos ||
        value.find("input") != std::string::npos) {
        return DiagnosticCategory::Pad;
    }
    if (value.find("file") != std::string::npos) return DiagnosticCategory::File;
    if (value.find("ram") != std::string::npos ||
        value.find("memory") != std::string::npos) {
        return DiagnosticCategory::Ram;
    }
    if (value.find("gap") != std::string::npos ||
        value.find("unsupported") != std::string::npos ||
        value.find("fault") != std::string::npos) {
        return DiagnosticCategory::Error;
    }
    if (value.find("jump") != std::string::npos ||
        value.find("jalr") != std::string::npos ||
        value.find("pc") != std::string::npos) {
        return DiagnosticCategory::Cfg;
    }
    return DiagnosticCategory::State;
}

DiagnosticConfiguration load_diagnostic_configuration()
{
    DiagnosticConfiguration configuration;
    const char* mode = std::getenv("ANYPS1_DIAGNOSTICS");
    const char* format = std::getenv("ANYPS1_TRACE_FORMAT");
    const char* level = std::getenv("ANYPS1_TRACE_LEVEL");
    const char* categories = std::getenv("ANYPS1_TRACE_CATEGORIES");
    const char* limit = std::getenv("ANYPS1_TRACE_LIMIT");
    const char* sample = std::getenv("ANYPS1_TRACE_SAMPLE");
    const char* output = std::getenv("ANYPS1_DIAGNOSTIC_FILE");
    configuration.active =
        (format != nullptr && format[0] != '\0') ||
        (level != nullptr && level[0] != '\0') ||
        (categories != nullptr && categories[0] != '\0') ||
        (limit != nullptr && limit[0] != '\0') ||
        (sample != nullptr && sample[0] != '\0') ||
        (output != nullptr && output[0] != '\0');
    configuration.json_lines =
        (format != nullptr && lower(format) == "jsonl") ||
        (mode != nullptr && lower(mode) == "json");
    configuration.verbose =
        (mode != nullptr && lower(mode) == "verbose") ||
        (level != nullptr &&
         (lower(level) == "debug" || lower(level) == "verbose"));
    if (limit != nullptr && limit[0] != '\0') {
        char* end = nullptr;
        const unsigned long long parsed = std::strtoull(limit, &end, 10);
        if (end != limit && *end == '\0' &&
            parsed <= std::numeric_limits<std::uint32_t>::max()) {
            configuration.max_events =
                static_cast<std::uint32_t>(parsed);
        }
    }
    if (sample != nullptr && sample[0] != '\0') {
        char* end = nullptr;
        const unsigned long long parsed = std::strtoull(sample, &end, 10);
        if (end != sample && *end == '\0' &&
            parsed >= 1u &&
            parsed <= std::numeric_limits<std::uint32_t>::max()) {
            configuration.sample_every =
                static_cast<std::uint32_t>(parsed);
        }
    }
    if (categories != nullptr && categories[0] != '\0' &&
        lower(categories) != "all") {
        configuration.categories =
            category_bit(DiagnosticCategory::Error);
        std::string remaining(categories);
        std::size_t start = 0u;
        for (;;) {
            const std::size_t comma = remaining.find(',', start);
            const std::string item =
                lower(remaining.substr(start, comma - start));
            for (unsigned index = 0u;
                 index <= static_cast<unsigned>(DiagnosticCategory::State);
                 ++index) {
                const auto category =
                    static_cast<DiagnosticCategory>(index);
                if (item == diagnostic_category_name(category)) {
                    configuration.categories |= category_bit(category);
                }
            }
            if (comma == std::string::npos) break;
            start = comma + 1u;
        }
    }
    if (output != nullptr) configuration.output_path = output;
    if (level != nullptr && lower(level) == "error") {
        configuration.categories =
            category_bit(DiagnosticCategory::Error);
    }
    return configuration;
}

bool diagnostic_category_enabled(
    const DiagnosticConfiguration& configuration,
    DiagnosticCategory category)
{
    return (configuration.categories & category_bit(category)) != 0u;
}

std::string format_diagnostic_event(
    const DiagnosticConfiguration& configuration,
    DiagnosticCategory category,
    std::string_view event,
    const std::vector<DiagnosticField>& fields)
{
    std::ostringstream output;
    if (configuration.json_lines) {
        output << "{\"schemaVersion\":1,\"category\":\""
               << diagnostic_category_name(category)
               << "\",\"event\":\"" << escape_json(event) << "\"";
        for (const DiagnosticField& field : fields) {
            output << ",\"" << escape_json(field.name) << "\":";
            if (field.hexadecimal) {
                output << "\"" << hex(field.value) << "\"";
            } else {
                output << field.value;
            }
        }
        output << "}";
    } else {
        output << diagnostic_category_name(category) << "." << event;
        for (const DiagnosticField& field : fields) {
            output << " " << field.name << "="
                   << (field.hexadecimal
                           ? hex(field.value)
                           : std::to_string(field.value));
        }
    }
    return output.str();
}

struct RuntimeDiagnosticState::Impl {
    DiagnosticConfiguration configuration =
        load_diagnostic_configuration();
    std::ofstream output;
    std::uint32_t emitted = 0;
    std::uint32_t observed = 0;
    std::deque<std::uint32_t> recent_pcs;
    struct Call {
        std::uint32_t pc;
        std::uint32_t target;
        std::uint32_t ra;
    };
    std::deque<Call> calls;
    std::uint32_t last_pc = 0;
    std::uint32_t repeated_pc_count = 0;
    bool repeated_pc_reported = false;

    Impl()
    {
        if (!configuration.output_path.empty()) {
            output.open(
                configuration.output_path,
                std::ios::out | std::ios::trunc);
            if (!output.is_open()) {
                std::fprintf(
                    stderr,
                    "runtime_diagnostic_error=cannot open output file %s\n",
                    configuration.output_path.c_str());
            }
        }
    }
};

RuntimeDiagnosticState::RuntimeDiagnosticState()
    : impl_(new Impl())
{
}

RuntimeDiagnosticState::~RuntimeDiagnosticState()
{
    shutdown();
}

bool RuntimeDiagnosticState::enabled(DiagnosticCategory category)
{
    if (impl_ == nullptr) impl_ = new Impl();
    return impl_ != nullptr &&
        (impl_->configuration.active ||
         category == DiagnosticCategory::Error) &&
        diagnostic_category_enabled(impl_->configuration, category);
}

bool RuntimeDiagnosticState::accept_event()
{
    if (impl_ == nullptr) return false;
    if (impl_->configuration.max_events != 0u &&
        impl_->emitted >= impl_->configuration.max_events) {
        return false;
    }
    ++impl_->emitted;
    return true;
}

void RuntimeDiagnosticState::emit(
    DiagnosticCategory category,
    std::string_view event,
    std::vector<DiagnosticField> fields)
{
    if (!enabled(category)) return;
    ++impl_->observed;
    if (category != DiagnosticCategory::Error &&
        (impl_->observed % impl_->configuration.sample_every) != 0u) {
        return;
    }
    if (!accept_event()) return;
    const std::string line =
        format_diagnostic_event(
            impl_->configuration, category, event, fields);
    if (impl_->output.is_open()) {
        impl_->output << line << '\n';
        impl_->output.flush();
    } else {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
}

void RuntimeDiagnosticState::observe_pc(std::uint32_t pc)
{
    if (impl_ == nullptr) impl_ = new Impl();
    if (impl_ == nullptr) return;
    impl_->recent_pcs.push_back(pc);
    if (impl_->recent_pcs.size() > 64u) impl_->recent_pcs.pop_front();
    if (pc == impl_->last_pc) {
        ++impl_->repeated_pc_count;
    } else {
        impl_->last_pc = pc;
        impl_->repeated_pc_count = 1u;
        impl_->repeated_pc_reported = false;
    }
    if (impl_->repeated_pc_count == 256u &&
        !impl_->repeated_pc_reported) {
        impl_->repeated_pc_reported = true;
        emit(
            DiagnosticCategory::State,
            "potential_pc_stall",
            {
                {"pc", pc, true},
                {"samples", impl_->repeated_pc_count, false},
            });
    }
}

void RuntimeDiagnosticState::record_call(
    std::uint32_t pc,
    std::uint32_t target,
    std::uint32_t return_address)
{
    if (impl_ == nullptr) impl_ = new Impl();
    if (impl_ == nullptr) return;
    impl_->calls.push_back({pc, target, return_address});
    if (impl_->calls.size() > 32u) impl_->calls.pop_front();
}

std::vector<std::uint32_t> RuntimeDiagnosticState::recent_pcs() const
{
    return impl_ == nullptr
        ? std::vector<std::uint32_t>{}
        : std::vector<std::uint32_t>(
            impl_->recent_pcs.begin(), impl_->recent_pcs.end());
}

std::vector<DiagnosticField> RuntimeDiagnosticState::context_fields() const
{
    std::vector<DiagnosticField> fields;
    if (impl_ == nullptr) return fields;
    std::uint32_t index = 0u;
    for (const std::uint32_t pc : impl_->recent_pcs) {
        fields.push_back(
            {"pc" + std::to_string(index++), pc, true});
    }
    index = 0u;
    for (const auto& call : impl_->calls) {
        fields.push_back(
            {"call_pc" + std::to_string(index), call.pc, true});
        fields.push_back(
            {"call_target" + std::to_string(index), call.target, true});
        fields.push_back(
            {"call_ra" + std::to_string(index), call.ra, true});
        ++index;
    }
    return fields;
}

void RuntimeDiagnosticState::shutdown()
{
    if (impl_ == nullptr) return;
    impl_->output.close();
    delete impl_;
    impl_ = nullptr;
}

}

