#ifndef ANYPS1_GUEST_FILE_RUNTIME_H
#define ANYPS1_GUEST_FILE_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

#include "host/GuestMemoryRuntime.h"

namespace anyps1 {

struct GuestFileRuntime {
    static bool is_standard_output(uint32_t handle)
    {
        return handle == 1u || handle == 2u;
    }

    static bool normalize_buffer(
        uint32_t address,
        size_t size,
        size_t ram_size,
        uint32_t& physical)
    {
        return GuestMemoryRuntime::normalize_span(
            address, size, ram_size, physical);
    }
};

}

#endif
