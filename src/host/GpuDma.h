#ifndef ANYPS1_GPU_DMA_H
#define ANYPS1_GPU_DMA_H

#include <stdint.h>

namespace anyps1 {

static constexpr unsigned gpu_dma_words_per_slice = 4096u;
static constexpr unsigned gpu_dma_nodes_per_slice = 64u;

struct GpuDmaTransfer {
    bool active = false;
    bool header_pending = true;
    unsigned mode = 0u;
    unsigned block_words = 0u;
    unsigned blocks_remaining = 0u;
    unsigned word_in_block = 0u;
    unsigned payload_remaining = 0u;
    unsigned next_address = 0u;
    bool terminal = false;
    unsigned address = 0u;
    unsigned nodes = 0u;
    uint64_t words = 0u;

    void reset()
    {
        active = false;
        header_pending = true;
        mode = 0u;
        block_words = 0u;
        blocks_remaining = 0u;
        word_in_block = 0u;
        payload_remaining = 0u;
        next_address = 0u;
        terminal = false;
        address = 0u;
        nodes = 0u;
        words = 0u;
    }
};

inline int begin_gpu_dma(
    GpuDmaTransfer& transfer,
    unsigned& address,
    unsigned bcr,
    unsigned& control)
{
    const unsigned mode = (control >> 9u) & 3u;
    transfer.reset();
    if (!(control & (1u << 24u))) return 17;
    if (mode == 2u && address == 0x00ffffffu) {
        control &= ~0x11000000u;
        return 0;
    }
    if (mode == 3u || !(control & 1u) ||
        (address & 3u) != 0u || address >= 0x00200000u) {
        return 17;
    }

    transfer.active = true;
    transfer.mode = mode;
    transfer.address = address;
    transfer.header_pending = true;
    if (mode != 2u) {
        transfer.block_words = bcr & 0xffffu;
        if (transfer.block_words == 0u) transfer.block_words = 65536u;
        transfer.blocks_remaining = mode == 1u ? bcr >> 16u : 1u;
        if (transfer.blocks_remaining == 0u)
            transfer.blocks_remaining = 65536u;
    }
    return 0;
}

template<class WriteGp0>
int step_gpu_dma(
    const unsigned* ram,
    GpuDmaTransfer& transfer,
    unsigned& address,
    unsigned& bcr,
    unsigned& control,
    unsigned word_budget,
    unsigned node_budget,
    bool dma_request,
    unsigned& transferred_nodes,
    WriteGp0 write_gp0)
{
    transferred_nodes = 0u;
    if (!transfer.active) return 0;
    if (ram == nullptr || word_budget == 0u ||
        (transfer.mode == 2u && node_budget == 0u))
        return 17;
    if (!dma_request) return 0;
    if (!(control & (1u << 24u)) || (control >> 9u & 3u) != transfer.mode)
        return 17;

    unsigned words_this_slice = 0u;
    unsigned nodes_this_slice = 0u;
    while (true) {
        if (transfer.mode == 2u) {
            if (transfer.address == 0x00ffffffu) {
                control &= ~0x11000000u;
                transfer.active = false;
                address = 0x00ffffffu;
                break;
            }
            if (transfer.address >= 0x00200000u ||
                (transfer.address & 3u) != 0u) return 17;
            if (transfer.header_pending) {
                if (nodes_this_slice >= node_budget) break;
                if (transfer.nodes >= 524288u) return 17;
                const unsigned header =
                    ram[transfer.address >> 2u];
                ++transfer.nodes;
                ++nodes_this_slice;
                ++transferred_nodes;
                transfer.payload_remaining = header >> 24u;
                transfer.next_address = header & 0x001ffffcu;
                transfer.terminal = (header & 0x00800000u) != 0u;
                if (!transfer.terminal &&
                    transfer.next_address == transfer.address) return 17;
                transfer.header_pending = false;
                address = transfer.address;
                if (transfer.terminal) {
                    if (transfer.payload_remaining == 0u) {
                        control &= ~0x11000000u;
                        transfer.active = false;
                        address = 0x00ffffffu;
                        break;
                    }
                    transfer.address += 4u;
                    continue;
                }
                transfer.address += 4u;
            }
            if (transfer.payload_remaining != 0u) {
                if (words_this_slice >= word_budget) break;
                if (transfer.address >= 0x00200000u) return 17;
                if (write_gp0(ram[transfer.address >> 2u]) != 0)
                    return 17;
                transfer.address += 4u;
                address = transfer.address;
                --transfer.payload_remaining;
                ++transfer.words;
                ++words_this_slice;
                if (transfer.payload_remaining == 0u &&
                    transfer.terminal) {
                    control &= ~0x11000000u;
                    transfer.active = false;
                    address = 0x00ffffffu;
                    break;
                }
                continue;
            }

            if (transfer.terminal) {
                control &= ~0x11000000u;
                transfer.active = false;
                address = 0x00ffffffu;
                break;
            }
            transfer.address = transfer.next_address;
            address = transfer.address;
            transfer.header_pending = true;
            if (transfer.address >= 0x00200000u ||
                (transfer.address & 3u) != 0u) return 17;
            continue;
        }

        if (transfer.blocks_remaining == 0u) {
            control &= ~0x11000000u;
            transfer.active = false;
            break;
        }
        if (words_this_slice >= word_budget) break;
        if (transfer.address >= 0x00200000u ||
            (transfer.address & 3u) != 0u) return 17;
        if (write_gp0(ram[transfer.address >> 2u]) != 0)
            return 17;
        transfer.address =
            control & 2u
                ? (transfer.address - 4u) & 0x001ffffcu
                : (transfer.address + 4u) & 0x001ffffcu;
        address = transfer.address;
        ++transfer.words;
        ++words_this_slice;
        ++transfer.word_in_block;
        if (transfer.word_in_block == transfer.block_words) {
            transfer.word_in_block = 0u;
            --transfer.blocks_remaining;
        }
        const unsigned words_remaining =
            transfer.blocks_remaining == 0u
                ? 0u
                : transfer.block_words - transfer.word_in_block;
        bcr = words_remaining |
            (transfer.mode == 1u
                ? transfer.blocks_remaining << 16u
                : 0u);
        if (transfer.blocks_remaining == 0u) {
            control &= ~0x11000000u;
            transfer.active = false;
            break;
        }
    }

    return 0;
}

}
#endif
