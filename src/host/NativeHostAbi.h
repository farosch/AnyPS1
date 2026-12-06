#pragma once

#include <cstdint>

namespace anyps1 {
extern "C" {
int anyps1_host_loop_init(const char* title);
int anyps1_host_loop_install_fault_diagnostics();
void anyps1_host_loop_set_external_framebuffer(int enabled);
int anyps1_host_loop_poll();
int anyps1_host_loop_present(
    const std::uint32_t* pixels,
    std::uint32_t width,
    std::uint32_t height);
std::uint32_t anyps1_host_loop_controller_state();
std::uint32_t anyps1_host_loop_bios_table(
    std::uint32_t vector,
    std::uint32_t* ram);
std::uint32_t anyps1_host_loop_bios_sys_init_memory(
    std::uint32_t* ram);
int anyps1_host_loop_pad_init(
    std::uint32_t buffer1,
    std::uint32_t size1,
    std::uint32_t buffer2,
    std::uint32_t size2);
int anyps1_host_loop_pad_start();
int anyps1_host_loop_pad_stop();
int anyps1_host_loop_pad_update(std::uint32_t* ram);
int anyps1_host_loop_spu_write(
    std::uint32_t address,
    std::uint32_t value);
std::uint32_t anyps1_host_loop_spu_read(std::uint32_t address);
int anyps1_host_loop_audio_queue(
    const std::int16_t* samples,
    std::size_t sample_count);
int anyps1_host_loop_gpu_write(
    std::uint32_t address,
    std::uint32_t value);
std::uint32_t anyps1_host_loop_mmio_read(std::uint32_t address);
int anyps1_host_loop_mmio_write(
    std::uint32_t address,
    std::uint32_t value,
    const std::uint32_t* ram);
int anyps1_host_loop_mmio_write_scratchpad(
    std::uint32_t address,
    std::uint32_t value,
    std::uint32_t* ram,
    std::uint32_t* scratchpad);
int anyps1_host_loop_tick(std::uint32_t cycles);
int anyps1_host_loop_plan_interrupt_dispatch(
    std::uint32_t active,
    std::uint32_t interrupt_status,
    std::uint32_t interrupt_mask,
    std::uint32_t cop0_status,
    std::uint32_t irq_buffer,
    std::uint32_t delay_remaining);
std::uint32_t anyps1_host_loop_select_interrupt_stack(
    std::uint32_t hook_stack,
    std::uint32_t interrupted_stack);
std::uint32_t anyps1_host_loop_bios_event(
    std::uint32_t function,
    std::uint32_t argument0,
    std::uint32_t argument1,
    std::uint32_t argument2,
    std::uint32_t argument3);
std::uint32_t anyps1_host_loop_take_bios_event_callback(
    std::uint32_t event_class,
    std::uint32_t spec);
std::uint32_t anyps1_host_loop_take_pending_bios_event_callback();
void anyps1_host_loop_trace_irq_entry(std::uint32_t count);
void anyps1_host_loop_trace_runtime_gap(
    std::uint32_t status,
    std::uint32_t source_pc,
    std::uint32_t target_register,
    std::uint32_t target_value,
    std::uint32_t stack_depth);
void anyps1_host_loop_trace_indirect_call(
    std::uint32_t guest_pc,
    std::uint32_t target_register,
    std::uint32_t target_value,
    const std::uint32_t* registers,
    const std::uint32_t* ram,
    std::uint32_t stack_depth);
void anyps1_host_loop_trace_guest_call(
    std::uint32_t guest_pc,
    std::uint32_t target,
    std::uint32_t return_address);
void anyps1_host_loop_trace_guest_return(
    std::uint32_t guest_pc,
    std::uint32_t target);
int anyps1_host_loop_install_disc_manifest(
    std::uint32_t disc,
    const char* manifest,
    std::uint32_t size);
void anyps1_host_loop_trace_irq_hook(
    std::uint32_t phase,
    std::uint32_t buffer,
    std::uint32_t target,
    std::uint32_t stack,
    std::uint32_t global);
void anyps1_host_loop_trace_bios_gap(
    std::uint32_t status,
    std::uint32_t source_pc,
    std::uint32_t vector,
    std::uint32_t function);
void anyps1_host_loop_trace_bios_stub(
    std::uint32_t vector,
    std::uint32_t function);
void anyps1_host_loop_trace_bios_call(
    std::uint32_t vector,
    std::uint32_t function,
    const std::uint32_t* registers);
void anyps1_host_loop_trace_bios_result(
    std::uint32_t vector,
    std::uint32_t function,
    std::uint32_t result);
void anyps1_host_loop_trace_mmio_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value,
    std::uint32_t guest_ra);
void anyps1_host_loop_trace_ram_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value);
void anyps1_host_loop_trace_ram_load(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value);
std::uint32_t anyps1_host_loop_frame_count();
std::uint32_t anyps1_host_loop_presented_frame_count();
std::uint32_t anyps1_host_loop_changed_frame_count();
std::uint64_t anyps1_host_loop_presented_frame_checksum();
std::uint32_t anyps1_host_loop_vblank_count();
std::uint64_t anyps1_host_loop_queued_audio_samples();
std::uint64_t anyps1_host_loop_audio_output_frames();
std::uint64_t anyps1_host_loop_audio_output_checksum();
std::uint32_t anyps1_host_loop_audio_output_peak();
std::uint32_t anyps1_host_loop_gpu_command_count();
std::uint32_t anyps1_host_loop_dma_write_count();
std::uint32_t anyps1_host_loop_gpu_vram_write_count();
void anyps1_host_loop_trace_dma_state();
void anyps1_host_loop_trace_audio_state();
void anyps1_host_loop_trace_gpu_state();
void anyps1_host_loop_trace_guest_pc(
    std::uint32_t guest_pc,
    const std::uint32_t* registers);
