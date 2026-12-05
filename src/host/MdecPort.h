#ifndef ANYPS1_MDEC_PORT_H
#define ANYPS1_MDEC_PORT_H

namespace anyps1 {

struct MdecPort {
    static constexpr unsigned decode_word_capacity = 65536u;
    static constexpr unsigned output_word_capacity = 65536u;
    static constexpr short default_scale[64] = {
        static_cast<short>(0x5A82u), static_cast<short>(0x5A82u), static_cast<short>(0x5A82u), static_cast<short>(0x5A82u),
        static_cast<short>(0x5A82u), static_cast<short>(0x5A82u), static_cast<short>(0x5A82u), static_cast<short>(0x5A82u),
        static_cast<short>(0x7D8Au), static_cast<short>(0x6A6Du), static_cast<short>(0x471Cu), static_cast<short>(0x18F8u),
        static_cast<short>(0xE707u), static_cast<short>(0xB8E3u), static_cast<short>(0x9592u), static_cast<short>(0x8275u),
        static_cast<short>(0x7641u), static_cast<short>(0x30FBu), static_cast<short>(0xCF04u), static_cast<short>(0x89BEu),
        static_cast<short>(0x89BEu), static_cast<short>(0xCF04u), static_cast<short>(0x30FBu), static_cast<short>(0x7641u),
        static_cast<short>(0x6A6Du), static_cast<short>(0xE707u), static_cast<short>(0x8275u), static_cast<short>(0xB8E3u),
        static_cast<short>(0x471Cu), static_cast<short>(0x7D8Au), static_cast<short>(0x18F8u), static_cast<short>(0x9592u),
        static_cast<short>(0x5A82u), static_cast<short>(0xA57Du), static_cast<short>(0xA57Du), static_cast<short>(0x5A82u),
        static_cast<short>(0x5A82u), static_cast<short>(0xA57Du), static_cast<short>(0xA57Du), static_cast<short>(0x5A82u),
        static_cast<short>(0x471Cu), static_cast<short>(0x8275u), static_cast<short>(0x18F8u), static_cast<short>(0x6A6Du),
        static_cast<short>(0x9592u), static_cast<short>(0xE707u), static_cast<short>(0x7D8Au), static_cast<short>(0xB8E3u),
        static_cast<short>(0x30FBu), static_cast<short>(0x89BEu), static_cast<short>(0x7641u), static_cast<short>(0xCF04u),
        static_cast<short>(0xCF04u), static_cast<short>(0x7641u), static_cast<short>(0x89BEu), static_cast<short>(0x30FBu),
        static_cast<short>(0x18F8u), static_cast<short>(0xB8E3u), static_cast<short>(0x6A6Du), static_cast<short>(0x8275u),
        static_cast<short>(0x7D8Au), static_cast<short>(0x9592u), static_cast<short>(0x471Cu), static_cast<short>(0xE707u)
    };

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
    bool decode_ready = false;
    unsigned decode_words[decode_word_capacity]{};
    unsigned decode_word_count = 0;
    unsigned decode_parameter_words = 0;
    unsigned output_words[output_word_capacity]{};
    unsigned output_word_count = 0;
    unsigned output_cursor = 0;
    unsigned output_depth = 0;
    bool output_signed = false;
    bool output_bit15 = false;
    unsigned decode_input_block_count = 0;
    unsigned decode_output_block_count = 0;
    unsigned decode_nonzero_word_count = 0;
    bool enable_dma_in = false;
    bool enable_dma_out = false;
    bool decode_error = false;

    void update_status()
    {
        status &= 0x07800000u;
        status |= 0x00040000u;
        status |= (remaining ? 0x20000000u : 0u);
        status |= (remaining ? remaining - 1u : 0xffffu) & 0xffffu;
        status |= decode_ready && output_word_count == output_cursor
            ? 0x80000000u
            : decode_ready
                ? 0u
                : 0x80000000u;
        if (enable_dma_in)
            status |= 0x10000000u;
        if (enable_dma_out && decode_ready && output_cursor < output_word_count)
            status |= 0x08000000u;
        status |= (output_depth & 3u) << 25u;
        if (output_signed) status |= 0x01000000u;
        if (output_bit15) status |= 0x00800000u;
    }

