#pragma once

#include <cstdint>
#include <vector>

namespace anyps1 {

constexpr std::uint32_t PSX_HEADER_SIZE = 2048;
std::uint32_t read_psx32(const std::vector<unsigned char>& data, std::size_t offset);

}
