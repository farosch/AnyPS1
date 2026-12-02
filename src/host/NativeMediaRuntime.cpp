#include "host/NativeMediaRuntime.h"
#include "host/GpuDma.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace anyps1 {

void NativeMediaRuntime::set_controller_state(std::uint32_t buttons)
{
    controller_buttons = buttons;
}

std::uint32_t NativeMediaRuntime::read(std::uint32_t address)
{
    if (address >= 0x1F801000u && address <= 0x1F801020u &&
        (address & 3u) == 0u) {
        return memory_control[(address - 0x1F801000u) >> 2u];
    }
    if (address == 0x1F801060u) return ram_size_config;
    if (address >= 0x1F801800u && address <= 0x1F801803u) return cd_port.read(address & 3u);
    if (address >= 0x1F801100u && address < 0x1F801128u) {
        const std::uint32_t timer = (address - 0x1F801100u) / 0x10u;
        const std::uint32_t register_offset =
            (address - 0x1F801100u) % 0x10u;
        if (timer < 3u) {
            if (register_offset == 0u) return timer_current[timer];
            if (register_offset == 4u) return timer_mode[timer];
            if (register_offset == 8u) return timer_target[timer];
        }
    }
    if (address == 0x1F801070u) return interrupt_status;
    if (address == 0x1F801074u) return interrupt_mask;
    if (address == 0x1F801810u) {
        gpu_renderer.vram = gpu_vram.data();
        return gpu_renderer.read_gp0();
    }
    if (address == 0x1F801814u) {
        return 0x1C000000u | gpu_renderer.draw_status |
            (gpu_renderer.dma_direction << 29u) |
            (gpu_renderer.irq_pending ? 0x01000000u : 0u);
    }
    if (address == 0x1F801824u) return mdec.status;
    if (address == 0x1F801080u) return mdec.dma_address;
    if (address == 0x1F801084u) return mdec.dma_blocks;
    if (address == 0x1F801088u) return mdec.dma_control;
    if (address == 0x1F8010F4u) {
        const std::uint32_t completed_and_enabled =
            (dma_interrupt_control >> 24u) &
            (dma_interrupt_control >> 16u) & 0x7fu;
        const bool master =
            (dma_interrupt_control & 0x00008000u) != 0u ||
            ((dma_interrupt_control & 0x00800000u) != 0u &&
             completed_and_enabled != 0u);
        return (dma_interrupt_control & 0x7fffffffu) |
               (master ? 0x80000000u : 0u);
    }
    if (address >= 0x1F801080u && address < 0x1F8010F0u) {
        const std::uint32_t channel =
            (address - 0x1F801080u) / 16u;
        if (channel < dma_channel_source.size()) {
            const std::uint32_t register_offset =
                (address - 0x1F8010A0u) % 16u;
            if (register_offset == 0u)
                return dma_channel_source[channel];
            if (register_offset == 4u)
                return dma_channel_bcr[channel];
            if (register_offset == 8u)
                return dma_channel_chcr[channel];
        }
    }
    return 0u;
}

