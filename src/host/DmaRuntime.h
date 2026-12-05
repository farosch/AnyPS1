#ifndef ANYPS1_DMA_RUNTIME_H
#define ANYPS1_DMA_RUNTIME_H

#include <stddef.h>
#include <stdint.h>
#include "host/GpuDma.h"

namespace anyps1 {

struct DmaRuntime {
    uint32_t dma_write_count = 0u;
    uint32_t dma_channel_source[7]{};
    uint32_t dma_channel_bcr[7]{};
    uint32_t dma_channel_chcr[7]{};
    bool dma_channel_completed[7]{};
    bool dma_channel_waiting[7]{};
    uint64_t dma_channel_words[7]{};
    uint32_t dma_control = 0x07654321u;
    bool dma_control_valid = false;
    uint32_t dma_interrupt_control = 0u;
    GpuDmaTransfer gpu_dma_transfer;

    static bool handles(uint32_t address)
    {
        return address >= 0x1F801080u &&
            address < 0x1F801100u;
    }

    static uint32_t channel_for(uint32_t address)
    {
        return (address - 0x1F801080u) / 16u;
    }

    static uint32_t register_for(uint32_t address)
    {
        return (address - 0x1F801080u) % 16u;
    }

    uint32_t read_interrupt_control() const
    {
        const uint32_t completed_and_enabled =
            (dma_interrupt_control >> 24u) &
            (dma_interrupt_control >> 16u) & 0x7Fu;
        const bool master =
            (dma_interrupt_control & 0x00008000u) != 0u ||
            ((dma_interrupt_control & 0x00800000u) != 0u &&
             completed_and_enabled != 0u);
        return (dma_interrupt_control & 0x7FFFFFFFu) |
            (master ? 0x80000000u : 0u);
    }

    uint32_t read(uint32_t address) const
    {
        if (address == 0x1F8010F0u)
            return dma_control;
        if (address == 0x1F8010F4u)
            return read_interrupt_control();
        const uint32_t channel = channel_for(address);
        if (channel >= 7u) return 0u;
        const uint32_t offset = register_for(address);
        if (offset == 0u) return dma_channel_source[channel];
        if (offset == 4u) return dma_channel_bcr[channel];
        if (offset == 8u) return dma_channel_chcr[channel];
        return 0u;
    }

    uint32_t write_interrupt_control(
        uint32_t value,
        uint32_t& interrupt_status)
    {
        dma_interrupt_control =
            (dma_interrupt_control &
             ~(value & 0x7F000000u) & 0x7F000000u) |
            (value & 0x00FFFFFFu);
        const uint32_t completed_and_enabled =
            (dma_interrupt_control >> 24u) &
            (dma_interrupt_control >> 16u) & 0x7Fu;
        if ((value & 0x00008000u) != 0u ||
            ((value & 0x00800000u) != 0u &&
             completed_and_enabled != 0u)) {
            interrupt_status |= 8u;
        }
        return dma_interrupt_control;
    }

    int write_channel(uint32_t address, uint32_t value)
    {
        const uint32_t channel = channel_for(address);
        if (channel >= 7u) return 17;
        if (channel == 2u && gpu_dma_transfer.active) return 17;
        ++dma_write_count;
        const uint32_t offset = register_for(address);
        if (offset == 0u)
            dma_channel_source[channel] = value & 0x00FFFFFFu;
        else if (offset == 4u)
            dma_channel_bcr[channel] = value;
        else if (offset == 8u)
            dma_channel_chcr[channel] = value;
        return 0;
    }

    int write_control(uint32_t address, uint32_t value)
    {
        if (address == 0x1F8010F0u) {
            dma_control = value;
            dma_control_valid = true;
            return 0;
        }
        return 17;
    }

    bool channel_enabled(uint32_t channel) const
    {
        if (channel >= 7u) return false;
        return !dma_control_valid ||
            ((dma_control >> (channel * 4u + 3u)) & 1u) != 0u;
    }

    bool interrupt_requested() const
    {
        const uint32_t completed_and_enabled =
            (dma_interrupt_control >> 24u) &
            (dma_interrupt_control >> 16u) & 0x7Fu;
        return (dma_interrupt_control & 0x00008000u) != 0u ||
            ((dma_interrupt_control & 0x00800000u) != 0u &&
             completed_and_enabled != 0u);
    }

    void complete(uint32_t channel, uint32_t& interrupt_status)
    {
        if (channel >= 7u) return;
        dma_channel_chcr[channel] &= ~0x11000000u;
        dma_channel_waiting[channel] = false;
        dma_channel_completed[channel] = true;
        dma_interrupt_control |= 1u << (24u + channel);
        if (interrupt_requested()) interrupt_status |= 8u;
    }

    void cancel(uint32_t channel)
    {
        if (channel >= 7u) return;
        dma_channel_chcr[channel] &= ~0x11000000u;
        dma_channel_waiting[channel] = false;
        dma_channel_completed[channel] = false;
        if (channel == 2u) gpu_dma_transfer.reset();
    }

