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

inline bool find_u64(
    const char* text,
    size_t size,
    const char* key,
    size_t start,
    size_t end,
    uint64_t& output)
{
    size_t key_length = 0u;
    while (key[key_length]) ++key_length;
    for (size_t position = start;
         position + key_length <= end && position + key_length <= size;
         ++position) {
        if (!match(text, size, position, key)) continue;
        position += key_length;
        while (position < end && position < size &&
               (text[position] == ' ' || text[position] == '\t' ||
                text[position] == '\r' || text[position] == '\n')) {
            ++position;
        }
        if (position >= end || text[position++] != ':') continue;
        while (position < end &&
               (text[position] == ' ' || text[position] == '\t')) {
            ++position;
        }
        uint64_t parsed = 0u;
        bool digits = false;
        while (position < end && text[position] >= '0' &&
               text[position] <= '9') {
            parsed = parsed * 10u +
                static_cast<uint64_t>(text[position] - '0');
            ++position;
            digits = true;
        }
        if (digits) {
            output = parsed;
            return true;
        }
    }
    return false;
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
    size_t key_length = 0u;
    while (key[key_length]) ++key_length;
    for (size_t position = start;
         position + key_length <= end && position + key_length <= size;
         ++position) {
        if (!match(text, size, position, key)) continue;
        position += key_length;
        while (position < end &&
               (text[position] == ' ' || text[position] == '\t' ||
                text[position] == '\r' || text[position] == '\n' ||
                text[position] == ':')) {
            ++position;
        }
        if (position >= end || text[position] != '"') continue;
        ++position;
        size_t length = 0u;
        while (position < end && text[position] != '"') {
            if (length + 1u >= capacity) return false;
            output[length++] = text[position++];
        }
        if (position >= end || text[position] != '"') return false;
        output[length] = 0;
        return true;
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
    size_t marker_length = 0u;
    while (extents_key[marker_length]) ++marker_length;
    size_t position = 0u;
    while (position + marker_length <= size &&
           !disc_locator_detail::match(
               text, size, position, extents_key)) {
        ++position;
    }
    if (position + marker_length > size) {
        disc_locator_detail::set_error(
            error, error_capacity, "disc package has no extents");
        return false;
    }
    position += marker_length;
    const size_t extents_end =
        [&]() {
            for (size_t index = position; index < size; ++index) {
                if (text[index] == ']') return index;
            }
            return size;
        }();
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
            start_lba + extent_sectors > sector_count ||
            payload_size == 0u || payload_size > 2352u ||
            payload_offset > UINT32_MAX ||
            overhead_stride > UINT32_MAX ||
            (extent.file_backed &&
             (extent.overhead[0] == 0 ||
              overhead_stride == 0u ||
             payload_offset + payload_size > 2352u ||
             overhead_stride + payload_size != 2352u)) ||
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

}