int NativeMediaRuntime::write(std::uint32_t address, std::uint32_t value, const std::uint32_t* ram)
{
    if (address >= 0x1F801000u && address <= 0x1F801020u &&
        (address & 3u) == 0u) {
        memory_control[(address - 0x1F801000u) >> 2u] = value;
        return 0;
    }
    if (address == 0x1F801060u) {
        ram_size_config = value;
        return 0;
    }
    if (address >= 0x1F801100u && address < 0x1F801128u) {
        const std::uint32_t timer = (address - 0x1F801100u) / 0x10u;
        const std::uint32_t register_offset =
            (address - 0x1F801100u) % 0x10u;
        if (timer < 3u) {
            if (register_offset == 0u) {
                timer_current[timer] = 0u;
                timer_clock_remainder[timer] = 0u;
                return 0;
            }
            if (register_offset == 4u) {
                timer_mode[timer] = value;
                timer_clock_remainder[timer] = 0u;
                return 0;
            }
            if (register_offset == 8u) {
                timer_target[timer] = value & 0xFFFFu;
                return 0;
            }
        }
    }
    if (address == 0x1F801820u) return mdec.write_word(value);
    if (address == 0x1F801824u) {
        mdec.write_control(value);
        return 0;
    }
    if (address >= 0x1F801800u && address <= 0x1F801803u) {
        ++cd_write_count;
        return cd_port.write(address & 3u, value, interrupt_status);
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
        dma_interrupt_control =
            (dma_interrupt_control &
             ~(value & 0x7f000000u) & 0x7f000000u) |
            (value & 0x00ffffffu);
        const std::uint32_t completed_and_enabled =
            (dma_interrupt_control >> 24u) &
            (dma_interrupt_control >> 16u) & 0x7fu;
        if ((value & 0x00008000u) != 0u ||
            ((value & 0x00800000u) != 0u &&
             completed_and_enabled != 0u)) {
            interrupt_status |= 8u;
        }
        return 0;
    }
    if (address == 0x1F801810u || address == 0x1F801814u) {
        return gpu_write(address, value);
    }
    if (address >= 0x1F801080u && address < 0x1F801100u) {
        ++dma_write_count;
        if (address == 0x1F801080u) mdec.dma_address = value & 0xfffffcu;
        if (address == 0x1F801084u) mdec.dma_blocks = value;
        if (address == 0x1F801088u) return mdec.start_dma(value, ram);
        if (address >= 0x1F801080u && address < 0x1F8010F0u) {
            std::uint32_t channel = 7u;
            std::uint32_t channel_base = 0u;
            if (address >= 0x1F801080u && address < 0x1F801090u) {
                channel = 0u;
                channel_base = 0x1F801080u;
            } else if (address >= 0x1F801090u && address < 0x1F8010A0u) {
                channel = 1u;
                channel_base = 0x1F801090u;
            } else if (address >= 0x1F8010A0u && address < 0x1F8010B0u) {
                channel = 2u;
                channel_base = 0x1F8010A0u;
            } else if (address >= 0x1F8010B0u && address < 0x1F8010C0u) {
                channel = 3u;
                channel_base = 0x1F8010B0u;
            } else if (address >= 0x1F8010C0u && address < 0x1F8010D0u) {
                channel = 4u;
                channel_base = 0x1F8010C0u;
            } else if (address >= 0x1F8010D0u && address < 0x1F8010E0u) {
                channel = 5u;
                channel_base = 0x1F8010D0u;
            } else if (address >= 0x1F8010E0u && address < 0x1F8010F0u) {
                channel = 6u;
                channel_base = 0x1F8010E0u;
            }
            if (channel >= dma_channel_source.size()) return 17;
            const std::uint32_t register_offset =
                (address - channel_base) & 0x0Cu;
            if (register_offset == 0u) {
                dma_channel_source[channel] = value & 0x00FFFFFFu;
            } else if (register_offset == 4u) {
                dma_channel_bcr[channel] = value;
            } else if (register_offset == 8u) {
                dma_channel_chcr[channel] = value;
                if (ram != nullptr && (value & (1u << 24u))) {
                    const int status = execute_dma_channel(channel, ram);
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
    ++spu_write_count;
    if (address >= 0x1F801C00u && address < 0x1F801D80u) {
        const std::uint32_t offset = address - 0x1F801C00u;
        const std::uint32_t voice = offset / 16u;
        const std::uint32_t register_offset = offset % 16u;
        if (voice < 24u) {
            if (register_offset == 0u) voice_volume_left[voice] = value & 0xFFFFu;
            else if (register_offset == 2u) voice_volume_right[voice] = value & 0xFFFFu;
            else if (register_offset == 4u) voice_pitch[voice] = value & 0xFFFFu;
            else if (register_offset == 6u) voice_start_address[voice] =
                (value & 0xFFFFu) * 8u;
            else if (register_offset == 8u) voice_adsr_lo[voice] = value & 0xFFFFu;
            else if (register_offset == 10u) voice_adsr_hi[voice] = value & 0xFFFFu;
            else if (register_offset == 12u) voice_env[voice] = value & 0x7FFFu;
            else if (register_offset == 14u) voice_repeat_address[voice] =
                (value & 0xFFFFu) * 8u;
        }
        return 0;
    }
    switch (address) {
    case 0x1F801D80u:
        spu_main_volume_left = value & 0xFFFFu;
        break;
    case 0x1F801D82u:
        spu_main_volume_right = value & 0xFFFFu;
        break;
    case 0x1F801DAAu:
        spu_control = value & 0xFFFFu;
        break;
    case 0x1F801DAEu:
        spu_status = value & 0xFFFFu;
        break;
    case 0x1F801DB0u:
        spu_cd_volume_left = value & 0xFFFFu;
        break;
    case 0x1F801DB2u:
        spu_cd_volume_right = value & 0xFFFFu;
        break;
    case 0x1F801DA6u:
        spu_transfer_address = (value & 0xFFFFu) * 8u;
        break;
    case 0x1F801DA8u: {
        if (spu_transfer_address >= spu_ram.size() ||
            spu_ram.size() - spu_transfer_address < 2u) {
            return 17;
        }
        spu_ram[spu_transfer_address] =
            static_cast<std::uint8_t>(value);
        spu_ram[spu_transfer_address + 1u] =
            static_cast<std::uint8_t>(value >> 8);
        spu_transfer_address =
            (spu_transfer_address + 2u) & 0x7FFFFu;
        ++spu_direct_word_count;
        break;
    }
    case 0x1F801D88u:
    case 0x1F801D8Au:
    case 0x1F801D8Cu:
    case 0x1F801D8Eu: {
        const std::uint32_t first_voice =
            (address == 0x1F801D8Au || address == 0x1F801D8Eu) ? 16u : 0u;
        const bool key_on =
            address == 0x1F801D88u || address == 0x1F801D8Au;
        for (std::uint32_t bit = 0u; bit < 16u; ++bit) {
            if ((value & (1u << bit)) == 0u) continue;
            const std::uint32_t voice = first_voice + bit;
            if (voice >= voice_active.size()) continue;
            if (key_on) {
                voice_active[voice] = true;
                voice_env[voice] = 0u;
                voice_envelope_stage[voice] = 0u;
                voice_phase[voice] = 0u;
                voice_block_address[voice] = voice_start_address[voice];
                voice_adpcm_old[voice] = voice_adpcm_older[voice] = 0;
                voice_samples[voice].fill(0);
                voice_block_loaded[voice] = false;
            } else {
                voice_envelope_stage[voice] = 3u;
            }
        }
        break;
    }
    default:
        if (address < 0x1F801D80u || address >= 0x1F801E00u) return 17;
    }
    return 0;
}

std::uint32_t NativeMediaRuntime::spu_read(std::uint32_t address) const
{
    if (address >= 0x1F801C00u && address < 0x1F801D80u) {
        const std::uint32_t offset = address - 0x1F801C00u;
        const std::uint32_t voice = offset / 16u;
        const std::uint32_t register_offset = offset % 16u;
        if (voice >= 24u) return 0u;
        if (register_offset == 0u) return voice_volume_left[voice];
        if (register_offset == 2u) return voice_volume_right[voice];
        if (register_offset == 4u) return voice_pitch[voice];
        if (register_offset == 6u) return voice_start_address[voice] >> 3;
        if (register_offset == 8u) return voice_adsr_lo[voice];
        if (register_offset == 10u) return voice_adsr_hi[voice];
        if (register_offset == 12u) return voice_env[voice];
        if (register_offset == 14u) return voice_repeat_address[voice] >> 3;
        return 0u;
    }
    if (address == 0x1F801D80u) return spu_main_volume_left;
    if (address == 0x1F801D82u) return spu_main_volume_right;
    if (address == 0x1F801DAAu) return spu_control;
    if (address == 0x1F801DAEu) return spu_status;
    if (address == 0x1F801DB0u) return spu_cd_volume_left;
    if (address == 0x1F801DB2u) return spu_cd_volume_right;
    if (address == 0x1F801DA6u) return spu_transfer_address >> 3;
    if (address == 0x1F801DA8u) return 0u;
    return 0u;
}

int NativeMediaRuntime::execute_dma_channel(
    std::uint32_t channel,
    const std::uint32_t* ram)
{
    if (channel >= dma_channel_chcr.size()) return 17;
    std::uint32_t& source = dma_channel_source[channel];
    std::uint32_t& bcr = dma_channel_bcr[channel];
    std::uint32_t& chcr = dma_channel_chcr[channel];
    dma_channel_words[channel] = 0u;
    if (!(chcr & (1u << 24u))) return 17;

    dma_channel_completed[channel] = false;
    int status = 17;
    if (channel == 0u) {
        status = mdec.start_dma(chcr, ram);
    } else if (channel == 4u) {
        const std::uint32_t mode = (chcr >> 9u) & 3u;
        if (!ram || (mode != 0u && mode != 1u)) {
            status = 17;
        } else {
            std::uint32_t address = source;
            const std::uint32_t words =
                (bcr & 0xffffu) == 0u ? 65536u : (bcr & 0xffffu);
            const std::uint32_t blocks =
                mode == 1u
                    ? ((bcr >> 16u) == 0u ? 65536u : (bcr >> 16u))
                    : 1u;
            if (blocks > 0x100000u / words) {
                status = 17;
            } else {
                status = 0;
                std::uint32_t transferred_words = 0u;
                for (std::uint32_t block = 0u;
                     block < blocks && status == 0;
                     ++block) {
                    for (std::uint32_t index = 0u;
                         index < words;
                         ++index, address += 4u) {
                        if (address >= 0x00200000u) {
                            status = 17;
                            break;
                        }
                        const std::uint32_t word = ram[address >> 2u];
                        if ((chcr & 1u) != 0u) {
                            const std::size_t spu_address =
                                static_cast<std::size_t>(
                                    spu_transfer_address) +
                                static_cast<std::size_t>(
                                    transferred_words) * 4u;
                            if (spu_address > spu_ram.size() ||
                                spu_ram.size() - spu_address < 4u) {
                                status = 17;
                                break;
                            }
                            spu_ram[spu_address] =
                                static_cast<std::uint8_t>(word);
                            spu_ram[spu_address + 1u] =
                                static_cast<std::uint8_t>(word >> 8);
                            spu_ram[spu_address + 2u] =
                                static_cast<std::uint8_t>(word >> 16);
                            spu_ram[spu_address + 3u] =
                                static_cast<std::uint8_t>(word >> 24);
                        } else {
                            const std::size_t spu_address =
                                static_cast<std::size_t>(
                                    spu_transfer_address) +
                                static_cast<std::size_t>(
                                    transferred_words) * 4u;
                            if (spu_address > spu_ram.size() ||
                                spu_ram.size() - spu_address < 4u) {
                                status = 17;
                                break;
                            }
                            const std::uint32_t packed =
                                static_cast<std::uint32_t>(
                                    spu_ram[spu_address]) |
                                (static_cast<std::uint32_t>(
                                    spu_ram[spu_address + 1u]) << 8) |
                                (static_cast<std::uint32_t>(
                                    spu_ram[spu_address + 2u]) << 16) |
                                (static_cast<std::uint32_t>(
                                    spu_ram[spu_address + 3u]) << 24);
                            const_cast<std::uint32_t*>(
                                ram)[address >> 2u] = packed;
                        }
                        ++spu_write_count;
                        ++spu_dma_word_count;
                        ++transferred_words;
                        ++dma_channel_words[channel];
                    }
                }
                if (status == 0) {
                    spu_transfer_address =
                        (spu_transfer_address +
                         transferred_words * 4u) & 0x7FFFFu;
                    chcr &= ~0x11000000u;
                }
            }
        }
    } else if (channel == 2u) {
        std::uint32_t transferred_words = 0u;
        std::uint32_t transferred_nodes = 0u;
        status = transfer_gpu_dma(
            ram,
            source,
            bcr,
            chcr,
            transferred_words,
            [this](unsigned word) {
                return gpu_write(0x1F801810u, word);
            },
            &transferred_nodes);
        dma_channel_words[channel] = transferred_words;
        if (status == 0) {
            const std::uint32_t mode = (chcr >> 9u) & 3u;
            if (mode == 2u) {
                gpu_dma_linked_nodes += transferred_nodes;
            } else {
                gpu_dma_block_words += transferred_words;
            }
        }
    } else if (channel == 3u) {
        const std::uint32_t mode = (chcr >> 9u) & 3u;
        const std::uint32_t words =
            (bcr & 0xffffu) == 0u ? 65536u : (bcr & 0xffffu);
        if (!ram || (mode != 0u && mode != 1u) ||
            words > cd_port.sector_size / 4u ||
            !cd_port.data_requested) {
            status = 17;
        } else {
            std::uint32_t address = source;
            status = 0;
            for (std::uint32_t index = 0u; index < words; ++index) {
                if (address >= 0x00200000u) {
                    status = 17;
                    break;
                }
                std::uint32_t packed = 0u;
                for (std::uint32_t byte = 0u; byte < 4u && status == 0; ++byte) {
                    packed |= cd_port.read_data() << (byte * 8u);
                }
                const_cast<std::uint32_t*>(ram)[address >> 2u] = packed;
                address += 4u;
            }
            if (status == 0) chcr &= ~0x11000000u;
        }
    } else {
        status = 17;
    }
    if (status == 0) {
        dma_channel_completed[channel] = true;
        dma_interrupt_control |= 1u << (24u + channel);
        const std::uint32_t completed_and_enabled =
            (dma_interrupt_control >> 24u) &
            (dma_interrupt_control >> 16u) & 0x7fu;
        if ((dma_interrupt_control & 0x00008000u) != 0u ||
            ((dma_interrupt_control & 0x00800000u) != 0u &&
             completed_and_enabled != 0u)) {
            interrupt_status |= 8u;
        }
    }
    return status;
}

int NativeMediaRuntime::gpu_write(std::uint32_t address, std::uint32_t value)
{
    if (address != 0x1F801810u && address != 0x1F801814u) return 17;
    ++gpu_command_count;
    const int status =
        address == 0x1F801810u
            ? gpu_renderer.write_gp0(gpu_vram.data(), value)
            : gpu_renderer.write_gp1(value);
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
        std::fprintf(
            stderr,
            "runtime_gpu_write_error address=0x%08x value=0x%08x status=%d\n",
            static_cast<unsigned>(address),
            static_cast<unsigned>(value),
            status);
    }
    return status;
}

int NativeMediaRuntime::tick(std::uint32_t cycles)
{
    if (cycles) cd_port.advance(interrupt_status);
    timer_cycles += cycles;
    for (std::uint32_t timer = 0u; timer < timer_current.size(); ++timer) {
        const std::uint32_t clock_source =
            (timer_mode[timer] >> 8u) & 3u;
        std::uint32_t divisor = 1u;
        if (timer == 0u && clock_source != 0u) {
            divisor = 8u;
        } else if (timer == 1u && clock_source != 0u) {
            divisor = 2146u;
        } else if (timer == 2u && clock_source >= 2u) {
            divisor = 8u;
        }
        const std::uint64_t elapsed =
            static_cast<std::uint64_t>(
                timer_clock_remainder[timer]) + cycles;
        const std::uint32_t increment =
            static_cast<std::uint32_t>(elapsed / divisor);
        timer_clock_remainder[timer] =
            static_cast<std::uint32_t>(elapsed % divisor);
        timer_current[timer] =
            (timer_current[timer] + increment) & 0xFFFFu;
        if (timer_target[timer] != 0u &&
            timer_current[timer] >= timer_target[timer]) {
            timer_mode[timer] |= 0x800u;
        }
    }
    frame_cycles += cycles;
    while (frame_cycles >= 1024u) {
        frame_cycles -= 1024u;
        ++presented_vblank_count;
        interrupt_status |= 1u;
    }
    return 0;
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
    std::uint32_t height)
{
    gpu_renderer.vram = gpu_vram.data();
    gpu_renderer.render_scanout(
        gpu_vram.data(), framebuffer, width, height);
}

std::uint32_t NativeMediaRuntime::dma_write_count_value() const
{
    return dma_write_count;
}

std::uint32_t NativeMediaRuntime::dma_channel_source_value(
    std::uint32_t channel) const
{
    return channel < dma_channel_source.size()
        ? dma_channel_source[channel] : 0u;
}

std::uint32_t NativeMediaRuntime::dma_channel_block_value(
    std::uint32_t channel) const
{
    return channel < dma_channel_bcr.size()
        ? dma_channel_bcr[channel] : 0u;
}

std::uint32_t NativeMediaRuntime::dma_channel_control_value(
    std::uint32_t channel) const
{
    return channel < dma_channel_chcr.size()
        ? dma_channel_chcr[channel] : 0u;
}

bool NativeMediaRuntime::dma_channel_completed_value(
    std::uint32_t channel) const
{
    return channel < dma_channel_completed.size()
        && dma_channel_completed[channel];
}

std::uint64_t NativeMediaRuntime::dma_channel_words_value(
    std::uint32_t channel) const
{
    return channel < dma_channel_words.size()
        ? dma_channel_words[channel] : 0u;
}

std::uint32_t NativeMediaRuntime::timer_current_value(std::uint32_t timer) const
{
    return timer < timer_current.size() ? timer_current[timer] : 0u;
}

std::uint32_t NativeMediaRuntime::timer_mode_value(std::uint32_t timer) const
{
    return timer < timer_mode.size() ? timer_mode[timer] : 0u;
}

std::uint32_t NativeMediaRuntime::timer_target_value(std::uint32_t timer) const
{
    return timer < timer_target.size() ? timer_target[timer] : 0u;
}

std::uint64_t NativeMediaRuntime::spu_dma_word_count_value() const
{
    return spu_dma_word_count;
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
    return spu_direct_word_count;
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
    return voice < voice_env.size() ? voice_env[voice] : 0u;
}

bool NativeMediaRuntime::voice_active_value(std::uint32_t voice) const
{
    return voice < voice_active.size() && voice_active[voice];
}

void NativeMediaRuntime::note_xa_sector()
{
    ++xa_sector_count;
}

void NativeMediaRuntime::note_cd_da_sector()
{
    ++cd_da_sector_count;
}

void NativeMediaRuntime::submit_cd_audio(
    const std::int16_t* left,
    const std::int16_t* right,
    std::size_t frame_count)
{
    cd_audio_frames = 0u;
    if (left == nullptr || right == nullptr) return;
    const std::size_t count =
        frame_count < cd_audio_left.size()
            ? frame_count
            : cd_audio_left.size();
    for (std::size_t index = 0u; index < count; ++index) {
        cd_audio_left[index] = left[index];
        cd_audio_right[index] = right[index];
    }
    cd_audio_frames = count;
    cd_da_sample_frame_count += count;
}

std::uint32_t NativeMediaRuntime::spu_write_count_value() const
{
    return spu_write_count;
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
    if (left == nullptr || right == nullptr) return 0u;
    std::memset(left, 0, frame_count * sizeof(*left));
    std::memset(right, 0, frame_count * sizeof(*right));
    if ((spu_control & 0x8000u) == 0u) return 0u;
    std::uint32_t peak = 0u;
    for (std::size_t frame = 0; frame < frame_count; ++frame) {
        std::int32_t left_mix = 0;
        std::int32_t right_mix = 0;
        for (std::uint32_t voice = 0; voice < 24u; ++voice) {
            const std::uint32_t pitch = voice_pitch[voice];
            if (pitch == 0u || !voice_active[voice]) continue;
            if (!voice_block_loaded[voice]) {
                const std::uint32_t block = voice_block_address[voice];
                if (block > spu_ram.size() || spu_ram.size() - block < 16u) {
                    voice_active[voice] = false;
                    continue;
                }
                const std::uint8_t* data = spu_ram.data() + block;
                const std::uint32_t shift = data[0] & 0x0Fu;
                const std::uint32_t filter = (data[0] >> 4) & 3u;
                static constexpr std::int32_t f0[] = {0, 60, 115, 98};
                static constexpr std::int32_t f1[] = {0, 0, -52, -55};
                for (std::size_t sample = 0u; sample < 28u; ++sample) {
                    const std::uint8_t packed = data[2u + (sample >> 1u)];
                    const std::int32_t nibble =
                        static_cast<std::int8_t>(
                            ((sample & 1u) != 0u
                                ? packed >> 4u : packed) << 4u) >> 4;
                    const std::int64_t scaled =
                        (static_cast<std::int64_t>(nibble)
                         << (12u + shift)) +
                        static_cast<std::int64_t>(
                            voice_adpcm_old[voice]) * f0[filter] +
                        static_cast<std::int64_t>(
                            voice_adpcm_older[voice]) * f1[filter];
                    const std::int64_t value = scaled >> 6;
                    const std::int16_t decoded = static_cast<std::int16_t>(
                        std::max<std::int64_t>(
                            -32768, std::min<std::int64_t>(
                                32767, value)));
                    voice_adpcm_older[voice] = voice_adpcm_old[voice];
                    voice_adpcm_old[voice] = decoded;
                    voice_samples[voice][sample] = decoded;
                }
                voice_block_loaded[voice] = true;
            }
            const std::uint32_t sample_index =
                voice_phase[voice] >> 12u;
            voice_phase[voice] += pitch;
            if ((voice_phase[voice] >> 12u) >= 28u) {
                const std::uint32_t block = voice_block_address[voice];
                if (block > spu_ram.size() || spu_ram.size() - block < 16u) {
                    voice_active[voice] = false;
                    continue;
                }
                const std::uint8_t flags = spu_ram[block + 1u];
                voice_phase[voice] %= 28u << 12;
                voice_block_loaded[voice] = false;
                const bool loop_end = (flags & 1u) != 0u;
                const bool loop_repeat = (flags & 2u) != 0u;
                if (loop_end && !loop_repeat) {
                    voice_active[voice] = false;
                    continue;
                }
                voice_block_address[voice] =
                    loop_end ? voice_repeat_address[voice] : block + 16u;
            }
            std::uint32_t& env = voice_env[voice];
            const std::uint32_t sustain =
                std::min(0x7FFFu,
                    ((voice_adsr_lo[voice] & 0x0Fu) + 1u) * 0x800u);
            if (voice_envelope_stage[voice] == 0u) {
                const std::uint32_t attack_shift =
                    (voice_adsr_lo[voice] >> 10) & 0x1Fu;
                const std::uint32_t step =
                    std::max(1u, 0x2000u >> std::min(14u, attack_shift));
                env = std::min(0x7FFFu, env + step);
                if (env >= 0x7FFFu) voice_envelope_stage[voice] = 1u;
            } else if (voice_envelope_stage[voice] == 1u) {
                const std::uint32_t decay_shift =
                    (voice_adsr_lo[voice] >> 4) & 0x0Fu;
                const std::uint32_t step =
                    std::max(1u, 0x400u >> decay_shift);
                env = env > sustain ? std::max(sustain, env - step) : env;
                if (env <= sustain) voice_envelope_stage[voice] = 2u;
            } else if (voice_envelope_stage[voice] == 2u) {
                const std::uint32_t sustain_shift =
                    (voice_adsr_hi[voice] >> 8) & 0x1Fu;
                const bool decrease =
                    (voice_adsr_hi[voice] & 0x8000u) != 0u;
                const std::uint32_t step =
                    std::max(1u, 0x20u >> std::min(5u, sustain_shift));
                env = decrease
                    ? (env > step ? env - step : 0u)
                    : std::min(0x7FFFu, env + step);
            } else {
                const std::uint32_t release_shift =
                    voice_adsr_hi[voice] & 0x1Fu;
                const std::uint32_t step =
                    std::max(1u, 0x400u >> release_shift);
                env = env > step ? env - step : 0u;
                if (env == 0u) voice_active[voice] = false;
            }
            const std::int32_t wave =
                voice_samples[voice][sample_index < 28u ? sample_index : 0u];
            const std::int32_t level =
                static_cast<std::int32_t>((wave * env) >> 15);
            left_mix += (level *
                static_cast<std::int32_t>(
                    static_cast<std::int16_t>(
                        voice_volume_left[voice]))) >> 15;
            right_mix += (level *
                static_cast<std::int32_t>(
                    static_cast<std::int16_t>(
                        voice_volume_right[voice]))) >> 15;
        }
        if (!cd_port.muted && frame < cd_audio_frames) {
            left_mix += cd_audio_left[frame] *
                static_cast<std::int32_t>(
                    static_cast<std::int16_t>(
                        spu_cd_volume_left)) >> 15;
            right_mix += cd_audio_right[frame] *
                static_cast<std::int32_t>(
                    static_cast<std::int16_t>(
                        spu_cd_volume_right)) >> 15;
        }
        const std::int32_t main_left =
            static_cast<std::int32_t>(
                static_cast<std::int16_t>(spu_main_volume_left));
        const std::int32_t main_right =
            static_cast<std::int32_t>(
                static_cast<std::int16_t>(spu_main_volume_right));
        const std::int32_t scaled_left =
            left_mix * main_left >> 15;
        const std::int32_t scaled_right =
            right_mix * main_right >> 15;
        const std::int32_t delayed_left =
            reverb_buffer[(reverb_index + 128u) & 255u];
        const std::int32_t delayed_right =
            reverb_buffer[(reverb_index + 192u) & 255u];
        reverb_buffer[reverb_index & 255u] = scaled_left;
        const std::int32_t reverbed_left =
            scaled_left + ((delayed_left * 3) >> 5);
        const std::int32_t reverbed_right =
            scaled_right + ((delayed_right * 3) >> 5);
        ++reverb_index;
        left[frame] = static_cast<std::int16_t>(
            reverbed_left < -32768 ? -32768 :
            reverbed_left > 32767 ? 32767 : reverbed_left);
        right[frame] = static_cast<std::int16_t>(
            reverbed_right < -32768 ? -32768 :
            reverbed_right > 32767 ? 32767 : reverbed_right);
        const std::int16_t output[] = {left[frame], right[frame]};
        for (std::size_t channel = 0u; channel < 2u; ++channel) {
            const std::uint16_t sample =
                static_cast<std::uint16_t>(output[channel]);
            audio_output_checksum ^= sample & 0xffu;
            audio_output_checksum *= 16777619u;
            audio_output_checksum ^= sample >> 8;
            audio_output_checksum *= 16777619u;
        }
        ++audio_output_frame_count;
        const std::uint32_t left_peak =
            left[frame] < 0
                ? static_cast<std::uint32_t>(-left[frame])
                : static_cast<std::uint32_t>(left[frame]);
        const std::uint32_t right_peak =
            right[frame] < 0
                ? static_cast<std::uint32_t>(-right[frame])
                : static_cast<std::uint32_t>(right[frame]);
        peak = std::max(peak, std::max(left_peak, right_peak));
        audio_output_peak = std::max(audio_output_peak, peak);
    }
    spu_sample_clock += frame_count;
    return peak;
}

}
