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
#include <cctype>
#include <fcntl.h>
#include <unistd.h>
namespace anyps1 {
namespace {
std::string trim_copy(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1u);
}

std::string uppercase(std::string value)
{
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::toupper(character));
        });
    return value;
}

bool parse_msf(const std::string& text, std::uint32_t& frame)
{
    std::uint32_t minutes = 0u;
    std::uint32_t seconds = 0u;
    std::uint32_t frames = 0u;
    char trailing = '\0';
    if (std::sscanf(
            text.c_str(),
            "%u:%u:%u%c",
            &minutes,
            &seconds,
            &frames,
            &trailing) != 3 ||
        seconds >= 60u ||
        frames >= 75u) {
        return false;
    }
    frame = (minutes * 60u + seconds) * 75u + frames;
    return true;
}

std::string cue_file_name(const std::string& line)
{
    const auto first_quote = line.find('"');
    if (first_quote != std::string::npos) {
        const auto last_quote = line.find('"', first_quote + 1u);
        if (last_quote == std::string::npos) return {};
        return line.substr(first_quote + 1u, last_quote - first_quote - 1u);
    }
    std::istringstream parser(trim_copy(line.substr(4u)));
    std::string name;
    parser >> name;
    return name;
}

std::string cue_file_type(const std::string& line)
{
    const auto last_quote = line.find_last_of('"');
    if (last_quote != std::string::npos) {
        return uppercase(trim_copy(line.substr(last_quote + 1u)));
    }
    std::istringstream parser(trim_copy(line.substr(4u)));
    std::string name;
    std::string type;
    parser >> name >> type;
    return uppercase(type);
}

std::uint64_t checked_file_size(const std::filesystem::path& path)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) return 0u;
    return size;
}
}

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

