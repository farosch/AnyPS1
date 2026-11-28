#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace anyps1 {

struct NativeMediaRuntime {
    static constexpr std::size_t FRAMEBUFFER_WIDTH = 1024u;
    static constexpr std::size_t FRAMEBUFFER_HEIGHT = 512u;
    static constexpr std::size_t FRAMEBUFFER_WORDS =
        FRAMEBUFFER_WIDTH * FRAMEBUFFER_HEIGHT;

    std::uint32_t controller_buttons = 0xFFFFu;
    std::uint32_t timer_cycles = 0;
    std::uint32_t frame_cycles = 0;
    std::uint32_t gpu_command_count = 0;
    std::uint32_t gpu_dma_count = 0;
    std::uint32_t gpu_vram_write_count = 0;
    std::uint32_t spu_write_count = 0;
    std::uint32_t presented_vblank_count = 0;
    std::vector<std::uint16_t> gpu_vram;

    NativeMediaRuntime()
    {
        gpu_vram.resize(FRAMEBUFFER_WORDS, 0u);
    }

    void set_controller_state(std::uint32_t buttons);
    std::uint32_t read(std::uint32_t address) const;
    int write(std::uint32_t address, std::uint32_t value);
    int spu_write(std::uint32_t address, std::uint32_t value);
    std::uint32_t spu_read(std::uint32_t address) const;
    int gpu_write(std::uint32_t address, std::uint32_t value);
    int tick(std::uint32_t cycles);
    const std::uint16_t* gpu_vram_data() const;
    std::uint32_t gpu_vram_write_count_value() const;
    std::uint32_t gpu_command_count_value() const;
    std::uint32_t gpu_dma_count_value() const;
    std::uint32_t spu_write_count_value() const;
    std::uint32_t mix_spu(
        std::int16_t* left,
        std::int16_t* right,
        std::size_t frame_count);
};

}
