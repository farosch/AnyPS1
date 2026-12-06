#pragma once

#include <cstddef>

#include <cstdint>

#include <memory>

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace anyps1 {

class NativeFileRuntime {
public:
    NativeFileRuntime();
    ~NativeFileRuntime();

    NativeFileRuntime(const NativeFileRuntime&) = delete;
    NativeFileRuntime& operator=(const NativeFileRuntime&) = delete;

    int open(const std::string& path, bool write, bool append,
             std::string& error);
    int read(int handle, void* data, std::size_t size,
             std::string& error);
    int write(int handle, const void* data, std::size_t size,
              std::string& error);
    long seek(int handle, long offset, int origin,
              std::string& error);
    bool close(int handle, std::string& error);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class MemoryCardRuntime {
public:
    static constexpr std::size_t card_size = 128u * 1024u;

    MemoryCardRuntime();

    bool open_slot(
        int slot,
        const std::string& file_path,
        std::string& error);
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
    void close_slot(int slot);

private:
    std::string slot_paths_[2];
    std::vector<std::uint8_t> slots_[2];
    bool present_[2]{};
    bool dirty_[2]{};
    bool save_enabled_[2]{};
    bool writable_[2]{true, true};
};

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
