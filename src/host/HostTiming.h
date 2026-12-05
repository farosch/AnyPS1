#ifndef ANYPS1_HOST_TIMING_H
#define ANYPS1_HOST_TIMING_H

#include <stdint.h>
#include "host/NativeRuntimeCore.h"

namespace anyps1 {

struct HostTiming {
    static constexpr uint32_t ntsc_scanline_cycles = 3413u;
    static constexpr uint32_t ntsc_scanlines = 263u;
    static constexpr uint32_t ntsc_active_scanlines = 240u;
    static constexpr uint32_t pal_scanline_cycles = 3406u;
    static constexpr uint32_t pal_scanlines = 314u;
    static constexpr uint32_t pal_active_scanlines = 256u;
    static constexpr uint32_t ntsc_frame_cycles =
        ntsc_scanline_cycles * ntsc_scanlines;
    static constexpr uint32_t pal_frame_cycles =
        pal_scanline_cycles * pal_scanlines;
    static constexpr uint32_t native_frame_cycles = ntsc_frame_cycles;
};

}

#endif
