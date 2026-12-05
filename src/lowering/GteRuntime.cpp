#include "GteRuntime.h"

#include <stdint.h>

extern "C" void _RTC_InitBase() {}
extern "C" void _RTC_Shutdown() {}

namespace {

enum : std::uint32_t {
    kFlagIr0 = 1u << 12,
    kFlagSy2 = 1u << 13,
    kFlagSx2 = 1u << 14,
    kFlagDivision = 1u << 15,
    kFlagMac1Negative = 1u << 16,
    kFlagMac2Negative = 1u << 17,
    kFlagMac3Negative = 1u << 18,
    kFlagMac1Positive = 1u << 19,
    kFlagMac2Positive = 1u << 20,
    kFlagMac3Positive = 1u << 21,
    kFlagIr1 = 1u << 22,
    kFlagIr2 = 1u << 23,
    kFlagIr3 = 1u << 24,
    kFlagRgbR = 1u << 25,
    kFlagRgbG = 1u << 26,
    kFlagRgbB = 1u << 27,
    kFlagSz3 = 1u << 28,
    kFlagError = 1u << 31,
};

constexpr std::int64_t kMaxMac =
    static_cast<std::int64_t>((std::uint64_t{1} << 43) - 1);
constexpr std::int64_t kMinMac = -kMaxMac - 1;

std::int64_t clamp64(std::int64_t low, std::int64_t high, std::int64_t value)
{
    return value < low ? low : value > high ? high : value;
}

struct Gte {
    std::uint32_t* d;
    std::uint32_t* c;

    static std::int32_t s32(std::uint32_t value)
    {
        return static_cast<std::int32_t>(value);
    }

    static std::int32_t lo16(std::uint32_t value)
    {
        return static_cast<std::int16_t>(value & 0xffffu);
    }

    static std::int32_t hi16(std::uint32_t value)
    {
        return static_cast<std::int16_t>(value >> 16);
    }

    static std::int64_t shift12(std::int64_t value, bool sf)
    {
        return sf ? (value >> 12) : value;
    }

    std::int32_t component(unsigned base, unsigned index) const
    {
        const std::uint32_t word = c[base + index / 2];
        return (index & 1u) == 0u ? lo16(word) : hi16(word);
    }

    std::int32_t matrix(unsigned base, unsigned row, unsigned column) const
    {
        return component(base, row * 3u + column);
    }

    std::int32_t vector_x(unsigned index) const
    {
        return lo16(d[index * 2u]);
    }

    std::int32_t vector_y(unsigned index) const
    {
        return hi16(d[index * 2u]);
    }

    std::int32_t vector_z(unsigned index) const
    {
        return lo16(d[index * 2u + 1u]);
    }

    void flag(std::uint32_t value)
    {
        c[31] |= value;
    }

    void finish()
    {
        if ((c[31] & 0x7fffffffu) != 0u) {
            c[31] |= kFlagError;
        }
    }

    std::int64_t mac(std::int64_t value, unsigned index)
    {
        if (index == 0u) {
            d[24] = static_cast<std::uint32_t>(value);
            return value;
        }
        const std::uint32_t negative = kFlagMac1Negative << (index - 1u);
        const std::uint32_t positive = kFlagMac1Positive << (index - 1u);
        if (value < kMinMac) flag(negative);
        if (value > kMaxMac) flag(positive);
        value = clamp64(kMinMac, kMaxMac, value);
        d[24 + index] = static_cast<std::uint32_t>(
            static_cast<std::int32_t>(value));
        return value;
    }

    std::int32_t ir(std::int64_t value, unsigned index, bool lm)
    {
        const std::int64_t low = lm ? 0 : -32768;
        const std::int64_t high = 32767;
        if (value < low || value > high) flag(kFlagIr1 << (index - 1u));
        value = clamp64(low, high, value);
        d[8 + index] = static_cast<std::uint32_t>(
            static_cast<std::int32_t>(value));
        return static_cast<std::int32_t>(value);
    }

    std::int32_t ir0(std::int64_t value)
    {
        if (value < 0 || value > 4096) flag(kFlagIr0);
        value = clamp64(0, 4096, value);
        d[8] = static_cast<std::uint32_t>(value);
        return static_cast<std::int32_t>(value);
    }

