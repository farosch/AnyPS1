#ifndef ANYPS1_TIMER_RUNTIME_H
#define ANYPS1_TIMER_RUNTIME_H

#include <stdint.h>

namespace anyps1 {

struct TimerRuntime {
    uint32_t timer_cycles = 0u;
    uint32_t timer_current[3]{};
    uint32_t timer_mode[3]{};
    uint32_t timer_target[3]{};
    uint32_t timer_clock_remainder[3]{};
    bool timer_irq_fired[3]{};

    static bool handles(uint32_t address)
    {
        return address >= 0x1F801100u &&
            address < 0x1F801128u;
    }

    static uint32_t timer_for(uint32_t address)
    {
        return (address - 0x1F801100u) / 0x10u;
    }

    static uint32_t register_for(uint32_t address)
    {
        return (address - 0x1F801100u) % 0x10u;
    }

    uint32_t read(uint32_t address) const
    {
        const uint32_t timer = timer_for(address);
        const uint32_t offset = register_for(address);
        if (timer >= 3u) return 0u;
        if (offset == 0u) return timer_current[timer];
        if (offset == 4u) return timer_mode[timer];
        if (offset == 8u) return timer_target[timer];
        return 0u;
    }

    int write(uint32_t address, uint32_t value)
    {
        const uint32_t timer = timer_for(address);
        const uint32_t offset = register_for(address);
        if (timer >= 3u) return 17;
        if (offset == 0u) {
            timer_current[timer] = 0u;
            timer_clock_remainder[timer] = 0u;
        } else if (offset == 4u) {
            timer_mode[timer] = value & 0x03ffu;
            timer_clock_remainder[timer] = 0u;
            timer_irq_fired[timer] = false;
        } else if (offset == 8u) {
            timer_target[timer] = value & 0xFFFFu;
        }
        return 0;
    }

    void tick(
        uint32_t cycles,
        uint32_t& interrupt_status,
        uint32_t hblank_edges = 0u,
        uint32_t dot_clock_edges = 0u)
    {
        timer_cycles += cycles;
        for (uint32_t timer = 0u; timer < 3u; ++timer) {
            const uint32_t clock_source =
                (timer_mode[timer] >> 8u) & 3u;
            uint32_t divisor = 1u;
            uint64_t increment = 0u;
            if (timer == 2u && clock_source != 0u)
                divisor = 8u;

            const uint64_t elapsed =
                static_cast<uint64_t>(
                    timer_clock_remainder[timer]) + cycles;
            if (timer == 1u && clock_source != 0u) {
                increment = hblank_edges;
            } else if (timer == 0u && clock_source != 0u) {
                increment = dot_clock_edges;
            } else {
                increment = elapsed / divisor;
            }
            const uint64_t before =
                static_cast<uint64_t>(timer_current[timer]);
            const uint64_t after = before + increment;
            const uint32_t target = timer_target[timer];
            const bool reset_on_target =
                (timer_mode[timer] & 0x0008u) != 0u;
            bool target_reached = false;
            bool overflow_reached = false;

            if (reset_on_target) {
                const uint64_t period =
                    static_cast<uint64_t>(target) + 1u;
                target_reached =
                    increment != 0u &&
                    (after + 1u) / period !=
                        (before + 1u) / period;
                timer_current[timer] =
                    static_cast<uint32_t>(after % period);
            } else {
                uint64_t distance_to_target = 0u;
                if (target != 0u) {
                    distance_to_target =
                        before < target
                            ? static_cast<uint64_t>(target) - before
                            : 0x10000u - before +
                                static_cast<uint64_t>(target);
                    target_reached =
                        distance_to_target != 0u &&
                        increment >= distance_to_target;
                }
                overflow_reached = after >= 0x10000u;
                timer_current[timer] =
                    static_cast<uint32_t>(after & 0xFFFFu);
            }

            overflow_reached =
                overflow_reached ||
                (!reset_on_target && after >= 0x10000u);
            if (target_reached) timer_mode[timer] |= 0x0800u;
            if (overflow_reached) timer_mode[timer] |= 0x1000u;
            const bool irq_event =
                (target_reached &&
                 (timer_mode[timer] & 0x0010u) != 0u) ||
                (overflow_reached &&
                 (timer_mode[timer] & 0x0020u) != 0u);
            const bool repeat_irq =
                (timer_mode[timer] & 0x0040u) != 0u;
            if (irq_event &&
                (repeat_irq || !timer_irq_fired[timer])) {
                interrupt_status |= 1u << (4u + timer);
                timer_irq_fired[timer] = true;
            }
            timer_clock_remainder[timer] =
                timer == 1u && clock_source != 0u
                    ? 0u
                    : static_cast<uint32_t>(elapsed % divisor);
        }
    }
};

}
#endif
