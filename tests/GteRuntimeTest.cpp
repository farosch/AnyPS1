#include "lowering/GteRuntime.h"

#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::uint32_t cop2(std::uint32_t function)
{
    return 0x4A000000u | function;
}

std::uint32_t execute(
    std::uint32_t instruction,
    std::uint32_t (&data)[32],
    std::uint32_t (&control)[32])
{
    return static_cast<std::uint32_t>(
        anyps1_gte_execute(instruction, data, control));
}

void identity(std::uint32_t (&control)[32])
{
    control[0] = 0x00001000u;
    control[1] = 0u;
    control[2] = 0x00001000u;
    control[3] = 0u;
    control[4] = 0x00001000u;
    control[5] = 0u;
    control[6] = 0u;
    control[7] = 0u;
}

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

}

int main()
{
    std::uint32_t data[32]{};
    std::uint32_t control[32]{};
    identity(control);

    data[0] = 0x00020001u;
    data[1] = 3u;
    control[26] = 100u;
    require(execute(cop2(0x01u) | (1u << 19), data, control) == 1,
            "RTPS failed");
    require(data[9] == 1u && data[10] == 2u && data[11] == 3u,
            "RTPS SF scaling failed");
    require(data[14] == 0x00420021u && data[19] == 3u,
            "RTPS projection/FIFO failed");

    data[0] = 0x00c80064u;
    data[1] = 100u;
    require(execute(cop2(0x01u), data, control) == 1,
            "RTPS without SF failed");
    require((control[31] & (1u << 22)) != 0u &&
                (control[31] & (1u << 31)) != 0u,
            "IR saturation and error accumulation failed");
    require(data[9] == 32767u, "signed 16-bit saturation failed");

    data[0] = 5u;
    data[1] = 0u;
    control[26] = 100u;
    require(execute(cop2(0x01u), data, control) == 1,
            "divide-zero RTPS failed");
    require((control[31] & (1u << 15)) != 0u,
            "divide overflow flag missing");

    data[9] = 2u;
    data[10] = 3u;
    data[11] = 4u;
    require(execute(cop2(0x0cu), data, control) == 1 &&
                data[9] == 1u &&
                static_cast<std::int32_t>(data[10]) == -2 &&
                data[11] == 1u,
            "OP cross product failed");

    control[0] = 0x7fff7fffu;
    control[1] = 0x00007fffu;
    control[2] = 0x7fff7fffu;
    control[3] = 0x00007fffu;
    control[4] = 0x7fff7fffu;
    control[5] = 0x7fffffffu;
    control[6] = 0x7fffffffu;
    control[7] = 0x7fffffffu;
    data[0] = 0x7fff7fffu;
    data[1] = 0x7fffu;
    require(execute(cop2(0x12u), data, control) == 1,
            "hardware-edge MVMVA failed");
    require((control[31] &
                 ((1u << 19) | (1u << 20) | (1u << 21))) != 0u &&
                (control[31] & (1u << 31)) != 0u,
            "MAC positive overflow was not accumulated");

    identity(control);
    data[0] = 0xffff0001u;
    data[1] = 0u;
    data[6] = 0u;
    control[26] = 100u;
    require(execute(cop2(0x01u) | (1u << 19), data, control) == 1 &&
                data[14] == 0xfc0003ffu,
            "RTPS zero-depth division saturation failed");
    require((control[31] & (1u << 15)) != 0u &&
                (control[31] & (1u << 14)) != 0u,
            "RTPS division error flags missing");

    data[8] = 4096u;
    data[9] = data[10] = data[11] = 4096u;
    data[6] = 0x00408020u;
    require(execute(cop2(0x3du), data, control) == 1 &&
                (data[22] & 0x00ffffffu) == 0x00ffffffu,
            "GPF RGB saturation failed");
    require((control[31] &
                 ((1u << 25) | (1u << 26) | (1u << 27))) != 0u &&
                (control[31] & (1u << 31)) != 0u,
            "GPF RGB overflow flags missing");

    data[2] = 0x00060005u;
    data[3] = 7u;
    const std::uint32_t mvmva =
        cop2(0x12u) | (1u << 19) | (3u << 13) | (1u << 15);
    require(execute(mvmva, data, control) == 1 &&
                data[9] == 5u && data[10] == 6u && data[11] == 7u,
            "MVMVA vector/translation selection failed");

    data[8] = 2048u;
    data[9] = 100u;
    data[10] = 200u;
    data[11] = 300u;
    control[21] = 1000u;
    control[22] = 1400u;
    control[23] = 1700u;
    require(execute(cop2(0x11u), data, control) == 1 &&
                data[9] == 550u && data[10] == 800u &&
                data[11] == 1000u,
            "INTPL far-color interpolation failed");

    data[12] = data[13] = data[14] = 0u;
    data[16] = 10u;
    data[17] = 20u;
    data[18] = 30u;
    data[19] = 40u;
    control[26] = 20u;
    data[0] = 0x00010001u;
    data[1] = 10u;
    require(execute(cop2(0x01u) | (1u << 19), data, control) == 1,
            "FIFO first projection failed");
    data[0] = 0x00020002u;
    data[1] = 20u;
    require(execute(cop2(0x01u) | (1u << 19), data, control) == 1,
            "FIFO second projection failed");
    require(data[12] == 0u && data[13] == 0x00020002u &&
                data[14] == 0x00020002u &&
                data[16] == 30u && data[17] == 40u &&
                data[18] == 10u && data[19] == 20u,
            "SXY/SZ FIFO ordering failed");

    data[9] = 100u;
    data[10] = static_cast<std::uint32_t>(-200);
    data[11] = 300u;
    require(execute(cop2(0x28u) | (1u << 19), data, control) == 1 &&
                data[9] == 2u && data[10] == 9u && data[11] == 21u,
            "SQR fixed-point result failed");

    identity(control);
    data[0] = 0x1000u;
    data[1] = 0u;
    data[6] = 0x808080u;
    control[8] = 0x1000u;
    control[10] = 0x1000u;
    control[12] = 0x1000u;
    control[13] = 0u;
    control[14] = 0u;
    control[15] = 0u;
    control[16] = 0x1000u;
    control[17] = 0x20000000u;
    control[18] = 0u;
    control[19] = 0x3000u;
    control[20] = 0u;
    control[21] = 0x00007000u;
    control[22] = 0x00006000u;
    control[23] = 0x00005000u;
    require(execute(cop2(0x1eu) | (1u << 19), data, control) == 1,
            "NCS failed");
    require(data[22] == 0x181008u,
            "NCS skipped the color matrix or used the wrong normal");
    require(data[9] == 128u && data[10] == 256u &&
                data[11] == 384u,
            "NCS color-matrix result failed");
    require(execute(cop2(0x1bu) | (1u << 19), data, control) == 1 &&
                data[22] == 0x181008u,
            "NCCS incorrectly included far-color depth terms");

    data[16] = 100u;
    data[17] = 200u;
    data[18] = 300u;
    control[29] = 0x1000u;
    require(execute(cop2(0x2du), data, control) == 1 &&
                data[7] == 600u,
            "AVSZ3 failed");
    data[19] = 400u;
    control[30] = 0x1000u;
    require(execute(cop2(0x2eu), data, control) == 1 &&
                data[7] == 1000u,
            "AVSZ4 failed");

    require(execute(cop2(0x06u), data, control) == 1,
            "NCLIP failed");
    const std::uint32_t supported[] = {
        0x01u, 0x06u, 0x0cu, 0x10u, 0x11u, 0x12u, 0x13u,
        0x14u, 0x16u, 0x1bu, 0x1cu, 0x1du, 0x1eu, 0x1fu,
        0x20u, 0x28u, 0x29u, 0x2au, 0x2bu, 0x2du, 0x2eu,
        0x30u, 0x3du, 0x3eu, 0x3fu
    };
    for (std::uint32_t function : supported) {
        require(execute(cop2(function), data, control) == 1,
                "supported GTE instruction rejected");
    }
    require(execute(0xffffffffu, data, control) == 0,
            "unknown GTE instruction accepted");
    return 0;
}