void anyps1_host_loop_trace_termination(
    std::uint32_t kind,
    std::uint32_t guest_pc);
std::uint32_t anyps1_host_loop_spu_write_count();
std::uint32_t anyps1_host_loop_cd_write_count();
void anyps1_host_loop_remove_cd();
int anyps1_host_loop_memory_card_open(int slot, const char* path);
int anyps1_host_loop_memory_card_read(
    int slot, std::uint32_t block, std::uint32_t offset);
int anyps1_host_loop_memory_card_write(
    int slot, std::uint32_t block, std::uint32_t offset,
    std::uint32_t value);
int anyps1_host_loop_disc_open(const char* path, int mode2);
std::uint32_t anyps1_host_loop_disc_read(
    std::uint32_t lba, std::uint32_t offset);
void anyps1_host_loop_disc_close();
void anyps1_host_loop_memory_card_close(int slot);
int anyps1_host_loop_memory_card_bios(
    std::uint32_t function,
    const std::uint32_t* registers,
    std::uint32_t* ram);
std::uint32_t anyps1_host_loop_bios_init_heap(
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size);
int anyps1_host_loop_guest_file_open(
    const std::uint32_t* ram, std::uint32_t address, int write);
int anyps1_host_loop_guest_file_read(
    int handle, std::uint32_t* ram, std::uint32_t address,
    std::uint32_t size);
int anyps1_host_loop_guest_file_write(
    int handle, const std::uint32_t* ram, std::uint32_t address,
    std::uint32_t size);
long anyps1_host_loop_guest_file_seek(
    int handle, long offset, int origin);
int anyps1_host_loop_guest_file_close(int handle);
int anyps1_host_loop_load_guest_executable(
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t stack_base,
    std::uint32_t stack_offset,
    std::uint32_t* state);
int anyps1_host_loop_vulkan_init(
    const char* title, std::uint32_t width, std::uint32_t height);
int anyps1_host_loop_vulkan_present();
void anyps1_host_loop_shutdown();
}
}
