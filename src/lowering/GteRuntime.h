#pragma once

#include <stdint.h>

namespace std {
using ::int32_t;
using ::int64_t;
using ::int16_t;
using ::uint16_t;
using ::uint32_t;
using ::uint64_t;
}

// data and control use the PS1 COP2 register layout: packed 16-bit matrix,
// vector, and screen registers remain represented by their guest 32-bit words.
extern "C" int anyps1_gte_execute(
    std::uint32_t instruction,
    std::uint32_t* data,
    std::uint32_t* control);

extern "C" std::uint32_t anyps1_gte_read_data(
    const std::uint32_t* data, unsigned index);
extern "C" void anyps1_gte_write_data(
    std::uint32_t* data, unsigned index, std::uint32_t value);
extern "C" std::uint32_t anyps1_gte_read_control(
    const std::uint32_t* control, unsigned index);
extern "C" void anyps1_gte_write_control(
    std::uint32_t* control, unsigned index, std::uint32_t value);
