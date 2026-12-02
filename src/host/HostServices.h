#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include "host/NativeMediaRuntime.h"
#include "host/InterruptRuntime.h"
#include "input/Input.h"

namespace anyps1 {

enum class HostServiceKind {
    Console,
    File,
    Input,
    Audio,
    Video,
    VulkanFramebuffer,
    CdRom,
    Timers,
    Controllers,
    MemoryCard,
    Spu,
    Dma,
    Interrupt,
    Cache,
    Peripheral
};

struct HostServiceMapping {
    HostServiceKind kind = HostServiceKind::Console;
    std::string ps1_service;
    std::string native_service;
    bool implemented = false;
};

HostServiceMapping map_host_service(HostServiceKind kind);

enum class HostExitCode : int {
    Success = 0,
    UnsupportedInstruction = 16,
    UnsupportedHostService = 17,
    HostRuntimeError = 18,
};

std::string host_exit_log(HostExitCode code);

enum class Ps1FileCallKind {
    Unsupported,
    Open,
    Read,
    Seek,
    Write,
    Close,
};

struct Ps1FileCallPlan {
    Ps1FileCallKind kind = Ps1FileCallKind::Unsupported;
    std::uint32_t a0_vector = 0;
    int linux_syscall = -1;
    const char* windows_function = nullptr;
};

Ps1FileCallPlan map_ps1_file_call(std::uint32_t vector);

enum class Ps1BiosCallKind {
    Unsupported,
    InitHeap,
    A0SetMemSize,
    A0Setjmp,
    A0CdRemove,
    A0Printf,
    A0GpuCw,
    A0Strcmp,
    A0Strncmp,
    A0Strcpy,
    A0FileOpen,
    A0FileSeek,
    A0FileRead,
    A0FileWrite,
    A0FileClose,
    A0Memcpy,
    A0Bzero,
    A0LoadExec,
    A0FlushCache,
    A0Init96,
    A0InitBu,
    A0Unknown,
    B0Alloc,
    B0Free,
    B0InitTimer,
    B0GetTimer,
    B0EnableTimer,
    B0DisableTimer,
    B0RestartTimer,
    B0DeliverEvent,
    B0OpenEvent,
    B0CloseEvent,
    B0WaitEvent,
    B0TestEvent,
    B0EnableEvent,
    B0DisableEvent,
    B0InitPad,
    B0StartPad,
    B0StopPad,
    B0PadInitDirect,
    B0PadReceive,
    B0ReturnFromException,
    B0ResetEntryInt,
    B0FileOpen,
    B0FileSeek,
    B0FileRead,
    B0FileWrite,
    B0FileClose,
    B0FileIoctl,
    B0Exit,
    B0Isatty,
    B0Getc,
    B0Putc,
    B0Getchar,
    B0Putchar,
    B0Gets,
    B0Puts,
    B0Chdir,
    B0Format,
    B0FirstFile,
    B0NextFile,
    B0Rename,
    B0EraseCard,
    B0AllowNewCard,
    B0Undelete,
    B0AddDevice,
    B0RemoveDevice,
    B0PrintInstalledDevices,
    B0CardInfoSubfunc,
    B0WriteCardSector,
    B0ReadCardSector,
    B0Krom2RawAdd,
    B0Krom2Offset,
    B0GetLastError,
    B0GetLastFileError,
    B0GetC0Table,
    B0GetB0Table,
    B0UnDeliverEvent,
    B0SystemError,
    B0ChangeClearPad,
    B0CardChan,
    B0TestDevice,
    B0CardStatus,
    B0CardWait,
    B0SystemError52,
    B0SystemError5A,
    B0InitCard,
    B0StartCard,
    B0StopCard,
    B0BuInit,
    B0HookEntryInt,
    B0CdInit,
    C0InitRCnt,
    C0InitException,
    C0SysEnqIntRP,
    C0SysDeqIntRP,
    C0GetFreeEvCbSlot,
    C0GetFreeTcbSlot,
    C0ExceptionHandler,
    C0InstallExceptionHandlers,
    C0SysInitMemory,
    C0SysInitKernelVariables,
    C0ChangeClearRCnt,
    C0SystemError,
    C0InitDefInt,
    C0SetIrqAutoAck,
    C0InstallDevices,
    C0FlushStdInOutPut,
    C0IoAbort,
    C0SetCardFindMode,
    C0KernelRedirect,
    C0AdjustA0Table,
    C0GetCardFindMode
};

struct Ps1BiosCallPlan {
    Ps1BiosCallKind kind = Ps1BiosCallKind::Unsupported;
    std::uint32_t vector = 0;
    std::uint32_t function = 0;
};

enum class Ps1BiosSemanticState {
    Unsupported,
    Stubbed,
    Implemented
};

struct Ps1BiosSemanticPlan {
    Ps1BiosCallKind kind = Ps1BiosCallKind::Unsupported;
    Ps1BiosSemanticState state = Ps1BiosSemanticState::Unsupported;
    const char* semantics = "unsupported";
};

enum class Ps1BiosEffect {
    None,
    SetV0,
    SetV0MinusOne,
    SaveContext,
    RestoreException,
    HookInterrupt,
    ResetInterrupt,
    InitializeHeap,
    InitializeCard,
    InitializeDevice96,
    InitializeBu,
    InitializePad,
    InitializeTimer,
    EnableTimer,
    DisableTimer,
    CompareString,
    CopyString,
    CopyMemory,
    ZeroMemory,
    LoadExecutable,
    FlushCache,
    RemoveCd,
    WriteGpu
};

struct Ps1BiosExecutionPlan {
    Ps1BiosCallKind kind = Ps1BiosCallKind::Unsupported;
    Ps1BiosEffect effect = Ps1BiosEffect::None;
    std::uint32_t result_value = 0;
};

Ps1BiosCallPlan map_ps1_bios_call(
    std::uint32_t vector,
    std::uint32_t function);

bool is_supported_ps1_bios_call(
    std::uint32_t vector,
    std::uint32_t function);

Ps1BiosSemanticPlan describe_ps1_bios_call(
    std::uint32_t vector,
    std::uint32_t function);

Ps1BiosExecutionPlan build_ps1_bios_execution_plan(
    std::uint32_t vector,
    std::uint32_t function);

template<class Output,
         class EmitStart,
         class EmitFunction,
         class EmitFallback>
void emit_ps1_bios_dispatch(
    Output& output,
    std::uint32_t vector,
    EmitStart&& emit_start,
    EmitFunction&& emit_function,
    EmitFallback&& emit_fallback)
{
    emit_start(output, vector);
    for (std::uint32_t function = 0u; function <= 0xFFu; ++function) {
        if (!is_supported_ps1_bios_call(vector, function)) continue;
        emit_function(output, vector, function);
    }
    emit_fallback(output, vector);
}

class NativeFileRuntime {
public:
    NativeFileRuntime();
    ~NativeFileRuntime();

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
    Impl* impl_;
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

bool is_supported_bios_vector(std::uint32_t vector);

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

class SdlHostRuntime {
public:
    SdlHostRuntime();
    ~SdlHostRuntime();

