#include "host/HostStorage.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <sstream>
#include <limits>
#include <map>
#include <string>
#include <fcntl.h>
#include <unistd.h>
namespace anyps1 {
struct NativeFileRuntime::Impl {
    std::map<int, int> descriptors;
    int next_handle = 3;
};

NativeFileRuntime::NativeFileRuntime()
    : impl_(std::make_unique<Impl>())
{
}

NativeFileRuntime::~NativeFileRuntime()
{
    for (const auto& entry : impl_->descriptors) {
        ::close(entry.second);
    }

}

int NativeFileRuntime::open(const std::string& path, bool write, bool append,
                            std::string& error)
{
    int flags = write ? (O_WRONLY | O_CREAT) : O_RDONLY;
    if (append) flags |= O_APPEND;
    const int descriptor = ::open(path.c_str(), flags, 0666);
    if (descriptor < 0) {
        error = "native file open failed";
        return -1;
    }
    const int handle = impl_->next_handle++;
    impl_->descriptors.emplace(handle, descriptor);
    error.clear();
    return handle;
}

int NativeFileRuntime::read(int handle, void* data, std::size_t size,
                            std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file read used invalid handle";
        return -1;
    }
    const ssize_t result = ::read(entry->second, data, size);
    if (result < 0) {
        error = "native file read failed";
        return -1;
    }
    error.clear();
    return result;
}

int NativeFileRuntime::write(int handle, const void* data, std::size_t size,
                             std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file write used invalid handle";
        return -1;
    }
    const ssize_t result = ::write(entry->second, data, size);
    if (result < 0) {
        error = "native file write failed";
        return -1;
    }
    error.clear();
    return result;
}

long NativeFileRuntime::seek(int handle, long offset, int origin,
                             std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file seek used invalid handle";
        return -1;
    }
    const off_t result = ::lseek(entry->second, offset, origin);
    if (result < 0) {
        error = "native file seek failed";
        return -1;
    }
    error.clear();
    return static_cast<long>(result);
}

bool NativeFileRuntime::close(int handle, std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file close used invalid handle";
        return false;
    }
    const int result = ::close(entry->second);
    impl_->descriptors.erase(entry);
    if (result != 0) {
        error = "native file close failed";
        return false;
    }
    error.clear();
    return true;
}

bool MemoryCardRuntime::open_slot(
    int slot,
    const std::string& file_path,
    std::string& error)
{
    if (slot < 0 || slot >= 2) {
        error = "memory card slot is out of range";
        return false;
    }
    slot_paths_[slot] = file_path;
    std::fstream card(file_path,
                      std::ios::in | std::ios::out | std::ios::binary);
    if (!card) {
        std::ofstream create(file_path,
                             std::ios::binary | std::ios::trunc);
        if (!create) {
            error = "cannot create memory card file";
            return false;
        }
        create.write(std::string(128 * 1024, '\0').c_str(), 128 * 1024);
        if (!create) {
            error = "cannot initialize memory card file";
            return false;
        }
    }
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
        slot_paths_[slot].empty() ||
        block >= 1024u ||
        size != 128u ||
        data == nullptr) {
        error = "memory card read parameters are invalid";
        return false;
    }
    std::fstream card(slot_paths_[slot],
                      std::ios::in | std::ios::binary);
    if (!card) {
        error = "cannot open memory card file";
        return false;
    }
    card.seekg(static_cast<std::streamoff>(block) * 128u);
    card.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size));
    if (!card) {
        error = "memory card read failed";
        return false;
    }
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
        slot_paths_[slot].empty() ||
        block >= 1024u ||
        size != 128u ||
        data == nullptr) {
        error = "memory card write parameters are invalid";
        return false;
    }
    std::fstream card(slot_paths_[slot],
                      std::ios::in | std::ios::out | std::ios::binary);
    if (!card) {
        error = "cannot open memory card file";
        return false;
    }
    card.seekp(static_cast<std::streamoff>(block) * 128u);
    card.write(reinterpret_cast<const char*>(data),
               static_cast<std::streamsize>(size));
    if (!card) {
        error = "memory card write failed";
        return false;
    }
    error.clear();
    return true;
}

void MemoryCardRuntime::close_slot(int slot)
{
    if (slot >= 0 && slot < 2) {
        slot_paths_[slot].clear();
    }
}

