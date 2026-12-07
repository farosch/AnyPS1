#ifndef ANYPS1_GUEST_FILE_RUNTIME_H
#define ANYPS1_GUEST_FILE_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

#include "host/GuestMemoryRuntime.h"

namespace anyps1 {

struct GuestFileRuntime {
    struct ResolutionCandidate {
        const char* path = nullptr;
        size_t length = 0u;
    };

    struct ExecutableHeader {
        uint32_t entry = 0u;
        uint32_t gp = 0u;
        uint32_t load_address = 0u;
        uint32_t file_size = 0u;
        uint32_t stack_pointer = 0u;
    };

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
        output[0] = '\0';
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
        if (written == 0u) return false;
        size_t component = 0u;
        for (size_t index = 0u; index <= written; ++index) {
            if (index != written && output[index] != separator) continue;
            const size_t component_length = index - component;
            if ((component_length == 1u &&
                 output[component] == '.') ||
                (component_length == 2u &&
                 output[component] == '.' &&
                 output[component + 1u] == '.')) {
                output[0] = '\0';
                return false;
            }
            component = index + 1u;
        }
        return true;
    }

    static size_t resolution_candidates(
        const char* path,
        ResolutionCandidate* candidates,
        size_t capacity)
    {
        if (path == nullptr || candidates == nullptr || capacity == 0u) {
            return 0u;
        }
        const char* bin_relative = nullptr;
        const char* basename = path;
        const char* component = path;
        for (const char* cursor = path;; ++cursor) {
            const bool end = *cursor == '\0';
            if (!end && *cursor != '\\' && *cursor != '/') continue;
            const size_t length =
                static_cast<size_t>(cursor - component);
            if (!end && length == 3u &&
                (component[0] == 'b' || component[0] == 'B') &&
                (component[1] == 'i' || component[1] == 'I') &&
                (component[2] == 'n' || component[2] == 'N')) {
                bin_relative = cursor + 1u;
            }
            if (!end) basename = cursor + 1u;
            else break;
            component = cursor + 1u;
        }
        size_t count = 0u;
        const auto append = [&](
            const char* candidate,
            size_t length) {
            for (size_t index = 0u; index < count; ++index) {
                if (candidates[index].length == length) {
                    size_t matched = 0u;
                    while (matched < length &&
                           candidates[index].path[matched] ==
                               candidate[matched]) {
                        ++matched;
                    }
                    if (matched == length) return;
                }
            }
            if (count < capacity) {
                candidates[count++] = {candidate, length};
            }
        };
        const size_t path_length = string_length(path);
        if (path[0] != '\0') append(path, path_length);
        if (bin_relative != nullptr && bin_relative[0] != '\0') {
            append(bin_relative,
                   static_cast<size_t>(
                       path + path_length - bin_relative));
        }
        if (basename[0] != '\0') {
            append(basename, string_length(basename));
        }
        return count;
    }

    static uint32_t read_little_endian_u32(
        const uint8_t* data,
        size_t offset)
    {
        return static_cast<uint32_t>(data[offset]) |
            (static_cast<uint32_t>(data[offset + 1u]) << 8u) |
            (static_cast<uint32_t>(data[offset + 2u]) << 16u) |
            (static_cast<uint32_t>(data[offset + 3u]) << 24u);
    }

    static bool parse_executable_header(
        const uint8_t* data,
        size_t data_size,
        size_t ram_size,
        ExecutableHeader& header)
    {
        if (data == nullptr || data_size < 2048u) return false;
        static const uint8_t magic[] = {
            'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'
        };
        for (size_t index = 0u; index < sizeof(magic); ++index) {
            if (data[index] != magic[index]) return false;
        }
        const uint32_t entry = read_little_endian_u32(data, 0x10u);
        const uint32_t gp = read_little_endian_u32(data, 0x14u);
        const uint32_t load =
            read_little_endian_u32(data, 0x18u) & 0x1fffffffu;
        const uint32_t file_size =
            read_little_endian_u32(data, 0x1cu);
        const uint32_t stack =
            read_little_endian_u32(data, 0x30u) +
            read_little_endian_u32(data, 0x34u);
        if (file_size == 0u || (file_size & 3u) != 0u ||
            load >= ram_size ||
            static_cast<size_t>(file_size) > ram_size - load ||
            entry < (load | 0x80000000u) ||
            entry >= (load | 0x80000000u) + file_size ||
            (entry & 3u) != 0u) {
            return false;
        }
        header.entry = entry;
        header.gp = gp;
        header.load_address = load;
        header.file_size = file_size;
        header.stack_pointer = stack;
        return true;
    }

    static uint32_t normalize_result(int64_t result)
    {
        return result < 0
            ? 0xffffffffu
            : static_cast<uint32_t>(result);
    }

private:
    static size_t string_length(const char* value)
    {
        size_t length = 0u;
        while (value[length]) ++length;
        return length;
    }
};

}

#endif
