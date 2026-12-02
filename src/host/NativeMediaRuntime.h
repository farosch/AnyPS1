#pragma once
#include "host/CdStatusPort.h"
#include "host/GpuRenderer.h"
#include "host/GpuUpload.h"
#include "host/MdecPort.h"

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

struct NativeSpuRuntimeState {
    std::uint32_t spu_write_count = 0;
    std::uint64_t spu_sample_clock = 0;
    std::uint64_t spu_dma_word_count = 0;
    std::uint64_t xa_sample_frame_count = 0;
    std::uint64_t cd_da_sample_frame_count = 0;
    std::uint64_t audio_output_frame_count = 0;
    std::uint64_t audio_output_checksum = 2166136261u;
    std::uint32_t audio_output_peak = 0;
    std::uint32_t spu_control = 0;
    std::uint32_t spu_status = 0;
    std::uint32_t spu_cd_volume_left = 0;
    std::uint32_t spu_cd_volume_right = 0;
    std::uint32_t spu_main_volume_left = 0;
    std::uint32_t spu_main_volume_right = 0;
    std::array<std::uint32_t, 24u> voice_volume_left{};
    std::array<std::uint32_t, 24u> voice_volume_right{};
    std::array<std::uint32_t, 24u> voice_pitch{};
    std::array<std::uint32_t, 24u> voice_adsr_lo{};
    std::array<std::uint32_t, 24u> voice_adsr_hi{};
    std::array<std::uint32_t, 24u> voice_env{};
    std::array<std::uint32_t, 24u> voice_phase{};
    std::array<std::uint32_t, 24u> voice_start_address{};
    std::array<std::uint32_t, 24u> voice_repeat_address{};
    std::array<std::uint32_t, 24u> voice_block_address{};
    std::array<std::int32_t, 24u> voice_adpcm_old{};
    std::array<std::int32_t, 24u> voice_adpcm_older{};
    std::array<std::array<std::int16_t, 28u>, 24u> voice_samples{};
    std::array<std::uint8_t, 24u> voice_envelope_stage{};
    std::array<bool, 24u> voice_block_loaded{};
    std::array<bool, 24u> voice_active{};
    std::vector<std::uint8_t> spu_ram;
    std::uint32_t spu_transfer_address = 0u;
    std::uint64_t spu_direct_word_count = 0u;
    std::array<std::int16_t, 735u> cd_audio_left{};
    std::array<std::int16_t, 735u> cd_audio_right{};
    std::array<std::int32_t, 256u> reverb_buffer{};
    std::size_t cd_audio_frames = 0u;
    std::uint64_t xa_sector_count = 0u;
    std::uint64_t cd_da_sector_count = 0u;
    std::size_t reverb_index = 0u;
};

struct NativeCdRuntimeState {
    std::uint32_t cd_write_count = 0;
    CdStatusPort cd_port;
};

struct NativeDmaRuntimeState {
    std::uint32_t dma_write_count = 0;
    std::array<std::uint32_t, 7u> dma_channel_source{};
    std::array<std::uint32_t, 7u> dma_channel_bcr{};
    std::array<std::uint32_t, 7u> dma_channel_chcr{};
    std::array<bool, 7u> dma_channel_completed{};
    std::array<std::uint64_t, 7u> dma_channel_words{};
    std::uint32_t dma_interrupt_control = 0u;
};

struct NativeDeviceSchedulerState {
    std::uint32_t timer_cycles = 0;
    std::uint32_t frame_cycles = 0;
    std::array<std::uint32_t, 3u> timer_current{};
    std::array<std::uint32_t, 3u> timer_mode{};
    std::array<std::uint32_t, 3u> timer_target{};
    std::array<std::uint32_t, 3u> timer_clock_remainder{};
    std::uint32_t interrupt_status = 0;
    std::uint32_t interrupt_mask = 0;
};

struct NativeMediaRuntime
    : NativeGpuRuntimeState,
      NativeSpuRuntimeState,
      NativeCdRuntimeState,
      NativeDmaRuntimeState,
      NativeDeviceSchedulerState {
    std::uint32_t controller_buttons = 0xFFFFu;
    std::array<std::uint32_t, 9u> memory_control{};
    std::uint32_t ram_size_config = 0;
    MdecPort mdec;

    NativeMediaRuntime()
    {
        gpu_vram.resize(FRAMEBUFFER_WORDS, 0u);
        spu_ram.resize(512u * 1024u, 0u);
    }

    void set_controller_state(std::uint32_t buttons);
    std::uint32_t read(std::uint32_t address);
    int write(std::uint32_t address, std::uint32_t value, const std::uint32_t* ram = nullptr);
    int spu_write(std::uint32_t address, std::uint32_t value);
    std::uint32_t spu_read(std::uint32_t address) const;
    int gpu_write(std::uint32_t address, std::uint32_t value);
    int execute_dma_channel(std::uint32_t channel,
                            const std::uint32_t* ram);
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
        std::uint32_t height);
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
    std::uint32_t mix_spu(
        std::int16_t* left,
        std::int16_t* right,
        std::size_t frame_count);
};

}