    int transfer_otc(
        uint32_t* ram,
        uint32_t& interrupt_status)
    {
        constexpr uint32_t channel = 6u;
        uint32_t& control = dma_channel_chcr[channel];
        const uint32_t mode = (control >> 9u) & 3u;
        const uint32_t source = dma_channel_source[channel];
        const uint32_t word_count =
            (dma_channel_bcr[channel] & 0xFFFFu) == 0u
                ? 65536u
                : dma_channel_bcr[channel] & 0xFFFFu;
        if (ram == nullptr ||
            mode != 0u ||
            (source & 3u) != 0u ||
            source >= 0x00200000u ||
            word_count > (source >> 2u) + 1u) {
            return 17;
        }

        uint32_t address = source;
        for (uint32_t word = 0u; word < word_count; ++word) {
            ram[address >> 2u] =
                word + 1u == word_count
                    ? 0x00FFFFFFu
                    : address - 4u;
            address -= 4u;
        }
        dma_channel_source[channel] = 0x00FFFFFFu;
        dma_channel_words[channel] = word_count;
        control &= ~0x11000000u;
        complete(channel, interrupt_status);
        return 0;
    }

    template<class Spu>
    int transfer_spu(
        const uint32_t* ram,
        Spu& spu,
        uint32_t& interrupt_status)
    {
        constexpr uint32_t channel = 4u;
        uint32_t& control = dma_channel_chcr[channel];
        const uint32_t mode = (control >> 9u) & 3u;
        if (ram == 0 || (mode != 0u && mode != 1u))
            return 17;
        const uint32_t block_word_count =
            (dma_channel_bcr[channel] & 0xFFFFu) == 0u
                ? 65536u
                : dma_channel_bcr[channel] & 0xFFFFu;
        const uint32_t block_count =
            mode == 1u
                ? ((dma_channel_bcr[channel] >> 16u) == 0u
                    ? 65536u
                    : dma_channel_bcr[channel] >> 16u)
                : 1u;
        if (block_word_count == 0u ||
            block_count > 0x100000u / block_word_count)
            return 17;

        uint32_t ram_address = dma_channel_source[channel];
        uint32_t transferred = 0u;
        dma_channel_words[channel] = 0u;
        for (uint32_t block = 0u; block < block_count; ++block) {
            for (uint32_t word = 0u;
                 word < block_word_count;
                 ++word, ram_address += 4u) {
                if (ram_address >= 0x00200000u)
                    return 17;
                const size_t spu_address =
                    (static_cast<size_t>(spu.transfer_address) +
                     static_cast<size_t>(transferred) * 4u) %
                    Spu::ram_size;
                spu.check_irq(
                    static_cast<uint32_t>(spu_address));
                if ((control & 1u) != 0u) {
                    const uint32_t value =
                        ram[ram_address >> 2u];
                    for (uint32_t byte = 0u; byte < 4u; ++byte)
                        spu.spu_ram[spu_address + byte] =
                            static_cast<uint8_t>(value >> (byte * 8u));
                } else {
                    uint32_t value = 0u;
                    for (uint32_t byte = 0u; byte < 4u; ++byte)
                        value |=
                            static_cast<uint32_t>(
                                spu.spu_ram[spu_address + byte]) <<
                            (byte * 8u);
                    const_cast<uint32_t*>(
                        ram)[ram_address >> 2u] = value;
                }
                ++transferred;
                ++spu.write_count;
                ++spu.dma_word_count;
                ++dma_channel_words[channel];
            }
        }
        spu.transfer_address =
            (spu.transfer_address + transferred * 4u) &
            0x7FFFFu;
        control &= ~0x11000000u;
        complete(channel, interrupt_status);
        return 0;
    }

    template<class Cd>
    int transfer_cd(
        const uint32_t channel,
        uint32_t* ram,
        uint32_t* scratchpad,
        Cd& cd,
        uint32_t& interrupt_status)
    {
        if (channel != 3u) return 17;
        const uint32_t mode =
            (dma_channel_chcr[channel] >> 9u) & 3u;
        const uint32_t block_word_count =
            (dma_channel_bcr[channel] & 0xFFFFu) == 0u
                ? 65536u
                : dma_channel_bcr[channel] & 0xFFFFu;
        const uint32_t block_count =
            mode == 1u
                ? ((dma_channel_bcr[channel] >> 16u) == 0u
                    ? 65536u
                    : dma_channel_bcr[channel] >> 16u)
                : 1u;
        if ((mode != 0u && mode != 1u) ||
            block_word_count == 0u ||
            block_count > 0x100000u / block_word_count ||
            (dma_channel_chcr[channel] & 1u) != 0u ||
            !cd.data_ready())
            return 17;

        const uint32_t words = block_word_count * block_count;
        const uint32_t source = dma_channel_source[channel];
        uint32_t address = source;
        uint32_t capacity = 0x00200000u;
        uint32_t* destination = ram;
        if (source >= 0x800000u && source < 0x800400u) {
            if (scratchpad == 0) return 17;
            destination = scratchpad;
            address -= 0x800000u;
            capacity = 0x400u;
        } else if (source >= 0x1F800000u &&
                   source < 0x1F800400u) {
            if (scratchpad == 0) return 17;
            destination = scratchpad;
            address -= 0x1F800000u;
            capacity = 0x400u;
        } else if (ram == 0) {
            return 17;
        }
        if (address > capacity ||
            words > (capacity - address) / 4u)
            return 17;
        for (uint32_t word = 0u; word < words; ++word) {
            uint32_t packed = 0u;
            for (uint32_t byte = 0u; byte < 4u; ++byte)
                packed |=
                    static_cast<uint32_t>(cd.read_data()) <<
                    (byte * 8u);
            destination[address >> 2u] = packed;
            address += 4u;
        }
        dma_channel_source[channel] =
            dma_channel_source[channel] + words * 4u;
        dma_channel_words[channel] = words;
        dma_channel_chcr[channel] &= ~0x11000000u;
        complete(channel, interrupt_status);
        return 0;
    }
};

}
#endif