    bool initialize(
        const std::string& title,
        std::uint32_t width,
        std::uint32_t height,
        std::string& error);
    bool poll_events(std::string& error);
    bool should_close() const;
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
    void shutdown();

private:
    struct Impl;
    Impl* impl_;
};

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
    bool poll(Ps1InputState& input, std::string& error);
    bool present_framebuffer(
        const std::uint32_t* pixels,
        std::uint32_t width,
        std::uint32_t height,
        std::string& error);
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
    void close_memory_card(int slot);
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
        const std::string& bin_path,
        bool mode2,
        std::string& error);
    bool read_disc(
        std::uint32_t lba,
        std::uint8_t* data,
        std::size_t size,
        std::string& error);
    void close_disc();
    std::string structured_exit_log(HostExitCode code) const;
    std::uint32_t controller_state() const;
    void set_controller_state(std::uint32_t buttons);
    std::uint32_t read(std::uint32_t address);
    int write(std::uint32_t address, std::uint32_t value);
    int spu_write(std::uint32_t address, std::uint32_t value);
    std::uint32_t spu_read(std::uint32_t address);
    int gpu_write(std::uint32_t address, std::uint32_t value);
    std::uint32_t mmio_read(std::uint32_t address);
    int mmio_write(std::uint32_t address, std::uint32_t value, const std::uint32_t* ram = nullptr);
    int dma_execute(const std::uint32_t* ram);
    int tick(std::uint32_t cycles);
    std::uint32_t frame_count() const;
    std::uint32_t presented_frame_count() const;
    std::uint32_t changed_frame_count() const;
    std::uint64_t presented_frame_checksum() const;
    std::uint32_t vblank_count() const;
    std::uint64_t queued_audio_samples() const;
    std::uint32_t gpu_command_count() const;
    std::uint32_t gpu_dma_count() const;
    std::uint32_t gpu_vram_write_count() const;
    std::uint32_t spu_write_count() const;
    std::uint32_t cd_write_count() const;
    std::uint64_t audio_output_frame_count() const;
    std::uint64_t audio_output_checksum() const;
    std::uint32_t audio_output_peak() const;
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
    Impl* impl_;
};

