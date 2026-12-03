#include "lowering/NativeLoweringCommon.h"

#include <cstdlib>
#include <stdexcept>
#include <string>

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

bool parse_watched_ram_ranges(
    const char* value,
    std::vector<WatchedRamRange>& ranges)
{
    ranges.clear();
    if (value == nullptr || value[0] == '\0') return true;
    const std::string input(value);
    std::size_t start = 0u;
    while (start < input.size() && ranges.size() < 8u) {
        const std::size_t comma = input.find(',', start);
        const std::string item =
            input.substr(start, comma - start);
        const std::size_t dash = item.find("..");
        const std::string first_text =
            item.substr(0, dash);
        const std::string last_text =
            dash == std::string::npos
                ? first_text
                : item.substr(dash + 2u);
        char* first_end = nullptr;
        char* last_end = nullptr;
        const unsigned long long first =
            std::strtoull(first_text.c_str(), &first_end, 0);
        const unsigned long long last =
            std::strtoull(last_text.c_str(), &last_end, 0);
        if (first_end == first_text.c_str() ||
            *first_end != '\0' ||
            last_end == last_text.c_str() ||
            *last_end != '\0' ||
            first > last ||
            first > 0xFFFFFFFFull ||
            last > 0xFFFFFFFFull) {
            ranges.clear();
            return false;
        }
        ranges.push_back(
            {static_cast<std::uint32_t>(first & 0x1FFFFFFFu),
             static_cast<std::uint32_t>(last & 0x1FFFFFFFu)});
        if (comma == std::string::npos) break;
        start = comma + 1u;
    }
    if (start < input.size() && ranges.size() >= 8u) {
        ranges.clear();
        return false;
    }
    return true;
}

std::vector<WatchedRamRange> watched_ram_ranges()
{
    std::vector<WatchedRamRange> ranges;
    if (!parse_watched_ram_ranges(
            std::getenv("ANYPS1_TRACE_RAM_ADDRESS"), ranges)) {
        throw std::invalid_argument(
            "invalid ANYPS1_TRACE_RAM_ADDRESS watch specification");
    }
    return ranges;
}

}

