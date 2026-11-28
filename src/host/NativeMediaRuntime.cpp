#include "host/NativeMediaRuntime.h"

#include <cstring>

namespace anyps1 {

void NativeMediaRuntime::set_controller_state(std::uint32_t buttons)
{
    controller_buttons = buttons;
}

std::uint32_t NativeMediaRuntime::read(std::uint32_t address) const
{
    (void)address;
    return 0u;
}

int NativeMediaRuntime::write(std::uint32_t address, std::uint32_t value)
{
    (void)value;
    if (address == 0x1F801810u || address == 0x1F801814u) {
        ++gpu_command_count;
        return 0;
    }
    return 17;
}

int NativeMediaRuntime::spu_write(std::uint32_t address, std::uint32_t value)
{
    (void)address;
    (void)value;
    ++spu_write_count;
    return 0;
}

std::uint32_t NativeMediaRuntime::spu_read(std::uint32_t address) const
{
    (void)address;
    return 0u;
}

int NativeMediaRuntime::gpu_write(std::uint32_t address, std::uint32_t value)
{
    (void)value;
    if (address == 0x1F801810u || address == 0x1F801814u) {
        ++gpu_command_count;
        return 0;
    }
    return 17;
}

int NativeMediaRuntime::tick(std::uint32_t cycles)
{
    timer_cycles += cycles;
    frame_cycles += cycles;
    while (frame_cycles >= 1024u) {
        frame_cycles -= 1024u;
        ++presented_vblank_count;
    }
    return 0;
}

const std::uint16_t* NativeMediaRuntime::gpu_vram_data() const
{
    return gpu_vram.data();
}

std::uint32_t NativeMediaRuntime::gpu_vram_write_count_value() const
{
    return gpu_vram_write_count;
}

std::uint32_t NativeMediaRuntime::gpu_command_count_value() const
{
    return gpu_command_count;
}

std::uint32_t NativeMediaRuntime::gpu_dma_count_value() const
{
    return gpu_dma_count;
}

std::uint32_t NativeMediaRuntime::spu_write_count_value() const
{
    return spu_write_count;
}

std::uint32_t NativeMediaRuntime::mix_spu(
    std::int16_t* left,
    std::int16_t* right,
    std::size_t frame_count)
{
    if (left == nullptr || right == nullptr) return 0u;
    std::memset(left, 0, frame_count * sizeof(*left));
    std::memset(right, 0, frame_count * sizeof(*right));
    return 0u;
}

}
