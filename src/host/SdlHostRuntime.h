#pragma once

#include <cstddef>

#include <cstdint>

#include <memory>

#include <string>

namespace anyps1 {

class SdlHostRuntime {
public:
    SdlHostRuntime();
    ~SdlHostRuntime();

    SdlHostRuntime(const SdlHostRuntime&) = delete;
    SdlHostRuntime& operator=(const SdlHostRuntime&) = delete;

    bool initialize(
        const std::string& title,
        std::uint32_t width,
        std::uint32_t height,
        std::string& error);
    bool poll_events(std::string& error);
    bool should_close() const;
    bool render_output_size(
        std::uint32_t& width,
        std::uint32_t& height,
        std::string& error) const;
    bool present_framebuffer(
        const std::uint32_t* pixels,
        std::uint32_t width,
        std::uint32_t height,
        std::string& error);
    bool set_window_title(const std::string& title, std::string& error);
    bool queue_audio(
        const std::int16_t* samples,
        std::size_t sample_count,
        std::string& error);
    bool audio_queue_full() const;
    void shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