    void write_control(unsigned value)
    {
        enable_dma_in = (value & 0x40000000u) != 0u;
        enable_dma_out = (value & 0x20000000u) != 0u;
        if (value & 0x80000000u) {
            remaining = 0;
            decode_input = false;
            decode_ready = false;
            decode_word_count = 0;
            decode_parameter_words = 0;
            output_word_count = 0;
            output_cursor = 0;
            decode_nonzero_word_count = 0;
            decode_error = false;
            status = 0x80040000u;
        }
        status = (status & ~0x10000000u) |
            (enable_dma_in ? 0x10000000u : 0u);
        status = (status & ~0x08000000u) |
            (enable_dma_out && decode_ready &&
             output_cursor < output_word_count
                ? 0x08000000u
                : 0u);
    }

    void begin_decode(unsigned value)
    {
        command = 1u;
        decode_input = true;
        decode_ready = false;
        decode_word_count = 0;
        decode_nonzero_word_count = 0;
        output_word_count = 0;
        output_cursor = 0;
        decode_parameter_words = value & 0xffffu;
        remaining = decode_parameter_words;
        output_depth = (value >> 27u) & 3u;
        output_signed = (value & 0x04000000u) != 0u;
        output_bit15 = (value & 0x02000000u) != 0u;
        decode_error = false;
        ++decode_input_block_count;
        update_status();
    }

    int write_word(unsigned value)
    {
        if (decode_input) {
            if (!decode_parameter_words &&
                decode_word_count >= decode_word_capacity) {
                return 17;
            }
            if (decode_parameter_words &&
                decode_word_count >= decode_parameter_words) {
                return 17;
            }
            decode_words[decode_word_count++] = value;
            if (value) ++decode_nonzero_word_count;
            if (remaining) --remaining;
            if (decode_parameter_words &&
                decode_word_count == decode_parameter_words) {
                if (!decode_stream()) {
                    decode_error = true;
                    return 17;
                }
            }
            update_status();
            return 0;
        }
        if (remaining) {
            (command == 2 ? quantization : scale)[received++] = value;
            --remaining;
            update_status();
            return 0;
        }

        const unsigned opcode = value >> 29u;
        if (opcode == 1u) {
            begin_decode(value);
            return 0;
        }
        if (opcode == 2u || opcode == 3u) {
            command = opcode;
            remaining = opcode == 2u && !(value & 1u) ? 16u : 32u;
            received = 0u;
            decode_input = false;
            status = (status & ~0x07800000u) | ((value >> 2u) & 0x07800000u);
            update_status();
            return 0;
        }

        // Preserve the historical command/table flow used by generated
        // callers, where the first parameter begins an all-zero decode.
        if ((command == 2u || command == 3u) &&
            opcode == 0u) {
            begin_decode(0x28000000u);
            decode_parameter_words = 0u;
            remaining = 0u;
            return 0;
        }
        return 17;
    }

