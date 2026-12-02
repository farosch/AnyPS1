#include "PsExe.h"

#include <stdexcept>
#include <vector>

namespace anyps1 {

std::uint32_t read_psx32(const std::vector<unsigned char>& data, std::size_t offset)
{
    if (offset > data.size() ||
        data.size() - offset < 4u) {
        throw std::runtime_error("truncated PS-X EXE header");
    }
    return static_cast<std::uint32_t>(data[offset])
        | (static_cast<std::uint32_t>(data[offset + 1]) << 8)
        | (static_cast<std::uint32_t>(data[offset + 2]) << 16)
        | (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

}