extern "C" {
int anyps1_host_loop_init(const char* title);
int anyps1_host_loop_poll();
int anyps1_host_loop_present(
    const std::uint32_t* pixels,
    std::uint32_t width,
    std::uint32_t height);
std::uint32_t anyps1_host_loop_controller_state();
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
int anyps1_host_loop_tick(std::uint32_t cycles);
int anyps1_host_loop_plan_interrupt_dispatch(
    std::uint32_t active,
    std::uint32_t interrupt_status,
    std::uint32_t interrupt_mask,
    std::uint32_t cop0_status,
    std::uint32_t irq_buffer,
    std::uint32_t delay_remaining);
void anyps1_host_loop_trace_irq_entry(std::uint32_t count);
void anyps1_host_loop_trace_runtime_gap(
    std::uint32_t status,
    std::uint32_t source_pc,
    std::uint32_t target_register,
    std::uint32_t target_value,
    std::uint32_t stack_depth);
void anyps1_host_loop_trace_bios_gap(
    std::uint32_t status,
    std::uint32_t source_pc,
    std::uint32_t vector,
    std::uint32_t function);
void anyps1_host_loop_trace_mmio_store(
    std::uint32_t guest_pc,
    std::uint32_t address,
    std::uint32_t value);
void anyps1_host_loop_trace_ram_store(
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
std::uint32_t anyps1_host_loop_gpu_dma_count();
std::uint32_t anyps1_host_loop_gpu_vram_write_count();
void anyps1_host_loop_trace_dma_state();
void anyps1_host_loop_trace_audio_state();
void anyps1_host_loop_trace_guest_pc(std::uint32_t guest_pc);
void anyps1_host_loop_trace_termination(
    std::uint32_t kind,
    std::uint32_t guest_pc);
std::uint32_t anyps1_host_loop_spu_write_count();
std::uint32_t anyps1_host_loop_cd_write_count();
void anyps1_host_loop_remove_cd();
int anyps1_host_loop_memory_card_open(
    int slot,
    const char* path);
int anyps1_host_loop_memory_card_read(
    int slot,
    std::uint32_t block,
    std::uint32_t offset);
int anyps1_host_loop_memory_card_write(
    int slot,
    std::uint32_t block,
    std::uint32_t offset,
    std::uint32_t value);
int anyps1_host_loop_disc_open(
    const char* path,
    int mode2);
std::uint32_t anyps1_host_loop_disc_read(
    std::uint32_t lba,
    std::uint32_t offset);
void anyps1_host_loop_disc_close();
void anyps1_host_loop_memory_card_close(int slot);
int anyps1_host_loop_guest_file_open(
    const std::uint32_t* ram,
    std::uint32_t address,
    int write);
int anyps1_host_loop_guest_file_read(
    int handle,
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size);
int anyps1_host_loop_guest_file_write(
    int handle,
    const std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t size);
long anyps1_host_loop_guest_file_seek(
    int handle,
    long offset,
    int origin);
int anyps1_host_loop_guest_file_close(int handle);
int anyps1_host_loop_load_guest_executable(
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t stack_base,
    std::uint32_t stack_offset,
    std::uint32_t* state);
int anyps1_host_loop_vulkan_init(
    const char* title,
    std::uint32_t width,
    std::uint32_t height);
int anyps1_host_loop_vulkan_present();
void anyps1_host_loop_shutdown();
}

}