bool DiscImageRuntime::open_disc(
    const std::string& bin_path,
    bool mode2,
    std::string& error)
{
    std::ifstream disc(bin_path, std::ios::binary | std::ios::ate);
    if (!disc) {
        error = "cannot open disc image";
        return false;
    }
    const std::streamoff image_size = disc.tellg();
    if (image_size <= 0) {
        error = "disc image is empty";
        return false;
    }
    disc.seekg(0);
    if (!mode2) {
        std::array<std::uint8_t, 12u> sync{};
        disc.read(reinterpret_cast<char*>(sync.data()),
                  static_cast<std::streamsize>(sync.size()));
        if (disc.gcount() == static_cast<std::streamsize>(sync.size()) &&
            sync[0] == 0u &&
            std::all_of(
                sync.begin() + 1,
                sync.end() - 1,
                [](std::uint8_t byte) { return byte == 0xffu; }) &&
            sync.back() == 0u) {
            mode2 = true;
        } else {
            mode2 = image_size % 2352u == 0u &&
                image_size % 2048u != 0u;
        }
    }
    const std::streamoff sector_size = mode2 ? 2352 : 2048;
    if (image_size % sector_size != 0) {
        error = mode2
            ? "raw disc track length is not a multiple of 2352 bytes"
            : "disc track length is not a multiple of 2048 or 2352 bytes";
        return false;
    }
    bin_path_ = bin_path;
    mode2_ = mode2;
    image_size_ = static_cast<std::uint64_t>(image_size);
    first_track_ = last_track_ = 1u;
    track_starts_.fill(0u);
    const std::filesystem::path manifest_path =
        std::filesystem::path(bin_path).parent_path() / "manifest.json";
    std::ifstream manifest(manifest_path);
    if (manifest) {
        std::ostringstream manifest_text;
        manifest_text << manifest.rdbuf();
        const std::string text = manifest_text.str();
        std::size_t position = 0u;
        while (true) {
            const std::size_t number_key =
                text.find("\"number\"", position);
            if (number_key == std::string::npos) break;
            const std::size_t number_colon =
                text.find(':', number_key);
            const std::size_t number_end =
                number_colon == std::string::npos
                    ? std::string::npos
                    : text.find_first_of(",}", number_colon + 1u);
            if (number_end == std::string::npos) break;
            const std::string number_text =
                text.substr(number_colon + 1u, number_end - number_colon - 1u);
            const std::uint32_t number =
                static_cast<std::uint32_t>(
                    std::strtoul(number_text.c_str(), nullptr, 10));
            const std::size_t lba_key =
                text.find("\"start_lba\"", number_end);
            const std::size_t next_number =
                text.find("\"number\"", number_end);
            if (lba_key == std::string::npos ||
                (next_number != std::string::npos &&
                 next_number < lba_key)) {
                position = number_end;
                continue;
            }
            const std::size_t lba_colon =
                text.find(':', lba_key);
            const std::size_t lba_end =
                lba_colon == std::string::npos
                    ? std::string::npos
                    : text.find_first_of(",}", lba_colon + 1u);
            if (lba_end == std::string::npos) break;
            const std::uint32_t lba =
                static_cast<std::uint32_t>(
                    std::strtoul(
                        text.substr(
                            lba_colon + 1u,
                            lba_end - lba_colon - 1u).c_str(),
                        nullptr,
                        10));
            if (number != 0u &&
                number <= track_starts_.size()) {
                if (last_track_ == 1u) first_track_ = number;
                first_track_ = std::min(first_track_, number);
                last_track_ = std::max(last_track_, number);
                track_starts_[number - 1u] = lba;
            }
            position = lba_end;
        }
    }
    error.clear();
    return true;
}

bool DiscImageRuntime::read_sector(
    std::uint32_t lba,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    if (bin_path_.empty() || data == nullptr || size == 0) {
        error = "disc image read parameters are invalid";
        return false;
    }
    const std::size_t sector_size =
        mode2_ ? 2352u : 2048u;
    const bool expand_user_sector =
        !mode2_ && size == 2340u;
    const std::size_t read_size =
        expand_user_sector ? 2048u : size;
    const std::streamoff payload_offset =
        mode2_
            ? (size == sector_size ? 0u :
               size == 2340u ? 12u : 24u)
            : 0u;
    if ((!mode2_ && size > 2048u && !expand_user_sector) ||
        (mode2_ && payload_offset + read_size > sector_size)) {
        error = "disc sector buffer is too large";
        return false;
    }
    const std::uint64_t absolute_sector =
        static_cast<std::uint64_t>(lba);
    if (absolute_sector > (std::numeric_limits<std::uint64_t>::max() /
                           sector_size)) {
        error = "disc sector LBA overflow";
        return false;
    }
    const std::streamoff sector_offset =
        static_cast<std::streamoff>(absolute_sector) * sector_size +
        payload_offset;
    const std::size_t destination_offset =
        expand_user_sector ? 12u : 0u;
    if (sector_offset < 0 ||
        static_cast<std::uint64_t>(
            sector_offset + static_cast<std::streamoff>(read_size)) >
        image_size_) {
        error = "disc sector read is outside disc image";
        return false;
    }
    std::ifstream disc(bin_path_, std::ios::binary);
    if (!disc) {
        error = "cannot reopen disc image";
        return false;
    }
    disc.seekg(sector_offset);
    if (expand_user_sector) {
        std::fill_n(data, size, static_cast<std::uint8_t>(0));
        const std::uint32_t absolute_frame = lba + 150u;
        const auto bcd = [](std::uint32_t value) {
            return static_cast<std::uint8_t>(
                (value / 10u) * 16u + value % 10u);
        };
        data[0] = bcd((absolute_frame / 75u) / 60u);
        data[1] = bcd((absolute_frame / 75u) % 60u);
        data[2] = bcd(absolute_frame % 75u);
        data[3] = 2u;
    }
    disc.read(
        reinterpret_cast<char*>(data + destination_offset),
        static_cast<std::streamsize>(read_size));
    if (disc.gcount() != static_cast<std::streamsize>(read_size)) {
        error = "disc sector read failed";
        return false;
    }
    error.clear();
    return true;
}

void DiscImageRuntime::close_disc()
{
    bin_path_.clear();
    image_size_ = 0;
}

bool DiscImageRuntime::is_open() const
{
    return !bin_path_.empty();
}

bool DiscImageRuntime::is_mode2() const
{
    return mode2_;
}

std::uint32_t DiscImageRuntime::first_track() const
{
    return first_track_;
}

std::uint32_t DiscImageRuntime::last_track() const
{
    return last_track_;
}

std::uint32_t DiscImageRuntime::track_sector(std::uint32_t track) const
{
    return track != 0u && track <= track_starts_.size()
        ? track_starts_[track - 1u]
        : 0u;
}

std::uint32_t DiscImageRuntime::sector_count() const
{
    const std::uint64_t sector_size = mode2_ ? 2352u : 2048u;
    return static_cast<std::uint32_t>(
        image_size_ / sector_size);
}

std::size_t DiscImageRuntime::sector_size() const
{
    return mode2_ ? 2352u : 2048u;
}

}
