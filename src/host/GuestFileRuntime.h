#ifndef ANYPS1_GUEST_FILE_RUNTIME_H
#define ANYPS1_GUEST_FILE_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

#include "host/GuestMemoryRuntime.h"

namespace anyps1 {

struct GuestFileRuntime {
    static bool is_standard_output(uint32_t handle)
    {
        return handle == 1u || handle == 2u;
    }

    static bool normalize_buffer(
        uint32_t address,
        size_t size,
        size_t ram_size,
        uint32_t& physical)
    {
        return GuestMemoryRuntime::normalize_span(
            address, size, ram_size, physical);
    }

    static bool normalize_path(
        const uint8_t* memory,
        uint32_t address,
        size_t memory_size,
        char* output,
        size_t output_size,
        char separator)
    {
        if (memory == nullptr || output == nullptr || output_size < 2u) {
            return false;
        }
        uint32_t physical = 0u;
        if (!GuestMemoryRuntime::normalize_address(
                address, memory_size, physical)) {
            return false;
        }
        size_t length = 0u;
        while (physical + length < memory_size &&
               length + 1u < output_size &&
               memory[physical + length] != 0u) {
            output[length] =
                static_cast<char>(memory[physical + length]);
            ++length;
        }
        if (length == 0u || length + 1u >= output_size ||
            physical + length >= memory_size) {
            return false;
        }
        output[length] = '\0';
        auto lower = [](char value) {
            return value >= 'A' && value <= 'Z'
                ? static_cast<char>(value + ('a' - 'A'))
                : value;
        };
        const bool sim = length >= 4u &&
            lower(output[0]) == 's' &&
            lower(output[1]) == 'i' &&
            lower(output[2]) == 'm' &&
            output[3] == ':';
        const bool cdrom = length >= 6u &&
            lower(output[0]) == 'c' &&
            lower(output[1]) == 'd' &&
            lower(output[2]) == 'r' &&
            lower(output[3]) == 'o' &&
            lower(output[4]) == 'm' &&
            output[5] == ':';
        if (!sim && !cdrom) return false;
        size_t input = sim ? 4u : 6u;
        while (input < length &&
               (output[input] == '\\' || output[input] == '/')) {
            ++input;
        }
        if (input + 1u < length && output[input + 1u] == ':') {
            input += 2u;
        }
        while (input < length &&
               (output[input] == '\\' || output[input] == '/')) {
            ++input;
        }
        size_t written = 0u;
        for (; input < length && output[input] != ';'; ++input) {
            const char value = output[input];
            output[written++] = value == '/' || value == '\\' || value == ':'
                ? separator
                : value;
        }
        output[written] = '\0';
        return written != 0u;
    }
};

}

#endif
