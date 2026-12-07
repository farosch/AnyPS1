#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace anyps1 {

class DiscPackageRuntime {
public:
    struct Track {
        std::string kind;
        std::uint32_t number = 0u;
        std::uint32_t start_lba = 0u;
        std::uint32_t file_sector = 0u;
        std::uint32_t sector_count = 0u;
        std::size_t sector_size = 0u;
        bool audio = false;
    };
    struct Extent {
        std::uint32_t start_lba = 0u;
        std::uint32_t sector_count = 0u;
        std::uint64_t source_offset = 0u;
        std::size_t payload_offset = 0u;
        std::size_t payload_size = 0u;
        std::uint64_t overhead_offset = 0u;
        std::size_t overhead_stride = 0u;
        std::filesystem::path source;
        std::filesystem::path overhead;
        std::string kind;
    };

    bool open_disc(
        const std::string& manifest_path,
        bool mode2,
        std::string& error);
    bool open_embedded_disc(
        const std::filesystem::path& package_root,
        const std::string& manifest,
        bool mode2,
        std::string& error);
    bool read_sector(
        std::uint32_t lba,
        std::uint8_t* data,
        std::size_t size,
        std::string& error);
    bool is_open() const;
    std::size_t sector_size() const;
    std::size_t sector_size(std::uint32_t lba) const;
    bool is_audio_track(std::uint32_t lba) const;
    bool is_mode2() const;
    std::uint32_t first_track() const;
    std::uint32_t last_track() const;
    std::uint32_t track_sector(std::uint32_t track) const;
    std::uint32_t sector_count() const;
    void close_disc();

private:
    bool open_ = false;
    bool mode2_ = false;
    std::uint64_t image_size_ = 0;
    std::vector<Track> tracks_;
    std::vector<Extent> extents_;
    std::uint32_t first_track_ = 1u;
    std::uint32_t last_track_ = 1u;
    std::array<std::uint32_t, 100u> track_starts_{};
};

}
