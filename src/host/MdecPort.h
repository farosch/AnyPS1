#ifndef ANYPS1_MDEC_PORT_H
#define ANYPS1_MDEC_PORT_H

namespace anyps1 {

struct MdecPort {
    unsigned status = 0x80040000u;
    unsigned quantization[32]{};
    unsigned scale[32]{};
    unsigned command = 0;
    unsigned received = 0;
    unsigned remaining = 0;
    unsigned dma_address = 0;
    unsigned dma_blocks = 0;
    unsigned dma_control = 0;

    void write_control(unsigned value)
    {
        if (value & 0x80000000u) {
            remaining = 0;
            status = 0x80040000u;
        }
        status = (status & ~0x10000000u) | ((value & 0x40000000u) >> 2);
    }

    int write_word(unsigned value)
    {
        if (remaining) {
            (command == 2 ? quantization : scale)[received++] = value;
            --remaining;
        } else {
            const unsigned opcode = value >> 29;
            if (opcode != 2 && opcode != 3) return 17;
            command = opcode;
            remaining = opcode == 2 && !(value & 1u) ? 16u : 32u;
            received = 0;
            status = (status & ~0x07800000u) | ((value >> 2) & 0x07800000u);
        }
        status = (status & ~0x2000ffffu) | (remaining ? 0x20000000u : 0u) |
                 ((remaining - 1u) & 0xffffu);
        return 0;
    }

    int start_dma(unsigned control, const unsigned* ram)
    {
        dma_control = control;
        if (!(control & 0x01000000u)) return 0;
        // Request-mode RAM-to-MDEC transfers, bounded by the current table.
        const unsigned words = dma_blocks & 0xffffu;
        const unsigned blocks = dma_blocks >> 16;
        if (!ram || (control & 0x701u) != 0x201u || !(status & 0x10000000u) ||
            !words || !blocks || blocks > remaining / words) return 17;
        for (unsigned i = 0; i < words * blocks; ++i) {
            const int error = write_word(ram[(dma_address & 0x1ffffcu) >> 2]);
            if (error) return error;
            dma_address = ((control & 2u)
                ? dma_address - 4u
                : dma_address + 4u) & 0xffffffu;
        }
        dma_blocks = words;
        dma_control &= ~0x11000000u;
        return 0;
    }
};

}
#endif
