#include "host/NativeHostRuntime.h"
#include "host/GuestFileRuntime.h"
#include "host/NativeHostAbi.h"
#include "diagnostics/StructuredLog.h"
#include "host/BiosServices.h"
#include "host/BiosTableRuntime.h"
#include "host/InterruptRuntime.h"
#include "diagnostics/RuntimeDiagnostics.h"

#include <cstddef>
#include <cstdint>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#ifndef _WIN32
#include <csignal>
#include <ucontext.h>
#include <unistd.h>
#endif

#if defined(__x86_64__) && (defined(__clang__) || defined(__GNUC__))
#define ANYPS1_NATIVE_ABI __attribute__((force_align_arg_pointer))
#else
#define ANYPS1_NATIVE_ABI
#endif

namespace {
std::unique_ptr<anyps1::NativeHostLoopRuntime> native_host_loop;
anyps1::BiosTableRuntime native_bios_tables;
anyps1::RuntimeDiagnosticState runtime_diagnostics;
struct EmbeddedDiscManifest {
    std::uint32_t disc = 0u;
    std::uint32_t size = 0u;
    std::uint32_t offset = 0u;
};
EmbeddedDiscManifest embedded_disc_manifests[16]{};
char embedded_disc_manifest_storage[1024u * 1024u]{};
std::uint32_t embedded_disc_manifest_count = 0u;
std::uint32_t embedded_disc_manifest_storage_size = 0u;
std::uint32_t mmio_last_values[0x800u]{};
bool mmio_value_seen[0x800u]{};

int host_runtime_error()
{
    return static_cast<int>(anyps1::HostExitCode::HostRuntimeError);
}

void report_unavailable_host_runtime(const char* operation)
{
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","host_runtime_error=operation %s rejected: runtime is not initialized\n",
        operation);
}

bool should_trace_runtime_state(std::size_t slot)
{
    if (anyps1_log_enabled("state", ANYPS1_LOG_TRACE)) return true;
    if (native_host_loop == nullptr) return false;
    static std::array<std::uint32_t, 4u> last_frame{};
    static std::array<bool, 4u> initialized{};
    const std::uint32_t frame = native_host_loop->frame_count();
    if (initialized[slot] && last_frame[slot] == frame) return false;
    initialized[slot] = true;
    last_frame[slot] = frame;
    return true;
}

#ifndef _WIN32
void write_fault_hex(std::uint64_t value)
{
    char digits[18]{};
    digits[0] = '0';
    digits[1] = 'x';
    for (int index = 17; index >= 2; --index) {
        const unsigned nibble = value & 0xfu;
        digits[index] = static_cast<char>(
            nibble < 10u ? '0' + nibble : 'a' + nibble - 10u);
        value >>= 4u;
    }
    ::write(STDERR_FILENO, digits, sizeof(digits));
}

void native_fault_handler(int signal, siginfo_t* info, void* context)
{
    static const char prefix[] = "runtime_native_fault signal=0x";
    ::write(STDERR_FILENO, prefix, sizeof(prefix) - 1u);
    write_fault_hex(static_cast<std::uint64_t>(signal));
    static const char address_prefix[] = " address=";
    ::write(STDERR_FILENO, address_prefix, sizeof(address_prefix) - 1u);
    write_fault_hex(reinterpret_cast<std::uintptr_t>(info->si_addr));
    static const char rip_prefix[] = " rip=";
    ::write(STDERR_FILENO, rip_prefix, sizeof(rip_prefix) - 1u);
    const auto* state = static_cast<ucontext_t*>(context);
    write_fault_hex(static_cast<std::uint64_t>(
        state->uc_mcontext.gregs[REG_RIP]));
    static const char suffix[] = "\n";
    ::write(STDERR_FILENO, suffix, sizeof(suffix) - 1u);
    _exit(128 + signal);
}
#endif

}

