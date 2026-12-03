#ifndef ANYPS1_INTERRUPT_RUNTIME_H
#define ANYPS1_INTERRUPT_RUNTIME_H

#include <stdint.h>

namespace anyps1 {

inline uint32_t enter_ps1_exception_status(uint32_t status)
{
    return (status & ~0x3fu) |
        ((status << 2u) & 0x3cu);
}

inline uint32_t restore_ps1_exception_status(uint32_t status)
{
    return (status & ~0x0fu) | ((status >> 2u) & 0x0fu);
}

enum class Ps1InterruptDispatchAction : uint8_t {
    None,
    Dispatch,
    InvalidBuffer,
    InvalidDepth,
};

inline Ps1InterruptDispatchAction plan_ps1_interrupt_dispatch(
    uint32_t active,
    uint32_t interrupt_status,
    uint32_t interrupt_mask,
    uint32_t cop0_status,
    uint32_t irq_buffer,
    uint32_t delay_remaining)
{
    if (active >= 8u) return Ps1InterruptDispatchAction::InvalidDepth;
    if (delay_remaining != 0u ||
        (cop0_status & 0x401u) != 0x401u ||
        (interrupt_status & interrupt_mask) == 0u) {
        return Ps1InterruptDispatchAction::None;
    }
    if (irq_buffer == 0u) {
        return Ps1InterruptDispatchAction::None;
    }
    const uint32_t physical = irq_buffer & 0x1FFFFFFFu;
    if ((physical & 3u) != 0u ||
        physical > 0x00200000u - 48u) {
        return Ps1InterruptDispatchAction::InvalidBuffer;
    }
    return Ps1InterruptDispatchAction::Dispatch;
}

inline uint32_t select_ps1_interrupt_stack(
    uint32_t hook_stack,
    uint32_t interrupted_stack)
{
    const uint32_t hook_physical = hook_stack & 0x1FFFFFFFu;
    const uint32_t interrupted_physical =
        interrupted_stack & 0x1FFFFFFFu;
    return hook_physical < interrupted_physical
        ? hook_stack
        : interrupted_stack;
}

}

#endif
