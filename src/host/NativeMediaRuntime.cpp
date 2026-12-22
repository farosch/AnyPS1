#include "host/NativeMediaRuntime.h"
#include "host/HostTiming.h"
#include "host/GpuDma.h"
#include "host/DeviceRuntime.h"
#include "host/NativeRuntimeCore.h"
#include "diagnostics/StructuredLog.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace anyps1 {

void NativeMediaRuntime::set_controller_state(std::uint32_t buttons)
{
    if (buttons != controller_buttons) {
        bios_events.deliver_event(0xF0000009u, 0x20u);
    }
    controller_buttons = buttons;
    joy_port.set_controller_buttons(buttons);
}

void NativeMediaRuntime::set_controller_input(const Ps1InputState& state)
{
    const auto axis = [](std::int16_t value) {
        return static_cast<unsigned char>(
            static_cast<std::uint32_t>(
                static_cast<std::int32_t>(value) + 32768) >> 8u);
    };
    set_controller_state(state.buttons);
    joy_port.set_controller_state(
        0u, 0u, state.buttons,
        axis(state.right_x),
        axis(state.right_y),
        axis(state.left_x),
        axis(state.left_y));
    if (state.analog_connected &&
        joy_port.controller_device_state[0] ==
            JoyPort::PadDevice::Digital) {
        joy_port.configure_pad(
            0u, JoyPort::PadDevice::Analog);
    }
    joy_port.set_mouse_state(
        0u, 0u, state.mouse_buttons,
        state.mouse_delta_x, state.mouse_delta_y);
}

std::uint32_t NativeMediaRuntime::read(std::uint32_t address)
{
    const NativeMmioDevice device = classify_native_mmio(address);
    if (device == NativeMmioDevice::CacheControl) return cache_control;
    if (device == NativeMmioDevice::MemoryControl) {
        return memory_control[(address - 0x1F801000u) >> 2u];
    }
    if (device == NativeMmioDevice::RamSize) return ram_size_config;
    if (device == NativeMmioDevice::Joy) return joy_port.read(address);
    if (device == NativeMmioDevice::Cd) return cd_port.read(address & 3u);
    if (device == NativeMmioDevice::Timer) return TimerRuntime::read(address);
    if (device == NativeMmioDevice::Interrupt && address == 0x1F801070u)
        return interrupt_status;
    if (device == NativeMmioDevice::Interrupt) return interrupt_mask;
    if (address == 0x1F8010F0u ||
        address == 0x1F8010F4u) return DmaRuntime::read(address);
    if (address == 0x1F801810u) {
        gpu_renderer.vram = gpu_vram.data();
        return gpu_renderer.read_gp0();
    }
    if (address == 0x1F801814u) {
        return gpu_renderer.status();
    }
    if (address == 0x1F801824u) return mdec.status;
    if (address == 0x1F801080u) return mdec.dma_address;
    if (address == 0x1F801084u) return mdec.dma_blocks;
    if (address == 0x1F801088u) return mdec.dma_control;
    if (DmaRuntime::handles(address)) return DmaRuntime::read(address);
    return 0u;
}

