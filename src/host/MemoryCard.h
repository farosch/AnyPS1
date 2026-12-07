#ifndef ANYPS1_HOST_MEMORY_CARD_H
#define ANYPS1_HOST_MEMORY_CARD_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

enum class MemoryCardOpenAction {
    Create,
    Load,
    RejectSize,
};

enum class MemoryCardSaveAction {
    None,
    AtomicReplace,
};

struct MemoryCardFormat {
    static constexpr size_t raw_size = 128u * 1024u;
    static constexpr size_t block_size = 128u;
    static constexpr size_t block_count = raw_size / block_size;

    static uint8_t block_checksum(const uint8_t* data)
    {
        uint8_t checksum = 0u;
        for (size_t byte = 0u; byte < block_size - 1u; ++byte) {
            checksum ^= data[byte];
        }
        return checksum;
    }

    static void initialize(uint8_t* data)
    {
        for (size_t byte = 0u; byte < raw_size; ++byte) {
            data[byte] = 0xffu;
        }
        data[0] = 'M';
        data[1] = 'C';
        for (size_t byte = 2u; byte < 127u; ++byte) {
            data[byte] = 0u;
        }
        data[127u] = block_checksum(data);

        for (size_t frame = 1u; frame < 16u; ++frame) {
            const size_t offset = frame * block_size;
            for (size_t byte = 0u; byte < block_size; ++byte) {
                data[offset + byte] = 0xffu;
            }
            data[offset] = 0xa0u;
            data[offset + 8u] = 0xffu;
            data[offset + 9u] = 0xffu;
            data[offset + 127u] = block_checksum(data + offset);
        }
        for (size_t frame = 16u; frame < 36u; ++frame) {
            const size_t offset = frame * block_size;
            for (size_t byte = 0u; byte < block_size; ++byte) {
                data[offset + byte] = 0u;
            }
            data[offset] = 0xffu;
            data[offset + 1u] = 0xffu;
            data[offset + 2u] = 0xffu;
            data[offset + 3u] = 0xffu;
            data[offset + 8u] = 0xffu;
            data[offset + 9u] = 0xffu;
            data[offset + 127u] = block_checksum(data + offset);
        }
        for (size_t byte = 36u * block_size;
             byte < 56u * block_size;
             ++byte) {
            data[byte] = 0u;
        }
    }

    static constexpr MemoryCardOpenAction open_action(
        bool exists,
        uint64_t size)
    {
        if (!exists) return MemoryCardOpenAction::Create;
        return size == raw_size
            ? MemoryCardOpenAction::Load
            : MemoryCardOpenAction::RejectSize;
    }
};

struct MemoryCardState {
    bool present = false;
    bool dirty = false;
    bool save_enabled = false;
    bool writable = true;

    void begin_open()
    {
        present = false;
        dirty = false;
        save_enabled = false;
        writable = true;
    }

    void opened(bool persistent)
    {
        present = true;
        save_enabled = persistent;
    }

    void set_writable(bool value)
    {
        writable = value && present;
        save_enabled = save_enabled && writable;
    }

    bool mark_dirty()
    {
        if (!present || !writable) return false;
        dirty = true;
        return true;
    }

    constexpr MemoryCardSaveAction save_action() const
    {
        return present && save_enabled && dirty
            ? MemoryCardSaveAction::AtomicReplace
            : MemoryCardSaveAction::None;
    }

    void save_completed()
    {
        dirty = false;
    }

    void close()
    {
        present = false;
        dirty = false;
        save_enabled = false;
        writable = false;
    }
};

}

#endif