bool DiscImageRuntime::open_disc(
    const std::string& bin_path,
    bool mode2,
    std::string& error)
{
    close_disc();
    const std::filesystem::path input_path(bin_path);
    if (uppercase(input_path.extension().string()) == ".CUE") {
        std::ifstream cue(input_path);
        if (!cue) {
            error = "cannot open disc cue sheet";
            return false;
        }
        std::filesystem::path current_file;
        std::uint32_t file_base_lba = 0u;
        std::uint32_t next_lba = 0u;
        std::uint32_t last_file_index = 0u;
        bool saw_file = false;
        const auto finish_file = [&]() -> bool {
            if (current_file.empty()) return true;
            const std::uint64_t size = checked_file_size(current_file);
            for (std::size_t index = last_file_index;
                 index < tracks_.size();
                 ++index) {
                const std::uint64_t offset =
                    static_cast<std::uint64_t>(
                        tracks_[index].file_sector) *
                    tracks_[index].sector_size;
                if (offset > size ||
                    (size - offset) % tracks_[index].sector_size != 0u) {
                    error = "CUE track length is not sector-aligned";
                    return false;
                }
                const std::uint32_t file_sectors =
                    static_cast<std::uint32_t>(
                        (size - offset) / tracks_[index].sector_size);
                if (index + 1u < tracks_.size() &&
                    tracks_[index + 1u].path == current_file.string()) {
                    if (tracks_[index + 1u].file_sector <
                        tracks_[index].file_sector) {
                        error = "CUE track indexes are out of order";
                        return false;
                    }
                    tracks_[index].sector_count =
                        tracks_[index + 1u].file_sector -
                        tracks_[index].file_sector;
                } else {
                    tracks_[index].sector_count = file_sectors;
                }
                const auto end =
                    tracks_[index].start_lba +
                    tracks_[index].sector_count;
                next_lba = std::max(next_lba, end);
                if (tracks_[index].sector_size == 0u ||
                    tracks_[index].sector_count == 0u) {
                    error = "CUE track has no readable sectors";
                    return false;
                }
            }
            return true;
        };
        std::string line;
        while (std::getline(cue, line)) {
            const std::string trimmed = trim_copy(line);
            const std::string keyword = uppercase(trimmed);
            if (keyword.rfind("FILE ", 0u) == 0u) {
                if (!finish_file()) {
                    close_disc();
                    return false;
                }
                const std::string name = cue_file_name(trimmed);
                if (name.empty() ||
                    cue_file_type(trimmed) != "BINARY") {
                    error = "CUE supports binary FILE entries only";
                    close_disc();
                    return false;
                }
                current_file = input_path.parent_path() / name;
                if (!std::filesystem::is_regular_file(current_file)) {
                    error = "CUE track file is missing: " +
                        current_file.string();
                    close_disc();
                    return false;
                }
                file_base_lba = next_lba;
                last_file_index = static_cast<std::uint32_t>(tracks_.size());
                saw_file = true;
                continue;
            }
            if (keyword.rfind("TRACK ", 0u) == 0u) {
                if (current_file.empty()) {
                    error = "CUE TRACK appears before FILE";
                    close_disc();
                    return false;
                }
                std::istringstream parser(trimmed);
                std::string track_keyword;
                std::uint32_t number = 0u;
                std::string type;
                parser >> track_keyword >> number >> type;
                if (number == 0u ||
                    number > track_starts_.size() ||
                    (number > 1u && !saw_file) ||
                    std::find_if(
                        tracks_.begin(),
                        tracks_.end(),
                        [number](const Track& track) {
                            return track.number == number;
                        }) != tracks_.end()) {
                    error = "CUE track number is invalid or duplicated";
                    close_disc();
                    return false;
                }
                const std::string upper_type = uppercase(type);
                std::size_t sector_size = 0u;
                if (upper_type == "AUDIO" ||
                    upper_type == "MODE1/2352" ||
                    upper_type == "MODE2/2352") {
                    sector_size = 2352u;
                } else if (upper_type == "MODE1/2048") {
                    sector_size = 2048u;
                } else {
                    error = "unsupported CUE track type: " + type;
                    close_disc();
                    return false;
                }
                tracks_.push_back({
                    current_file.string(),
                    number,
                    file_base_lba,
                    0u,
                    0u,
                    sector_size,
                    upper_type == "AUDIO",
                });
                continue;
            }
            if (keyword.rfind("INDEX ", 0u) == 0u) {
                if (tracks_.empty()) {
                    error = "CUE INDEX appears before TRACK";
                    close_disc();
                    return false;
                }
                std::istringstream parser(trimmed);
                std::string index_keyword;
                std::uint32_t index = 0u;
                std::string msf;
                parser >> index_keyword >> index >> msf;
                std::uint32_t frame = 0u;
                if (!parse_msf(msf, frame)) {
                    error = "CUE INDEX timestamp is invalid";
                    close_disc();
                    return false;
                }
                if (index == 1u) {
                    tracks_.back().file_sector = frame;
                    tracks_.back().start_lba = file_base_lba + frame;
                }
                continue;
            }
            if (keyword.rfind("PREGAP ", 0u) == 0u ||
                keyword.rfind("POSTGAP ", 0u) == 0u) {
                error = "CUE pregap and postgap tracks are unsupported";
                close_disc();
                return false;
            }
        }
        if (!finish_file()) {
            close_disc();
            return false;
        }
        if (tracks_.empty()) {
            error = "CUE sheet has no tracks";
            close_disc();
            return false;
        }
        bin_path_ = input_path.string();
        mode2_ = std::any_of(
            tracks_.begin(),
            tracks_.end(),
            [](const Track& track) {
                return track.sector_size == 2352u;
            });
        image_size_ = static_cast<std::uint64_t>(next_lba) *
            (mode2_ ? 2352u : 2048u);
        first_track_ = tracks_.front().number;
        last_track_ = tracks_.back().number;
        for (const Track& track : tracks_) {
            if (track.number <= track_starts_.size()) {
                track_starts_[track.number - 1u] = track.start_lba;
            }
        }
        error.clear();
        return true;
    }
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
    tracks_.push_back({
        bin_path,
        1u,
        0u,
        0u,
        static_cast<std::uint32_t>(image_size_ / sector_size),
        static_cast<std::size_t>(sector_size),
        false,
    });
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
    if (tracks_.empty() || data == nullptr || size == 0) {
        error = "disc image read parameters are invalid";
        return false;
    }
    const Track* track = nullptr;
    for (const Track& candidate : tracks_) {
        if (lba < candidate.start_lba) break;
        if (lba < candidate.start_lba + candidate.sector_count) {
            track = &candidate;
            break;
        }
    }
    if (track == nullptr) {
        error = "disc sector read is outside disc image";
        return false;
    }
    const std::size_t sector_size =
        track->sector_size;
    const bool mode2 = sector_size == 2352u;
    const bool expand_user_sector =
        !mode2 && size == 2340u;
    const std::size_t read_size =
        expand_user_sector ? 2048u : size;
    std::streamoff payload_offset =
        mode2
            ? (size == sector_size ? 0u :
               size == 2340u ? 12u : 24u)
            : 0u;
    if ((!mode2 && size > 2048u && !expand_user_sector) ||
        (mode2 && payload_offset + read_size > sector_size)) {
        error = "disc sector buffer is too large";
        return false;
    }
    const std::uint64_t absolute_sector =
        static_cast<std::uint64_t>(
            track->file_sector + lba - track->start_lba);
    if (absolute_sector > (std::numeric_limits<std::uint64_t>::max() /
                           sector_size)) {
        error = "disc sector LBA overflow";
        return false;
    }
    std::streamoff sector_offset =
        static_cast<std::streamoff>(absolute_sector) * sector_size +
        payload_offset;
    const std::size_t destination_offset =
        expand_user_sector ? 12u : 0u;
    if (sector_offset < 0) {
        error = "disc sector read is outside disc image";
        return false;
    }
    std::ifstream disc(track->path, std::ios::binary | std::ios::ate);
    if (!disc) {
        error = "cannot reopen disc image";
        return false;
    }
    const std::streamoff track_size = disc.tellg();
    if (mode2 && size == 2048u) {
        std::uint8_t mode_byte = 0u;
        disc.seekg(
            static_cast<std::streamoff>(absolute_sector) * sector_size +
            15u);
        disc.read(
            reinterpret_cast<char*>(&mode_byte),
            static_cast<std::streamsize>(1u));
        payload_offset = mode_byte == 1u ? 16u : 24u;
        sector_offset =
            static_cast<std::streamoff>(absolute_sector) * sector_size +
            payload_offset;
    }
    if (sector_offset + static_cast<std::streamoff>(read_size) > track_size) {
        error = "disc sector read is outside disc image";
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
    tracks_.clear();
    track_starts_.fill(0u);
    first_track_ = last_track_ = 1u;
    mode2_ = false;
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
    return tracks_.empty()
        ? 0u
        : tracks_.back().start_lba + tracks_.back().sector_count;
}

std::size_t DiscImageRuntime::sector_size() const
{
    return tracks_.empty() ? 0u : tracks_.front().sector_size;
}

std::size_t DiscImageRuntime::sector_size(std::uint32_t lba) const
{
    for (const Track& track : tracks_) {
        if (lba >= track.start_lba &&
            lba < track.start_lba + track.sector_count) {
            return track.sector_size;
        }
    }
    return 0u;
}

bool DiscImageRuntime::is_audio_track(std::uint32_t lba) const
{
    for (const Track& track : tracks_) {
        if (lba >= track.start_lba &&
            lba < track.start_lba + track.sector_count) {
            return track.audio;
        }
    }
    return false;
}

}
