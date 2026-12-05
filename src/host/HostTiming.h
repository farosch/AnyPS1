#ifndef ANYPS1_HOST_TIMING_H
#define ANYPS1_HOST_TIMING_H

#include <stdint.h>
#include "host/NativeRuntimeCore.h"

namespace anyps1 {

struct HostTiming {
    static constexpr uint32_t native_frame_cycles =
        NativeRuntimeCadence::native_frame_cycles;
};

}

#endif
