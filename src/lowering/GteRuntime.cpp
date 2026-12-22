#include "GteRuntime.h"

#include <stdint.h>

extern "C" void _RTC_InitBase() {}
extern "C" void _RTC_Shutdown() {}

namespace {

enum : std::uint32_t {
    kFlagIr0 = 1u << 12,
    kFlagSy2 = 1u << 13,
    kFlagSx2 = 1u << 14,
    kFlagMac0Negative = 1u << 15,
    kFlagMac0Positive = 1u << 16,
    kFlagDivision = 1u << 17,
    kFlagSz3 = 1u << 18,
    kFlagRgbR = 1u << 19,
    kFlagRgbG = 1u << 20,
    kFlagRgbB = 1u << 21,
    kFlagIr3 = 1u << 22,
    kFlagIr2 = 1u << 23,
    kFlagIr1 = 1u << 24,
    kFlagMac3Negative = 1u << 25,
    kFlagMac2Negative = 1u << 26,
    kFlagMac1Negative = 1u << 27,
    kFlagMac3Positive = 1u << 28,
    kFlagMac2Positive = 1u << 29,
    kFlagMac1Positive = 1u << 30,
    kFlagError = 1u << 31,
};

constexpr std::int64_t kMaxMac =
    static_cast<std::int64_t>((std::uint64_t{1} << 43) - 1);
constexpr std::int64_t kMinMac = -kMaxMac - 1;
constexpr std::int64_t kMaxMac0 =
    static_cast<std::int64_t>((std::uint64_t{1} << 31) - 1);
constexpr std::int64_t kMinMac0 = -kMaxMac0 - 1;

std::int64_t clamp64(std::int64_t low, std::int64_t high, std::int64_t value)
{
    return value < low ? low : value > high ? high : value;
}

std::int64_t sign_extend(std::int64_t value, unsigned bits)
{
    const std::uint64_t mask =
        (std::uint64_t{1} << bits) - 1u;
    const std::uint64_t sign =
        std::uint64_t{1} << (bits - 1u);
    const std::uint64_t masked =
        static_cast<std::uint64_t>(value) & mask;
    return static_cast<std::int64_t>(
        (masked ^ sign) - sign);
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
            if (value < kMinMac0) flag(kFlagMac0Negative);
            if (value > kMaxMac0) flag(kFlagMac0Positive);
            value = sign_extend(value, 32u);
            d[24] = static_cast<std::uint32_t>(value);
            return static_cast<std::int32_t>(value);
        }
        const std::uint32_t negative =
            index == 1u ? kFlagMac1Negative :
            index == 2u ? kFlagMac2Negative : kFlagMac3Negative;
        const std::uint32_t positive =
            index == 1u ? kFlagMac1Positive :
            index == 2u ? kFlagMac2Positive : kFlagMac3Positive;
        if (value < kMinMac) flag(negative);
        if (value > kMaxMac) flag(positive);
        value = sign_extend(value, 44u);
        d[24 + index] = static_cast<std::uint32_t>(
            static_cast<std::int32_t>(value));
        return value;
    }

    std::int32_t ir(std::int64_t value, unsigned index, bool lm)
    {
        const std::int64_t low = lm ? 0 : -32768;
        const std::int64_t high = 32767;
        if (value < low || value > high) {
            flag(index == 1u ? kFlagIr1 :
                 index == 2u ? kFlagIr2 : kFlagIr3);
        }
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

    std::int64_t mac_shift(std::int64_t value, unsigned index, bool sf)
    {
        value = mac(value, index);
        const std::int64_t shifted = shift12(value, sf);
        d[24 + index] = static_cast<std::uint32_t>(shifted);
        return shifted;
    }

    void transform(unsigned matrix_base, unsigned vector_index, unsigned cv,
                   bool sf, bool lm)
    {
        std::int64_t values[3];
        matrix_product(matrix_base, vector_index, cv, false, nullptr, values);
        for (unsigned i = 0; i != 3; ++i) {
            values[i] = mac_shift(values[i], i + 1u, sf);
        }
        set_ir(values, lm);
    }

    void project(std::int64_t raw_z)
    {
        push_z(static_cast<std::int32_t>(raw_z >> 12));
        const std::int64_t z = d[19];
        const std::int64_t h = static_cast<std::uint16_t>(c[26]);
        const std::int64_t divisor = z;
        const std::int64_t reciprocal =
            divisor > 0 && h < divisor * 2
                ? (h << 16) / divisor
                : 0x1ffff;
        if (divisor == 0 || h >= divisor * 2) flag(kFlagDivision);
        auto project_component = [=](std::int64_t coordinate) {
            return reciprocal * coordinate;
        };
        const std::int64_t mac_x =
            static_cast<std::int64_t>(s32(c[24])) +
            project_component(ir_value(1));
        const std::int64_t mac_y =
            static_cast<std::int64_t>(s32(c[25])) +
            project_component(ir_value(2));
        mac(mac_x, 0);
        const std::int64_t x = mac_x >> 16;
        mac(mac_y, 0);
        const std::int64_t y = mac_y >> 16;
        push_xy(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
        const std::int64_t depth_factor =
            reciprocal * lo16(c[27]) + s32(c[28]);
        mac(depth_factor, 0);
        ir0(depth_factor >> 12);
    }

    void perspective(unsigned vector, bool sf, bool lm)
    {
        std::int64_t raw[3];
        matrix_product(0, vector, 0, false, nullptr, raw);
        for (unsigned i = 0; i != 3; ++i) {
            const std::int64_t shifted =
                mac_shift(raw[i], i + 1u, sf);
            if (i != 2u) {
                ir(shifted, i + 1u, lm);
            } else {
                ir(raw[i] >> 12, i + 1u, false);
                d[11] = static_cast<std::uint32_t>(
                    clamp64(lm ? 0 : -32768, 32767, shifted));
            }
        }
        project(raw[2]);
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

    std::int64_t color_product_input(unsigned component) const
    {
        const unsigned char value =
            static_cast<unsigned char>(d[6] >> (component * 8u));
        return static_cast<std::int64_t>(value) *
            ir_value(component + 1u) << 4;
    }

    void set_color_from_mac(const std::int64_t values[3],
                            bool shift, bool lm)
    {
        std::int64_t shifted[3];
        for (unsigned i = 0; i != 3; ++i) {
            shifted[i] = mac_shift(values[i], i + 1u, shift);
        }
        set_ir(shifted, lm);
        color_from_ir();
    }

    void interpolate(const std::int64_t input[3], bool sf, bool lm)
    {
        const std::int64_t factor = lo16(d[8]);
        std::int64_t delta[3];
        for (unsigned i = 0; i != 3; ++i) {
            const std::int64_t raw =
                (static_cast<std::int64_t>(s32(c[21 + i])) << 12) -
                input[i];
            delta[i] = mac_shift(raw, i + 1u, sf);
            delta[i] = ir(delta[i], i + 1u, false);
        }
        std::int64_t values[3];
        for (unsigned i = 0; i != 3; ++i) {
            values[i] = delta[i] * factor + input[i];
        }
        set_color_from_mac(values, sf, lm);
    }

    void normal_color(
        unsigned vector, bool triple, bool multiply_color, bool depth,
        bool sf, bool lm)
    {
        for (unsigned n = 0; n != (triple ? 3u : 1u); ++n) {
            transform(8, triple ? n : vector, 1, sf, lm);
            transform(16, 3, 1, sf, lm);
            if (!multiply_color) {
                color_from_ir();
                continue;
            }
            std::int64_t input[3];
            for (unsigned i = 0; i != 3; ++i)
                input[i] = color_product_input(i);
            if (depth) interpolate(input, sf, lm);
            else set_color_from_mac(input, sf, lm);
        }
    }

    void dpcs_like(bool triple, bool sf, bool lm)
    {
        for (unsigned n = 0; n != (triple ? 3u : 1u); ++n) {
            const std::uint32_t rgb = d[6];
            const std::uint32_t color = triple ? d[20] : rgb;
            std::int64_t values[3];
            for (unsigned i = 0; i != 3; ++i) {
                values[i] =
                    static_cast<std::int64_t>(
                        static_cast<unsigned char>(
                            color >> (i * 8u))) << 16;
            }
            interpolate(values, sf, lm);
        }
    }

    void color_product(bool sf, bool lm, bool depth)
    {
        std::int64_t input[3];
        for (unsigned i = 0; i != 3; ++i)
            input[i] = color_product_input(i);
        if (depth) {
            interpolate(input, sf, lm);
        } else {
            set_color_from_mac(input, sf, lm);
        }
    }

    void mvmva(const std::uint32_t instruction)
    {
        const unsigned mx = (instruction >> 17) & 3u;
        const unsigned v = (instruction >> 15) & 3u;
        const unsigned cv = (instruction >> 13) & 3u;
        const unsigned base = mx == 0u ? 0u : mx == 1u ? 8u : 16u;
        const bool sf = ((instruction >> 19) & 1u) != 0u;
        const bool lm = ((instruction >> 10) & 1u) != 0u;
        const std::int32_t x = v == 3u ? ir_value(1) : vector_x(v);
        const std::int32_t y = v == 3u ? ir_value(2) : vector_y(v);
        const std::int32_t z = v == 3u ? ir_value(3) : vector_z(v);
        for (unsigned row = 0; row != 3; ++row) {
            std::int32_t first = 0;
            std::int32_t second = 0;
            std::int32_t third = 0;
            if (mx == 3u) {
                if (row == 0u) {
                    const std::int32_t color =
                        static_cast<std::int32_t>(
                            static_cast<unsigned char>(d[6])) << 4;
                    first = -color;
                    second = color;
                    third = lo16(d[8]);
                } else if (row == 1u) {
                    first = second = third = component(0u, 2u);
                } else {
                    first = second = third = component(0u, 4u);
                }
            } else {
                first = matrix(base, row, 0);
                second = matrix(base, row, 1);
                third = matrix(base, row, 2);
            }
            const std::int32_t translation =
                cv == 0u ? s32(c[5 + row]) :
                cv == 1u ? s32(c[13 + row]) :
                cv == 2u ? s32(c[21 + row]) : 0;
            const std::int64_t first_term =
                (static_cast<std::int64_t>(translation) << 12) +
                static_cast<std::int64_t>(first) * x;
            if (cv == 2u) {
                ir(
                    mac_shift(first_term, row + 1u, sf),
                    row + 1u, false);
            }
            std::int64_t value =
                static_cast<std::int64_t>(second) * y +
                static_cast<std::int64_t>(third) * z;
            if (cv != 2u) {
                value += first_term;
            }
            const std::int64_t shifted =
                mac_shift(value, row + 1u, sf);
            ir(shifted, row + 1u, lm);
        }
    }

    void average(unsigned count)
    {
        std::int64_t sum = 0;
        for (unsigned i = 0; i != count; ++i) {
            sum += static_cast<std::uint16_t>(d[16 + i]);
        }
        const std::int64_t value =
            sum * static_cast<std::int64_t>(
                s32(c[count == 3 ? 29 : 30]));
        const std::int64_t result = shift12(value, true);
        mac(value, 0);
        if (result < 0 || result > 65535) flag(kFlagSz3);
        d[7] = static_cast<std::uint32_t>(
            clamp64(0, 65535, result));
    }

    void op(bool sf, bool lm)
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
        const std::int64_t values[] = {
            shift12(x, sf), shift12(y, sf), shift12(z, sf)};
        for (unsigned i = 0; i != 3; ++i) mac(values[i], i + 1u);
        set_ir(values, lm);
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

    void gpf(bool add, bool sf, bool lm)
    {
        std::int64_t values[3];
        for (unsigned i = 0; i != 3; ++i) {
            values[i] =
                static_cast<std::int64_t>(ir_value(i + 1u)) * lo16(d[8]);
            if (add) {
                values[i] +=
                    static_cast<std::int64_t>(s32(d[25 + i]))
                    << (sf ? 12u : 0u);
            }
            values[i] = shift12(values[i], sf);
            mac(values[i], i + 1u);
        }
        set_ir(values, lm);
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
    case 0x00: // RTPS alias
    case 0x01: // RTPS
        gte.perspective(0, sf, lm);
        break;
    case 0x30: // RTPT
        for (unsigned i = 0; i != 3; ++i) gte.perspective(i, sf, lm);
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
        gte.op(sf, lm);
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
        gte.gpf(false, sf, lm);
        break;
    case 0x3e: // GPL
        gte.gpf(true, sf, lm);
        break;
    case 0x11: // INTPL
    {
        std::int64_t input[] = {
            static_cast<std::int64_t>(Gte::lo16(data[9])) << 12,
            static_cast<std::int64_t>(Gte::lo16(data[10])) << 12,
            static_cast<std::int64_t>(Gte::lo16(data[11])) << 12,
        };
        gte.interpolate(input, sf, lm);
        break;
    }
    case 0x1a: // DCPL alias
    case 0x29: // DCPL
    {
        std::int64_t input[3];
        for (unsigned i = 0; i != 3; ++i)
            input[i] =
                static_cast<std::int64_t>(
                    static_cast<unsigned char>(data[6] >> (i * 8u))) *
                static_cast<std::int32_t>(data[9 + i]) << 4;
        gte.interpolate(input, sf, lm);
        break;
    }
    case 0x10: // DPCS
    case 0x2a: // DPCT
        gte.dpcs_like(function == 0x2a, sf, lm);
        break;
    case 0x13: // NCDS
        gte.normal_color(0, false, true, true, sf, lm);
        break;
    case 0x16: // NCDT
        gte.normal_color(0, true, true, true, sf, lm);
        break;
    case 0x3f: // NCCT
        gte.normal_color(0, true, true, false, sf, lm);
        break;
    case 0x1b: // NCCS
        gte.normal_color(0, false, true, false, sf, lm);
        break;
    case 0x14: // CDP
        gte.transform(16, 3, 1, sf, lm);
        gte.color_product(sf, lm, true);
        break;
    case 0x1c: // CC
        gte.transform(16, 3, 1, sf, lm);
        gte.color_product(sf, lm, false);
        break;
    case 0x1e: // NCS
        gte.normal_color(0, false, false, false, sf, lm);
        break;
    case 0x20: // NCT
        gte.normal_color(0, true, false, false, sf, lm);
        break;
    default:
        control[31] = 0;
        return false;
    }
    gte.finish();
    return true;
}

}

std::uint32_t leading_sign_bits(std::uint32_t value)
{
    const std::uint32_t inverted =
        (value & 0x80000000u) != 0u ? ~value : value;
    if (inverted == 0u) return 32u;
    std::uint32_t count = 0u;
    for (std::uint32_t mask = 0x80000000u;
         (inverted & mask) == 0u;
         mask >>= 1u) {
        ++count;
    }
    return count;
}

std::uint32_t rgb_register(const std::uint32_t* data)
{
    const auto component = [data](unsigned index) {
        const std::int32_t shifted = static_cast<std::int32_t>(
            data[9u + index]) >> 7;
        return static_cast<std::uint32_t>(
            clamp64(0, 31, shifted));
    };
    return component(0) | (component(1) << 5u) |
        (component(2) << 10u);
}

extern "C" std::uint32_t anyps1_gte_read_data(
    const std::uint32_t* data, unsigned index)
{
    if (index >= 32u) return 0u;
    if (index == 15u) return data[14];
    if (index == 28u || index == 29u) return rgb_register(data);
    return data[index];
}

extern "C" void anyps1_gte_write_data(
    std::uint32_t* data, unsigned index, std::uint32_t value)
{
    if (index >= 32u) return;
    if (index == 1u || index == 3u || index == 5u ||
        (index >= 8u && index <= 11u)) {
        data[index] = static_cast<std::uint32_t>(
            static_cast<std::int16_t>(value));
        return;
    }
    if (index == 7u || (index >= 16u && index <= 19u)) {
        data[index] = static_cast<std::uint16_t>(value);
        return;
    }
    if (index == 15u) {
        data[12] = data[13];
        data[13] = data[14];
        data[14] = value;
        data[15] = value;
        return;
    }
    if (index == 28u) {
        data[index] = value & 0x7fffu;
        data[9] = static_cast<std::uint32_t>(
            static_cast<std::int16_t>((value & 31u) * 128u));
        data[10] = static_cast<std::uint32_t>(
            static_cast<std::int16_t>(((value >> 5u) & 31u) * 128u));
        data[11] = static_cast<std::uint32_t>(
            static_cast<std::int16_t>(((value >> 10u) & 31u) * 128u));
        return;
    }
    if (index == 30u) {
        data[30] = value;
        data[31] = leading_sign_bits(value);
        return;
    }
    if (index == 29u || index == 31u) return;
    data[index] = value;
}

extern "C" std::uint32_t anyps1_gte_read_control(
    const std::uint32_t* control, unsigned index)
{
    if (index >= 32u) return 0u;
    return control[index];
}

extern "C" void anyps1_gte_write_control(
    std::uint32_t* control, unsigned index, std::uint32_t value)
{
    if (index >= 32u) return;
    if (index == 4u || index == 12u || index == 20u ||
        index == 26u || index == 27u || index == 29u ||
        index == 30u) {
        control[index] = static_cast<std::uint32_t>(
            static_cast<std::int16_t>(value));
        return;
    }
    if (index == 31u) {
        control[index] = value & 0x7ffff000u;
        if ((control[index] & 0x7fffffffu) != 0u) {
            control[index] |= 0x80000000u;
        }
        return;
    }
    control[index] = value;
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
