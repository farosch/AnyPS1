#include "format/PsExe.h"

#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

int main()
{
    try {
        const std::vector<unsigned char> data{1u, 2u, 3u, 4u};
        if (anyps1::read_psx32(data, 0u) != 0x04030201u) {
            throw std::runtime_error("PS-X little-endian word read failed");
        }
        bool rejected = false;
        try {
            (void)anyps1::read_psx32(
                data, std::numeric_limits<std::size_t>::max());
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        if (!rejected) {
            throw std::runtime_error(
                "overflowing PS-X header offset was not rejected");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "PS-X parser test failed: " << error.what() << "\n";
        return 1;
    }
}
