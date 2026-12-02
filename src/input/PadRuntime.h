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
};

}
#endif
