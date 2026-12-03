#ifndef ANYPS1_HOST_TIMING_H
#define ANYPS1_HOST_TIMING_H

#include <stdint.h>

namespace anyps1 {

struct HostTiming {
    static constexpr uint32_t native_frame_cycles = 262144u;
};

}

#endif
