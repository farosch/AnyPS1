#ifndef ANYPS1_NATIVE_RUNTIME_CORE_H
#define ANYPS1_NATIVE_RUNTIME_CORE_H

#include <stdint.h>

namespace anyps1 {

enum class NativeMmioDevice {
    Unsupported,
    CacheControl,
    MemoryControl,
    RamSize,
    Joy,
    Timer,
    Cd,
    Interrupt,
    Dma,
    Gpu,
    Mdec,
    Spu,
    RawMmio,
};

inline NativeMmioDevice classify_native_mmio(uint32_t address)
{
    if (address == 0x1FFE0130u) return NativeMmioDevice::CacheControl;
    if (address >= 0x1F801000u && address <= 0x1F801020u &&
        (address & 3u) == 0u) {
        return NativeMmioDevice::MemoryControl;
    }
    if (address == 0x1F801060u) return NativeMmioDevice::RamSize;
    if (address >= 0x1F801040u && address < 0x1F801050u) {
        return NativeMmioDevice::Joy;
    }
    if (address >= 0x1F801100u && address < 0x1F801128u) {
        return NativeMmioDevice::Timer;
    }
    if (address >= 0x1F801800u && address <= 0x1F801803u) {
        return NativeMmioDevice::Cd;
    }
    if (address == 0x1F801070u || address == 0x1F801074u) {
        return NativeMmioDevice::Interrupt;
    }
    if ((address >= 0x1F801080u && address <= 0x1F8010F4u)) {
        return NativeMmioDevice::Dma;
    }
    if (address == 0x1F801810u || address == 0x1F801814u) {
        return NativeMmioDevice::Gpu;
    }
    if (address == 0x1F801820u || address == 0x1F801824u) {
        return NativeMmioDevice::Mdec;
    }
    if (address >= 0x1F801C00u && address < 0x1F801E00u) {
        return NativeMmioDevice::Spu;
    }
    if (address >= 0x1F800000u && address < 0x1F802000u) {
        return NativeMmioDevice::RawMmio;
    }
    return NativeMmioDevice::Unsupported;
}

struct NativeRuntimeCadence {
    static constexpr uint32_t host_slice_cycles = 1024u;
    static constexpr uint32_t native_frame_cycles = 262144u;
    static constexpr uint32_t presentation_cycles = 524288u;
    static constexpr uint32_t fast_headless_cycles = 525312u;

    static uint32_t device_cycles(bool headless, bool fast_headless)
    {
        return headless && fast_headless
            ? fast_headless_cycles
            : host_slice_cycles;
    }
};

template<uint32_t Capacity>
struct NativeTraceRing {
    uint32_t index = 0u;
    uint32_t count = 0u;

    uint32_t record()
    {
        const uint32_t slot = index;
        index = (index + 1u) % Capacity;
        if (count < Capacity) ++count;
        return slot;
    }
};

inline uint32_t record_native_trace_ring(
    uint32_t& index,
    uint32_t& count,
    uint32_t capacity)
{
    const uint32_t slot = index;
    index = (index + 1u) % capacity;
    if (count < capacity) ++count;
    return slot;
}

}

#endif