int NativeMediaRuntime::write(
    std::uint32_t address,
    std::uint32_t value,
    std::uint32_t* ram,
    std::uint32_t* scratchpad)
{
    const NativeMmioDevice device = classify_native_mmio(address);
    if (device == NativeMmioDevice::CacheControl) {
        cache_control = value;
        return 0;
    }
    if (device == NativeMmioDevice::MemoryControl) {
        memory_control[(address - 0x1F801000u) >> 2u] = value;
        return 0;
    }
    if (device == NativeMmioDevice::RamSize) {
        ram_size_config = value;
        return 0;
    }
    if (device == NativeMmioDevice::Joy) {
        const int status = joy_port.write(address, value);
        if (status == 0 && joy_port.irq_pending) interrupt_status |= 0x80u;
        return status;
    }
    if (device == NativeMmioDevice::Timer)
        return TimerRuntime::write(address, value);
    if (address == 0x1F801820u) return mdec.write_word(value);
    if (address == 0x1F801824u) {
        mdec.write_control(value);
        return 0;
    }
    if (device == NativeMmioDevice::Cd) {
        ++cd_write_count;
        const std::uint32_t previous_pending =
            cd_port.flags & cd_port.enable;
        const std::uint32_t previous_flags = cd_port.flags;
        const int status =
            cd_port.write(address & 3u, value, interrupt_status);
        if (status == 0 &&
            (cd_port.cd_volume_write_mask & 0x10u) != 0u) {
            set_cd_matrix(
                static_cast<std::uint8_t>(
                    cd_port.cd_volume_left_to_left),
                static_cast<std::uint8_t>(
                    cd_port.cd_volume_left_to_right),
                static_cast<std::uint8_t>(
                    cd_port.cd_volume_right_to_right),
                static_cast<std::uint8_t>(
                    cd_port.cd_volume_right_to_left));
            cd_port.cd_volume_write_mask = 0u;
        }
        if (anyps1_log_enabled("cd", ANYPS1_LOG_TRACE)) {
            anyps1_log_printf("media", ANYPS1_LOG_TRACE, "native_trace","runtime_cd_write_state command=0x%08x status=%d "
                "index=%u flags=%u enable=%u response=%u "
                "parameters=%u\n",
                static_cast<unsigned>(value),
                status,
                cd_port.index,
                cd_port.flags,
                cd_port.enable,
                cd_port.response_pending ? cd_port.response_count : 0u,
                cd_port.parameters);
        }
        if (status == 0 &&
            (cd_port.flags != previous_flags ||
             ((previous_pending == 0u) &&
              (cd_port.flags & cd_port.enable) != 0u)) &&
            cd_port.flags != 0u) {
            deliver_cd_interrupt(cd_port.flags);
        }
        return status;
    }
    if (address == 0x1F801070u) {
        interrupt_status &= value;
        return 0;
    }
    if (address == 0x1F801074u) {
        interrupt_mask = value & 0x7ffu;
        return 0;
    }
    if (address == 0x1F8010F4u) {
        DmaRuntime::write_interrupt_control(value, interrupt_status);
        return 0;
    }
    if (address == 0x1F8010F0u) {
        const int control_status =
            DmaRuntime::write_control(address, value);
        if (control_status != 0) return control_status;
        for (std::uint32_t channel = 0u;
             channel < 7u && ram != nullptr; ++channel) {
            if (dma_channel_waiting[channel] &&
                DmaRuntime::channel_enabled(channel)) {
                const int status =
                    execute_dma_channel(channel, ram, scratchpad);
                if (status != 0) return status;
            }
        }
        return 0;
    }
    if (address == 0x1F801810u || address == 0x1F801814u) {
        return gpu_write(address, value);
    }
    if (address >= 0x1F801080u && address < 0x1F801100u) {
        if (address == 0x1F801080u) mdec.dma_address = value & 0xfffffcu;
        if (address == 0x1F801084u) mdec.dma_blocks = value;
        if (address < 0x1F8010F0u) {
            if (DmaRuntime::write_channel(address, value) != 0) return 17;
            if (DmaRuntime::register_for(address) == 8u) {
                const std::uint32_t channel =
                    DmaRuntime::channel_for(address);
                if (ram != nullptr && (value & (1u << 24u))) {
                    const int status =
                        execute_dma_channel(channel, ram, scratchpad);
                    return status;
                }
            }
            return 0;
        }
        return 0;
    }
    return 17;
}

int NativeMediaRuntime::spu_write(std::uint32_t address, std::uint32_t value)
{
    const int status = SpuRuntime::write(address, value);
    if (irq_asserted) interrupt_status |= 0x200u;
    return status;
}

void NativeMediaRuntime::deliver_cd_interrupt(std::uint32_t interrupt)
{
    bios_events.deliver_cd_interrupt(interrupt);
}

std::uint32_t NativeMediaRuntime::spu_read(std::uint32_t address) const
{
    return SpuRuntime::read(address);
}

