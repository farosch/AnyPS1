#ifndef ANYPS1_GPU_DMA_H
#define ANYPS1_GPU_DMA_H

namespace anyps1 {

// Also embedded in freestanding PE output; do not depend on host libraries.
template<class WriteGp0>
int transfer_gpu_dma(const unsigned* ram, unsigned address, unsigned bcr,
                     unsigned& control, unsigned& transferred, WriteGp0 write_gp0,
                     unsigned* transferred_nodes = nullptr)
{
    const unsigned mode = (control >> 9) & 3u;
    transferred = 0;
    if (transferred_nodes) *transferred_nodes = 0;
    if (!(control & (1u << 24))) return 0;
    if (address == 0x00ffffffu) {
        control &= ~0x11000000u;
        return 0;
    }
    if (!ram || !(control & 1u) || mode == 3u) return 17;
    if ((address & 3u) != 0u) return 17;
    if (address >= 0x200000u) return 17;

    constexpr unsigned ram_mask = 0x1ffffcu;
    constexpr unsigned ram_word_count = 0x200000u / 4u;
    if (mode == 2u) {
        // A terminating chain cannot visit more headers than there are RAM words.
        for (unsigned nodes = 0; nodes < 524288u; ++nodes) {
            if (address >= 0x200000u) return 17;
            const unsigned header = ram[address >> 2];
            if (transferred_nodes) ++*transferred_nodes;
            const unsigned word_count = header >> 24;
            if (word_count > ram_word_count - transferred) return 17;
            for (unsigned i = 1; i <= word_count; ++i) {
                const unsigned payload_address = address + 4u * i;
                if (payload_address >= 0x200000u) return 17;
                if (write_gp0(ram[payload_address >> 2]) != 0) return 17;
                ++transferred;
            }
            if (header & 0x800000u) {
                control &= ~0x11000000u;
                return 0;
            }
            address = header & ram_mask;
            if (address >= 0x200000u) return 17;
        }
        return 17;
    }

    unsigned words = bcr & 0xffffu;
    if (!words) words = 65536u;
    unsigned blocks = mode == 1u ? bcr >> 16 : 1u;
    if (!blocks) blocks = 65536u;
    // Keep synchronous host work bounded; never report a truncated transfer as complete.
    if (blocks > ram_word_count / words) return 17;
    for (unsigned block = 0; block < blocks; ++block) {
        for (unsigned i = 0; i < words; ++i) {
            if (address >= 0x200000u) return 17;
            if (write_gp0(ram[(address & ram_mask) >> 2]) != 0) return 17;
            ++transferred;
            address = control & 2u
                ? (address - 4u) & ram_mask
                : (address + 4u) & ram_mask;
        }
    }
    control &= ~0x11000000u;
    return 0;
}

}
#endif
