#pragma once

#include "host/BiosEventRuntime.h"
#include "host/GpuRenderer.h"
#include "host/JoyPort.h"
#include "host/TimerRuntime.h"

#include <stdint.h>

namespace anyps1 {

template<typename TickDma, typename CardChanged>
inline int advance_device_runtime(
    Ps1GpuRenderer& gpu,
    TimerRuntime& timer,
    JoyPort& joy,
    BiosEventRuntime& events,
    uint32_t& interrupt_status,
    uint32_t cycles,
    uint32_t video_cycles,
    uint32_t& presented_vblank_count,
    TickDma&& tick_dma,
    CardChanged&& card_changed)
{
    const uint32_t vblank_edges = gpu.tick(video_cycles);
    const int dma_status = tick_dma();
    if (dma_status != 0) return dma_status;
    joy.tick(cycles, interrupt_status);
    for (uint32_t slot = 0u; slot < 2u; ++slot) {
        const uint32_t card_spec = joy.take_card_completion(slot);
        if (card_spec) card_changed(card_spec);
    }
    timer.tick(
        cycles,
        interrupt_status,
        gpu.last_hblank_edges,
        gpu.last_dot_clock_edges);
    for (uint32_t edge = 0u; edge < vblank_edges; ++edge) {
        ++presented_vblank_count;
        events.deliver_event(0xF0000003u, 0x20u);
        events.deliver_event(0xF2000003u, 0x02u);
        interrupt_status |= 1u;
    }
    return 0;
}

}
