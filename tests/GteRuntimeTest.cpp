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
    require(data[14] == 0x00030001u && data[19] == 3u,
            "RTPS projection/FIFO failed");
    require((control[31] & (1u << 17)) != 0u,
            "RTPS reciprocal-overflow flag missing");

    data[0] = 0x00400020u;
    data[1] = 10u;
    identity(control);
    control[26] = 10u;
    require(execute(cop2(0x01u) | (1u << 19), data, control) == 1 &&
                data[14] == 0x00400020u &&
                (control[31] & (1u << 17)) == 0u,
            "RTPS normal reciprocal range used the wrong projection scale");

    data[0] = 0xffff0001u;
    data[1] = 0xffffu;
    identity(control);
    control[26] = 100u;
    require(execute(
                cop2(0x01u) | (1u << 19) | (1u << 10),
                data, control) == 1 &&
                data[9] == 1u && data[10] == 0u &&
                data[11] == 0u,
            "RTPS LM mode was not applied");

    data[0] = 0u;
    data[1] = 0u;
    identity(control);
    control[7] = 4096u;
    control[26] = 100u;
    control[27] = 10u;
    control[28] = 20u;
    require(execute(cop2(0x01u), data, control) == 1 &&
                data[19] == 4096u &&
                data[24] == 16020u && data[8] == 3u,
            "RTPS SF=0 screen-depth FIFO used IR3 instead of MAC3>>12");
    control[7] = 0u;
    control[27] = 0u;
    control[28] = 0u;

    data[0] = 0x00c80064u;
    data[1] = 100u;
    require(execute(cop2(0x01u), data, control) == 1,
            "RTPS without SF failed");
    require((control[31] & (1u << 24)) != 0u &&
                (control[31] & (1u << 31)) != 0u,
            "IR saturation and error accumulation failed");
    require(data[9] == 32767u, "signed 16-bit saturation failed");

    data[0] = 5u;
    data[1] = 0u;
    control[26] = 100u;
    require(execute(cop2(0x01u), data, control) == 1,
            "divide-zero RTPS failed");
    require((control[31] & (1u << 17)) != 0u,
            "divide overflow flag missing");

    data[9] = 2u;
    data[10] = 3u;
    data[11] = 4u;
    require(execute(cop2(0x0cu) | (1u << 19), data, control) == 1 &&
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
                 ((1u << 28) | (1u << 29) | (1u << 30))) != 0u &&
                (control[31] & (1u << 31)) != 0u,
            "MAC positive overflow was not accumulated");

    identity(control);
    data[0] = 0xffff0001u;
    data[1] = 0u;
    data[6] = 0u;
    control[26] = 100u;
    require(execute(cop2(0x01u) | (1u << 19), data, control) == 1 &&
                data[14] == 0xfffe0001u,
            "RTPS zero-depth division saturation failed");
    require((control[31] & (1u << 17)) != 0u,
            "RTPS division error flags missing");

    data[8] = 4096u;
    data[9] = data[10] = data[11] = 4096u;
    data[6] = 0x00408020u;
    require(execute(cop2(0x3du) | (1u << 19), data, control) == 1 &&
                (data[22] & 0x00ffffffu) == 0x00ffffffu,
            "GPF RGB saturation failed");
    require((control[31] &
                 ((1u << 19) | (1u << 20) | (1u << 21))) != 0u &&
                (control[31] & (1u << 31)) != 0u,
            "GPF RGB overflow flags missing");

    data[2] = 0x00060005u;
    data[3] = 7u;
    const std::uint32_t mvmva =
        cop2(0x12u) | (1u << 19) | (3u << 13) | (1u << 15);
    require(execute(mvmva, data, control) == 1 &&
                data[9] == 5u && data[10] == 6u && data[11] == 7u,
            "MVMVA vector/translation selection failed");

    for (unsigned row = 0; row != 3; ++row) {
        for (unsigned column = 0; column != 3; ++column) {
            const unsigned index = row * 3u + column;
            std::uint32_t& word = control[index / 2u];
            if ((index & 1u) == 0u)
                word = (word & 0xffff0000u) | 0x1000u;
            else
                word = (word & 0xffffu) | (0x1000u << 16u);
        }
    }
    data[0] = 0x00040002u;
    data[1] = 6u;
    control[21] = 1000u;
    control[22] = 1000u;
    control[23] = 1000u;
    require(execute(
                cop2(0x12u) | (1u << 19) | (2u << 13),
                data, control) == 1 &&
                data[9] == 10u && data[10] == 10u &&
                data[11] == 10u,
            "MVMVA FC translation used the ordinary matrix path");
    identity(control);

    data[8] = 2048u;
    data[9] = 100u;
    data[10] = 200u;
    data[11] = 300u;
    control[21] = 1000u;
    control[22] = 1400u;
    control[23] = 1700u;
    require(execute(cop2(0x11u) | (1u << 19), data, control) == 1 &&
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
    require(data[12] == 0u && data[13] == 0x00010001u &&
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
    require(data[22] == 0x00ffffffu,
            "NCS skipped the color matrix or used the wrong normal");
    require(data[9] == 4096u && data[10] == 8192u &&
                data[11] == 12288u,
            "NCS color-matrix result failed");
    require(execute(cop2(0x1bu) | (1u << 19), data, control) == 1 &&
                data[22] == 0x00ffff80u &&
                data[9] == 2048u && data[10] == 4096u &&
                data[11] == 6144u,
            "NCCS color-product path failed");

    data[16] = 100u;
    data[17] = 200u;
    data[18] = 300u;
    control[29] = 0x1000u;
    require(execute(cop2(0x2du), data, control) == 1 &&
                data[7] == 600u &&
                data[24] == 600u * 4096u,
            "AVSZ3 failed");
    data[19] = 400u;
    control[30] = 0x1000u;
    require(execute(cop2(0x2eu), data, control) == 1 &&
                data[7] == 1000u,
            "AVSZ4 failed");
    data[16] = data[17] = data[18] = 0xffffu;
    control[29] = 0x1000u;
    require(execute(cop2(0x2du), data, control) == 1 &&
                data[7] == 65535u,
            "AVSZ3 treated SZ FIFO entries as signed");
    control[29] = 0x7fffu;
    require(execute(cop2(0x2du), data, control) == 1 &&
                (control[31] & (1u << 16u)) != 0u &&
                (control[31] & (1u << 31u)) != 0u,
            "AVSZ3 MAC0 overflow flags failed");

    data[6] = 0x777777u;
    data[8] = 0u;
    data[20] = 0x110101u;
    data[21] = 0x220202u;
    data[22] = 0x330303u;
    require(execute(
                cop2(0x2au) | (1u << 19), data, control) == 1 &&
                data[25] == 0x30u && data[26] == 0x30u &&
                data[27] == 0x330u,
            "DPCT did not consume the RGB FIFO");

    require(execute(cop2(0x06u), data, control) == 1,
            "NCLIP failed");

    anyps1_gte_write_data(data, 1u, 0x00008000u);
    require(data[1] == 0xffff8000u,
            "GTE VZ write was not sign extended");
    anyps1_gte_write_data(data, 19u, 0xffff8000u);
    require(data[19] == 0x00008000u,
            "GTE SZ3 write was not zero extended");
    data[12] = 0x11112222u;
    data[13] = 0x33334444u;
    data[14] = 0x55556666u;
    anyps1_gte_write_data(data, 15u, 0x77778888u);
    require(data[12] == 0x33334444u &&
                data[13] == 0x55556666u &&
                data[14] == 0x77778888u &&
                anyps1_gte_read_data(data, 15u) == 0x77778888u,
            "GTE SXY FIFO write/read semantics failed");
    anyps1_gte_write_data(data, 28u, 1u | (2u << 5u) | (3u << 10u));
    require(data[9] == 128u && data[10] == 256u &&
                data[11] == 384u &&
                anyps1_gte_read_data(data, 29u) ==
                    (1u | (2u << 5u) | (3u << 10u)),
            "GTE IRGB/ORGB register conversion failed");
    anyps1_gte_write_data(data, 30u, 0xf0000000u);
    require(data[31] == 4u, "GTE LZCR conversion failed");
    anyps1_gte_write_control(control, 31u, 0x01234000u);
    require(control[31] == 0x81234000u,
            "GTE FLAG control write semantics failed");

    const std::uint32_t supported[] = {
        0x00u, 0x01u, 0x06u, 0x0cu, 0x10u, 0x11u, 0x12u,
        0x13u, 0x14u, 0x16u, 0x1au, 0x1bu, 0x1cu, 0x1eu,
        0x20u, 0x28u, 0x29u, 0x2au, 0x2du, 0x2eu,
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
