#ifndef ANYPS1_PAD_RUNTIME_H
#define ANYPS1_PAD_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct PadRuntime {
    uint32_t buffer[2]{};
    uint32_t capacity[2]{};
    bool active = false;

    int initialize(
        uint32_t buffer1,
        uint32_t size1,
        uint32_t buffer2,
        uint32_t size2)
    {
        if ((buffer1 & 0x3u) != 0u ||
            (buffer2 & 0x3u) != 0u ||
            (buffer1 & 0x1FFFFFFFu) >= 0x00200000u ||
            (buffer2 & 0x1FFFFFFFu) >= 0x00200000u ||
            size1 < 4u ||
            size2 < 4u) {
            return 17;
        }
        buffer[0] = buffer1;
        capacity[0] = size1;
        buffer[1] = buffer2;
        capacity[1] = size2;
        return 0;
    }

    void start()
    {
        active = true;
    }

    void stop()
    {
        active = false;
    }

    int update(uint8_t* ram, uint32_t buttons)
    {
        if (!active || ram == 0) return 0;
        for (uint32_t port = 0u; port < 2u; ++port) {
            const uint32_t address = buffer[port] & 0x1FFFFFFFu;
            if (buffer[port] == 0u || capacity[port] < 4u)
                continue;
            if (address > 0x00200000u - 4u) return 17;
            ram[address] = 0u;
            ram[address + 1u] = 0x41u;
            ram[address + 2u] =
                static_cast<uint8_t>(buttons);
            ram[address + 3u] =
                static_cast<uint8_t>(buttons >> 8u);
        }
        return 0;
    }

    int update(
        uint8_t* ram,
        uint32_t buttons_value,
        int16_t right_x,
        int16_t right_y,
        int16_t left_x,
        int16_t left_y,
        bool analog = false)
    {
        if (!active || ram == 0) return 0;
        for (uint32_t port = 0u; port < 2u; ++port) {
            const uint32_t address = buffer[port] & 0x1FFFFFFFu;
            const uint32_t required =
                analog ? 8u : 4u;
            if (buffer[port] == 0u || capacity[port] < required)
                continue;
            if (address > 0x00200000u - required) return 17;
            ram[address] = 0u;
            ram[address + 1u] = analog ? 0x73u : 0x41u;
            ram[address + 2u] =
                static_cast<uint8_t>(buttons_value);
            ram[address + 3u] =
                static_cast<uint8_t>(buttons_value >> 8u);
            if (analog) {
                const auto axis = [](int16_t value) {
                    return static_cast<uint8_t>(
                        static_cast<uint32_t>(
                            static_cast<int32_t>(value) + 32768) >> 8u);
                };
                ram[address + 4u] = axis(right_x);
                ram[address + 5u] = axis(right_y);
                ram[address + 6u] = axis(left_x);
                ram[address + 7u] = axis(left_y);
            }
        }
        return 0;
    }
};

}
#endif