int NativeMediaRuntime::execute_dma_channel(
    std::uint32_t channel,
    std::uint32_t* ram,
    std::uint32_t* scratchpad)
{
    if (channel >= 7u) return 17;
    std::uint32_t& source = dma_channel_source[channel];
    std::uint32_t& bcr = dma_channel_bcr[channel];
    std::uint32_t& chcr = dma_channel_chcr[channel];
    dma_channel_words[channel] = 0u;
    if (!(chcr & (1u << 24u))) return 17;
    if (!DmaRuntime::channel_enabled(channel)) {
        dma_channel_waiting[channel] = true;
        return 0;
    }
    dma_channel_waiting[channel] = false;

    dma_channel_completed[channel] = false;
    int status = 17;
    if (channel == 0u) {
        mdec.dma_address = source;
        mdec.dma_blocks = bcr;
        status = mdec.start_dma(chcr, ram);
    } else if (channel == 1u) {
        status = mdec.transfer_output(chcr, source, bcr, ram);
        if (status == 0) {
            dma_channel_source[channel] +=
                (bcr & 0xFFFFu) *
                (bcr >> 16 ? bcr >> 16 : 1u) * 4u;
            dma_channel_words[channel] =
                (bcr & 0xFFFFu) *
                (bcr >> 16 ? bcr >> 16 : 1u);
            chcr &= ~0x11000000u;
        }
    } else if (channel == 4u) {
        status = DmaRuntime::transfer_spu(
            ram, static_cast<SpuRuntime&>(*this), interrupt_status);
        if (irq_asserted) interrupt_status |= 0x200u;
    } else if (channel == 6u) {
        status = DmaRuntime::transfer_otc(ram, interrupt_status);
    } else if (channel == 2u) {
        status = begin_gpu_dma(
            gpu_dma_transfer, source, bcr, chcr);
        if (status == 0) {
            gpu_dma_ram = ram;
            gpu_dma_scratchpad = scratchpad;
            status = tick_gpu_dma();
            if (!gpu_dma_transfer.active) {
                DmaRuntime::complete(channel, interrupt_status);
                dma_channel_completed[channel] = true;
            }
        }
    } else if (channel == 3u) {
        const std::uint32_t destination = source;
        const std::size_t word_count =
            (bcr & 0xFFFFu) == 0u ? 65536u : bcr & 0xFFFFu;
        status = DmaRuntime::transfer_cd(
            channel, const_cast<std::uint32_t*>(ram), scratchpad, cd_port,
            interrupt_status);
        if (status == 0 && anyps1_log_enabled("cd", ANYPS1_LOG_TRACE) &&
            destination <= 0x00200000u &&
            word_count <= (0x00200000u - destination) / 4u) {
            const auto* bytes =
                reinterpret_cast<const std::uint8_t*>(ram) + destination;
            anyps1_log_printf("media", ANYPS1_LOG_TRACE, "native_trace","runtime_cd_dma destination=0x%08x words=%zu header=",
                destination,
                word_count);
            const std::size_t prefix_size =
                std::min<std::size_t>(word_count * 4u, 12u);
            for (std::size_t index = 0u; index < prefix_size; ++index) {
                anyps1_log_printf("media", ANYPS1_LOG_TRACE, "native_trace", "%02x", bytes[index]);
            }

            std::fputc('\n', stderr);
        }
    } else {
        status = 17;
    }
    if (status == 0 && (channel != 2u || !gpu_dma_transfer.active)) {
        if (!dma_channel_completed[channel])
            DmaRuntime::complete(channel, interrupt_status);
    }
    return status;
}

int NativeMediaRuntime::tick_gpu_dma()
{
    constexpr std::uint32_t channel = 2u;
    if (!gpu_dma_transfer.active) return 0;
    if (gpu_dma_ram == nullptr) return 17;

    const std::uint32_t previous_words =
        static_cast<std::uint32_t>(gpu_dma_transfer.words);
    const std::uint32_t previous_nodes = gpu_dma_transfer.nodes;
    std::uint32_t transferred_nodes = 0u;
    const bool dma_request =
        (gpu_renderer.status() & 0x02000000u) != 0u;
    const int status = step_gpu_dma(
        gpu_dma_ram,
        gpu_dma_transfer,
        dma_channel_source[channel],
        dma_channel_bcr[channel],
        dma_channel_chcr[channel],
        gpu_dma_words_per_slice,
        gpu_dma_nodes_per_slice,
        dma_request,
        transferred_nodes,
        [this](unsigned word) {
            return gpu_write(0x1F801810u, word);
        });
    if (status != 0) return status;

    dma_channel_words[channel] = gpu_dma_transfer.words;
    const std::uint32_t new_words =
        static_cast<std::uint32_t>(gpu_dma_transfer.words) - previous_words;
    if (gpu_dma_transfer.mode == 2u)
        gpu_dma_linked_nodes += gpu_dma_transfer.nodes - previous_nodes;
    else
        gpu_dma_block_words += new_words;

    if (!gpu_dma_transfer.active) {
        DmaRuntime::complete(channel, interrupt_status);
        gpu_dma_ram = nullptr;
        gpu_dma_scratchpad = nullptr;
    }
    return 0;
}

