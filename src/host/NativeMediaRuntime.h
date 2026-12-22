#pragma once
#include "host/CdStatusPort.h"
#include "host/GpuRenderer.h"
#include "host/GpuUpload.h"
#include "host/JoyPort.h"
#include "host/MdecPort.h"
#include "host/SpuRuntime.h"
#include "host/DmaRuntime.h"
#include "host/TimerRuntime.h"
#include "host/BiosEventRuntime.h"
#include "input/PadRuntime.h"
#include "input/Input.h"

#include <cstddef>
#include <cstdint>
#include <array>
#include <vector>

namespace anyps1 {

struct NativeGpuRuntimeState {
    static constexpr std::size_t FRAMEBUFFER_WIDTH = 1024u;
    static constexpr std::size_t FRAMEBUFFER_HEIGHT = 512u;
    static constexpr std::size_t FRAMEBUFFER_WORDS =
        FRAMEBUFFER_WIDTH * FRAMEBUFFER_HEIGHT;

    std::uint32_t gpu_command_count = 0;
    std::uint32_t gpu_vram_write_count = 0;
    std::uint32_t gpu_dma_block_words = 0;
    std::uint32_t gpu_dma_linked_nodes = 0;
    std::uint32_t* gpu_dma_ram = nullptr;
    std::uint32_t* gpu_dma_scratchpad = nullptr;
    std::uint32_t gpu_gp0_mode = 0u;
    std::uint32_t gpu_gp0_x = 0u;
    std::uint32_t gpu_gp0_y = 0u;
    std::uint32_t gpu_gp0_width = 0u;
    std::uint32_t gpu_gp0_height = 0u;
    std::uint32_t gpu_gp0_color = 0u;
    std::uint32_t gpu_polygon_step = 0u;
    std::uint32_t gpu_polygon_x0 = 0u;
    std::uint32_t gpu_polygon_y0 = 0u;
    std::uint32_t gpu_polygon_x1 = 0u;
    std::uint32_t gpu_polygon_y1 = 0u;
    std::uint32_t gpu_vram_x = 0u;
    std::uint32_t gpu_vram_y = 0u;
    std::uint32_t gpu_read_x = 0u;
    std::uint32_t gpu_read_y = 0u;
    std::uint32_t gpu_read_width = 0u;
    std::uint32_t gpu_read_height = 0u;
    std::uint32_t gpu_read_cursor = 0u;
    GpuUpload gpu_upload;
    std::uint32_t gpu_display_x = 0u;
    std::uint32_t gpu_display_y = 0u;
    std::uint32_t gpu_display_width = 320u;
    std::uint32_t gpu_display_height = 240u;
    std::uint32_t gpu_draw_x1 = 0u;
    std::uint32_t gpu_draw_y1 = 0u;
    std::uint32_t gpu_draw_x2 = 1023u;
    std::uint32_t gpu_draw_y2 = 511u;
    std::int32_t gpu_draw_offset_x = 0;
    std::int32_t gpu_draw_offset_y = 0;
    std::uint32_t gpu_copy_source_x = 0u;
    std::uint32_t gpu_copy_source_y = 0u;
    std::uint32_t gpu_copy_destination_x = 0u;
    std::uint32_t gpu_copy_destination_y = 0u;
    std::uint32_t gpu_copy_width = 0u;
    std::uint32_t gpu_copy_height = 0u;
    std::uint32_t gpu_copy_step = 0u;
    std::uint32_t presented_vblank_count = 0;
    std::vector<std::uint16_t> gpu_vram;
    Ps1GpuRenderer gpu_renderer;
};

struct NativeSpuRuntimeState : SpuRuntime {};

struct NativeCdRuntimeState {
    std::uint32_t cd_write_count = 0;
    CdStatusPort cd_port;
};

struct NativeDmaRuntimeState : DmaRuntime {};

struct NativeDeviceSchedulerState : TimerRuntime {
    std::uint32_t frame_cycles = 0;
    std::uint32_t interrupt_status = 0;
    std::uint32_t interrupt_mask = 0x7ffu;
};

struct NativeMediaRuntime
    : NativeGpuRuntimeState,
      NativeSpuRuntimeState,
      NativeCdRuntimeState,
      NativeDmaRuntimeState,
      NativeDeviceSchedulerState {
    std::uint32_t controller_buttons = 0xFFFFu;
    JoyPort joy_port;
    PadRuntime pad_runtime;
    std::array<std::uint32_t, 9u> memory_control{};
    std::uint32_t ram_size_config = 0;
    std::uint32_t cache_control = 0;
    MdecPort mdec;
    BiosEventRuntime bios_events;

    NativeMediaRuntime()
    {
        gpu_vram.resize(FRAMEBUFFER_WORDS, 0u);
    }

    void set_controller_state(std::uint32_t buttons);
    void set_controller_input(const Ps1InputState& state);
    std::uint32_t read(std::uint32_t address);
    int write(
        std::uint32_t address,
        std::uint32_t value,
        std::uint32_t* ram = nullptr,
        std::uint32_t* scratchpad = nullptr);
    void deliver_cd_interrupt(std::uint32_t interrupt);
    int spu_write(std::uint32_t address, std::uint32_t value);
    std::uint32_t spu_read(std::uint32_t address) const;
    int gpu_write(std::uint32_t address, std::uint32_t value);
    int execute_dma_channel(std::uint32_t channel,
                            std::uint32_t* ram,
                            std::uint32_t* scratchpad = nullptr);
    int tick_gpu_dma();
    int tick(std::uint32_t cycles);
    const std::uint16_t* gpu_vram_data() const;
    std::uint32_t gpu_vram_write_count_value() const;
    std::uint32_t gpu_command_count_value() const;
    std::uint32_t gpu_polygon_count_value() const;
    std::uint32_t gpu_rectangle_count_value() const;
    std::uint32_t gpu_transfer_count_value() const;
    std::uint32_t gp1_command_count_value() const;
    std::uint32_t gpu_dma_block_words_value() const;
    std::uint32_t gpu_dma_linked_nodes_value() const;
    std::uint64_t gpu_vram_checksum_value() const;
    std::uint32_t gpu_vram_nonzero_value() const;
    void render_framebuffer(
        std::uint32_t* framebuffer,
        std::uint32_t width,
        std::uint32_t height,
        bool include_full_vram_bank = true);
    std::uint32_t dma_write_count_value() const;
    std::uint32_t spu_write_count_value() const;
    std::uint32_t cd_write_count_value() const;
    std::uint32_t dma_channel_source_value(std::uint32_t channel) const;
    std::uint32_t dma_channel_block_value(std::uint32_t channel) const;
    std::uint32_t dma_channel_control_value(std::uint32_t channel) const;
    bool dma_channel_completed_value(std::uint32_t channel) const;
    std::uint64_t dma_channel_words_value(std::uint32_t channel) const;
    std::uint32_t timer_current_value(std::uint32_t timer) const;
    std::uint32_t timer_mode_value(std::uint32_t timer) const;
    std::uint32_t timer_target_value(std::uint32_t timer) const;
    std::uint64_t spu_dma_word_count_value() const;
    std::uint64_t xa_sample_frame_count_value() const;
    std::uint64_t cd_da_sample_frame_count_value() const;
    std::uint64_t xa_sector_count_value() const;
    std::uint64_t cd_da_sector_count_value() const;
    std::uint64_t audio_output_frame_count_value() const;
    std::uint64_t spu_direct_word_count_value() const;
    std::uint32_t active_spu_voice_count_value() const;
    std::uint64_t audio_output_checksum_value() const;
    std::uint32_t audio_output_peak_value() const;
    std::uint32_t voice_envelope_value(std::uint32_t voice) const;
    bool voice_active_value(std::uint32_t voice) const;
    void note_xa_sector();
    void note_cd_da_sector();
    void submit_cd_audio(
        const std::int16_t* left,
        const std::int16_t* right,
        std::size_t frame_count);
    void submit_xa_audio(
        const std::int16_t* left,
        const std::int16_t* right,
        std::size_t frame_count);
    std::uint32_t mix_spu(
        std::int16_t* left,
        std::int16_t* right,
        std::size_t frame_count);
    std::uint32_t spu_sample_capacity_for_cycles(
        std::uint32_t cycles);
};

}
