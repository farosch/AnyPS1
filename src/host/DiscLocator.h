#pragma once

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct DiscLocatorExtent {
    uint32_t start_lba = 0u;
    uint32_t sector_count = 0u;
    uint64_t source_offset = 0u;
    uint32_t payload_offset = 0u;
    uint32_t payload_size = 0u;
    uint64_t overhead_offset = 0u;
    uint32_t overhead_stride = 0u;
    bool file_backed = false;
    bool audio = false;
    char source[1024]{};
    char overhead[1024]{};
};

namespace disc_locator_detail {

inline bool match(
    const char* text, size_t size, size_t start, const char* value)
{
    size_t index = 0u;
    while (value[index]) {
        if (start + index >= size || text[start + index] != value[index]) {
            return false;
        }
        ++index;
    }
    return true;
}

inline int json_hex(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

inline bool valid_json(const char* text, size_t size)
{
    char stack[64];
    size_t depth = 0u;
    bool in_string = false;
    bool escaped = false;
    for (size_t index = 0u; index < size; ++index) {
        const unsigned char value =
            static_cast<unsigned char>(text[index]);
        if (in_string) {
            if (escaped) {
                if (text[index] == 'u') {
                    if (index + 4u >= size) return false;
                    for (size_t digit = 1u; digit <= 4u; ++digit) {
                        if (json_hex(text[index + digit]) < 0) return false;
                    }
                    index += 4u;
                } else if (text[index] != '"' &&
                           text[index] != '\\' &&
                           text[index] != '/' &&
                           text[index] != 'b' &&
                           text[index] != 'f' &&
                           text[index] != 'n' &&
                           text[index] != 'r' &&
                           text[index] != 't') {
                    return false;
                }
                escaped = false;
            } else if (value == '\\') {
                escaped = true;
            } else if (value == '"') {
                in_string = false;
            } else if (value < 0x20u) {
                return false;
            }
            continue;
        }
        if (value == '"') {
            in_string = true;
        } else if (value == '{' || value == '[') {
            if (depth >= sizeof(stack)) return false;
            stack[depth++] = static_cast<char>(value);
        } else if (value == '}' || value == ']') {
            if (depth == 0u ||
                stack[--depth] != (value == '}' ? '{' : '[')) {
                return false;
            }
        }
    }
    return !in_string && !escaped && depth == 0u;
}

inline size_t key_at_depth(
    const char* text,
    size_t start,
    size_t end,
    const char* key)
{
    size_t token = start;
    while (token < end &&
           (text[token] == ' ' || text[token] == '\t' ||
            text[token] == '\r' || text[token] == '\n')) {
        ++token;
    }
    const bool direct_object = token < end && text[token] == '{';
    size_t object_depth = 0u;
    bool in_string = false;
    bool escaped = false;
    for (size_t position = start; position < end; ++position) {
        const char value = text[position];
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (value == '\\') {
                escaped = true;
            } else if (value == '"') {
                in_string = false;
            }
            continue;
        }
        if (value == '"') {
            if (object_depth == 1u &&
                direct_object &&
                match(text, end, position, key)) {
                return position;
            }
            if (object_depth == 0u &&
                !direct_object &&
                match(text, end, position, key)) {
                return position;
            }
            in_string = true;
            continue;
        }
        if (value == '{') ++object_depth;
        if (value == '}' && object_depth != 0u) --object_depth;
    }
    return end;
}

inline bool find_u64(
    const char* text,
    size_t size,
    const char* key,
    size_t start,
    size_t end,
    uint64_t& output)
{
    const size_t key_position =
        key_at_depth(text, start, end < size ? end : size, key);
    if (key_position == end) return false;
    size_t position = key_position;
    while (key[position - key_position]) ++position;
    while (position < end &&
           (text[position] == ' ' || text[position] == '\t' ||
            text[position] == '\r' || text[position] == '\n')) {
        ++position;
    }
    if (position >= end || text[position++] != ':') return false;
    while (position < end &&
           (text[position] == ' ' || text[position] == '\t' ||
            text[position] == '\r' || text[position] == '\n')) {
        ++position;
    }
    uint64_t parsed = 0u;
    bool digits = false;
    while (position < end && text[position] >= '0' &&
           text[position] <= '9') {
        const uint64_t digit =
            static_cast<uint64_t>(text[position] - '0');
        if (parsed > (UINT64_MAX - digit) / 10u) return false;
        parsed = parsed * 10u + digit;
        ++position;
        digits = true;
    }
    if (!digits) return false;
    output = parsed;
    return true;
}

inline bool find_string(
    const char* text,
    size_t size,
    const char* key,
    size_t start,
    size_t end,
    char* output,
    size_t capacity)
{
    const size_t key_position =
        key_at_depth(text, start, end < size ? end : size, key);
    if (key_position == end) return false;
    size_t position = key_position;
    while (key[position - key_position]) ++position;
    while (position < end &&
           (text[position] == ' ' || text[position] == '\t' ||
            text[position] == '\r' || text[position] == '\n')) {
        ++position;
    }
    if (position >= end || text[position++] != ':' ) return false;
    while (position < end &&
           (text[position] == ' ' || text[position] == '\t' ||
            text[position] == '\r' || text[position] == '\n')) {
        ++position;
    }
    if (position >= end || text[position++] != '"') return false;
    size_t length = 0u;
    while (position < end) {
        const char value = text[position++];
        if (value == '"') {
            output[length] = 0;
            return true;
        }
        if (value == '\\') {
            if (position >= end || length + 1u >= capacity) return false;
            const char escape = text[position++];
            if (escape == '"' || escape == '\\' || escape == '/') {
                output[length++] = escape;
            } else if (escape == 'b') {
                output[length++] = '\b';
            } else if (escape == 'f') {
                output[length++] = '\f';
            } else if (escape == 'n') {
                output[length++] = '\n';
            } else if (escape == 'r') {
                output[length++] = '\r';
            } else if (escape == 't') {
                output[length++] = '\t';
            } else if (escape == 'u') {
                if (position + 4u > end) return false;
                uint32_t codepoint = 0u;
                for (size_t digit = 0u; digit < 4u; ++digit) {
                    const int hex = json_hex(text[position++]);
                    if (hex < 0) return false;
                    codepoint = (codepoint << 4u) |
                        static_cast<uint32_t>(hex);
                }
                if (codepoint >= 0xD800u && codepoint <= 0xDFFFu) {
                    return false;
                }
                if (codepoint <= 0x7Fu) {
                    if (length + 1u >= capacity) return false;
                    output[length++] = static_cast<char>(codepoint);
                } else if (codepoint <= 0x7FFu) {
                    if (length + 2u >= capacity) return false;
                    output[length++] =
                        static_cast<char>(0xC0u | (codepoint >> 6u));
                    output[length++] =
                        static_cast<char>(0x80u | (codepoint & 0x3Fu));
                } else {
                    if (length + 3u >= capacity) return false;
                    output[length++] =
                        static_cast<char>(0xE0u | (codepoint >> 12u));
                    output[length++] =
                        static_cast<char>(
                            0x80u | ((codepoint >> 6u) & 0x3Fu));
                    output[length++] =
                        static_cast<char>(0x80u | (codepoint & 0x3Fu));
                }
            } else {
                return false;
            }
            continue;
        }
        if (length + 1u >= capacity) return false;
        output[length++] = value;
    }
    return false;
}

inline void set_error(
    char* output, size_t capacity, const char* message)
{
    if (output == nullptr || capacity == 0u) return;
    size_t index = 0u;
    while (message[index] && index + 1u < capacity) {
        output[index] = message[index];
        ++index;
    }
    output[index] = 0;
}

}

