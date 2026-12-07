#pragma once

#include <cstddef>
#include <memory>
#include <string>

namespace anyps1 {

class NativeFileRuntime {
public:
    NativeFileRuntime();
    ~NativeFileRuntime();

    NativeFileRuntime(const NativeFileRuntime&) = delete;
    NativeFileRuntime& operator=(const NativeFileRuntime&) = delete;

    int open(
        const std::string& path,
        bool write,
        bool append,
        std::string& error);
    int read(
        int handle,
        void* data,
        std::size_t size,
        std::string& error);
    int write(
        int handle,
        const void* data,
        std::size_t size,
        std::string& error);
    long seek(
        int handle,
        long offset,
        int origin,
        std::string& error);
    bool close(int handle, std::string& error);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
