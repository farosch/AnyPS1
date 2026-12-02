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
            timer_mode[timer] = value;
            timer_clock_remainder[timer] = 0u;
        } else if (offset == 8u) {
            timer_target[timer] = value & 0xFFFFu;
        }
        return 0;
    }

    void tick(uint32_t cycles)
    {
        timer_cycles += cycles;
        for (uint32_t timer = 0u; timer < 3u; ++timer) {
            const uint32_t clock_source =
                (timer_mode[timer] >> 8u) & 3u;
            uint32_t divisor = 1u;
            if (timer == 0u && clock_source != 0u)
                divisor = 8u;
            else if (timer == 1u && clock_source != 0u)
                divisor = 2146u;
            else if (timer == 2u && clock_source >= 2u)
                divisor = 8u;

            const uint64_t elapsed =
                static_cast<uint64_t>(
                    timer_clock_remainder[timer]) + cycles;
            timer_current[timer] =
                (timer_current[timer] +
                 static_cast<uint32_t>(
                     elapsed / divisor)) & 0xFFFFu;
            timer_clock_remainder[timer] =
                static_cast<uint32_t>(elapsed % divisor);
            if (timer_target[timer] != 0u &&
                timer_current[timer] >= timer_target[timer])
                timer_mode[timer] |= 0x800u;
        }
    }
};

}
#endif
