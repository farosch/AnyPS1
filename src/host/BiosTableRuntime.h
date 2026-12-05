#ifndef ANYPS1_BIOS_TABLE_RUNTIME_H
#define ANYPS1_BIOS_TABLE_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct BiosTableRuntime {
    static constexpr uint32_t bios_table_base = 0x8000F000u;
    static constexpr uint32_t table_word_count = 0x100u;
    static constexpr uint32_t a0_table_address = bios_table_base;
    static constexpr uint32_t b0_table_address = bios_table_base + 0x400u;
    static constexpr uint32_t c0_table_address = bios_table_base + 0x800u;
    static constexpr uint32_t bios_stub_address = 0x10000000u;
    static constexpr uint32_t bios_stub_size = 0x10000u;
    static constexpr uint32_t bios_stub_vector_offset = 0x1000u;

    bool initialized[3]{};

    static bool vector_index(uint32_t vector, size_t& index)
    {
        index = vector == 0xA0u ? 0u
            : vector == 0xB0u ? 1u
            : vector == 0xC0u ? 2u
            : 3u;
        return index < 3u;
    }

    static uint32_t table_address(uint32_t vector)
    {
        return vector == 0xA0u ? a0_table_address
            : vector == 0xB0u ? b0_table_address
            : c0_table_address;
    }

    static uint32_t table_entry(
        uint32_t vector,
        uint32_t function)
    {
        return (vector << 24u) |
            bios_stub_vector_offset |
            (function * 4u);
    }

    static bool stub_offset(
        uint32_t address,
        size_t access_size,
        uint32_t& offset)
    {
        const uint32_t normalized = address & 0x1FFFFFFFu;
        if (normalized < bios_stub_address ||
            access_size == 0u ||
            access_size > bios_stub_size ||
            normalized > bios_stub_address + bios_stub_size - access_size) {
            return false;
        }
        offset = normalized - bios_stub_address;
        return true;
    }

    uint32_t initialize(
        uint32_t vector,
        uint32_t* ram,
        size_t ram_word_count)
    {
        size_t index = 0u;
        if (ram == nullptr || !vector_index(vector, index)) return 0u;
        const uint32_t address = table_address(vector);
        const uint32_t physical = address & 0x1FFFFFFFu;
        const uint32_t base_word = physical >> 2u;
        if (table_word_count > ram_word_count ||
            base_word > ram_word_count - table_word_count) {
            return 0u;
        }
        if (!initialized[index]) {
            for (uint32_t function = 0u;
                 function < table_word_count;
                 ++function) {
                ram[base_word + function] =
                    table_entry(vector, function);
            }
            initialized[index] = true;
        }
        return address;
    }

    bool initialize_system(
        uint32_t* ram,
        size_t ram_word_count)
    {
        for (bool& state : initialized) state = false;
        const uint32_t a0 = initialize(0xA0u, ram, ram_word_count);
        const uint32_t b0 = initialize(0xB0u, ram, ram_word_count);
        const uint32_t c0 = initialize(0xC0u, ram, ram_word_count);
        return a0 == a0_table_address &&
            b0 == b0_table_address &&
            c0 == c0_table_address;
    }
};

}

#endif
