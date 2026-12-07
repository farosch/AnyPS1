#include "host/HostStorage.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <cstring>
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

namespace {
void set_memory_card_frame_checksum(
    std::vector<std::uint8_t>& card,
    std::size_t frame)
{
    std::uint8_t checksum = 0u;
    const std::size_t offset = frame * 128u;
    for (std::size_t byte = 0u; byte < 127u; ++byte) {
        checksum ^= card[offset + byte];
    }
    card[offset + 127u] = checksum;
}

void format_memory_card(std::vector<std::uint8_t>& card)
{
    card.assign(MemoryCardRuntime::card_size, 0xffu);
    card[0] = 'M';
    card[1] = 'C';
    std::fill(card.begin() + 2u, card.begin() + 127u, 0u);
    set_memory_card_frame_checksum(card, 0u);
    for (std::size_t frame = 1u; frame < 16u; ++frame) {
        const std::size_t offset = frame * 128u;
        std::fill(
            card.begin() + offset,
            card.begin() + offset + 128u,
            0xffu);
        card[offset] = 0xa0u;
        card[offset + 8u] = card[offset + 9u] = 0xffu;
        set_memory_card_frame_checksum(card, frame);
    }
    for (std::size_t frame = 16u; frame < 36u; ++frame) {
        const std::size_t offset = frame * 128u;
        std::fill(
            card.begin() + offset,
            card.begin() + offset + 128u,
            0u);
        card[offset] = card[offset + 1u] =
            card[offset + 2u] = card[offset + 3u] = 0xffu;
        card[offset + 8u] = card[offset + 9u] = 0xffu;
        set_memory_card_frame_checksum(card, frame);
    }
    std::fill(
        card.begin() + 36u * 128u,
        card.begin() + 56u * 128u,
        0u);
}
}

MemoryCardRuntime::MemoryCardRuntime()
{
    for (std::vector<std::uint8_t>& slot : slots_) {
        format_memory_card(slot);
    }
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
    slots_[slot].assign(card_size, 0xffu);
    format_memory_card(slots_[slot]);
    slot_paths_[slot].clear();
    present_[slot] = false;
    dirty_[slot] = false;
    save_enabled_[slot] = false;
    writable_[slot] = true;
    if (file_path.empty()) {
        present_[slot] = true;
        error.clear();
        return true;
    }
    std::fstream card(file_path,
                      std::ios::in | std::ios::out | std::ios::binary);
    if (!card) {
        if (std::filesystem::exists(file_path)) {
            error = "memory card file is not readable or writable";
            present_[slot] = true;
            return false;
        }
        std::ofstream create(file_path, std::ios::binary);
        create.write(
            reinterpret_cast<const char*>(slots_[slot].data()),
            static_cast<std::streamsize>(slots_[slot].size()));
        if (!create) {
            error = "cannot create memory card file";
            present_[slot] = true;
            return false;
        }
    } else {
        card.seekg(0, std::ios::end);
        const std::streamoff size = card.tellg();
        if (size != static_cast<std::streamoff>(card_size)) {
            error = "memory card file must be exactly 131072 bytes";
            present_[slot] = true;
            return false;
        }
        card.seekg(0);
        card.read(
            reinterpret_cast<char*>(slots_[slot].data()),
            static_cast<std::streamsize>(slots_[slot].size()));
        if (!card) {
            error = "memory card file read failed";
            present_[slot] = true;
            return false;
        }
    }
    slot_paths_[slot] = file_path;
    present_[slot] = true;
    save_enabled_[slot] = true;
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
        !present_[slot] ||
        block >= 1024u ||
        size != 128u ||
        data == nullptr) {
        error = "memory card read parameters are invalid";
        return false;
    }
    std::copy_n(
        slots_[slot].data() + block * 128u,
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
        !present_[slot] ||
        !writable_[slot] ||
        block >= 1024u ||
        size != 128u ||
        data == nullptr) {
        error = "memory card write parameters are invalid";
        return false;
    }
    std::uint8_t* destination =
        slots_[slot].data() + block * 128u;
    if (!std::equal(destination, destination + size, data)) {
        std::copy_n(data, size, destination);
        dirty_[slot] = true;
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
    if (!present_[slot] || !save_enabled_[slot] || !dirty_[slot]) {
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
        error = "memory card temporary save failed";
        return false;
    }
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, path, filesystem_error);
    if (filesystem_error) {
        error = "memory card atomic save failed: " +
            filesystem_error.message();
        return false;
    }
    dirty_[slot] = false;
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
    return slot >= 0 && slot < 2 && present_[slot]
        ? slots_[slot].data() : nullptr;
}

