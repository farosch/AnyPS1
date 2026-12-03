#pragma once

#include <cstdint>
#include <vector>

namespace anyps1 {

struct WatchedRamRange {
    std::uint32_t first;
    std::uint32_t last;
};

std::uint32_t watched_ram_address();
std::vector<WatchedRamRange> watched_ram_ranges();
bool parse_watched_ram_ranges(
    const char* value,
    std::vector<WatchedRamRange>& ranges);

}
