#include "host/HostServices.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {

anyps1::NativeHostLoopRuntime* native_host_loop = nullptr;

int host_runtime_error()
{
    return static_cast<int>(anyps1::HostExitCode::HostRuntimeError);
}

}

extern "C" {

int anyps1_host_loop_init(const char* title)
{
    if (native_host_loop == nullptr) {
        native_host_loop = new anyps1::NativeHostLoopRuntime();
    }
    std::string error;
    return native_host_loop->initialize(
        title == nullptr ? "AnyPS1" : title,
        640,
        480,
        "",
        error) ? 0 : host_runtime_error();
}

int anyps1_host_loop_poll()
{
    if (native_host_loop == nullptr) return host_runtime_error();
    anyps1::Ps1InputState input;
    std::string error;
    if (!native_host_loop->poll(input, error)) return host_runtime_error();
    return native_host_loop->should_close() ? 1 : 0;
}

int anyps1_host_loop_present(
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

std::uint32_t anyps1_host_loop_controller_state()
{
    return native_host_loop == nullptr
        ? 0xFFFFu
        : native_host_loop->controller_state();
}

int anyps1_host_loop_spu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    return native_host_loop == nullptr
        ? host_runtime_error()
        : native_host_loop->spu_write(address, value);
}

std::uint32_t anyps1_host_loop_spu_read(std::uint32_t address)
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->spu_read(address);
}

int anyps1_host_loop_audio_queue(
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

int anyps1_host_loop_gpu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    return native_host_loop == nullptr
        ? host_runtime_error()
        : native_host_loop->gpu_write(address, value);
}

std::uint32_t anyps1_host_loop_mmio_read(std::uint32_t address)
{
    if (native_host_loop == nullptr) return 0u;
    if (address >= 0x1F801C00u && address < 0x1F801E00u) {
        return native_host_loop->spu_read(address);
    }
    return native_host_loop->mmio_read(address);
}

int anyps1_host_loop_mmio_write(
    std::uint32_t address,
    std::uint32_t value,
    const std::uint32_t* ram)
{
    if (!native_host_loop) return host_runtime_error();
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
    const int status =
        address >= 0x1F801C00u && address < 0x1F801E00u
            ? native_host_loop->spu_write(address, value)
            : native_host_loop->mmio_write(address, value, ram);
    if (status) {
        std::fprintf(stderr,
            "runtime_mmio_write_error address=0x%08x value=0x%08x status=%d\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            status);
        return status;
    }
    if (address != 0x1F801088u &&
        address != 0x1F801098u &&
        address != 0x1F8010A8u &&
        address != 0x1F8010B8u) {
        return status;
    }
    const int dma_status = native_host_loop->dma_execute(ram);
    if (dma_status) {
        std::fprintf(stderr,
            "runtime_dma_error address=0x%08x value=0x%08x status=%d\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            dma_status);
    }
    return dma_status;
}

int anyps1_host_loop_dma_execute(
    const std::uint32_t* ram)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::fprintf(
        stderr,
        "runtime_dma_execute source=0x%08x bcr=0x%08x chcr=0x%08x\n",
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A0u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A4u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A8u)));
    const int status = native_host_loop->dma_execute(ram);
    std::fprintf(
        stderr,
        "runtime_dma_result status=%d gpu_dma=%u gpu_vram_write=%u\n",
        status,
        static_cast<unsigned>(native_host_loop->gpu_dma_count()),
        static_cast<unsigned>(native_host_loop->gpu_vram_write_count()));
    return status;
}

int anyps1_host_loop_tick(std::uint32_t cycles)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    return native_host_loop->tick(cycles);
}

int anyps1_host_loop_plan_interrupt_dispatch(
    std::uint32_t active,
    std::uint32_t interrupt_status,
    std::uint32_t interrupt_mask,
    std::uint32_t cop0_status,
    std::uint32_t irq_buffer,
    std::uint32_t delay_remaining)
{
    return static_cast<int>(
        anyps1::plan_ps1_interrupt_dispatch(
            active,
            interrupt_status,
            interrupt_mask,
            cop0_status,
            irq_buffer,
            delay_remaining));
}

void anyps1_host_loop_trace_irq_entry(std::uint32_t count)
{
    std::fprintf(stderr, "runtime_irq_entries=0x%08x\n", count);
}

void anyps1_host_loop_trace_runtime_gap(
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

void anyps1_host_loop_trace_bios_gap(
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

void anyps1_host_loop_trace_mmio_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value)
{
    if (address >= 0x1F801080u && address < 0x1F801100u) {
        std::fprintf(
            stderr,
            "runtime_mmio_store guest_pc=0x%08x address=0x%08x value=0x%08x\n",
            static_cast<unsigned>(guest_pc),
            static_cast<unsigned>(address),
            static_cast<unsigned>(value));
    }
}

void anyps1_host_loop_trace_ram_store(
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



std::uint32_t anyps1_host_loop_frame_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->frame_count();
}

std::uint32_t anyps1_host_loop_presented_frame_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->presented_frame_count();
}

std::uint32_t anyps1_host_loop_changed_frame_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->changed_frame_count();
}

std::uint64_t anyps1_host_loop_presented_frame_checksum()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->presented_frame_checksum();
}

std::uint32_t anyps1_host_loop_vblank_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->vblank_count();
}

std::uint64_t anyps1_host_loop_queued_audio_samples()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->queued_audio_samples();
}

std::uint64_t anyps1_host_loop_audio_output_frames()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->audio_output_frame_count();
}