const std::uint8_t* MemoryCardRuntime::data(int slot) const
{
    return slot >= 0 && slot < 2 && present_[slot]
        ? slots_[slot].data() : nullptr;
}

bool MemoryCardRuntime::present(int slot) const
{
    return slot >= 0 && slot < 2 && present_[slot];
}

bool MemoryCardRuntime::dirty(int slot) const
{
    return slot >= 0 && slot < 2 && dirty_[slot];
}

void MemoryCardRuntime::mark_dirty(int slot)
{
    if (slot >= 0 && slot < 2 && present_[slot]) {
        dirty_[slot] = true;
    }
}

void MemoryCardRuntime::set_writable(int slot, bool writable)
{
    if (slot >= 0 && slot < 2) {
        writable_[slot] = writable;
        save_enabled_[slot] = save_enabled_[slot] && writable;
    }
}

void MemoryCardRuntime::close_slot(int slot)
{
    if (slot >= 0 && slot < 2) {
        std::string ignored;
        (void)flush_slot(slot, ignored);
        slot_paths_[slot].clear();
        present_[slot] = false;
        save_enabled_[slot] = false;
        dirty_[slot] = false;
    }
}

bool DiscPackageRuntime::open_disc(
    const std::string& manifest_path,
    bool mode2,
    std::string& error)
{
    const std::filesystem::path input_path(manifest_path);
    std::ifstream manifest_stream(input_path);
    if (!manifest_stream) {
        error = "cannot open extracted disc manifest";
        return false;
    }
    std::ostringstream manifest_output;
    manifest_output << manifest_stream.rdbuf();
    return open_embedded_disc(
        input_path.parent_path(),
        manifest_output.str(),
        mode2,
        error);
}