    std::int32_t screen(std::int64_t value, bool y)
    {
        const std::uint32_t saturation = y ? kFlagSy2 : kFlagSx2;
        if (value < -1024 || value > 1023) flag(saturation);
        return static_cast<std::int32_t>(
            clamp64(-1024, 1023, value));
    }

    void set_ir(const std::int64_t values[3], bool lm)
    {
        for (unsigned i = 0; i != 3; ++i) ir(values[i], i + 1u, lm);
    }

    void push_xy(std::int32_t x, std::int32_t y)
    {
        x = screen(x, false);
        y = screen(y, true);
        const std::uint32_t packed =
            static_cast<std::uint16_t>(x) |
            (static_cast<std::uint32_t>(static_cast<std::uint16_t>(y)) << 16);
        d[12] = d[13];
        d[13] = d[14];
        d[14] = packed;
        d[15] = packed;
    }

    void push_z(std::int32_t z)
    {
        d[16] = d[17];
        d[17] = d[18];
        d[18] = d[19];
        if (z < 0 || z > 65535) flag(kFlagSz3);
        d[19] = static_cast<std::uint32_t>(
            clamp64(0, 65535, z));
    }

    void matrix_product(
        unsigned matrix_base, unsigned vector_index, unsigned cv,
        bool sf, const std::int64_t* add, std::int64_t result[3])
    {
        const std::int32_t x = vector_index == 3 ? ir_value(1) : vector_x(vector_index);
        const std::int32_t y = vector_index == 3 ? ir_value(2) : vector_y(vector_index);
        const std::int32_t z = vector_index == 3 ? ir_value(3) : vector_z(vector_index);
        for (unsigned row = 0; row != 3; ++row) {
            std::int64_t value =
                static_cast<std::int64_t>(matrix(matrix_base, row, 0)) * x +
                static_cast<std::int64_t>(matrix(matrix_base, row, 1)) * y +
                static_cast<std::int64_t>(matrix(matrix_base, row, 2)) * z;
            if (cv != 3u) {
                std::int32_t tr = cv == 0u ? s32(c[5 + row]) :
                                   cv == 1u ? s32(c[13 + row]) :
                                              s32(c[21 + row]);
                value += static_cast<std::int64_t>(tr) << 12;
            }
            if (add != nullptr) value += add[row];
            result[row] = shift12(value, sf);
        }
    }

    std::int32_t ir_value(unsigned index) const
    {
        return lo16(d[8 + index]);
    }

    void transform(unsigned matrix_base, unsigned vector_index, unsigned cv,
                   bool sf, bool lm)
    {
        std::int64_t values[3];
        matrix_product(matrix_base, vector_index, cv, sf, nullptr, values);
        for (unsigned i = 0; i != 3; ++i) mac(values[i], i + 1u);
        set_ir(values, lm);
    }

