#include "lowering/NativeLoweringCommon.h"

#include <cstdlib>

namespace anyps1 {

std::uint32_t watched_ram_address()
{
    const char* value = std::getenv("ANYPS1_TRACE_RAM_ADDRESS");
    if (value == nullptr || value[0] == '\0') return 0u;
    char* end = nullptr;
    const auto parsed = std::strtoull(value, &end, 0);
    return end != value && *end == '\0'
        ? static_cast<std::uint32_t>(parsed & 0x1FFFFFFFu)
        : 0u;
}

}