int NativeMediaRuntime::gpu_write(std::uint32_t address, std::uint32_t value)
{
    if (address != 0x1F801810u && address != 0x1F801814u) return 17;
    ++gpu_command_count;
    const bool trace_command =
        address == 0x1F801810u &&
        gpu_renderer.upload_remaining == 0u &&
        anyps1_log_enabled("gpu", ANYPS1_LOG_TRACE);
    if (trace_command) {
        anyps1_log_printf("media", ANYPS1_LOG_TRACE, "native_trace","runtime_gpu_command=0x%08x pending=%u\n",
            static_cast<unsigned>(value),
            static_cast<unsigned>(gpu_renderer.packet_words));
    }
    const int status =
        address == 0x1F801810u
            ? gpu_renderer.write_gp0(gpu_vram.data(), value)
            : gpu_renderer.write_gp1(value);
    if (gpu_renderer.irq_pending) interrupt_status |= 2u;
    gpu_vram_write_count = gpu_renderer.write_count;
    gpu_display_x = gpu_renderer.display_x;
    gpu_display_y = gpu_renderer.display_y;
    gpu_display_width = gpu_renderer.display_width;
    gpu_display_height = gpu_renderer.display_height;
    gpu_draw_x1 = gpu_renderer.draw_x1;
    gpu_draw_y1 = gpu_renderer.draw_y1;
    gpu_draw_x2 = gpu_renderer.draw_x2;
    gpu_draw_y2 = gpu_renderer.draw_y2;
    gpu_draw_offset_x = gpu_renderer.draw_offset_x;
    gpu_draw_offset_y = gpu_renderer.draw_offset_y;
    if (status) {
        anyps1_log_printf("media", ANYPS1_LOG_TRACE, "native_trace","runtime_gpu_write_error address=0x%08x value=0x%08x status=%d\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            status);
    }
    if (address == 0x1F801814u &&
        ((value >> 24u) == 0u || (value >> 24u) == 1u) &&
        gpu_dma_transfer.active) {
        DmaRuntime::cancel(2u);
        gpu_dma_ram = nullptr;
        gpu_dma_scratchpad = nullptr;
    }
    return status;
}

int NativeMediaRuntime::tick(std::uint32_t cycles)
{
    return advance_device_runtime(
        gpu_renderer,
        static_cast<TimerRuntime&>(*this),
        joy_port,
        bios_events,
        interrupt_status,
        cycles,
        cycles,
        presented_vblank_count,
        [this]() { return tick_gpu_dma(); },
        [this](std::uint32_t spec) {
            bios_events.deliver_event(0xF0000011u, spec);
            bios_events.deliver_event(0xF4000001u, spec);
        });
}

const std::uint16_t* NativeMediaRuntime::gpu_vram_data() const
{
    return gpu_vram.data();
}

std::uint32_t NativeMediaRuntime::gpu_vram_write_count_value() const
{
    return gpu_vram_write_count;
}

std::uint32_t NativeMediaRuntime::gpu_command_count_value() const
{
    return gpu_command_count;
}

std::uint32_t NativeMediaRuntime::gpu_polygon_count_value() const
{
    return gpu_renderer.gp0_polygon_count;
}

std::uint32_t NativeMediaRuntime::gpu_rectangle_count_value() const
{
    return gpu_renderer.gp0_rectangle_count;
}

std::uint32_t NativeMediaRuntime::gpu_transfer_count_value() const
{
    return gpu_renderer.gp0_transfer_count;
}

std::uint32_t NativeMediaRuntime::gp1_command_count_value() const
{
    return gpu_renderer.gp1_command_count;
}

std::uint32_t NativeMediaRuntime::gpu_dma_block_words_value() const
{
    return gpu_dma_block_words;
}

std::uint32_t NativeMediaRuntime::gpu_dma_linked_nodes_value() const
{
    return gpu_dma_linked_nodes;
}

std::uint64_t NativeMediaRuntime::gpu_vram_checksum_value() const
{
    std::uint32_t checksum = 2166136261u;
    for (std::uint16_t texel : gpu_vram) {
        if (texel == 0u) continue;
        checksum ^= texel;
        checksum *= 16777619u;
    }
    return checksum;
}

std::uint32_t NativeMediaRuntime::gpu_vram_nonzero_value() const
{
    return static_cast<std::uint32_t>(std::count_if(
        gpu_vram.begin(),
        gpu_vram.end(),
        [](std::uint16_t texel) { return texel != 0u; }));
}

void NativeMediaRuntime::render_framebuffer(
    std::uint32_t* framebuffer,
    std::uint32_t width,
    std::uint32_t height,
    bool include_full_vram_bank)
{
    gpu_renderer.vram = gpu_vram.data();
    gpu_renderer.render_scanout(
        gpu_vram.data(), framebuffer, width, height,
        include_full_vram_bank);
}

std::uint32_t NativeMediaRuntime::dma_write_count_value() const
{
    return dma_write_count;
}

std::uint32_t NativeMediaRuntime::dma_channel_source_value(
    std::uint32_t channel) const
{
    return channel < 7u
        ? dma_channel_source[channel] : 0u;
}

std::uint32_t NativeMediaRuntime::dma_channel_block_value(
    std::uint32_t channel) const
{
    return channel < 7u
        ? dma_channel_bcr[channel] : 0u;
}

std::uint32_t NativeMediaRuntime::dma_channel_control_value(
    std::uint32_t channel) const
{
    return channel < 7u
        ? dma_channel_chcr[channel] : 0u;
}

bool NativeMediaRuntime::dma_channel_completed_value(
    std::uint32_t channel) const
{
    return channel < 7u
        && dma_channel_completed[channel];
}

std::uint64_t NativeMediaRuntime::dma_channel_words_value(
    std::uint32_t channel) const
{
    return channel < 7u
        ? dma_channel_words[channel] : 0u;
}

std::uint32_t NativeMediaRuntime::timer_current_value(std::uint32_t timer) const
{
    return timer < 3u ? timer_current[timer] : 0u;
}

std::uint32_t NativeMediaRuntime::timer_mode_value(std::uint32_t timer) const
{
    return timer < 3u ? timer_mode[timer] : 0u;
}

std::uint32_t NativeMediaRuntime::timer_target_value(std::uint32_t timer) const
{
    return timer < 3u ? timer_target[timer] : 0u;
}

std::uint64_t NativeMediaRuntime::spu_dma_word_count_value() const
{
    return dma_word_count;
}

std::uint64_t NativeMediaRuntime::xa_sample_frame_count_value() const
{
    return xa_sample_frame_count;
}

std::uint64_t NativeMediaRuntime::cd_da_sample_frame_count_value() const
{
    return cd_da_sample_frame_count;
}

std::uint64_t NativeMediaRuntime::xa_sector_count_value() const
{
    return xa_sector_count;
}

std::uint64_t NativeMediaRuntime::cd_da_sector_count_value() const
{
    return cd_da_sector_count;
}

std::uint64_t NativeMediaRuntime::audio_output_frame_count_value() const
{
    return audio_output_frame_count;
}

std::uint64_t NativeMediaRuntime::spu_direct_word_count_value() const
{
    return direct_word_count;
}

std::uint32_t NativeMediaRuntime::active_spu_voice_count_value() const
{
    return active_voice_count();
}

std::uint64_t NativeMediaRuntime::audio_output_checksum_value() const
{
    return audio_output_checksum;
}

std::uint32_t NativeMediaRuntime::audio_output_peak_value() const
{
    return audio_output_peak;
}

std::uint32_t NativeMediaRuntime::voice_envelope_value(
    std::uint32_t voice) const
{
    return voice < 24u ? voice_env[voice] : 0u;
}

bool NativeMediaRuntime::voice_active_value(std::uint32_t voice) const
{
    return voice < 24u && voice_active[voice];
}

void NativeMediaRuntime::note_xa_sector()
{
    SpuRuntime::note_xa_sector();
}

void NativeMediaRuntime::note_cd_da_sector()
{
    SpuRuntime::note_cd_da_sector();
}

void NativeMediaRuntime::submit_cd_audio(
    const std::int16_t* left,
    const std::int16_t* right,
    std::size_t frame_count)
{
    SpuRuntime::submit_cd_audio(left, right, frame_count);
}

void NativeMediaRuntime::submit_xa_audio(
    const std::int16_t* left,
    const std::int16_t* right,
    std::size_t frame_count)
{
    SpuRuntime::submit_xa_audio(left, right, frame_count);
}

std::uint32_t NativeMediaRuntime::spu_write_count_value() const
{
    return write_count;
}

std::uint32_t NativeMediaRuntime::cd_write_count_value() const
{
    return cd_write_count;
}

std::uint32_t NativeMediaRuntime::mix_spu(
    std::int16_t* left,
    std::int16_t* right,
    std::size_t frame_count)
{
    const uint32_t peak = SpuRuntime::mix(
        left, right, frame_count, cd_port.muted);
    if (irq_asserted) interrupt_status |= 0x200u;
    return peak;

}

std::uint32_t NativeMediaRuntime::spu_sample_capacity_for_cycles(
    std::uint32_t cycles)
{
    return sample_capacity_for_cycles(cycles);
}

}
