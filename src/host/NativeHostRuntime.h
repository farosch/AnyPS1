#pragma once

#include <cstddef>

#include <cstdint>

#include <memory>

#include <string>

#include "input/Input.h"
namespace anyps1 {

enum class HostExitCode : int {
    Success = 0,
    UnsupportedInstruction = 16,
    UnsupportedHostService = 17,
    HostRuntimeError = 18,
};

struct HostLoopPlan {
    bool input_polling = true;
    bool window_events = true;
    bool audio = true;
    bool framebuffer = true;
    bool vulkan = true;
    bool memory_card = true;
    bool disc = true;
    bool vblank_scheduling = true;
};

HostLoopPlan plan_native_host_loop();

class NativeHostLoopRuntime {
public:
    NativeHostLoopRuntime();
    ~NativeHostLoopRuntime();

    NativeHostLoopRuntime(const NativeHostLoopRuntime&) = delete;
    NativeHostLoopRuntime& operator=(const NativeHostLoopRuntime&) = delete;

    bool initialize(
        const std::string& title,
        std::uint32_t width,
        std::uint32_t height,
        const std::string& input_config_path,
        std::string& error);
    void install_disc_manifest(
        std::uint32_t disc,
        std::string manifest);
    bool poll(Ps1InputState& input, std::string& error);
    bool present_framebuffer(
        const std::uint32_t* pixels,
        std::uint32_t width,
        std::uint32_t height,
        std::string& error);
    void set_external_framebuffer(bool enabled);
    bool queue_audio(
        const std::int16_t* samples,
        std::size_t sample_count,
        std::string& error);
    bool should_close() const;
    bool open_memory_card(
        int slot,
        const std::string& file_path,
        std::string& error);
    bool read_memory_card(
        int slot,
        std::uint32_t block,
        std::uint8_t* data,
        std::size_t size,
        std::string& error);
    bool write_memory_card(
        int slot,
        std::uint32_t block,
        const std::uint8_t* data,
        std::size_t size,
        std::string& error);
    bool close_memory_card(int slot, std::string& error);
    int memory_card_bios(
        std::uint32_t function,
        const std::uint32_t* registers,
        std::uint32_t* ram);
    int open_guest_file(
        const std::uint32_t* ram,
        std::uint32_t address,
        bool write);
    int read_guest_file(
        int handle,
        std::uint32_t* ram,
        std::uint32_t address,
        std::size_t size);
    int write_guest_file(
        int handle,
        const std::uint32_t* ram,
        std::uint32_t address,
        std::size_t size);
    long seek_guest_file(int handle, long offset, int origin);
    int close_guest_file(int handle);
    int load_guest_executable(
        std::uint32_t* ram,
        std::uint32_t address,
        std::uint32_t stack_base,
        std::uint32_t stack_offset,
        std::uint32_t* entry,
        std::uint32_t* gp,
        std::uint32_t* sp);
    bool open_disc(
        const std::string& manifest_path,
        bool mode2,
        std::string& error);
    bool read_disc(
        std::uint32_t lba,
        std::uint8_t* data,
        std::size_t size,
        std::string& error);
    void close_disc();
    std::uint32_t disc_first_track() const;
    std::uint32_t disc_last_track() const;
    std::uint32_t disc_track_sector(std::uint32_t track) const;
    std::uint32_t disc_sector_count() const;
    std::string structured_exit_log(HostExitCode code) const;
    std::uint32_t controller_state() const;
    void set_controller_state(std::uint32_t buttons);
    int initialize_pad(
        std::uint32_t buffer1,
        std::uint32_t size1,
        std::uint32_t buffer2,
        std::uint32_t size2);
    void start_pad();
    void stop_pad();
    int update_pad(std::uint32_t* ram);
    std::uint32_t call_bios_event(
        std::uint32_t function,
        std::uint32_t argument0,
        std::uint32_t argument1,
        std::uint32_t argument2,
        std::uint32_t argument3);
    std::uint32_t take_bios_event_callback(
        std::uint32_t event_class,
        std::uint32_t spec);
    std::uint32_t take_pending_bios_event_callback();
    void reset_bios_state();
    std::uint32_t read(std::uint32_t address);
    int write(std::uint32_t address, std::uint32_t value);
    int spu_write(std::uint32_t address, std::uint32_t value);
    std::uint32_t spu_read(std::uint32_t address);
    int gpu_write(std::uint32_t address, std::uint32_t value);
    std::uint32_t mmio_read(std::uint32_t address);
    int mmio_write(
        std::uint32_t address,
        std::uint32_t value,
        std::uint32_t* ram = nullptr,
        std::uint32_t* scratchpad = nullptr);
    int tick(std::uint32_t cycles);
    std::uint32_t frame_count() const;
    std::uint32_t presented_frame_count() const;
    std::uint32_t changed_frame_count() const;
    std::uint64_t presented_frame_checksum() const;
    std::uint32_t vblank_count() const;
    std::uint64_t queued_audio_samples() const;
    std::uint32_t gpu_command_count() const;
    std::uint32_t gpu_polygon_count() const;
    std::uint32_t gpu_rectangle_count() const;
    std::uint32_t gpu_transfer_count() const;
    std::uint32_t gp1_command_count() const;
    std::uint32_t gpu_dma_block_words() const;
    std::uint32_t gpu_dma_linked_nodes() const;
    std::uint32_t gpu_vram_nonzero() const;
    std::uint64_t gpu_vram_checksum() const;
    std::uint32_t dma_write_count() const;
    std::uint32_t gpu_vram_write_count() const;
    std::uint32_t gpu_display_x() const;
    std::uint32_t gpu_display_y() const;
    std::uint32_t gpu_display_width() const;
    std::uint32_t gpu_display_height() const;
    std::uint32_t spu_write_count() const;
    std::uint32_t cd_write_count() const;
    std::uint64_t audio_output_frame_count() const;
    std::uint64_t audio_output_checksum() const;
    std::uint32_t audio_output_peak() const;
    std::uint64_t spu_dma_word_count() const;
    std::uint32_t active_spu_voice_count() const;
    std::uint32_t timer_current_value(std::uint32_t timer) const;
    std::uint32_t timer_mode_value(std::uint32_t timer) const;
    std::uint32_t timer_target_value(std::uint32_t timer) const;
    void remove_cd();
    int vulkan_init(
        const std::string& title,
        std::uint32_t width,
        std::uint32_t height,
        std::string& error);
    int vulkan_present(std::string& error);
    void shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
