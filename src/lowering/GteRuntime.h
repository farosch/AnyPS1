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
