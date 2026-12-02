#include "NativeLoweringIr.h"

#include "lowering/MipsLowerer.h"

#include <algorithm>
#include <utility>

namespace anyps1 {

NativeLoweringIr build_native_lowering_ir(
    TargetPlatform target,
    const MipsExecutablePlan& plan,
    const std::vector<unsigned char>& data)
{
    NativeLoweringIr ir;
    ir.target = target;
    for (std::uint32_t address : plan.emittable_leaders) {
        MipsNativeBlockIr block;
        block.address = address;
        const auto next_leader = plan.leaders.upper_bound(address);
        std::uint32_t region_end = plan.load_address + plan.file_size;
        if (address < plan.load_address ||
            address >= plan.load_address + plan.file_size) {
            region_end = address;
            for (const MipsExecutableOverlay& overlay : plan.overlays) {
                if (address >= overlay.load_address &&
                    address < overlay.load_address +
                                  static_cast<std::uint32_t>(
                                      overlay.data.size())) {
                    region_end = overlay.load_address +
                        static_cast<std::uint32_t>(overlay.data.size());
                    break;
                }
            }
        }
        const std::uint32_t end =
            next_leader == plan.leaders.end()
                ? region_end
                : std::min(*next_leader, region_end);
        for (std::uint32_t current = address;
             current < end;
             current += 4u) {
            std::uint32_t word = 0u;
            if (!read_mips_planned_word(plan, data, current, word)) break;
            block.instructions.push_back(
                build_mips_instruction_ir(current, word));
            const MipsInstructionKind kind =
                block.instructions.back().kind;
            if (kind == MipsInstructionKind::Branch ||
                kind == MipsInstructionKind::Jump ||
                kind == MipsInstructionKind::Jr ||
                kind == MipsInstructionKind::Jalr ||
                kind == MipsInstructionKind::System) {
                break;
            }
        }
        if (!block.instructions.empty()) {
            ir.blocks.emplace(address, std::move(block));
        }
    }
    return ir;
}

const MipsInstructionIr* find_native_instruction(
    const NativeLoweringIr& ir,
    std::uint32_t address)
{
    auto entry = ir.blocks.upper_bound(address);
    if (entry == ir.blocks.begin()) return nullptr;
    --entry;
    const MipsNativeBlockIr& block = entry->second;
    if (address < block.address || block.instructions.empty()) return nullptr;
    const std::size_t offset =
        static_cast<std::size_t>(address - block.address) / 4u;
    return offset < block.instructions.size() &&
                   block.instructions[offset].address == address
        ? &block.instructions[offset]
        : nullptr;
}

}