std::uint64_t anyps1_host_loop_audio_output_checksum()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->audio_output_checksum();
}

std::uint32_t anyps1_host_loop_audio_output_peak()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->audio_output_peak();
}

std::uint32_t anyps1_host_loop_gpu_command_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->gpu_command_count();
}

std::uint32_t anyps1_host_loop_gpu_dma_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->gpu_dma_count();
}

std::uint32_t anyps1_host_loop_gpu_vram_write_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->gpu_vram_write_count();
}

void anyps1_host_loop_trace_dma_state()
{
    if (native_host_loop == nullptr) return;
    std::fprintf(
        stderr,
        "runtime_dma_state madr=0x%08x bcr=0x%08x chcr=0x%08x gpu_dma=%u gpu_vram_write=%u\n",
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A0u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A4u)),
        static_cast<unsigned>(native_host_loop->mmio_read(0x1F8010A8u)),
        static_cast<unsigned>(native_host_loop->gpu_dma_count()),
        static_cast<unsigned>(native_host_loop->gpu_vram_write_count()));
}

void anyps1_host_loop_trace_audio_state()
{
    if (native_host_loop == nullptr) return;
    std::fprintf(
        stderr,
        "runtime_audio_frames=0x%08x runtime_audio_peak=0x%08x "
        "runtime_audio_checksum=0x%08x\n",
        static_cast<unsigned>(native_host_loop->audio_output_frame_count()),
        static_cast<unsigned>(native_host_loop->audio_output_peak()),
        static_cast<unsigned>(
            native_host_loop->audio_output_checksum()));
}

void anyps1_host_loop_trace_guest_pc(std::uint32_t guest_pc)
{
    std::fprintf(stderr, "runtime_guest_pc=0x%08x\n",
                 static_cast<unsigned>(guest_pc));
}

void anyps1_host_loop_trace_termination(
    std::uint32_t kind,
    std::uint32_t guest_pc)
{
    std::fprintf(stderr,
        "runtime_termination kind=0x%08x guest_pc=0x%08x\n",
        static_cast<unsigned>(kind),
        static_cast<unsigned>(guest_pc));
}

std::uint32_t anyps1_host_loop_spu_write_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->spu_write_count();
}

std::uint32_t anyps1_host_loop_cd_write_count()
{
    return native_host_loop == nullptr
        ? 0u
        : native_host_loop->cd_write_count();
}

void anyps1_host_loop_remove_cd()
{
    if (native_host_loop != nullptr) native_host_loop->remove_cd();
}

int anyps1_host_loop_vulkan_init(
    const char* title,
    std::uint32_t width,
    std::uint32_t height)
{
    if (native_host_loop == nullptr) {
        native_host_loop = new anyps1::NativeHostLoopRuntime();
    }
    std::string error;
    return native_host_loop->vulkan_init(
        title == nullptr ? "AnyPS1" : title,
        width,
        height,
        error);
}

int anyps1_host_loop_vulkan_present()
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->vulkan_present(error);
}

int anyps1_host_loop_memory_card_open(int slot, const char* path)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->open_memory_card(
        slot,
        path == nullptr ? "" : path,
        error) ? 0 : host_runtime_error();
}

int anyps1_host_loop_memory_card_read(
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

int anyps1_host_loop_memory_card_write(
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

void anyps1_host_loop_memory_card_close(int slot)
{
    if (native_host_loop != nullptr) {
        native_host_loop->close_memory_card(slot);
    }
}

int anyps1_host_loop_guest_file_open(
    const std::uint32_t* ram,
    std::uint32_t address,
    int write)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->open_guest_file(
        ram, address, write != 0);
}

int anyps1_host_loop_guest_file_read(
    int handle,
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->read_guest_file(
        handle, ram, address, size);
}

int anyps1_host_loop_guest_file_write(
    int handle,
    const std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->write_guest_file(
        handle, ram, address, size);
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

int anyps1_host_loop_guest_file_close(int handle)
{
    if (native_host_loop == nullptr) return -1;
    return native_host_loop->close_guest_file(handle);
}

int anyps1_host_loop_load_guest_executable(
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

int anyps1_host_loop_disc_open(const char* path, int mode2)
{
    if (native_host_loop == nullptr) return host_runtime_error();
    std::string error;
    return native_host_loop->open_disc(
        path == nullptr ? "" : path,
        mode2 != 0,
        error) ? 0 : host_runtime_error();
}

std::uint32_t anyps1_host_loop_disc_read(
    std::uint32_t lba,
    std::uint32_t offset)
{
    static std::uint8_t sector[2048]{};
    if (native_host_loop == nullptr || offset > 2044u) return 0u;
    std::string error;
    if (!native_host_loop->read_disc(
            lba,
            sector,
            2048u,
            error)) {
        return 0u;
    }
    return static_cast<std::uint32_t>(sector[offset])
        | (static_cast<std::uint32_t>(sector[offset + 1u]) << 8)
        | (static_cast<std::uint32_t>(sector[offset + 2u]) << 16)
        | (static_cast<std::uint32_t>(sector[offset + 3u]) << 24);
}

void anyps1_host_loop_disc_close()
{
    if (native_host_loop != nullptr) native_host_loop->close_disc();
}

void anyps1_host_loop_shutdown()
{
    if (native_host_loop != nullptr) {
        native_host_loop->shutdown();
        delete native_host_loop;
        native_host_loop = nullptr;
    }
}

}
