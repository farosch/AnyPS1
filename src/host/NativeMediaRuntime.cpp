#include "host/NativeMediaRuntime.h"
#include "host/GpuDma.h"

#include <algorithm>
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
        const std::uint32_t width =
            gpu_read_width == 0u ? 1u : gpu_read_width;
        const std::uint32_t height =
            gpu_read_height == 0u ? 1u : gpu_read_height;
        const std::uint32_t total =
            width * height;
        if (gpu_read_cursor >= total) return 0u;
        const std::uint32_t first = gpu_read_cursor++;
        const std::uint32_t first_x =
            (gpu_read_x + first % width) & 1023u;
        const std::uint32_t first_y =
            (gpu_read_y + first / width) & 511u;
        std::uint32_t second = 0u;
        if (gpu_read_cursor < total) {
            const std::uint32_t second_index = gpu_read_cursor++;
            const std::uint32_t second_x =
                (gpu_read_x + second_index % width) & 1023u;
            const std::uint32_t second_y =
                (gpu_read_y + second_index / width) & 511u;
            second = gpu_vram[second_y * 1024u + second_x];
        }
        const std::uint32_t first_color =
            gpu_vram[first_y * 1024u + first_x];
        return first_color | (second << 16);
    }
    if (address == 0x1F801814u) return 0x1C000000u;
    if (address == 0x1F801824u) return mdec.status;
    if (address == 0x1F801080u) return mdec.dma_address;
    if (address == 0x1F801084u) return mdec.dma_blocks;
    if (address == 0x1F801088u) return mdec.dma_control;
    if (address == 0x1F8010F4u) return dma_interrupt_control;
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
        for (std::uint32_t channel = 0u;
             channel < dma_channel_completed.size();
             ++channel) {
            if (value & (1u << (24u + channel))) {
                dma_interrupt_control &= ~(1u << (24u + channel));
            }
        }
        dma_interrupt_control =
            (dma_interrupt_control & 0x7F000000u) |
            (value & 0x807FFFFFu);
        return 0;
    }
    if (address == 0x1F801810u || address == 0x1F801814u) {
        return gpu_write(address, value);
    }
    if (address >= 0x1F801080u && address < 0x1F801100u) {
        ++gpu_dma_count;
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
                if (channel == 2u) dma_source = dma_channel_source[channel];
            } else if (register_offset == 4u) {
                dma_channel_bcr[channel] = value;
                if (channel == 2u) dma_bcr = dma_channel_bcr[channel];
            } else if (register_offset == 8u) {
                dma_channel_chcr[channel] = value;
                if (channel == 2u) {
                    dma_source = dma_channel_source[channel];
                    dma_bcr = dma_channel_bcr[channel];
                    dma_chcr = dma_channel_chcr[channel];
                }
                if (ram != nullptr && (value & (1u << 24u))) {
                    return execute_dma_channel(channel, ram);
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

int NativeMediaRuntime::execute_dma_from_ram(
    const std::uint32_t* ram)
{
    if (!(dma_chcr & (1u << 24u))) {
        dma_count = 0u;
        return 0;
    }
    return execute_dma_channel(2u, ram);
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
        status = transfer_gpu_dma(
            ram,
            source,
            bcr,
            chcr,
            dma_count,
            [this](unsigned word) {
                return gpu_write(0x1F801810u, word);
            });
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
        const std::uint32_t enable_mask =
            1u << (16u + channel);
        if ((dma_interrupt_control & (1u << 31u)) &&
            (dma_interrupt_control & enable_mask)) {
            interrupt_status |= 8u;
        }
    }
    return status;
}

int NativeMediaRuntime::gpu_write(std::uint32_t address, std::uint32_t value)
{
    if (address == 0x1F801810u || address == 0x1F801814u) {
        ++gpu_command_count;
        const std::uint32_t command = (value >> 24) & 0xFFu;
        if (address == 0x1F801814u) {
            const std::uint32_t parameter = value & 0x00FFFFFFu;
            if (command == 0x05u) {
                gpu_display_x = parameter & 0x3FFu;
                gpu_display_y = (parameter >> 10) & 0x1FFu;
            } else if (command == 0x06u) {
                const std::uint32_t x1 = parameter & 0xFFFu;
                const std::uint32_t x2 = (parameter >> 12) & 0xFFFu;
                gpu_display_width =
                    x2 >= x1 ? x2 - x1 + 1u : 320u;
            } else if (command == 0x07u) {
                const std::uint32_t y1 = parameter & 0x3FFu;
                const std::uint32_t y2 = (parameter >> 10) & 0x3FFu;
                gpu_display_height =
                    y2 >= y1 ? y2 - y1 + 1u : 240u;
            } else if (command == 0x08u) {
                gpu_display_width = (parameter & 1u) ? 640u : 320u;
                gpu_display_height = (parameter & 0x18u) ? 480u : 240u;
            }
            return 0;
        }
        if (gpu_gp0_mode != 0u) {
            if (gpu_gp0_mode == 7u) {
                if (gpu_copy_step == 1u) {
                    gpu_copy_source_x = value & 0xFFFFu;
                    gpu_copy_source_y = (value >> 16) & 0xFFFFu;
                    gpu_copy_step = 2u;
                } else if (gpu_copy_step == 2u) {
                    gpu_copy_destination_x = value & 0xFFFFu;
                    gpu_copy_destination_y = (value >> 16) & 0xFFFFu;
                    gpu_copy_step = 3u;
                } else if (gpu_copy_step == 3u) {
                    gpu_copy_width = value & 0xFFFFu;
                    gpu_copy_height = (value >> 16) & 0xFFFFu;
                    for (std::uint32_t y = 0u;
                         y < gpu_copy_height;
                         ++y) {
                        for (std::uint32_t x = 0u;
                             x < gpu_copy_width;
                             ++x) {
                            const std::uint32_t source =
                                ((gpu_copy_source_y + y) & 511u) *
                                FRAMEBUFFER_WIDTH +
                                ((gpu_copy_source_x + x) & 1023u);
                            const std::uint32_t destination =
                                ((gpu_copy_destination_y + y) & 511u) *
                                FRAMEBUFFER_WIDTH +
                                ((gpu_copy_destination_x + x) & 1023u);
                            gpu_vram[destination] = gpu_vram[source];
                            ++gpu_vram_write_count;
                        }
                    }
                    gpu_copy_step = 0u;
                    gpu_gp0_mode = 0u;
                }
            } else if (gpu_gp0_mode == 1u) {
                gpu_gp0_x = value & 0xFFFFu;
                gpu_gp0_y = (value >> 16) & 0xFFFFu;
                gpu_gp0_mode = 2u;
            } else if (gpu_gp0_mode == 2u) {
                gpu_gp0_width = value & 0xFFFFu;
                gpu_gp0_height = (value >> 16) & 0xFFFFu;
                const std::uint32_t width =
                    gpu_gp0_width == 0u ? 1u : gpu_gp0_width;
                const std::uint32_t height =
                    gpu_gp0_height == 0u ? 1u : gpu_gp0_height;
                for (std::uint32_t y = 0u;
                     y < height && gpu_gp0_y + y < FRAMEBUFFER_HEIGHT;
                     ++y) {
                    for (std::uint32_t x = 0u;
                         x < width && gpu_gp0_x + x < FRAMEBUFFER_WIDTH;
                         ++x) {
                        gpu_vram[(gpu_gp0_y + y) * FRAMEBUFFER_WIDTH +
                                 gpu_gp0_x + x] =
                            static_cast<std::uint16_t>(gpu_gp0_color);
                        ++gpu_vram_write_count;
                    }
                }
                gpu_gp0_mode = 0u;
            } else if (gpu_gp0_mode == 3u) {
                if (gpu_polygon_step == 0u) {
                    gpu_polygon_x0 = value & 0xFFFFu;
                    gpu_polygon_y0 = (value >> 16) & 0xFFFFu;
                    gpu_polygon_step = 1u;
                } else if (gpu_polygon_step == 1u) {
                    gpu_polygon_x1 = value & 0xFFFFu;
                    gpu_polygon_y1 = (value >> 16) & 0xFFFFu;
                    gpu_polygon_step = 2u;
                } else {
                    const std::uint32_t x2 = value & 0xFFFFu;
                    const std::uint32_t y2 = (value >> 16) & 0xFFFFu;
                    const std::uint32_t min_y =
                        std::min(gpu_polygon_y0, std::min(gpu_polygon_y1, y2));
                    const std::uint32_t max_y =
                        std::max(gpu_polygon_y0, std::max(gpu_polygon_y1, y2));
                    for (std::uint32_t y = min_y;
                         y <= max_y && y < FRAMEBUFFER_HEIGHT;
                         ++y) {
                        std::array<std::int64_t, 6u> intersections{};
                        std::size_t intersection_count = 0u;
                        const std::uint32_t vertices_x[] =
                            {gpu_polygon_x0, gpu_polygon_x1, x2};
                        const std::uint32_t vertices_y[] =
                            {gpu_polygon_y0, gpu_polygon_y1, y2};
                        for (std::size_t edge = 0u; edge < 3u; ++edge) {
                            const std::size_t next = (edge + 1u) % 3u;
                            const std::int64_t edge_y0 =
                                vertices_y[edge];
                            const std::int64_t edge_y1 =
                                vertices_y[next];
                            if (edge_y0 == edge_y1) continue;
                            if (y < std::min(vertices_y[edge],
                                              vertices_y[next]) ||
                                y > std::max(vertices_y[edge],
                                              vertices_y[next])) {
                                continue;
                            }
                            const std::int64_t edge_x0 =
                                vertices_x[edge];
                            const std::int64_t edge_x1 =
                                vertices_x[next];
                            const std::int64_t numerator =
                                (static_cast<std::int64_t>(y) - edge_y0) *
                                (edge_x1 - edge_x0);
                            intersections[intersection_count++] =
                                edge_x0 +
                                numerator / (edge_y1 - edge_y0);
                        }
                        if (intersection_count < 2u) continue;
                        std::sort(intersections.begin(),
                                  intersections.begin() + intersection_count);
                        std::int64_t left = intersections[0];
                        std::int64_t right = intersections[1];
                        for (std::int64_t x = left;
                             x <= right &&
                             x < static_cast<std::int64_t>(FRAMEBUFFER_WIDTH);
                             ++x) {
                            if (x >= 0) {
                                gpu_vram[y * FRAMEBUFFER_WIDTH +
                                         static_cast<std::uint32_t>(x)] =
                                    static_cast<std::uint16_t>(gpu_gp0_color);
                                ++gpu_vram_write_count;
                            }
                        }
                    }
                    gpu_gp0_mode = 0u;
                    gpu_polygon_step = 0u;
                }
            } else if (gpu_gp0_mode == 4u) {
                gpu_vram_x = value & 0xFFFFu;
                gpu_vram_y = (value >> 16) & 0xFFFFu;
                gpu_gp0_mode = 5u;
            } else if (gpu_gp0_mode == 5u) {
                gpu_upload.begin(gpu_vram_x, gpu_vram_y, value);
                gpu_gp0_mode = 6u;
            } else if (gpu_gp0_mode == 6u) {
                gpu_vram_write_count += gpu_upload.write(gpu_vram.data(), value);
                if (!gpu_upload.remaining) gpu_gp0_mode = 0u;
            } else if (gpu_gp0_mode == 9u) {
                gpu_read_x = value & 0xFFFFu;
                gpu_read_y = (value >> 16) & 0xFFFFu;
                gpu_gp0_mode = 10u;
            } else if (gpu_gp0_mode == 10u) {
                gpu_read_width = value & 0xFFFFu;
                gpu_read_height = (value >> 16) & 0xFFFFu;
                gpu_read_cursor = 0u;
                gpu_gp0_mode = 0u;
            }
            return 0;
        }
        if (command >= 0x60u && command <= 0x7Fu) {
            gpu_gp0_mode = 1u;
            gpu_gp0_color = value & 0xFFFFu;
        } else if (command >= 0x20u && command <= 0x2Du) {
            gpu_gp0_mode = 3u;
            gpu_gp0_color = value & 0xFFFFu;
        } else if (command == 0xA0u) {
            gpu_gp0_mode = 4u;
        } else if (command == 0xC0u) {
            gpu_gp0_mode = 9u;
            gpu_read_cursor = 0u;
        } else if (command == 0x80u) {
            gpu_copy_step = 1u;
            gpu_gp0_mode = 7u;
        } else if (command == 0xE1u) {
            gpu_vram_x = value & 0xFFFFu;
        } else if (command == 0xE2u) {
            gpu_draw_x1 = value & 0x3FFu;
            gpu_draw_y1 = (value >> 10) & 0x3FFu;
        } else if (command == 0xE3u) {
            gpu_draw_x2 = value & 0x3FFu;
            gpu_draw_y2 = (value >> 10) & 0x3FFu;
        } else if (command == 0xE4u) {
            gpu_draw_offset_x =
                static_cast<std::int32_t>(
                    static_cast<std::int16_t>(value & 0x7FFu));
            gpu_draw_offset_y =
                static_cast<std::int32_t>(
                    static_cast<std::int16_t>((value >> 11) & 0x7FFu));
        } else if (command == 0xE5u) {
            gpu_display_x = value & 0xFFFFu;
        } else if (command == 0xE6u) {
            gpu_display_y = (value >> 10) & 0xFFFFu;
        }
        return 0;
    }
    return 17;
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

std::uint32_t NativeMediaRuntime::gpu_dma_count_value() const
{
    return gpu_dma_count;
}

std::uint32_t NativeMediaRuntime::dma_source_value() const
{
    return dma_source;
}

std::uint32_t NativeMediaRuntime::dma_block_count_value() const
{
    return dma_bcr;
}

std::uint32_t NativeMediaRuntime::dma_control_value() const
{
    return dma_chcr;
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