template<typename EmitExtent>
bool parse_disc_locator(
    const char* text,
    size_t size,
    EmitExtent emit_extent,
    uint64_t& sector_count,
    char* error,
    size_t error_capacity)
{
    if (!disc_locator_detail::valid_json(text, size)) {
        disc_locator_detail::set_error(
            error, error_capacity, "disc locator JSON is malformed");
        return false;
    }
    uint64_t version = 0u;
    if (!disc_locator_detail::find_u64(
            text, size, "\"version\"", 0u, size, version) ||
        version != 2u) {
        disc_locator_detail::set_error(
            error, error_capacity,
            "unsupported extracted disc package version");
        return false;
    }
    if (!disc_locator_detail::find_u64(
            text, size, "\"sectorCount\"", 0u, size, sector_count) ||
        sector_count == 0u || sector_count > UINT32_MAX) {
        disc_locator_detail::set_error(
            error, error_capacity,
            "disc locator has invalid sectorCount");
        return false;
    }
    const char* extents_key = "\"extents\"";
    const size_t key_position =
        disc_locator_detail::key_at_depth(
            text, 0u, size, extents_key);
    if (key_position == size) {
        disc_locator_detail::set_error(
            error, error_capacity, "disc package has no extents");
        return false;
    }
    size_t position = key_position;
    while (extents_key[position - key_position]) ++position;
    while (position < size && text[position] != '[') ++position;
    if (position >= size) {
        disc_locator_detail::set_error(
            error, error_capacity, "disc package has no extents");
        return false;
    }
    ++position;
    size_t extents_end = position;
    size_t array_depth = 1u;
    bool in_string = false;
    bool escaped = false;
    for (; extents_end < size; ++extents_end) {
        const char value = text[extents_end];
        if (in_string) {
            if (escaped) escaped = false;
            else if (value == '\\') escaped = true;
            else if (value == '"') in_string = false;
            continue;
        }
        if (value == '"') {
            in_string = true;
        } else if (value == '[') {
            ++array_depth;
        } else if (value == ']' && --array_depth == 0u) {
            break;
        }
    }
    if (extents_end == size) {
        disc_locator_detail::set_error(
            error, error_capacity,
            "disc package extents array is unterminated");
        return false;
    }
    uint64_t expected = 0u;
    while (position < extents_end) {
        while (position < extents_end && text[position] != '{') ++position;
        if (position >= extents_end) break;
        const size_t start = position++;
        size_t depth = 1u;
        while (position < extents_end && depth) {
            if (text[position] == '{') ++depth;
            if (text[position] == '}') --depth;
            ++position;
        }
        if (depth != 0u) {
            disc_locator_detail::set_error(
                error, error_capacity,
                "disc locator extent is malformed");
            return false;
        }
        DiscLocatorExtent extent{};
        uint64_t start_lba = 0u;
        uint64_t extent_sectors = 0u;
        uint64_t payload_offset = 0u;
        uint64_t payload_size = 0u;
        uint64_t source_offset = 0u;
        uint64_t overhead_offset = 0u;
        uint64_t overhead_stride = 0u;
        char kind[16]{};
        if (!disc_locator_detail::find_u64(
                text, size, "\"startLba\"", start, position, start_lba) ||
            !disc_locator_detail::find_u64(
                text, size, "\"sectorCount\"",
                start, position, extent_sectors) ||
            !disc_locator_detail::find_u64(
                text, size, "\"sourceOffset\"",
                start, position, source_offset) ||
            !disc_locator_detail::find_u64(
                text, size, "\"payloadSize\"",
                start, position, payload_size) ||
            !disc_locator_detail::find_string(
                text, size, "\"kind\"", start, position,
                kind, sizeof(kind)) ||
            !disc_locator_detail::find_string(
                text, size, "\"source\"", start, position,
                extent.source, sizeof(extent.source))) {
            disc_locator_detail::set_error(
                error, error_capacity,
                "disc locator extent is missing a required field");
            return false;
        }
        (void)disc_locator_detail::find_u64(
            text, size, "\"payloadOffset\"",
            start, position, payload_offset);
        (void)disc_locator_detail::find_u64(
            text, size, "\"overheadOffset\"",
            start, position, overhead_offset);
        (void)disc_locator_detail::find_u64(
            text, size, "\"overheadStride\"",
            start, position, overhead_stride);
        (void)disc_locator_detail::find_string(
            text, size, "\"overheadSource\"",
            start, position, extent.overhead,
            sizeof(extent.overhead));
        extent.file_backed = kind[0] == 'f';
        extent.audio = kind[0] == 'a';
        if (start_lba != expected || extent_sectors == 0u ||
            start_lba > sector_count ||
            extent_sectors > sector_count - start_lba ||
            payload_size == 0u || payload_size > 2352u ||
            payload_offset > UINT32_MAX ||
            overhead_stride > UINT32_MAX ||
            (extent.file_backed &&
             (extent.overhead[0] == 0 ||
              overhead_stride == 0u ||
             payload_offset > 2352u ||
             payload_size > 2352u - payload_offset ||
             overhead_stride != 2352u - payload_size)) ||
            (!extent.file_backed && payload_size != 2352u)) {
            disc_locator_detail::set_error(
                error, error_capacity,
                "disc locator extent has invalid range or geometry");
            return false;
        }
        extent.start_lba = static_cast<uint32_t>(start_lba);
        extent.sector_count =
            static_cast<uint32_t>(extent_sectors);
        extent.source_offset = source_offset;
        extent.payload_offset =
            static_cast<uint32_t>(payload_offset);
        extent.payload_size =
            static_cast<uint32_t>(payload_size);
        extent.overhead_offset = overhead_offset;
        extent.overhead_stride =
            static_cast<uint32_t>(overhead_stride);
        if (!emit_extent(extent)) {
            disc_locator_detail::set_error(
                error, error_capacity,
                "disc locator extent source is missing or outside the package");
            return false;
        }
        expected += extent_sectors;
    }
    if (expected != sector_count) {
        disc_locator_detail::set_error(
            error, error_capacity,
            "disc locator does not cover every sector");
        return false;
    }
    disc_locator_detail::set_error(error, error_capacity, "");
    return true;
}

inline uint32_t disc_sector_view_offset(
    const uint8_t raw[2352], size_t size)
{
    if (size == 2352u) return 0u;
    if (size == 2340u) return 12u;
    return raw[15] == 1u ? 16u : 24u;
}

inline void copy_disc_sector_view(
    const uint8_t raw[2352],
    uint8_t* destination,
    size_t size)
{
    if (size == 2352u) {
        for (size_t byte = 0u; byte < 2352u; ++byte) {
            destination[byte] = raw[byte];
        }
        return;
    }
    if (size == 2340u && raw[15] == 1u) {
        for (size_t byte = 0u; byte < 4u; ++byte) {
            destination[byte] = raw[12u + byte];
        }
        for (size_t byte = 4u; byte < 8u; ++byte) {
            destination[byte] = 0u;
        }
        for (size_t byte = 8u; byte < 2340u; ++byte) {
            destination[byte] = raw[8u + byte];
        }
        return;
    }
    const uint32_t offset =
        size == 2340u ? 12u : disc_sector_view_offset(raw, size);
    for (size_t byte = 0u; byte < size; ++byte) {
        destination[byte] = raw[offset + byte];
    }
}

}