    int start_dma(unsigned control, const unsigned* ram)
    {
        dma_control = control;
        if (!(control & 0x01000000u)) return 0;
        const unsigned words = dma_blocks & 0xffffu;
        const unsigned blocks =
            dma_blocks >> 16u ? dma_blocks >> 16u : 1u;
        if (!ram || (control & 0x701u) != 0x201u ||
            !enable_dma_in || !words || !blocks) {
            return 17;
        }
        if (blocks > 0xffffffffu / words) {
            return 17;
        }
        const unsigned transfer_words = words * blocks;
        if (decode_input && decode_parameter_words &&
            transfer_words >
                decode_parameter_words - decode_word_count) {
            return 17;
        }
        if (!decode_input && transfer_words > remaining) {
            return 17;
        }
        if (decode_input && !decode_parameter_words &&
            transfer_words >
                decode_word_capacity - decode_word_count) {
            return 17;
        }
        for (unsigned index = 0u; index < transfer_words; ++index) {
            const unsigned address = dma_address & 0x1ffffcu;
            if (address >= 0x00200000u) return 17;
            const int error = write_word(ram[address >> 2u]);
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
        if (!decode_ready &&
            decode_input &&
            decode_parameter_words == 0u &&
            !decode_stream()) {
            decode_error = true;
            return 17;
        }
        if (decode_error) return 17;
        if (!(control & 0x01000000u) ||
            (control & 0x701u) != 0x200u ||
            !enable_dma_out ||
            !decode_ready ||
            output_cursor >= output_word_count ||
            !ram) {
            return 17;
        }
        const unsigned words = blocks & 0xffffu;
        const unsigned block_count =
            blocks >> 16u ? blocks >> 16u : 1u;
        if (!words || (block_count > 0xffffffffu / words) ||
            (address & 3u) != 0u ||
            address >= 0x00200000u ||
            words * block_count >
                (0x00200000u - address) / 4u ||
            words * block_count >
                output_word_count - output_cursor) {
            return 17;
        }
        const unsigned transfer_words = words * block_count;
        for (unsigned index = 0u; index < transfer_words; ++index)
            ram[(address >> 2u) + index] =
                output_words[output_cursor++];
        if (output_cursor == output_word_count) {
            decode_input = false;
            decode_ready = false;
            ++decode_output_block_count;
        }
        dma_control &= ~0x11000000u;
        update_status();
        return 0;
    }

private:
    static int sign_extend10(unsigned value)
    {
        return static_cast<int>(value & 0x3ffu) -
            ((value & 0x200u) ? 0x400 : 0);
    }

    static int saturate(int value, int low, int high)
    {
        return value < low ? low : value > high ? high : value;
    }

    static int arithmetic_shift(long long value, unsigned shift)
    {
        return static_cast<int>(value >> static_cast<int>(shift));
    }

    unsigned short input_halfword(unsigned halfword) const
    {
        const unsigned word = halfword >> 1u;
        return static_cast<unsigned short>(
            decode_words[word] >> ((halfword & 1u) * 16u));
    }

    unsigned char quant_byte(bool chroma, unsigned index) const
    {
        const unsigned base = chroma ? 16u : 0u;
        const unsigned word = base + (index >> 2u);
        return static_cast<unsigned char>(
            quantization[word] >> ((index & 3u) * 8u));
    }

    static bool is_zigzag_padding(
        unsigned short value, unsigned coefficient)
    {
        return value == 0xfe00u && coefficient < 64u;
    }

    bool decode_block(
        short* block,
        bool chroma,
        unsigned& halfword,
        unsigned available)
    {
        static constexpr unsigned char zagzig[64] = {
            0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
            12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14,
            21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
            30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60,
            61, 54, 47, 55, 62, 63
        };
        for (unsigned index = 0u; index < 64u; ++index) block[index] = 0;
        unsigned short dc = 0u;
        do {
            if (halfword >= available) return false;
            dc = input_halfword(halfword++);
        } while (dc == 0xfe00u);

        unsigned coefficient = 0u;
        const unsigned q_scale = dc >> 10u;
        int value = sign_extend10(dc) *
            (q_scale ? quant_byte(chroma, 0u) : 2);
        block[0u] = static_cast<short>(
            saturate(value, -0x400, 0x3ff));
        for (;;) {
            if (halfword >= available) return false;
            const unsigned short entry = input_halfword(halfword++);
            if (is_zigzag_padding(entry, coefficient)) return true;
            coefficient += (entry >> 10u) + 1u;
            if (coefficient >= 64u) return coefficient == 64u;
            value = (sign_extend10(entry) *
                     quant_byte(chroma, coefficient) *
                     static_cast<int>(q_scale) + 4) / 8;
            const unsigned destination =
                q_scale ? zagzig[coefficient] : coefficient;
            if (!q_scale) value = sign_extend10(entry) * 2;
            block[destination] = static_cast<short>(
                saturate(value, -0x400, 0x3ff));
        }
    }

    void idct(short* block) const
    {
        long long temporary[64]{};
        for (unsigned x = 0u; x < 8u; ++x) {
            for (unsigned y = 0u; y < 8u; ++y) {
                long long sum = 0;
                for (unsigned z = 0u; z < 8u; ++z) {
                    sum += static_cast<long long>(
                        block[z * 8u + x]) * scale_halfword(y * 8u + z);
                }
                temporary[x + y * 8u] = sum;
            }
        }
        for (unsigned x = 0u; x < 8u; ++x) {
            for (unsigned y = 0u; y < 8u; ++y) {
                long long sum = 0;
                for (unsigned z = 0u; z < 8u; ++z) {
                    sum += temporary[z + y * 8u] *
                        scale_halfword(x * 8u + z);
                }
                const int pixel = arithmetic_shift(
                    sum, 32u) + ((sum >> 31u) & 1);
                block[x + y * 8u] = static_cast<short>(
                    saturate(pixel & 0x1ffu, 0, 0x1ff));
            }
        }
    }

    int scale_halfword(unsigned index) const
    {
        const unsigned packed = scale[index >> 1u];
        const unsigned short value = static_cast<unsigned short>(
            packed >> ((index & 1u) * 16u));
        return static_cast<short>(value);
    }

    bool append_word(unsigned value)
    {
        if (output_word_count >= output_word_capacity) return false;
        output_words[output_word_count++] = value;
        return true;
    }

    unsigned decoded_byte(const short* block, unsigned index) const
    {
        int value = static_cast<unsigned>(
            static_cast<unsigned short>(block[index])) & 0x1ffu;
        value = (value ^ 0x100) - 0x100;
        value = saturate(value, -128, 127);
        return static_cast<unsigned>(
            static_cast<unsigned char>(value ^ (output_signed ? 0 : 0x80)));
    }

    bool pack_mono(const short* block)
    {
        unsigned pixels[64]{};
        for (unsigned index = 0u; index < 64u; ++index)
            pixels[index] = decoded_byte(block, index);
        if (output_depth == 0u) {
            for (unsigned index = 0u; index < 64u; index += 8u) {
                unsigned value = 0u;
                for (unsigned pixel = 0u; pixel < 8u; ++pixel)
                    value |= (pixels[index + pixel] >> 4u) <<
                        (pixel * 4u);
                if (!append_word(value)) return false;
            }
        } else {
            for (unsigned index = 0u; index < 64u; index += 4u) {
                unsigned value = pixels[index] |
                    (pixels[index + 1u] << 8u) |
                    (pixels[index + 2u] << 16u) |
                    (pixels[index + 3u] << 24u);
                if (!append_word(value)) return false;
            }
        }
        return true;
    }

    bool pack_color(unsigned char* pixels)
    {
        if (output_depth == 2u) {
            unsigned packed = 0u;
            unsigned byte = 0u;
            for (unsigned index = 0u; index < 256u; ++index) {
                for (unsigned component = 0u; component < 3u; ++component) {
                    packed |= static_cast<unsigned>(
                        pixels[index * 3u + component]) << (byte * 8u);
                    if (++byte == 4u) {
                        if (!append_word(packed)) return false;
                        packed = 0u;
                        byte = 0u;
                    }
                }
            }
            return byte == 0u;
        }
        for (unsigned index = 0u; index < 256u; index += 2u) {
            const unsigned first = rgb555(
                pixels[index * 3u],
                pixels[index * 3u + 1u],
                pixels[index * 3u + 2u]);
            const unsigned second = rgb555(
                pixels[(index + 1u) * 3u],
                pixels[(index + 1u) * 3u + 1u],
                pixels[(index + 1u) * 3u + 2u]);
            if (!append_word(first | (second << 16u))) return false;
        }
        return true;
    }

    unsigned rgb555(unsigned red, unsigned green, unsigned blue) const
    {
        const auto five_bits = [](unsigned value) {
            const unsigned shifted = (value + 4u) >> 3u; return shifted > 31u ? 31u : shifted;
        };
        return five_bits(red) |
            (five_bits(green) << 5u) |
            (five_bits(blue) << 10u) |
            (output_bit15 ? 0x8000u : 0u);
    }

    bool color_macroblock(
        short blocks[6][64],
        unsigned char* pixels)
    {
        for (unsigned y = 0u; y < 16u; ++y) {
            for (unsigned x = 0u; x < 16u; ++x) {
                const unsigned luminance_block =
                    2u + (x >= 8u) + (y >= 8u ? 2u : 0u);
                const unsigned luminance_index =
                    (x & 7u) + (y & 7u) * 8u;
                const int luminance =
                    decoded_luminance(blocks[luminance_block][luminance_index]);
                const int chroma_index =
                    (x >> 1u) + (y >> 1u) * 8u;
                int red = decoded_luminance(
                    blocks[0u][chroma_index]);
                int blue = decoded_luminance(
                    blocks[1u][chroma_index]);
                const int red_contribution =
                    arithmetic_shift(
                        static_cast<long long>(359) * red + 128,
                        8u);
                const int blue_contribution =
                    arithmetic_shift(
                        static_cast<long long>(454) * blue + 128,
                        8u);
                const int green_contribution =
                    arithmetic_shift(
                        ((static_cast<long long>(-88) * blue) &
                         ~0x1f) +
                        ((static_cast<long long>(-183) * red) &
                         ~0x07) + 128,
                        8u);
                red = saturate(
                    luminance + red_contribution,
                    -128, 127);
                blue = saturate(
                    luminance + blue_contribution,
                    -128, 127);
                const int green = saturate(
                    luminance + green_contribution, -128, 127);
                const unsigned pixel = (x + y * 16u) * 3u;
                pixels[pixel] = static_cast<unsigned char>(
                    red ^ (output_signed ? 0 : 0x80));
                pixels[pixel + 1u] = static_cast<unsigned char>(
                    green ^ (output_signed ? 0 : 0x80));
                pixels[pixel + 2u] = static_cast<unsigned char>(
                    blue ^ (output_signed ? 0 : 0x80));
            }
        }
        return pack_color(pixels);
    }

    static int decoded_luminance(short value)
    {
        const int wrapped = static_cast<unsigned>(
            static_cast<unsigned short>(value)) & 0x1ffu;
        return (wrapped ^ 0x100) - 0x100;
    }

    bool decode_stream()
    {
        const unsigned available = decode_word_count * 2u;
        unsigned halfword = 0u;
        output_word_count = 0u;
        output_cursor = 0u;

        bool any_nonzero = false;
        for (unsigned index = 0u; index < decode_word_count; ++index)
            any_nonzero |= decode_words[index] != 0u;
        if (!any_nonzero) {
            const unsigned words = decode_parameter_words == 0u
                ? 32u
                : output_depth <= 1u
                    ? (output_depth == 0u ? 8u : 16u)
                    : (output_depth == 2u ? 192u : 128u);
            for (unsigned index = 0u; index < words; ++index)
                if (!append_word(0u)) return false;
            decode_ready = true;
            return true;
        }

        while (halfword < available) {
            if (input_halfword(halfword) == 0xfe00u) {
                ++halfword;
                continue;
            }
            if (output_depth <= 1u) {
                short block[64]{};
                if (!decode_block(block, false, halfword, available))
                    return false;
                idct(block);
                if (!pack_mono(block)) return false;
            } else {
                short blocks[6][64]{};
                for (unsigned index = 0u; index < 6u; ++index) {
                    if (!decode_block(
                            blocks[index], index < 2u,
                            halfword, available)) {
                        return false;
                    }
                    idct(blocks[index]);
                }
                unsigned char pixels[256u * 3u]{};
                if (!color_macroblock(blocks, pixels)) return false;
            }
        }
        if (!output_word_count) return false;
        decode_ready = true;
        return true;
    }
};

}
#endif