bool DiscPackageRuntime::open_embedded_disc(
    const std::filesystem::path& package_root,
    const std::string& manifest,
    bool mode2,
    std::string& error)
{
    close_disc();
    if (!mode2) {
        error = "extracted disc packages require raw 2352-byte mode";
        return false;
    }
    if (manifest.find("\"version\": 2") == std::string::npos &&
        manifest.find("\"version\":2") == std::string::npos) {
        error = "unsupported extracted disc package version";
        return false;
    }
    mode2_ = true;
    const auto parse_u64 =
        [&](const std::string& key, std::size_t object_start,
            std::size_t object_end, std::uint64_t& value) {
            const std::size_t key_position =
                manifest.find(key, object_start);
            if (key_position == std::string::npos ||
                key_position >= object_end) {
                return false;
            }
            const std::size_t colon =
                manifest.find(':', key_position);
            if (colon == std::string::npos || colon >= object_end) {
                return false;
            }
            char* end = nullptr;
            value = std::strtoull(
                manifest.c_str() + colon + 1u, &end, 10);
            return end != manifest.c_str() + colon + 1u;
        };
    const auto parse_string =
        [&](const std::string& key, std::size_t object_start,
            std::size_t object_end, std::string& value) {
            const std::size_t key_position =
                manifest.find(key, object_start);
            if (key_position == std::string::npos ||
                key_position >= object_end) {
                return false;
            }
            const std::size_t first =
                manifest.find('"', key_position + key.size());
            if (first == std::string::npos || first >= object_end) {
                return false;
            }
            const std::size_t last = manifest.find('"', first + 1u);
            if (last == std::string::npos || last >= object_end) {
                return false;
            }
            value = manifest.substr(first + 1u, last - first - 1u);
            return true;
        };
    std::uint64_t sector_count = 0u;
    const std::size_t top_level_sector_count =
        manifest.rfind("\"sectorCount\"");
    if (top_level_sector_count == std::string::npos ||
        !parse_u64(
            "\"sectorCount\"",
            top_level_sector_count,
            manifest.size(),
            sector_count) ||
        sector_count == 0u ||
        sector_count > std::numeric_limits<std::uint32_t>::max()) {
        error = "disc locator has invalid sectorCount";
        return false;
    }
    image_size_ = sector_count * 2352u;
    std::error_code root_error;
    const std::filesystem::path root =
        std::filesystem::canonical(package_root, root_error);
    if (root_error ||
        !std::filesystem::is_directory(root, root_error) ||
        root_error) {
        error = "disc package root is unavailable";
        return false;
    }
    const std::size_t extents_start = manifest.find("\"extents\"");
    if (extents_start == std::string::npos) {
        error = "disc package has no extents";
        return false;
    }
    std::size_t position = extents_start;
    const std::size_t extents_end =
        manifest.find(']', extents_start);
    if (extents_end == std::string::npos) {
        error = "disc package extents array is unterminated";
        return false;
    }
    std::uint64_t expected_lba = 0u;
    for (;;) {
        const std::size_t object_start = manifest.find('{', position);
        if (object_start == std::string::npos ||
            object_start >= extents_end) break;
        std::size_t depth = 1u;
        std::size_t object_end = object_start + 1u;
        for (; object_end < manifest.size() && depth != 0u;
             ++object_end) {
            if (manifest[object_end] == '{') ++depth;
            if (manifest[object_end] == '}') --depth;
        }
        if (depth != 0u) {
            error = "disc locator extent is malformed";
            return false;
        }
        Extent extent;
        std::uint64_t start_lba = 0u;
        std::uint64_t extent_sectors = 0u;
        std::uint64_t payload_offset = 0u;
        std::uint64_t payload_size = 0u;
        std::uint64_t source_offset = 0u;
        std::uint64_t overhead_offset = 0u;
        std::uint64_t overhead_stride = 0u;
        std::string source;
        std::string overhead;
        const std::size_t extent_index = extents_.size();
        if (!parse_u64("\"startLba\"", object_start, object_end, start_lba) ||
            !parse_u64("\"sectorCount\"", object_start, object_end, extent_sectors) ||
            !parse_u64("\"sourceOffset\"", object_start, object_end, source_offset) ||
            !parse_u64("\"payloadSize\"", object_start, object_end, payload_size) ||
            !parse_string("\"kind\"", object_start, object_end, extent.kind) ||
            !parse_string("\"source\"", object_start, object_end, source)) {
            error = "disc locator extent " +
                std::to_string(extent_index) +
                " is missing a required field";
            return false;
        }
        if (start_lba != expected_lba ||
            extent_sectors == 0u ||
            start_lba + extent_sectors > sector_count ||
            payload_size == 0u ||
            payload_size > 2352u) {
            error = "disc locator extent " +
                std::to_string(extent_index) +
                " has invalid range or payload geometry: start=" +
                std::to_string(start_lba) + " expected=" +
                std::to_string(expected_lba) + " sectors=" +
                std::to_string(extent_sectors) + " payload=" +
                std::to_string(payload_size) + " total=" +
                std::to_string(sector_count);
            return false;
        }
        (void)parse_u64(
            "\"payloadOffset\"", object_start, object_end, payload_offset);
        (void)parse_u64(
            "\"overheadOffset\"", object_start, object_end, overhead_offset);
        (void)parse_u64(
            "\"overheadStride\"", object_start, object_end, overhead_stride);
        (void)parse_string(
            "\"overheadSource\"", object_start, object_end, overhead);
        if (extent.kind == "file" &&
            (overhead.empty() || overhead_stride == 0u ||
             payload_size + payload_offset > 2352u)) {
            error = "file-backed disc extent lacks overhead metadata";
            return false;
        }
        if (extent.kind != "file" &&
            payload_size != 2352u) {
            error = "raw/audio disc extent must contain 2352-byte sectors";
            return false;
        }
        const auto safe_path = [&](const std::string& relative) {
            const std::filesystem::path requested(relative);
            if (requested.is_absolute()) return std::filesystem::path{};
            std::error_code path_error;
            const std::filesystem::path unresolved =
                (root / requested).lexically_normal();
            const auto status =
                std::filesystem::symlink_status(unresolved, path_error);
            if (path_error ||
                std::filesystem::is_symlink(status)) {
                return std::filesystem::path{};
            }
            const std::filesystem::path candidate =
                std::filesystem::canonical(unresolved, path_error);
            if (path_error) return std::filesystem::path{};
            const std::filesystem::path relative_path =
                candidate.lexically_relative(root);
            if (relative_path.empty() ||
                *relative_path.begin() == "..") {
                return std::filesystem::path{};
            }
            return candidate;
        };
        extent.source = safe_path(source);
        extent.overhead = overhead.empty()
            ? std::filesystem::path{}
            : safe_path(overhead);
        if (extent.source.empty() ||
            !std::filesystem::is_regular_file(extent.source) ||
            (!overhead.empty() &&
             (extent.overhead.empty() ||
              !std::filesystem::is_regular_file(extent.overhead)))) {
            error = "disc locator extent " +
                std::to_string(extent_index) +
                " source is missing or outside the package: " + source;
            return false;
        }
        extent.start_lba = static_cast<std::uint32_t>(start_lba);
        extent.sector_count =
            static_cast<std::uint32_t>(extent_sectors);
        extent.source_offset = source_offset;
        extent.payload_offset =
            static_cast<std::size_t>(payload_offset);
        extent.payload_size = static_cast<std::size_t>(payload_size);
        extent.overhead_offset = overhead_offset;
        extent.overhead_stride =
            static_cast<std::size_t>(overhead_stride);
        extents_.push_back(std::move(extent));
        expected_lba += extent_sectors;
        position = object_end;
        if (position >= extents_end) break;
    }
    if (expected_lba != sector_count) {
        error = "disc locator does not cover every sector";
        return false;
    }
    tracks_.push_back({
        "data", 1u, 0u, 0u,
        static_cast<std::uint32_t>(sector_count), 2352u, false,
    });
    first_track_ = last_track_ = 1u;
    track_starts_.fill(0u);
    {
        std::size_t track_position = 0u;
        while (true) {
            const std::size_t number_key =
                manifest.find("\"number\"", track_position);
            if (number_key == std::string::npos) break;
            const std::size_t number_colon =
                manifest.find(':', number_key);
            const std::size_t number_end =
                number_colon == std::string::npos
                    ? std::string::npos
                    : manifest.find_first_of(",}", number_colon + 1u);
            if (number_end == std::string::npos) break;
            const std::string number_text =
                manifest.substr(number_colon + 1u, number_end - number_colon - 1u);
            const std::uint32_t number =
                static_cast<std::uint32_t>(
                    std::strtoul(number_text.c_str(), nullptr, 10));
            const std::size_t lba_key =
                manifest.find("\"start_lba\"", number_end);
            const std::size_t next_number =
                manifest.find("\"number\"", number_end);
            if (lba_key == std::string::npos ||
                (next_number != std::string::npos &&
                 next_number < lba_key)) {
                track_position = number_end;
                continue;
            }
            const std::size_t lba_colon =
                manifest.find(':', lba_key);
            const std::size_t lba_end =
                lba_colon == std::string::npos
                    ? std::string::npos
                    : manifest.find_first_of(",}", lba_colon + 1u);
            if (lba_end == std::string::npos) break;
            const std::uint32_t lba =
                static_cast<std::uint32_t>(
                    std::strtoul(
                        manifest.substr(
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
            track_position = lba_end;
        }
    }
    open_ = true;
    error.clear();
    return true;
}

bool DiscPackageRuntime::read_sector(
    std::uint32_t lba,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    if (extents_.empty() || data == nullptr ||
        (size != 2048u && size != 2340u && size != 2352u)) {
        error = "disc image read parameters are invalid";
        return false;
    }
    const Extent* extent = nullptr;
    for (const Extent& candidate : extents_) {
        if (lba < candidate.start_lba) break;
        if (lba < candidate.start_lba + candidate.sector_count) {
            extent = &candidate;
            break;
        }
    }
    if (extent == nullptr) {
        error = "disc sector read is outside disc image";
        return false;
    }
    const std::uint64_t relative_sector =
        lba - extent->start_lba;
    std::array<std::uint8_t, 2352u> raw_sector{};
    if (extent->kind == "file") {
        std::ifstream overhead(extent->overhead, std::ios::binary);
        std::ifstream payload(extent->source, std::ios::binary);
        if (!overhead || !payload) {
            error = "cannot open disc package extent source";
            return false;
        }
        overhead.seekg(
            static_cast<std::streamoff>(
                extent->overhead_offset +
                relative_sector * extent->overhead_stride));
        overhead.read(
            reinterpret_cast<char*>(raw_sector.data()),
            static_cast<std::streamsize>(extent->payload_offset));
        const std::streamsize prefix_read = overhead.gcount();
        overhead.read(
            reinterpret_cast<char*>(
                raw_sector.data() +
                extent->payload_offset + extent->payload_size),
            static_cast<std::streamsize>(
                extent->overhead_stride - extent->payload_offset));
        payload.seekg(
            static_cast<std::streamoff>(
                extent->source_offset +
                relative_sector * extent->payload_size));
        payload.read(
            reinterpret_cast<char*>(
                raw_sector.data() + extent->payload_offset),
            static_cast<std::streamsize>(extent->payload_size));
        if (prefix_read !=
                static_cast<std::streamsize>(extent->payload_offset) ||
            overhead.gcount() !=
                static_cast<std::streamsize>(
                    extent->overhead_stride - extent->payload_offset) ||
            payload.gcount() !=
                static_cast<std::streamsize>(extent->payload_size)) {
            error = "disc package extent source is truncated";
            return false;
        }
    } else {
        std::ifstream source(extent->source, std::ios::binary);
        if (!source) {
            error = "cannot open raw disc package extent";
            return false;
        }
        source.seekg(
            static_cast<std::streamoff>(
                extent->source_offset + relative_sector * 2352u));
        source.read(
            reinterpret_cast<char*>(raw_sector.data()),
            raw_sector.size());
        if (source.gcount() !=
            static_cast<std::streamsize>(raw_sector.size())) {
            error = "disc package raw extent is truncated";
            return false;
        }
    }
    const std::size_t view_offset =
        size == 2352u ? 0u :
        size == 2340u ? 12u :
        raw_sector[15] == 1u ? 16u : 24u;
    std::memcpy(data, raw_sector.data() + view_offset, size);
    error.clear();
    return true;
}

void DiscPackageRuntime::close_disc()
{
    open_ = false;
    image_size_ = 0;
    tracks_.clear();
    extents_.clear();
    track_starts_.fill(0u);
    first_track_ = last_track_ = 1u;
    mode2_ = false;
}

bool DiscPackageRuntime::is_open() const
{
    return open_;
}

bool DiscPackageRuntime::is_mode2() const
{
    return mode2_;
}

std::uint32_t DiscPackageRuntime::first_track() const
{
    return first_track_;
}

std::uint32_t DiscPackageRuntime::last_track() const
{
    return last_track_;
}

std::uint32_t DiscPackageRuntime::track_sector(std::uint32_t track) const
{
    return track != 0u && track <= track_starts_.size()
        ? track_starts_[track - 1u]
        : 0u;
}

std::uint32_t DiscPackageRuntime::sector_count() const
{
    return tracks_.empty()
        ? 0u
        : tracks_.back().start_lba + tracks_.back().sector_count;
}

std::size_t DiscPackageRuntime::sector_size() const
{
    return tracks_.empty() ? 0u : tracks_.front().sector_size;
}

std::size_t DiscPackageRuntime::sector_size(std::uint32_t lba) const
{
    for (const Track& track : tracks_) {
        if (lba >= track.start_lba &&
            lba < track.start_lba + track.sector_count) {
            return track.sector_size;
        }
    }
    return 0u;
}

bool DiscPackageRuntime::is_audio_track(std::uint32_t lba) const
{
    for (const Extent& extent : extents_) {
        if (lba >= extent.start_lba &&
            lba < extent.start_lba + extent.sector_count) {
            return extent.kind == "audio";
        }
    }
    return false;
}

}
