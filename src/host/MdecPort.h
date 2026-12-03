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
    bool decode_input = false;
    unsigned decode_words[1024]{};
    unsigned decode_word_count = 0;
    unsigned decode_input_block_count = 0;
    unsigned decode_output_block_count = 0;
    unsigned decode_nonzero_word_count = 0;

    void write_control(unsigned value)
    {
        if (value & 0x80000000u) {
            remaining = 0;
            decode_input = false;
            decode_word_count = 0;
            decode_nonzero_word_count = 0;
            status = 0x80040000u;
        }
        status = (status & ~0x10000000u) | ((value & 0x40000000u) >> 2);
    }

    int write_word(unsigned value)
    {
        if (decode_input) {
            if (decode_word_count <
                sizeof(decode_words) / sizeof(decode_words[0])) {
                decode_words[decode_word_count++] = value;
                if (value) ++decode_nonzero_word_count;
            }
            return 0;
        } else if (remaining == 0u && (value >> 29) == 0u &&
                   (command == 2u || command == 3u)) {
            decode_input = true;
            decode_word_count = 0;
            decode_nonzero_word_count = 0;
            ++decode_input_block_count;
        } else if (remaining) {
            (command == 2 ? quantization : scale)[received++] = value;
            --remaining;
        } else {
            const unsigned opcode = value >> 29;
            if (opcode != 2 && opcode != 3) return 17;
            command = opcode;
            remaining = opcode == 2 && !(value & 1u) ? 16u : 32u;
            received = 0;
            decode_input = false;
            status = (status & ~0x07800000u) | 0x10000000u |
                     ((value >> 2) & 0x07800000u);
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
        const unsigned blocks = dma_blocks >> 16 ? dma_blocks >> 16 : 1u;
        if (!ram || (control & 0x701u) != 0x201u || !(status & 0x10000000u) ||
            !words || !blocks ||
            (!decode_input && blocks > remaining / words)) return 17;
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

    int transfer_output(
        unsigned control,
        unsigned address,
        unsigned blocks,
        unsigned* ram)
    {
        if (!(control & 0x01000000u) ||
            (control & 0x701u) != 0x200u ||
            !decode_input ||
            decode_word_count == 0u ||
            !ram) {
            return 17;
        }
        const unsigned words = blocks & 0xffffu;
        const unsigned block_count =
            blocks >> 16 ? blocks >> 16 : 1u;
        if (!words || decode_word_count % words != 0u ||
            address > 0x00200000u ||
            words * block_count > (0x00200000u - address) / 4u) {
            return 17;
        }
        for (unsigned index = 0u; index < decode_word_count; ++index) {
            if (decode_words[index] != 0u) return 17;
        }
        for (unsigned index = 0u; index < words * block_count; ++index) {
            ram[(address >> 2u) + index] = 0u;
        }
        decode_word_count = 0u;
        decode_input = false;
        ++decode_output_block_count;
        status = (status & ~0x20000000u) | 0x10000000u;
        dma_control &= ~0x11000000u;
        return 0;
    }
};

}
#endif
