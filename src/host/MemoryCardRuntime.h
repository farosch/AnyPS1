#pragma once

#include "host/MemoryCard.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace anyps1 {

class MemoryCardRuntime {
public:
    static constexpr std::size_t card_size = MemoryCardFormat::raw_size;

    MemoryCardRuntime();

    bool open_slot(
        int slot,
        const std::string& file_path,
        std::string& error,
        bool read_only = false);
    bool read_block(
        int slot,
        std::uint32_t block,
        std::uint8_t* data,
        std::size_t size,
        std::string& error);
    bool write_block(
        int slot,
        std::uint32_t block,
        const std::uint8_t* data,
        std::size_t size,
        std::string& error);
    bool flush_slot(int slot, std::string& error);
    bool flush_all(std::string& error);
    std::uint8_t* data(int slot);
    const std::uint8_t* data(int slot) const;
    bool present(int slot) const;
    bool dirty(int slot) const;
    void mark_dirty(int slot);
    void set_writable(int slot, bool writable);
    bool close_slot(int slot, std::string& error);

private:
    std::string slot_paths_[2];
    std::vector<std::uint8_t> slots_[2];
    MemoryCardState states_[2]{};
};

}