extern "C" {

ANYPS1_NATIVE_ABI int anyps1_host_loop_install_fault_diagnostics()
{
#ifndef _WIN32
    struct sigaction action{};
    action.sa_sigaction = native_fault_handler;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    for (const int signal : {SIGSEGV, SIGBUS, SIGILL}) {
        if (sigaction(signal, &action, nullptr) != 0) {
            anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","host_runtime_error=cannot install native fault diagnostic "
                "for signal %d\n",
                signal);
            return host_runtime_error();
        }
    }
#endif
    return 0;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_init(const char* title)
{
    if (native_host_loop == nullptr) {
        native_host_loop = std::make_unique<anyps1::NativeHostLoopRuntime>();
        for (std::uint32_t index = 0u;
             index < embedded_disc_manifest_count;
             ++index) {
            const auto& manifest = embedded_disc_manifests[index];
            native_host_loop->install_disc_manifest(
                manifest.disc,
                std::string(
                    embedded_disc_manifest_storage + manifest.offset,
                    manifest.size));
        }
    }

    std::string error;
    const bool initialized = native_host_loop->initialize(
        title == nullptr ? "AnyPS1" : title,
        960,
        720,
        "",
        error);
    if (!initialized) {
        anyps1_log_printf(
            "runtime",
            ANYPS1_LOG_ERROR,
            "native_trace",
            "host_runtime_error=%s\n",
            error.c_str());
    }
    return initialized ? 0 : host_runtime_error();
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_install_disc_manifest(
    std::uint32_t disc,
    const char* manifest,
    std::uint32_t size)
{
    if (manifest == nullptr || size == 0u) return 1;
    for (std::uint32_t index = 0u;
         index < embedded_disc_manifest_count;
         ++index) {
        if (embedded_disc_manifests[index].disc == disc) return 0;
    }
    if (embedded_disc_manifest_count >=
            sizeof(embedded_disc_manifests) /
                sizeof(embedded_disc_manifests[0]) ||
        size > sizeof(embedded_disc_manifest_storage) -
            embedded_disc_manifest_storage_size) {
        return 1;
    }
    EmbeddedDiscManifest& entry =
        embedded_disc_manifests[embedded_disc_manifest_count++];
    entry.disc = disc;
    entry.size = size;
    entry.offset = embedded_disc_manifest_storage_size;
    std::memcpy(
        embedded_disc_manifest_storage + entry.offset,
        manifest,
        size);
    embedded_disc_manifest_storage_size += size;
    return 0;
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_set_external_framebuffer(int enabled)
{
    if (native_host_loop == nullptr) {
        native_host_loop = std::make_unique<anyps1::NativeHostLoopRuntime>();
    }
    native_host_loop->set_external_framebuffer(enabled != 0);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_poll()
{
    if (native_host_loop == nullptr) return host_runtime_error();
    anyps1::Ps1InputState input;
    std::string error;
    if (!native_host_loop->poll(input, error)) return host_runtime_error();
    return native_host_loop->should_close() ? 1 : 0;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_present(
    const std::uint32_t* pixels,
    std::uint32_t width,
    std::uint32_t height)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->present_framebuffer(
        pixels,
        width,
        height,
        error) ? 0 : host_runtime_error();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_controller_state()
{
    return native_host_loop == nullptr
        ? 0xFFFFu
        : native_host_loop->controller_state();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_bios_table(
    std::uint32_t vector,
    std::uint32_t* ram)
{
    const std::uint32_t address =
        native_bios_tables.initialize(vector, ram, 0x200000u / 4u);
    if (address == 0u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","host_runtime_error=cannot initialize BIOS table 0x%02x\n",
            static_cast<unsigned>(vector));
    }
    return address;
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_bios_sys_init_memory(
    std::uint32_t* ram)
{
    if (!native_bios_tables.initialize_system(
            ram, 0x200000u / 4u)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","host_runtime_error=cannot initialize BIOS system memory\n");
        return 0xffffffffu;
    }
    if (native_host_loop != nullptr) {
        native_host_loop->reset_bios_state();
    }
    return 0u;
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_bios_init_heap(
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size)
{
    if (!anyps1::initialize_ps1_bios_heap(
            ram, 0x200000u / 4u, address, size)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","host_runtime_error=cannot initialize BIOS heap at 0x%08x\n",
            static_cast<unsigned>(address));
        return 0xffffffffu;
    }
    return 0u;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_pad_init(
    std::uint32_t buffer1,
    std::uint32_t size1,
    std::uint32_t buffer2,
    std::uint32_t size2)
{
    runtime_diagnostics.milestone("pad_init", buffer1);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Pad,
        "init",
        {
            {"buffer1", buffer1, true},
            {"size1", size1, false},
            {"buffer2", buffer2, true},
            {"size2", size2, false},
        });
    if (anyps1_log_enabled("pad", ANYPS1_LOG_TRACE)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_pad_init buffer1=0x%08x size1=%u "
            "buffer2=0x%08x size2=%u\n",
            static_cast<unsigned>(buffer1),
            static_cast<unsigned>(size1),
            static_cast<unsigned>(buffer2),
            static_cast<unsigned>(size2));
    }
    return native_host_loop == nullptr
        ? host_runtime_error()
        : native_host_loop->initialize_pad(
            buffer1, size1, buffer2, size2);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_pad_start()
{
    if (native_host_loop == nullptr) return host_runtime_error();
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Pad, "start");
    runtime_diagnostics.milestone("pad_started");
    if (anyps1_log_enabled("pad", ANYPS1_LOG_TRACE))
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace", "runtime_pad_start\n");
    native_host_loop->start_pad();
    return 0;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_pad_stop()
{
    if (native_host_loop == nullptr) return host_runtime_error();
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Pad, "stop");
    if (anyps1_log_enabled("pad", ANYPS1_LOG_TRACE))
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace", "runtime_pad_stop\n");
    native_host_loop->stop_pad();
    return 0;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_pad_update(std::uint32_t* ram)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    const int result = native_host_loop->update_pad(ram);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Pad,
        "update",
        {
            {"buttons", native_host_loop->controller_state(), true},
            {"result", static_cast<std::uint32_t>(result), false},
        });
    return result;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_spu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Spu,
        "write",
        {{"address", address, true}, {"value", value, true}});
    if (address == 0x1F801D88u || address == 0x1F801D8Au) {
        runtime_diagnostics.milestone("spu_key_on", value);
    }
    return native_host_loop == nullptr
        ? host_runtime_error()
        : native_host_loop->spu_write(address, value);
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_spu_read(std::uint32_t address)
{
    if (native_host_loop == nullptr) {
        report_unavailable_host_runtime("SPU read");
        return 0u;
    }
    return native_host_loop->spu_read(address);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_audio_queue(
    const std::int16_t* samples,
    std::size_t sample_count)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->queue_audio(
        samples,
        sample_count,
        error) ? 0 : host_runtime_error();
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_gpu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Gpu,
        "write",
        {{"address", address, true}, {"value", value, true}});
    if (address == 0x1F801814u) {
        runtime_diagnostics.milestone("gpu_gp1", value);
    }
    return native_host_loop == nullptr
        ? host_runtime_error()
        : native_host_loop->gpu_write(address, value);
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_mmio_read(std::uint32_t address)
{
    if (native_host_loop == nullptr) {
        report_unavailable_host_runtime("MMIO read");
        return 0u;
    }
    const std::uint32_t value = native_host_loop->mmio_read(address);
    const std::uint32_t mmio_index = (address >> 2u) & 0x7FFu;
    const std::uint32_t previous = mmio_last_values[mmio_index];
    const bool changed =
        !mmio_value_seen[mmio_index] ||
        previous != value;
    mmio_last_values[mmio_index] = value;
    mmio_value_seen[mmio_index] = true;
    if (address >= 0x1F801100u && address < 0x1F801128u) {
        runtime_diagnostics.emit(
            anyps1::DiagnosticCategory::Timer,
            "read",
            {
                {"address", address, true},
                {"previous", previous, true},
                {"value", value, true},
                {"changed", changed, false},
            });
    } else if (address == 0x1F801070u || address == 0x1F801074u) {
        runtime_diagnostics.emit(
            anyps1::DiagnosticCategory::Irq,
            "register_read",
            {
                {"address", address, true},
                {"previous", previous, true},
                {"value", value, true},
                {"changed", changed, false},
            });
    } else if (address >= 0x1F801800u && address <= 0x1F801803u) {
        runtime_diagnostics.emit(
            anyps1::DiagnosticCategory::Cd,
            "register_read",
            {
                {"address", address, true},
                {"previous", previous, true},
                {"value", value, true},
                {"changed", changed, false},
            });
    }
    if (changed) {
        const auto category =
            address >= 0x1F801800u && address <= 0x1F801803u
                ? anyps1::DiagnosticCategory::Cd
                : address >= 0x1F801100u && address < 0x1F801128u
                    ? anyps1::DiagnosticCategory::Timer
                    : address == 0x1F801070u || address == 0x1F801074u
                        ? anyps1::DiagnosticCategory::Irq
                        : anyps1::DiagnosticCategory::State;
        runtime_diagnostics.observe_mmio(
            category, 0u, address, previous, value, true);
    }
    if (anyps1_log_enabled("timer", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801100u &&
        address < 0x1F801128u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_timer_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("irq", ANYPS1_LOG_TRACE) &&
        (address == 0x1F801070u || address == 0x1F801074u)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_mmio_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("pad", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801040u &&
        address < 0x1F801050u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_input_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("spu", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801C00u &&
        address < 0x1F801E00u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_spu_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("cd", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801800u &&
        address <= 0x1F801803u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_cd_read address=0x%08x value=0x%08x "
            "status=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            static_cast<unsigned>(
                native_host_loop->mmio_read(0x1F801800u)));
    }
    if (anyps1_log_enabled("cd", ANYPS1_LOG_TRACE) &&
        address >= 0x1F8010B0u &&
        address <= 0x1F8010B8u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_cd_dma_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("cd", ANYPS1_LOG_TRACE) &&
        address == 0x1F8010F4u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_cd_dma_interrupt value=0x%08x\n",
            static_cast<unsigned>(value));
    }
    return value;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_mmio_write_scratchpad(
    std::uint32_t address,
    std::uint32_t value,
    std::uint32_t* ram,
    std::uint32_t* scratchpad)
{
    if (!native_host_loop) return host_runtime_error();
    const bool cd_register =
        address >= 0x1F801800u && address <= 0x1F801803u;
    const auto category =
        address >= 0x1F801100u && address < 0x1F801128u
            ? anyps1::DiagnosticCategory::Timer
            : address >= 0x1F801800u && address <= 0x1F801803u
                ? anyps1::DiagnosticCategory::Cd
                : address >= 0x1F801080u && address < 0x1F801100u
                    ? anyps1::DiagnosticCategory::Dma
                    : anyps1::DiagnosticCategory::State;
    runtime_diagnostics.emit(
        category,
        "write",
        {
            {"address", address, true},
            {"previous",
             cd_register
                ? 0u : native_host_loop->mmio_read(address), true},
            {"value", value, true},
        });
    const std::uint32_t previous_value = cd_register
        ? 0u : native_host_loop->mmio_read(address);
    runtime_diagnostics.observe_mmio(
        category, 0u, address, previous_value, value, false);
    if (anyps1_log_enabled("gpu", ANYPS1_LOG_TRACE) &&
        (address == 0x1F801810u || address == 0x1F801814u)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_gpu_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("timer", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801100u &&
        address < 0x1F801128u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_timer_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("pad", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801040u &&
        address < 0x1F801050u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_input_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (anyps1_log_enabled("cd", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801800u &&
        address <= 0x1F801803u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_cd_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (address == 0x1F8010A0u ||
        address == 0x1F8010A4u ||
        address == 0x1F8010A8u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_dma_register address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (address >= 0x1F801080u && address < 0x1F801100u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_dma_range_store address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    const int status = native_host_loop->mmio_write(
        address, value, ram, scratchpad);
    if (status) {
        runtime_diagnostics.emit(
            anyps1::DiagnosticCategory::Error,
            "mmio_write_error",
            {
                {"address", address, true},
                {"value", value, true},
                {"status", static_cast<std::uint32_t>(status), true},
            });
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace",
            "runtime_mmio_write_error address=0x%08x value=0x%08x status=%d\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            status);
        return status;
    }
    runtime_diagnostics.observe_mmio(
        category, 0u, address, value,
        cd_register ? value : native_host_loop->mmio_read(address), true);
    if (address >= 0x1F801800u && address <= 0x1F801803u) {
        runtime_diagnostics.milestone("cd_write", value);
        if (address == 0x1F801801u) {
            runtime_diagnostics.milestone("cd_command", value & 0xFFu);
        }
    }
    if (address >= 0x1F801080u && address < 0x1F801100u) {
        runtime_diagnostics.milestone("dma_write", address);
    }
    return status;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_mmio_write(
    std::uint32_t address,
    std::uint32_t value,
    const std::uint32_t* ram)
{
    return anyps1_host_loop_mmio_write_scratchpad(
        address,
        value,
        const_cast<std::uint32_t*>(ram),
        nullptr);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_tick(std::uint32_t cycles)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    const int result = native_host_loop->tick(cycles);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Timer,
        "tick",
        {
            {"cycles", cycles, false},
            {"timer0", native_host_loop->timer_current_value(0u), true},
            {"mode0", native_host_loop->timer_mode_value(0u), true},
            {"target0", native_host_loop->timer_target_value(0u), true},
            {"timer1", native_host_loop->timer_current_value(1u), true},
            {"mode1", native_host_loop->timer_mode_value(1u), true},
            {"target1", native_host_loop->timer_target_value(1u), true},
            {"timer2", native_host_loop->timer_current_value(2u), true},
            {"mode2", native_host_loop->timer_mode_value(2u), true},
            {"target2", native_host_loop->timer_target_value(2u), true},
        });
    return result;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_plan_interrupt_dispatch(
    std::uint32_t active,
    std::uint32_t interrupt_status,
    std::uint32_t interrupt_mask,
    std::uint32_t cop0_status,
    std::uint32_t irq_buffer,
    std::uint32_t delay_remaining)
{
    const int action = static_cast<int>(
        anyps1::plan_ps1_interrupt_dispatch(
            active,
            interrupt_status,
            interrupt_mask,
            cop0_status,
            irq_buffer,
            delay_remaining));
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Irq,
        "dispatch_plan",
        {
            {"action", static_cast<std::uint32_t>(action), false},
            {"active", active, false},
            {"status", interrupt_status, true},
            {"mask", interrupt_mask, true},
            {"cop0", cop0_status, true},
            {"hook", irq_buffer, true},
            {"delay", delay_remaining, false},
        });
    if (anyps1_log_enabled("irq", ANYPS1_LOG_TRACE) &&
        (interrupt_status & interrupt_mask) != 0u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_irq_plan action=%d active=%u status=0x%08x "
            "mask=0x%08x cop0=0x%08x hook=0x%08x delay=%u\n",
            action,
            static_cast<unsigned>(active),
            static_cast<unsigned>(interrupt_status),
            static_cast<unsigned>(interrupt_mask),
            static_cast<unsigned>(cop0_status),
            static_cast<unsigned>(irq_buffer),
            static_cast<unsigned>(delay_remaining));
    }

    return action;
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_enter_cpu_exception(
    std::uint32_t* cop0,
    const std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t exception_code,
    std::uint32_t in_delay_slot)
{
    const std::uint32_t target = anyps1::enter_ps1_cpu_exception(
        cop0, ram, address, exception_code, in_delay_slot != 0u);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::State,
        "cpu_exception",
        {
            {"address", address, true},
            {"code", exception_code, false},
            {"delay", in_delay_slot, false},
            {"target", target, true},
            {"epc", cop0[14], true},
            {"cause", cop0[13], true},
        });
    return target;
}

ANYPS1_NATIVE_ABI std::uint32_t
anyps1_host_loop_select_interrupt_stack(
    std::uint32_t hook_stack,
    std::uint32_t interrupted_stack)
{
    return anyps1::select_ps1_interrupt_stack(
        hook_stack, interrupted_stack);
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_bios_event(
    std::uint32_t function,
    std::uint32_t argument0,
    std::uint32_t argument1,
    std::uint32_t argument2,
    std::uint32_t argument3)
{
    if (native_host_loop == nullptr) return 0u;
    return native_host_loop->call_bios_event(
        function, argument0, argument1, argument2, argument3);
}

ANYPS1_NATIVE_ABI std::uint32_t
anyps1_host_loop_take_bios_event_callback(
    std::uint32_t event_class,
    std::uint32_t spec)
{
    if (native_host_loop == nullptr) return 0u;
    return native_host_loop->take_bios_event_callback(
        event_class, spec);
}

ANYPS1_NATIVE_ABI std::uint32_t
anyps1_host_loop_take_pending_bios_event_callback()
{
    if (native_host_loop == nullptr) return 0u;
    return native_host_loop->take_pending_bios_event_callback();
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_irq_entry(std::uint32_t count)
{
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace", "runtime_irq_entries=0x%08x\n", count);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Irq,
        "entry",
        {{"count", count, false}});
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_runtime_gap(
    std::uint32_t status,
    std::uint32_t source_pc,
    std::uint32_t target_register,
    std::uint32_t target_value,
    std::uint32_t stack_depth)
{
    auto fields = runtime_diagnostics.context_fields();
    fields.insert(
        fields.end(),
        {
            {"status", status, true},
            {"pc", source_pc, true},
            {"register", target_register, false},
            {"target", target_value, true},
            {"stack_depth", stack_depth, false},
        });
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Error,
        "runtime_gap",
        std::move(fields));
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_gap status=0x%08x source_pc=0x%08x "
        "target_register=%u target_value=0x%08x stack_depth=%u\n",
        static_cast<unsigned>(status),
        static_cast<unsigned>(source_pc),
        static_cast<unsigned>(target_register),
        static_cast<unsigned>(target_value),
        static_cast<unsigned>(stack_depth));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_indirect_call(
    std::uint32_t guest_pc,
    std::uint32_t target_register,
    std::uint32_t target_value,
    const std::uint32_t* registers,
    const std::uint32_t* ram,
    std::uint32_t stack_depth)
{
    runtime_diagnostics.record_call(
        guest_pc, target_value, registers == nullptr ? 0u : registers[31]);
    if (!anyps1_log_enabled("cfg", ANYPS1_LOG_TRACE) &&
        !runtime_diagnostics.enabled(anyps1::DiagnosticCategory::Cfg)) {
        return;
    }
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Cfg,
        "indirect_call",
        {
            {"pc", guest_pc, true},
            {"register", target_register, false},
            {"target", target_value, true},
            {"ra", registers == nullptr ? 0u : registers[31], true},
            {"stack", registers == nullptr ? 0u : registers[29], true},
            {"depth", stack_depth, false},
        });
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_indirect_call pc=0x%08x register=%u target=0x%08x "
        "stack_depth=%u\n",
        static_cast<unsigned>(guest_pc),
        static_cast<unsigned>(target_register),
        static_cast<unsigned>(target_value),
        static_cast<unsigned>(stack_depth));
    if (registers != nullptr) {
        for (std::uint32_t index = 0u; index < 32u; ++index) {
            if (registers[index] != 0u) {
                anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_register index=%u value=0x%08x\n",
                    static_cast<unsigned>(index),
                    static_cast<unsigned>(registers[index]));
            }

        }
    }
    if (ram == nullptr) return;
    unsigned matches = 0u;
    for (std::uint32_t index = 0u; index < 0x200000u / 4u; ++index) {
        if (ram[index] != target_value) continue;
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_indirect_slot word=0x%08x address=0x%08x index=%u\n",
            static_cast<unsigned>(target_value),
            static_cast<unsigned>(0x80000000u + index * 4u),
            matches);
        if (++matches == 32u) break;
    }
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_guest_call(
    std::uint32_t guest_pc,
    std::uint32_t target,
    std::uint32_t return_address)
{
    runtime_diagnostics.record_call(
        guest_pc, target, return_address);
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_guest_return(
    std::uint32_t guest_pc,
    std::uint32_t target)
{
    runtime_diagnostics.record_return(guest_pc, target);
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_irq_hook(
    std::uint32_t phase,
    std::uint32_t buffer,
    std::uint32_t target,
    std::uint32_t stack,
    std::uint32_t global)
{
    if (anyps1_log_enabled("irq", ANYPS1_LOG_TRACE)) {
        runtime_diagnostics.emit(
            anyps1::DiagnosticCategory::Irq,
            "hook",
            {
                {"phase", phase, false},
                {"buffer", buffer, true},
                {"target", target, true},
                {"stack", stack, true},
                {"gp", global, true},
            });
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_irq_hook phase=%u buffer=0x%08x target=0x%08x "
            "stack=0x%08x gp=0x%08x\n",
            static_cast<unsigned>(phase),
            static_cast<unsigned>(buffer),
            static_cast<unsigned>(target),
            static_cast<unsigned>(stack),
            static_cast<unsigned>(global));
    }
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_bios_gap(
    std::uint32_t status,
    std::uint32_t source_pc,
    std::uint32_t vector,
    std::uint32_t function)
{
    auto fields = runtime_diagnostics.context_fields();
    fields.insert(
        fields.end(),
        {
            {"status", status, true},
            {"pc", source_pc, true},
            {"vector", vector, true},
            {"function", function, true},
        });
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Bios,
        "gap",
        std::move(fields));
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_bios_gap status=0x%08x source_pc=0x%08x "
        "vector=0x%08x function=0x%08x\n",
        static_cast<unsigned>(status),
        static_cast<unsigned>(source_pc),
        static_cast<unsigned>(vector),
        static_cast<unsigned>(function));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_bios_stub(
    std::uint32_t vector,
    std::uint32_t function)
{
    if (!anyps1_log_enabled("bios", ANYPS1_LOG_TRACE) &&
        !runtime_diagnostics.enabled(anyps1::DiagnosticCategory::Bios)) {
        return;
    }
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Bios,
        "stub",
        {{"vector", vector, true}, {"function", function, true}});
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_bios_stub vector=0x%08x function=0x%08x\n",
        static_cast<unsigned>(vector),
        static_cast<unsigned>(function));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_bios_call(
    std::uint32_t vector,
    std::uint32_t function,
    const std::uint32_t* registers)
{
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Bios,
        "call",
        {
            {"pc", registers == nullptr ? 0u : registers[31], true},
            {"vector", vector, true},
            {"function", function, true},
            {"a0", registers == nullptr ? 0u : registers[4], true},
            {"a1", registers == nullptr ? 0u : registers[5], true},
            {"a2", registers == nullptr ? 0u : registers[6], true},
            {"a3", registers == nullptr ? 0u : registers[7], true},
        });
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_bios_result(
    std::uint32_t vector,
    std::uint32_t function,
    std::uint32_t result)
{
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Bios,
        "result",
        {
            {"vector", vector, true},
            {"function", function, true},
            {"result", result, true},
        });
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_mmio_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value,
    std::uint32_t guest_ra)
{
    const bool trace_interrupt_registers =
        anyps1_log_enabled("irq", ANYPS1_LOG_TRACE) &&
        (address == 0x1F801070u || address == 0x1F801074u);
    const bool trace_cd_registers =
        anyps1_log_enabled("cd", ANYPS1_LOG_TRACE) &&
        address >= 0x1F801800u &&
        address <= 0x1F801803u;
    if (trace_interrupt_registers ||
        trace_cd_registers ||
        (address >= 0x1F801080u && address < 0x1F801100u)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_mmio_store guest_pc=0x%08x address=0x%08x value=0x%08x "
            "guest_ra=0x%08x\n",
            static_cast<unsigned>(guest_pc),
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            static_cast<unsigned>(guest_ra));
    }
    runtime_diagnostics.emit(
        address >= 0x1F801800u && address <= 0x1F801803u
            ? anyps1::DiagnosticCategory::Cd
            : address == 0x1F801070u || address == 0x1F801074u
                ? anyps1::DiagnosticCategory::Irq
                : address >= 0x1F801080u && address < 0x1F801100u
                    ? anyps1::DiagnosticCategory::Dma
                    : anyps1::DiagnosticCategory::State,
        "mmio_store",
        {
            {"pc", guest_pc, true},
            {"address", address, true},
            {"value", value, true},
            {"ra", guest_ra, true},
        });
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_ram_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value)
{
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Ram,
        "store",
        {
            {"pc", guest_pc, true},
            {"address", address, true},
            {"value", value, true},
        });
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_ram_store guest_pc=0x%08x address=0x%08x value=0x%08x\n",
        static_cast<unsigned>(guest_pc),
        static_cast<unsigned>(address),
        static_cast<unsigned>(value));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_ram_load(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value)
{
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Ram,
        "load",
        {
            {"pc", guest_pc, true},
            {"address", address, true},
            {"value", value, true},
        });
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_ram_load guest_pc=0x%08x address=0x%08x value=0x%08x\n",
        static_cast<unsigned>(guest_pc),
        static_cast<unsigned>(address),
        static_cast<unsigned>(value));
}


ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_frame_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->frame_count();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_presented_frame_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->presented_frame_count();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_changed_frame_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->changed_frame_count();
}

ANYPS1_NATIVE_ABI std::uint64_t anyps1_host_loop_presented_frame_checksum()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->presented_frame_checksum();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_vblank_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->vblank_count();
}

ANYPS1_NATIVE_ABI std::uint64_t anyps1_host_loop_queued_audio_samples()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->queued_audio_samples();
}

ANYPS1_NATIVE_ABI std::uint64_t anyps1_host_loop_audio_output_frames()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->audio_output_frame_count();
}

ANYPS1_NATIVE_ABI std::uint64_t anyps1_host_loop_audio_output_checksum()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->audio_output_checksum();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_audio_output_peak()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->audio_output_peak();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_gpu_command_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->gpu_command_count();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_dma_write_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->dma_write_count();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_gpu_vram_write_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->gpu_vram_write_count();
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_dma_state()
{
    if (!should_trace_runtime_state(0u)) return;
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Dma,
        "state",
        {
            {"madr", native_host_loop->mmio_read(0x1F8010A0u), true},
            {"bcr", native_host_loop->mmio_read(0x1F8010A4u), true},
            {"chcr", native_host_loop->mmio_read(0x1F8010A8u), true},
            {"direction",
             (native_host_loop->mmio_read(0x1F8010A8u) >> 1u) & 1u,
             false},
            {"completion",
             (native_host_loop->mmio_read(0x1F8010A8u) >> 24u) & 1u,
             false},
            {"gpu_dma", native_host_loop->dma_write_count(), false},
            {"gpu_vram_write",
             native_host_loop->gpu_vram_write_count(), false},
        });
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_dma_state madr=0x%08x bcr=0x%08x chcr=0x%08x gpu_dma=%u gpu_vram_write=%u\n",
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A0u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A4u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A8u)),
        static_cast<unsigned>(native_host_loop->dma_write_count()),
        static_cast<unsigned>(native_host_loop->gpu_vram_write_count()));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_audio_state()
{
    if (!should_trace_runtime_state(1u)) return;
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Spu,
        "state",
        {
            {"frames",
             static_cast<std::uint64_t>(
                 native_host_loop->audio_output_frame_count()), false},
            {"peak", native_host_loop->audio_output_peak(), true},
            {"checksum",
             native_host_loop->audio_output_checksum(), true},
            {"dma_words",
             native_host_loop->spu_dma_word_count(), false},
            {"voices",
             native_host_loop->active_spu_voice_count(), false},
        });
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_audio_frames=0x%08x runtime_audio_peak=0x%08x "
        "runtime_audio_checksum=0x%08x\n"
        "runtime_spu_dma_words=0x%08x\n"
        "runtime_audio_voices=0x%08x\n",
        static_cast<unsigned>(native_host_loop->audio_output_frame_count()),
        static_cast<unsigned>(native_host_loop->audio_output_peak()),
        static_cast<unsigned>(
            native_host_loop->audio_output_checksum()),
        static_cast<unsigned>(
            native_host_loop->spu_dma_word_count()),
        static_cast<unsigned>(
            native_host_loop->active_spu_voice_count()));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_gpu_state()
{
    if (!should_trace_runtime_state(2u)) return;
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Gpu,
        "state",
        {
            {"frames", native_host_loop->frame_count(), false},
            {"changed", native_host_loop->changed_frame_count(), false},
            {"commands", native_host_loop->gpu_command_count(), false},
            {"vram_writes",
             native_host_loop->gpu_vram_write_count(), false},
            {"polygons", native_host_loop->gpu_polygon_count(), false},
            {"rectangles", native_host_loop->gpu_rectangle_count(), false},
            {"transfers", native_host_loop->gpu_transfer_count(), false},
            {"display_x", native_host_loop->gpu_display_x(), false},
            {"display_y", native_host_loop->gpu_display_y(), false},
            {"display_width", native_host_loop->gpu_display_width(), false},
            {"display_height", native_host_loop->gpu_display_height(), false},
        });
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_frame=0x%08x "
        "runtime_changed_frames=0x%08x "
        "runtime_gpu=0x%08x "
        "runtime_gpu_vram=0x%08x "
        "runtime_gpu_polygons=0x%08x "
        "runtime_gpu_rectangles=0x%08x "
        "runtime_gpu_transfers=0x%08x "
        "runtime_gp1_commands=0x%08x "
        "runtime_gpu_dma_block_words=0x%08x "
        "runtime_gpu_dma_linked_nodes=0x%08x "
        "runtime_vram_nonzero=0x%08x "
        "runtime_vram_checksum=0x%08x "
        "runtime_display_x=0x%08x "
        "runtime_display_y=0x%08x "
        "runtime_display_width=0x%08x "
        "runtime_display_height=0x%08x\n",
        static_cast<unsigned>(native_host_loop->frame_count()),
        static_cast<unsigned>(native_host_loop->changed_frame_count()),
        static_cast<unsigned>(native_host_loop->gpu_command_count()),
        static_cast<unsigned>(native_host_loop->gpu_vram_write_count()),
        static_cast<unsigned>(native_host_loop->gpu_polygon_count()),
        static_cast<unsigned>(native_host_loop->gpu_rectangle_count()),
        static_cast<unsigned>(native_host_loop->gpu_transfer_count()),
        static_cast<unsigned>(native_host_loop->gp1_command_count()),
        static_cast<unsigned>(native_host_loop->gpu_dma_block_words()),
        static_cast<unsigned>(native_host_loop->gpu_dma_linked_nodes()),
        static_cast<unsigned>(native_host_loop->gpu_vram_nonzero()),
        static_cast<unsigned>(
            native_host_loop->gpu_vram_checksum()),
        static_cast<unsigned>(native_host_loop->gpu_display_x()),
        static_cast<unsigned>(native_host_loop->gpu_display_y()),
        static_cast<unsigned>(native_host_loop->gpu_display_width()),
        static_cast<unsigned>(native_host_loop->gpu_display_height()));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_guest_pc(
    std::uint32_t guest_pc,
    const std::uint32_t* registers)
{
    runtime_diagnostics.observe_registers(registers);
    runtime_diagnostics.observe_pc(guest_pc);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Cfg,
        "pc",
        {{"pc", guest_pc, true}});
    if (!should_trace_runtime_state(3u)) return;
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace", "runtime_guest_pc=0x%08x\n",
                 static_cast<unsigned>(guest_pc));
    if (registers != nullptr &&
        anyps1_log_enabled("state", ANYPS1_LOG_TRACE)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_guest_registers pc=0x%08x "
            "v0=0x%08x v1=0x%08x a0=0x%08x s0=0x%08x "
            "s2=0x%08x sp=0x%08x ra=0x%08x\n",
            static_cast<unsigned>(guest_pc),
            static_cast<unsigned>(registers[2]),
            static_cast<unsigned>(registers[3]),
            static_cast<unsigned>(registers[4]),
            static_cast<unsigned>(registers[16]),
            static_cast<unsigned>(registers[18]),
            static_cast<unsigned>(registers[29]),
            static_cast<unsigned>(registers[31]));
    }
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_termination(
    std::uint32_t kind,
    std::uint32_t guest_pc)
{
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Error,
        "termination",
        {{"kind", kind, true}, {"pc", guest_pc, true}});
    runtime_diagnostics.summary(kind, "termination");
    anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace",
        "runtime_termination kind=0x%08x guest_pc=0x%08x\n",
        static_cast<unsigned>(kind),
        static_cast<unsigned>(guest_pc));
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_spu_write_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->spu_write_count();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_cd_write_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->cd_write_count();
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_remove_cd()
{
    if (native_host_loop != nullptr) native_host_loop->remove_cd();
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_vulkan_init(
    const char* title,
    std::uint32_t width,
    std::uint32_t height)
{
    if (native_host_loop == nullptr) {
        native_host_loop = std::make_unique<anyps1::NativeHostLoopRuntime>();
    }
    std::string error;
    return native_host_loop->vulkan_init(
        title == nullptr ? "AnyPS1" : title,
        width,
        height,
        error);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_vulkan_present()
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->vulkan_present(error);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_memory_card_open(int slot, const char* path)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->open_memory_card(
        slot,
        path == nullptr ? "" : path,
        error) ? 0 : host_runtime_error();
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_memory_card_read(
    int slot,
    std::uint32_t block,
    std::uint32_t offset)
{
    static std::uint8_t scratch[2][128]{};
    if (native_host_loop == nullptr ||
        slot < 0 || slot >= 2 ||
        block >= 1024u ||
        offset > 124u) {
        return -1;
    }
    std::string error;
    if (!native_host_loop->read_memory_card(
            slot,
            block,
            scratch[slot],
            128u,
            error)) {
        return -1;
    }
    const std::uint32_t value =
        static_cast<std::uint32_t>(scratch[slot][offset])
        | (static_cast<std::uint32_t>(scratch[slot][offset + 1u]) << 8)
        | (static_cast<std::uint32_t>(scratch[slot][offset + 2u]) << 16)
        | (static_cast<std::uint32_t>(scratch[slot][offset + 3u]) << 24);
    return static_cast<int>(value);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_memory_card_write(
    int slot,
    std::uint32_t block,
    std::uint32_t offset,
    std::uint32_t value)
{
    static std::uint8_t scratch[2][128]{};
    if (native_host_loop == nullptr ||
        slot < 0 || slot >= 2 ||
        block >= 1024u ||
        offset > 124u) {
        return host_runtime_error();
    }
    std::string error;
    if (!native_host_loop->read_memory_card(
            slot,
            block,
            scratch[slot],
            128u,
            error)) {
        return host_runtime_error();
    }
    scratch[slot][offset] = static_cast<std::uint8_t>(value);
    scratch[slot][offset + 1u] = static_cast<std::uint8_t>(value >> 8);
    scratch[slot][offset + 2u] = static_cast<std::uint8_t>(value >> 16);
    scratch[slot][offset + 3u] = static_cast<std::uint8_t>(value >> 24);
    return native_host_loop->write_memory_card(
        slot,
        block,
        scratch[slot],
        128u,
        error) ? 0 : host_runtime_error();
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_memory_card_close(int slot)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->close_memory_card(slot, error)
        ? 0
        : host_runtime_error();
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_memory_card_bios(
    std::uint32_t function,
    const std::uint32_t* registers,
    std::uint32_t* ram)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    return native_host_loop->memory_card_bios(
        function, registers, ram);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_guest_file_open(
    const std::uint32_t* ram,
    std::uint32_t address,
    int write)
{
    if (native_host_loop == nullptr) return -1;
    const int result = native_host_loop->open_guest_file(
        ram, address, write != 0);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::File,
        "open",
        {
            {"address", address, true},
            {"write", static_cast<std::uint32_t>(write != 0), false},
            {"handle", static_cast<std::uint32_t>(result), false},
        });
    return static_cast<int>(
        anyps1::GuestFileRuntime::normalize_result(result));
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_guest_file_read(
    int handle,
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size)
{
    if (native_host_loop == nullptr) return -1;
    const int result = native_host_loop->read_guest_file(
        handle, ram, address, size);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::File,
        "read",
        {
            {"handle", static_cast<std::uint32_t>(handle), false},
            {"address", address, true},
            {"size", size, false},
            {"result", static_cast<std::uint32_t>(result), false},
        });
    return static_cast<int>(
        anyps1::GuestFileRuntime::normalize_result(result));
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_guest_file_write(
    int handle,
    const std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size)
{
    if (native_host_loop == nullptr) return -1;
    const int result = native_host_loop->write_guest_file(
        handle, ram, address, size);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::File,
        "write",
        {
            {"handle", static_cast<std::uint32_t>(handle), false},
            {"address", address, true},
            {"size", size, false},
            {"result", static_cast<std::uint32_t>(result), false},
        });
    if (anyps1_log_enabled("file", ANYPS1_LOG_TRACE)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","runtime_file_write handle=%d address=0x%08x size=%u result=%d\n",
            handle,
            static_cast<unsigned>(address),
            static_cast<unsigned>(size),
            result);
    }
    return static_cast<int>(
        anyps1::GuestFileRuntime::normalize_result(result));
}

long anyps1_host_loop_guest_file_seek(
    int handle,
    long offset,
    int origin)
{
    if (native_host_loop == nullptr) return -1;
    const long result = native_host_loop->seek_guest_file(
        handle, offset, origin);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::File,
        "seek",
        {
            {"handle", static_cast<std::uint32_t>(handle), false},
            {"offset", static_cast<std::uint64_t>(offset), true},
            {"origin", static_cast<std::uint32_t>(origin), false},
            {"result", static_cast<std::uint64_t>(result), true},
        });
    return static_cast<long>(
        anyps1::GuestFileRuntime::normalize_result(result));
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_guest_file_close(int handle)
{
    if (native_host_loop == nullptr) return -1;
    const int result = native_host_loop->close_guest_file(handle);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::File,
        "close",
        {
            {"handle", static_cast<std::uint32_t>(handle), false},
            {"result", static_cast<std::uint32_t>(result), false},
        });
    return static_cast<int>(
        anyps1::GuestFileRuntime::normalize_result(result));
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_load_guest_executable(
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t stack_base,
    std::uint32_t stack_offset,
    std::uint32_t* state)
{
    if (native_host_loop == nullptr || state == nullptr) return -1;
    return native_host_loop->load_guest_executable(
        ram,
        address,
        stack_base,
        stack_offset,
        state + 0u,
        state + 1u,
        state + 2u);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_disc_open(const char* path, int mode2)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->open_disc(
        path == nullptr ? "" : path,
        mode2 != 0,
        error) ? 0 : host_runtime_error();
}

ANYPS1_NATIVE_ABI std::uint32_t anyps1_host_loop_disc_read(
    std::uint32_t lba,
    std::uint32_t offset)
{
    static std::uint8_t sector[2048]{};
    if (native_host_loop == nullptr) {
        report_unavailable_host_runtime("disc read");
        return 0u;
    }
    if (offset > 2044u) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","host_runtime_error=disc read offset %u is out of range\n",
            static_cast<unsigned>(offset));
        return 0u;
    }
    std::string error;
    if (!native_host_loop->read_disc(
            lba,
            sector,
            2048u,
            error)) {
        anyps1_log_printf("runtime", ANYPS1_LOG_TRACE, "native_trace","host_runtime_error=disc read at LBA %u failed: %s\n",
            static_cast<unsigned>(lba),
            error.c_str());
        return 0u;
    }
    const std::uint32_t word =
        static_cast<std::uint32_t>(sector[offset])
        | (static_cast<std::uint32_t>(sector[offset + 1u]) << 8)
        | (static_cast<std::uint32_t>(sector[offset + 2u]) << 16)
        | (static_cast<std::uint32_t>(sector[offset + 3u]) << 24);
    runtime_diagnostics.emit(
        anyps1::DiagnosticCategory::Cd,
        "sector_read",
        {
            {"lba", lba, false},
            {"offset", offset, false},
            {"word", word, true},
        });
    return word;
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_disc_close()
{
    if (native_host_loop != nullptr) native_host_loop->close_disc();
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_shutdown()
{
    if (native_host_loop != nullptr) {
        runtime_diagnostics.emit(
            anyps1::DiagnosticCategory::State,
            "runtime_snapshot",
            {
                {"frames", native_host_loop->frame_count(), false},
                {"changed_frames",
                 native_host_loop->changed_frame_count(), false},
                {"gpu_commands",
                 native_host_loop->gpu_command_count(), false},
                {"gpu_transfers",
                 native_host_loop->gpu_transfer_count(), false},
                {"vram_nonzero",
                 native_host_loop->gpu_vram_nonzero(), false},
                {"cd_writes",
                 native_host_loop->cd_write_count(), false},
                {"dma_writes",
                 native_host_loop->dma_write_count(), false},
                {"spu_writes",
                 native_host_loop->spu_write_count(), false},
                {"audio_peak",
                 native_host_loop->audio_output_peak(), false},
            },
            anyps1::DiagnosticLevel::Blocker);
    }
    runtime_diagnostics.shutdown(0u, "host_shutdown");
    if (native_host_loop != nullptr) {
        native_host_loop->shutdown();
        native_host_loop.reset();
    }
}

}
