#include "host/NativeHostRuntime.h"
#include "host/NativeHostAbi.h"
#include "host/BiosTableRuntime.h"
#include "host/InterruptRuntime.h"

#include <cstddef>
#include <cstdint>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#if defined(__x86_64__) && (defined(__clang__) || defined(__GNUC__))
#define ANYPS1_NATIVE_ABI __attribute__((force_align_arg_pointer))
#else
#define ANYPS1_NATIVE_ABI
#endif

namespace {
std::unique_ptr<anyps1::NativeHostLoopRuntime> native_host_loop;
anyps1::BiosTableRuntime native_bios_tables;

int host_runtime_error()
{
    return static_cast<int>(anyps1::HostExitCode::HostRuntimeError);
}

void report_unavailable_host_runtime(const char* operation)
{
    std::fprintf(
        stderr,
        "host_runtime_error=operation %s rejected: runtime is not initialized\n",
        operation);
}

bool should_trace_runtime_state(std::size_t slot)
{
    if (std::getenv("ANYPS1_TRACE_STATE") != nullptr) return true;
    if (native_host_loop == nullptr) return false;
    static std::array<std::uint32_t, 4u> last_frame{};
    static std::array<bool, 4u> initialized{};
    const std::uint32_t frame = native_host_loop->frame_count();
    if (initialized[slot] && last_frame[slot] == frame) return false;
    initialized[slot] = true;
    last_frame[slot] = frame;
    return true;
}

}

