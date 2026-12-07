#include "host/HostStorage.h"
#include "host/MemoryCard.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
namespace anyps1 {
MemoryCardRuntime::MemoryCardRuntime()
{
    for (std::vector<std::uint8_t>& slot : slots_) {
        slot.resize(card_size);
        MemoryCardFormat::initialize(slot.data());
    }
}

bool MemoryCardRuntime::open_slot(
    int slot,
    const std::string& file_path,
    std::string& error,
    bool read_only)
{
    if (slot < 0 || slot >= 2) {
        error = "memory card slot is out of range";
        return false;
    }
    MemoryCardFormat::initialize(slots_[slot].data());
    slot_paths_[slot].clear();
    states_[slot].begin_open();
    if (file_path.empty()) {
        states_[slot].opened(false);
        states_[slot].set_writable(!read_only);
        error.clear();
        return true;
    }
    std::fstream writable_card;
    std::ifstream read_only_card;
    std::istream* card = &writable_card;
    if (read_only) {
        read_only_card.open(file_path, std::ios::binary);
        card = &read_only_card;
    } else {
        writable_card.open(
            file_path, std::ios::in | std::ios::out | std::ios::binary);
    }
    if (!*card) {
        if (std::filesystem::exists(file_path)) {
            error = "memory card file is not readable or writable";
            return false;
        }
        std::ofstream create(file_path, std::ios::binary);
        create.write(
            reinterpret_cast<const char*>(slots_[slot].data()),
            static_cast<std::streamsize>(slots_[slot].size()));
        if (!create) {
            error = "cannot create memory card file";
            return false;
        }
    } else {
        card->seekg(0, std::ios::end);
        const std::streamoff size = card->tellg();
        const MemoryCardOpenAction action =
            MemoryCardFormat::open_action(true, static_cast<std::uint64_t>(size));
        if (action != MemoryCardOpenAction::Load) {
            error = "memory card file must be exactly 131072 bytes";
            return false;
        }
        card->seekg(0);
        card->read(
            reinterpret_cast<char*>(slots_[slot].data()),
            static_cast<std::streamsize>(slots_[slot].size()));
        if (!*card) {
            error = "memory card file read failed";
            return false;
        }
    }
    slot_paths_[slot] = file_path;
    states_[slot].opened(true);
    states_[slot].set_writable(!read_only);
    error.clear();
    return true;
}

bool MemoryCardRuntime::read_block(
    int slot,
    std::uint32_t block,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    if (slot < 0 || slot >= 2 ||
        !states_[slot].present ||
        block >= MemoryCardFormat::block_count ||
        size != MemoryCardFormat::block_size ||
        data == nullptr) {
        error = "memory card read parameters are invalid";
        return false;
    }
    std::copy_n(
        slots_[slot].data() + block * MemoryCardFormat::block_size,
        size,
        data);
    error.clear();
    return true;
}

bool MemoryCardRuntime::write_block(
    int slot,
    std::uint32_t block,
    const std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    if (slot < 0 || slot >= 2 ||
        !states_[slot].present ||
        !states_[slot].writable ||
        block >= MemoryCardFormat::block_count ||
        size != MemoryCardFormat::block_size ||
        data == nullptr) {
        error = "memory card write parameters are invalid";
        return false;
    }
    std::uint8_t* destination =
        slots_[slot].data() + block * MemoryCardFormat::block_size;
    if (!std::equal(destination, destination + size, data)) {
        std::copy_n(data, size, destination);
        (void)states_[slot].mark_dirty();
    }
    error.clear();
    return true;
}

bool MemoryCardRuntime::flush_slot(int slot, std::string& error)
{
    if (slot < 0 || slot >= 2) {
        error = "memory card slot is out of range";
        return false;
    }
    if (states_[slot].save_action() == MemoryCardSaveAction::None) {
        error.clear();
        return true;
    }
    const std::filesystem::path path(slot_paths_[slot]);
    const std::filesystem::path temporary =
        path.string() + ".tmp";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output.write(
        reinterpret_cast<const char*>(slots_[slot].data()),
        static_cast<std::streamsize>(slots_[slot].size()));
    output.close();
    if (!output) {
        std::error_code cleanup_error;
        std::filesystem::remove(temporary, cleanup_error);
        error = "memory card temporary save failed";
        return false;
    }
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, path, filesystem_error);
    if (filesystem_error) {
        std::error_code cleanup_error;
        std::filesystem::remove(temporary, cleanup_error);
        error = "memory card atomic save failed: " +
            filesystem_error.message();
        return false;
    }
    states_[slot].save_completed();
    error.clear();
    return true;
}

bool MemoryCardRuntime::flush_all(std::string& error)
{
    for (int slot = 0; slot < 2; ++slot) {
        if (!flush_slot(slot, error)) return false;
    }
    return true;
}

std::uint8_t* MemoryCardRuntime::data(int slot)
{
    return slot >= 0 && slot < 2 && states_[slot].present
        ? slots_[slot].data() : nullptr;
}

const std::uint8_t* MemoryCardRuntime::data(int slot) const
{
    return slot >= 0 && slot < 2 && states_[slot].present
        ? slots_[slot].data() : nullptr;
}

bool MemoryCardRuntime::present(int slot) const
{
    return slot >= 0 && slot < 2 && states_[slot].present;
}

bool MemoryCardRuntime::dirty(int slot) const
{
    return slot >= 0 && slot < 2 && states_[slot].dirty;
}

void MemoryCardRuntime::mark_dirty(int slot)
{
    if (slot >= 0 && slot < 2) {
        (void)states_[slot].mark_dirty();
    }
}

void MemoryCardRuntime::set_writable(int slot, bool writable)
{
    if (slot >= 0 && slot < 2) {
        states_[slot].set_writable(writable);
    }
}

bool MemoryCardRuntime::close_slot(int slot, std::string& error)
{
    if (slot < 0 || slot >= 2) {
        error = "memory card slot is out of range";
        return false;
    }
    if (!flush_slot(slot, error)) return false;
    slot_paths_[slot].clear();
    states_[slot].close();
    return true;
}

}
