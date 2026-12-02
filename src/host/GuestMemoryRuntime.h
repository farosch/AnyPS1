#ifndef ANYPS1_GUEST_MEMORY_RUNTIME_H
#define ANYPS1_GUEST_MEMORY_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct GuestMemoryRuntime {
    static bool normalize_address(
        uint32_t address,
        size_t ram_size,
        uint32_t& physical)
    {
        physical = address & 0x1FFFFFFFu;
        if (physical >= 0x00800000u || ram_size == 0u) return false;
        physical %= static_cast<uint32_t>(ram_size);
        return true;
    }

    static bool normalize_span(
        uint32_t address,
        size_t size,
        size_t ram_size,
        uint32_t& physical)
    {
        return normalize_address(address, ram_size, physical) &&
            size <= ram_size - physical;
    }
};

}

#endif
