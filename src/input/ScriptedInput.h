#ifndef ANYPS1_SCRIPTED_INPUT_H
#define ANYPS1_SCRIPTED_INPUT_H

#include <stdint.h>

namespace anyps1 {

constexpr uint32_t cross_button = 1u << 14u;

inline uint32_t update_scripted_cross(
    uint32_t controller_state,
    uint32_t frame_count,
    bool enabled)
{
    if (enabled && frame_count >= 300u && frame_count < 330u) {
        return controller_state & ~cross_button;
    }
    return controller_state | cross_button;
}

}

#endif