extern "C" {

ANYPS1_NATIVE_ABI int anyps1_host_loop_init(const char* title)
{
    if (native_host_loop == nullptr) {
        native_host_loop = std::make_unique<anyps1::NativeHostLoopRuntime>();
    }
    std::string error;
    const bool initialized = native_host_loop->initialize(
        title == nullptr ? "AnyPS1" : title,
        960,
        720,
        "",
        error);
    if (!initialized) {
        std::fprintf(stderr, "host_runtime_error=%s\n", error.c_str());
    }
    return initialized ? 0 : host_runtime_error();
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
        std::fprintf(
            stderr,
            "host_runtime_error=cannot initialize BIOS table 0x%02x\n",
            static_cast<unsigned>(vector));
    }
    return address;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_pad_init(
    std::uint32_t buffer1,
    std::uint32_t size1,
    std::uint32_t buffer2,
    std::uint32_t size2)
{
    if (std::getenv("ANYPS1_TRACE_INPUT") != nullptr) {
        std::fprintf(
            stderr,
            "runtime_pad_init buffer1=0x%08x size1=%u "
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
    if (std::getenv("ANYPS1_TRACE_INPUT") != nullptr)
        std::fprintf(stderr, "runtime_pad_start\n");
    native_host_loop->start_pad();
    return 0;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_pad_stop()
{
    if (native_host_loop == nullptr) return host_runtime_error();
    if (std::getenv("ANYPS1_TRACE_INPUT") != nullptr)
        std::fprintf(stderr, "runtime_pad_stop\n");
    native_host_loop->stop_pad();
    return 0;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_pad_update(std::uint32_t* ram)
{
    return native_host_loop == nullptr
        ? host_runtime_error()
        : native_host_loop->update_pad(ram);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_spu_write(
    std::uint32_t address,
    std::uint32_t value)
{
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
    if (std::getenv("ANYPS1_TRACE_TIMER") != nullptr &&
        address >= 0x1F801100u &&
        address < 0x1F801128u) {
        std::fprintf(
            stderr,
            "runtime_timer_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (std::getenv("ANYPS1_TRACE_IRQ") != nullptr &&
        (address == 0x1F801070u || address == 0x1F801074u)) {
        std::fprintf(
            stderr,
            "runtime_mmio_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (std::getenv("ANYPS1_TRACE_INPUT") != nullptr &&
        address >= 0x1F801040u &&
        address < 0x1F801050u) {
        std::fprintf(
            stderr,
            "runtime_input_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (std::getenv("ANYPS1_TRACE_CD") != nullptr &&
        address >= 0x1F801800u &&
        address <= 0x1F801803u) {
        std::fprintf(
            stderr,
            "runtime_cd_read address=0x%08x value=0x%08x "
            "status=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            static_cast<unsigned>(
                native_host_loop->mmio_read(0x1F801800u)));
    }
    if (std::getenv("ANYPS1_TRACE_CD") != nullptr &&
        address >= 0x1F8010B0u &&
        address <= 0x1F8010B8u) {
        std::fprintf(
            stderr,
            "runtime_cd_dma_read address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (std::getenv("ANYPS1_TRACE_CD") != nullptr &&
        address == 0x1F8010F4u) {
        std::fprintf(
            stderr,
            "runtime_cd_dma_interrupt value=0x%08x\n",
            static_cast<unsigned>(value));
    }
    return value;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_mmio_write(
    std::uint32_t address,
    std::uint32_t value,
    const std::uint32_t* ram)
{
    if (!native_host_loop) return host_runtime_error();
    if (std::getenv("ANYPS1_TRACE_GPU") != nullptr &&
        (address == 0x1F801810u || address == 0x1F801814u)) {
        std::fprintf(
            stderr,
            "runtime_gpu_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (std::getenv("ANYPS1_TRACE_TIMER") != nullptr &&
        address >= 0x1F801100u &&
        address < 0x1F801128u) {
        std::fprintf(
            stderr,
            "runtime_timer_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (std::getenv("ANYPS1_TRACE_INPUT") != nullptr &&
        address >= 0x1F801040u &&
        address < 0x1F801050u) {
        std::fprintf(
            stderr,
            "runtime_input_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (std::getenv("ANYPS1_TRACE_CD") != nullptr &&
        address >= 0x1F801800u &&
        address <= 0x1F801803u) {
        std::fprintf(
            stderr,
            "runtime_cd_write address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (address == 0x1F8010A0u ||
        address == 0x1F8010A4u ||
        address == 0x1F8010A8u) {
        std::fprintf(
            stderr,
            "runtime_dma_register address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    if (address >= 0x1F801080u && address < 0x1F801100u) {
        std::fprintf(
            stderr,
            "runtime_dma_range_store address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
    const int status = native_host_loop->mmio_write(address, value, ram);
    if (status) {
        std::fprintf(stderr,
            "runtime_mmio_write_error address=0x%08x value=0x%08x status=%d\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            status);
        return status;
    }
    return status;
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_tick(std::uint32_t cycles)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    return native_host_loop->tick(cycles);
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
    if (std::getenv("ANYPS1_TRACE_IRQ") != nullptr &&
        (interrupt_status & interrupt_mask) != 0u) {
        std::fprintf(
            stderr,
            "runtime_irq_plan action=%d active=%u status=0x%08x "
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

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_irq_entry(std::uint32_t count)
{
    std::fprintf(stderr, "runtime_irq_entries=0x%08x\n", count);
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_runtime_gap(
    std::uint32_t status,
    std::uint32_t source_pc,
    std::uint32_t target_register,
    std::uint32_t target_value,
    std::uint32_t stack_depth)
{
    std::fprintf(
        stderr,
        "runtime_gap status=0x%08x source_pc=0x%08x "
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
    if (std::getenv("ANYPS1_TRACE_JUMPS") == nullptr) return;
    std::fprintf(
        stderr,
        "runtime_indirect_call pc=0x%08x register=%u target=0x%08x "
        "stack_depth=%u\n",
        static_cast<unsigned>(guest_pc),
        static_cast<unsigned>(target_register),
        static_cast<unsigned>(target_value),
        static_cast<unsigned>(stack_depth));
    if (registers != nullptr) {
        for (std::uint32_t index = 0u; index < 32u; ++index) {
            if (registers[index] != 0u) {
                std::fprintf(
                    stderr,
                    "runtime_register index=%u value=0x%08x\n",
                    static_cast<unsigned>(index),
                    static_cast<unsigned>(registers[index]));
            }
        }
    }
    if (ram == nullptr) return;
    unsigned matches = 0u;
    for (std::uint32_t index = 0u; index < 0x200000u / 4u; ++index) {
        if (ram[index] != target_value) continue;
        std::fprintf(
            stderr,
            "runtime_indirect_slot word=0x%08x address=0x%08x index=%u\n",
            static_cast<unsigned>(target_value),
            static_cast<unsigned>(0x80000000u + index * 4u),
            matches);
        if (++matches == 32u) break;
    }
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_irq_hook(
    std::uint32_t phase,
    std::uint32_t buffer,
    std::uint32_t target,
    std::uint32_t stack,
    std::uint32_t global)
{
    if (std::getenv("ANYPS1_TRACE_IRQ") != nullptr) {
        std::fprintf(
            stderr,
            "runtime_irq_hook phase=%u buffer=0x%08x target=0x%08x "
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
    std::fprintf(
        stderr,
        "runtime_bios_gap status=0x%08x source_pc=0x%08x "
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
    if (std::getenv("ANYPS1_TRACE_BIOS_EVENTS") == nullptr) return;
    std::fprintf(
        stderr,
        "runtime_bios_stub vector=0x%08x function=0x%08x\n",
        static_cast<unsigned>(vector),
        static_cast<unsigned>(function));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_mmio_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value,
    std::uint32_t guest_ra)
{
    const bool trace_interrupt_registers =
        std::getenv("ANYPS1_TRACE_IRQ") != nullptr &&
        (address == 0x1F801070u || address == 0x1F801074u);
    const bool trace_cd_registers =
        std::getenv("ANYPS1_TRACE_CD") != nullptr &&
        address >= 0x1F801800u &&
        address <= 0x1F801803u;
    if (trace_interrupt_registers ||
        trace_cd_registers ||
        (address >= 0x1F801080u && address < 0x1F801100u)) {
        std::fprintf(
            stderr,
            "runtime_mmio_store guest_pc=0x%08x address=0x%08x value=0x%08x "
            "guest_ra=0x%08x\n",
            static_cast<unsigned>(guest_pc),
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            static_cast<unsigned>(guest_ra));
    }
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_ram_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value)
{
    std::fprintf(
        stderr,
        "runtime_ram_store guest_pc=0x%08x address=0x%08x value=0x%08x\n",
        static_cast<unsigned>(guest_pc),
        static_cast<unsigned>(address),
        static_cast<unsigned>(value));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_ram_load(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value)
{
    std::fprintf(
        stderr,
        "runtime_ram_load guest_pc=0x%08x address=0x%08x value=0x%08x\n",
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
    std::fprintf(
        stderr,
        "runtime_dma_state madr=0x%08x bcr=0x%08x chcr=0x%08x gpu_dma=%u gpu_vram_write=%u\n",
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A0u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A4u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A8u)),
        static_cast<unsigned>(native_host_loop->dma_write_count()),
        static_cast<unsigned>(native_host_loop->gpu_vram_write_count()));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_audio_state()
{
    if (!should_trace_runtime_state(1u)) return;
    std::fprintf(
        stderr,
        "runtime_audio_frames=0x%08x runtime_audio_peak=0x%08x "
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
    std::fprintf(
        stderr,
        "runtime_frame=0x%08x "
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

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_guest_pc(std::uint32_t guest_pc)
{
    if (!should_trace_runtime_state(3u)) return;
    std::fprintf(stderr, "runtime_guest_pc=0x%08x\n",
                 static_cast<unsigned>(guest_pc));
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_trace_termination(
    std::uint32_t kind,
    std::uint32_t guest_pc)
{
    std::fprintf(stderr,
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

ANYPS1_NATIVE_ABI void anyps1_host_loop_memory_card_close(int slot)
{
    if (native_host_loop != nullptr) {
        native_host_loop->close_memory_card(slot);
    }
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_guest_file_open(
    const std::uint32_t* ram,
    std::uint32_t address,
    int write)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->open_guest_file(
        ram, address, write != 0);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_guest_file_read(
    int handle,
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->read_guest_file(
        handle, ram, address, size);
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
    if (std::getenv("ANYPS1_TRACE_FILE") != nullptr) {
        std::fprintf(
            stderr,
            "runtime_file_write handle=%d address=0x%08x size=%u result=%d\n",
            handle,
            static_cast<unsigned>(address),
            static_cast<unsigned>(size),
            result);
    }
    return result;
}

long anyps1_host_loop_guest_file_seek(
    int handle,
    long offset,
    int origin)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->seek_guest_file(
        handle, offset, origin);
}

ANYPS1_NATIVE_ABI int anyps1_host_loop_guest_file_close(int handle)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->close_guest_file(handle);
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
        std::fprintf(
            stderr,
            "host_runtime_error=disc read offset %u is out of range\n",
            static_cast<unsigned>(offset));
        return 0u;
    }
    std::string error;
    if (!native_host_loop->read_disc(
            lba,
            sector,
            2048u,
            error)) {
        std::fprintf(
            stderr,
            "host_runtime_error=disc read at LBA %u failed: %s\n",
            static_cast<unsigned>(lba),
            error.c_str());
        return 0u;
    }
    return static_cast<std::uint32_t>(sector[offset])
        | (static_cast<std::uint32_t>(sector[offset + 1u]) << 8)
        | (static_cast<std::uint32_t>(sector[offset + 2u]) << 16)
        | (static_cast<std::uint32_t>(sector[offset + 3u]) << 24);
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_disc_close()
{
    if (native_host_loop != nullptr) native_host_loop->close_disc();
}

ANYPS1_NATIVE_ABI void anyps1_host_loop_shutdown()
{
    if (native_host_loop != nullptr) {
        native_host_loop->shutdown();
        native_host_loop.reset();
    }
}

}