    void project()
    {
        const std::int64_t z = ir_value(3);
        const std::int64_t h = static_cast<std::uint16_t>(c[26]);
        const std::int64_t divisor = z > 0 ? z : 1;
        auto project_component = [=](std::int64_t coordinate) {
            const std::int64_t magnitude =
                clamp64(-0x20000, 0x1ffff,
                        (h * coordinate) / divisor);
            return (z <= 0
                        ? coordinate < 0 ? -0x20000 : 0x1ffff
                        : magnitude);
        };
        const std::int64_t x = (
            static_cast<std::int64_t>(s32(c[24])) +
            (project_component(ir_value(1)) << 16)) >> 16;
        const std::int64_t y = (
            static_cast<std::int64_t>(s32(c[25])) +
            (project_component(ir_value(2)) << 16)) >> 16;
        if (z <= 0 || h >= z * 2) {
            flag(kFlagDivision);
        }
        push_xy(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
        push_z(static_cast<std::int32_t>(
            clamp64(0, 32767, ir_value(3))));
        const std::int64_t depth_factor =
            (static_cast<std::int64_t>(lo16(c[27])) << 12) / divisor +
            s32(c[28]);
        ir0(depth_factor);
    }

    void perspective(unsigned vector, bool sf)
    {
        transform(0, vector, 0, sf, false);
        project();
    }

    void color_from_ir()
    {
        const std::uint32_t code = d[6] & 0xff000000u;
        const std::int32_t r = ir_value(1) >> 4;
        const std::int32_t g = ir_value(2) >> 4;
        const std::int32_t b = ir_value(3) >> 4;
        if (r < 0 || r > 255) flag(kFlagRgbR);
        if (g < 0 || g > 255) flag(kFlagRgbG);
        if (b < 0 || b > 255) flag(kFlagRgbB);
        d[20] = d[21];
        d[21] = d[22];
        d[22] = code |
            static_cast<std::uint32_t>(clamp64(0, 255, r)) |
            (static_cast<std::uint32_t>(clamp64(0, 255, g)) << 8) |
            (static_cast<std::uint32_t>(clamp64(0, 255, b)) << 16);
    }

    void color_product(bool include_fc)
    {
        const std::uint32_t rgb = d[6];
        std::int64_t values[3];
        for (unsigned i = 0; i != 3; ++i) {
            std::int64_t value =
                static_cast<std::int64_t>(ir_value(i + 1u)) *
                static_cast<unsigned char>(rgb >> (i * 8u));
            if (include_fc) value += static_cast<std::int64_t>(s32(c[21 + i])) << 12;
            values[i] = value >> 12;
            mac(values[i], i + 1u);
        }
        set_ir(values, true);
        color_from_ir();
    }

    void normal_color(unsigned vector, bool triple, bool depth, bool include_fc)
    {
        for (unsigned n = 0; n != (triple ? 3u : 1u); ++n) {
            transform(8, triple ? n : vector, 1, true, true);
            transform(16, 3, 3, true, true);
            color_product(include_fc);
            if (depth) {
                interpolate();
            }
        }
    }

    void dpcs_like(bool triple)
    {
        for (unsigned n = 0; n != (triple ? 3u : 1u); ++n) {
            const std::int64_t t = lo16(d[8]);
            std::int64_t values[3];
            const std::uint32_t rgb = d[6];
            for (unsigned i = 0; i != 3; ++i) {
                const std::int64_t source =
                    static_cast<unsigned char>(rgb >> (i * 8u)) << 4;
                values[i] = shift12(source * t, true);
                mac(values[i], i + 1u);
            }
            set_ir(values, true);
            color_from_ir();
        }
    }

    void interpolate()
    {
        std::int64_t values[3];
        const std::int64_t factor = lo16(d[8]);
        for (unsigned i = 0; i != 3; ++i) {
            values[i] = ir_value(i + 1u) +
                shift12((static_cast<std::int64_t>(s32(c[21 + i])) -
                         ir_value(i + 1u)) * factor, true);
            mac(values[i], i + 1u);
        }
        set_ir(values, true);
        color_from_ir();
    }

    void mvmva(const std::uint32_t instruction)
    {
        const unsigned mx = (instruction >> 17) & 3u;
        const unsigned v = (instruction >> 15) & 3u;
        const unsigned cv = (instruction >> 13) & 3u;
        const unsigned base = mx == 0u ? 0u : mx == 1u ? 8u : 16u;
        const bool sf = ((instruction >> 19) & 1u) != 0u;
        const bool lm = ((instruction >> 10) & 1u) != 0u;
        if (mx == 3u) {
            c[31] = 0;
        }
        std::int64_t values[3];
        matrix_product(base, v, cv, sf, nullptr, values);
        for (unsigned i = 0; i != 3; ++i) mac(values[i], i + 1u);
        set_ir(values, lm);
    }

    void average(unsigned count)
    {
        std::int64_t sum = 0;
        for (unsigned i = 0; i != count; ++i) sum += lo16(d[16 + i]);
        const std::int64_t result = shift12(sum * static_cast<std::int64_t>(s32(c[count == 3 ? 29 : 30])), true);
        mac(result, 1);
        if (result < 0 || result > 65535) flag(kFlagSz3);
        d[7] = static_cast<std::uint32_t>(
            clamp64(0, 65535, result));
    }

    void op()
    {
        const std::int64_t x =
            static_cast<std::int64_t>(ir_value(3)) * matrix(0, 1, 1) -
            static_cast<std::int64_t>(ir_value(2)) * matrix(0, 2, 2);
        const std::int64_t y =
            static_cast<std::int64_t>(ir_value(1)) * matrix(0, 2, 2) -
            static_cast<std::int64_t>(ir_value(3)) * matrix(0, 0, 0);
        const std::int64_t z =
            static_cast<std::int64_t>(ir_value(2)) * matrix(0, 0, 0) -
            static_cast<std::int64_t>(ir_value(1)) * matrix(0, 1, 1);
        const std::int64_t values[] = {x >> 12, y >> 12, z >> 12};
        for (unsigned i = 0; i != 3; ++i) mac(values[i], i + 1u);
        set_ir(values, false);
    }

    void square(bool sf, bool lm)
    {
        std::int64_t values[3];
        for (unsigned i = 0; i != 3; ++i) {
            values[i] = shift12(
                static_cast<std::int64_t>(ir_value(i + 1u)) *
                ir_value(i + 1u), sf);
            mac(values[i], i + 1u);
        }
        set_ir(values, lm);
    }

    void gpf(bool add)
    {
        std::int64_t values[3];
        for (unsigned i = 0; i != 3; ++i) {
            values[i] = shift12(
                static_cast<std::int64_t>(ir_value(i + 1u)) * lo16(d[8]), true);
            if (add) values[i] += s32(d[25 + i]);
            mac(values[i], i + 1u);
        }
        set_ir(values, true);
        color_from_ir();
    }
};

bool execute(std::uint32_t instruction, std::uint32_t* data, std::uint32_t* control)
{
    if ((instruction >> 26) != 0x12u) return false;
    const unsigned rs = (instruction >> 21) & 31u;
    if (rs < 16u) return false;
    const unsigned function = instruction & 63u;
    Gte gte{data, control};
    control[31] = 0;
    const bool sf = ((instruction >> 19) & 1u) != 0u;
    const bool lm = ((instruction >> 10) & 1u) != 0u;
    switch (function) {
    case 0x01: // RTPS
        gte.perspective(0, sf);
        break;
    case 0x30: // RTPT
        for (unsigned i = 0; i != 3; ++i) gte.perspective(i, sf);
        break;
    case 0x12: // MVMVA
        gte.mvmva(instruction);
        break;
    case 0x06: // NCLIP
    {
        const std::int64_t x0 = Gte::lo16(data[12]);
        const std::int64_t y0 = Gte::hi16(data[12]);
        const std::int64_t x1 = Gte::lo16(data[13]);
        const std::int64_t y1 = Gte::hi16(data[13]);
        const std::int64_t x2 = Gte::lo16(data[14]);
        const std::int64_t y2 = Gte::hi16(data[14]);
        gte.mac(x0 * (y1 - y2) + x1 * (y2 - y0) + x2 * (y0 - y1), 0);
        break;
    }
    case 0x0c: // OP
        gte.op();
        break;
    case 0x28: // SQR
        gte.square(sf, lm);
        break;
    case 0x2d:
        gte.average(3);
        break;
    case 0x2e:
        gte.average(4);
        break;
    case 0x3d: // GPF
        gte.gpf(false);
        break;
    case 0x3e: // GPL
        gte.gpf(true);
        break;
    case 0x11: // INTPL
        gte.interpolate();
        break;
    case 0x29: // DCPL
        gte.dpcs_like(false);
        gte.interpolate();
        break;
    case 0x10: // DPCS
    case 0x2a: // DPCT
        gte.dpcs_like(function == 0x2a);
        break;
    case 0x13: // NCDS
        gte.normal_color(0, false, true, false);
        break;
    case 0x16: // NCDT
        gte.normal_color(0, true, true, false);
        break;
    case 0x3f: // NCCT
        gte.normal_color(0, true, false, false);
        break;
    case 0x1b: // NCCS
        gte.normal_color(0, false, false, false);
        break;
    case 0x14: // CDP
        gte.color_product(true);
        break;
    case 0x1c: // CC
        gte.transform(16, 3, 1, sf, lm);
        gte.color_product(false);
        break;
    case 0x1e: // NCS
        gte.normal_color(0, false, false, false);
        break;
    case 0x20: // NCT
        gte.normal_color(0, true, false, false);
        break;
    case 0x1d: // DCCS
        gte.color_product(false);
        break;
    case 0x1f: // NCCT
        gte.normal_color(0, true, false, false);
        break;
    case 0x2b: // DCCT
        for (unsigned i = 0; i != 3; ++i) gte.color_product(true);
        break;
    default:
        control[31] = 0;
        return false;
    }
    gte.finish();
    return true;
}

}

extern "C" int anyps1_gte_execute(
    std::uint32_t instruction,
    std::uint32_t* data,
    std::uint32_t* control)
{
    return data != nullptr && control != nullptr &&
               execute(instruction, data, control)
        ? 1
        : 0;
}
