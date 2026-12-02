#pragma once

#include <cstddef>

#include <cstdint>

#include <memory>

#include <string>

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
    void close_slot(int slot);

private:
    std::string slot_paths_[2];
};

class DiscImageRuntime {
public:
    bool open_disc(
        const std::string& bin_path,
        bool mode2,
        std::string& error);
    bool read_sector(
        std::uint32_t lba,
        std::uint8_t* data,
        std::size_t size,
        std::string& error);
    bool is_open() const;
    std::size_t sector_size() const;
    bool is_mode2() const;
    void close_disc();

private:
    std::string bin_path_;
    bool mode2_ = false;
    std::uint64_t image_size_ = 0;
};

}
