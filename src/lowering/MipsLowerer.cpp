#include "MipsLowerer.h"

#include "MipsLinuxLowerer.h"
#include "MipsWindowsLowerer.h"
#include "relinker/Relinker.h"
#include "format/PsExe.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/PayloadRegion.h"
#include "lowering/UnsupportedInstructions.h"
#include "host/HostServices.h"

#include <memory>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace anyps1 {

std::unique_ptr<MipsLowerer> create_mips_lowerer(TargetPlatform target)
{
    if (target == TargetPlatform::Linux) {
        return std::make_unique<MipsLinuxLowerer>();
    }
    if (target == TargetPlatform::Windows) {
        return std::make_unique<MipsWindowsLowerer>();
    }
    throw std::invalid_argument("unsupported native MIPS target platform");
}

MipsExecutablePlan build_mips_executable_plan(
    const RelinkOptions&,
    const std::vector<unsigned char>& data)
{
    MipsExecutablePlan plan;
    plan.file_size = read_psx32(data, 0x1C);
    plan.load_address = read_psx32(data, 0x18);
    plan.initial_pc = read_psx32(data, 0x10);
    plan.initial_gp = read_psx32(data, 0x14);
    const std::uint32_t initial_sp_base = read_psx32(data, 0x30);
    const std::uint32_t initial_sp_offset = read_psx32(data, 0x34);
    plan.initial_sp =
        initial_sp_base == 0 && initial_sp_offset == 0
            ? 0x801FF000u
            : initial_sp_base + initial_sp_offset;
    if (plan.file_size == 0 || plan.file_size % 4 != 0) {
        throw std::runtime_error(
            "unsupported native lowering: executable size is not a MIPS word sequence");
    }
    if (plan.initial_pc < plan.load_address ||
        plan.initial_pc >= plan.load_address + plan.file_size) {
        throw std::runtime_error(
            "unsupported native lowering: entry point outside executable payload");
    }
    plan.payload_ram_offset = plan.load_address & 0x1FFFFFu;
    if (plan.payload_ram_offset > 0x200000u ||
        plan.file_size > 0x200000u - plan.payload_ram_offset) {
        throw std::runtime_error(
            "unsupported native lowering: executable payload exceeds PS1 RAM");
    }

    std::set<std::uint32_t> processed;
    std::queue<std::uint32_t> work;
    plan.leaders.insert(plan.initial_pc);
    work.push(plan.initial_pc);
    for (std::uint32_t target : discover_payload_pointer_targets(
             data, plan.load_address, plan.file_size)) {
        plan.leaders.insert(target);
        if (target >= plan.load_address &&
            target < plan.load_address + plan.file_size &&
            (target & 3u) == 0u) {
            plan.emittable_leaders.insert(target);
        }
        work.push(target);
    }
    const std::uint32_t cop0_word_count = plan.file_size / 4u;
    for (std::uint32_t index = 0u; index < cop0_word_count; ++index) {
        const std::uint32_t address = plan.load_address + index * 4u;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + index * 4u);
        const MipsInstructionIr ir =
            build_mips_instruction_ir(address, instruction);
        if (ir.kind == MipsInstructionKind::Cop0 && !ir.supported) {
            plan.leaders.insert(address);
            plan.emittable_leaders.insert(address);
            work.push(address);
        }
    }

    while (!work.empty()) {
        const std::uint32_t address = work.front();
        work.pop();
        if (!processed.insert(address).second) continue;
        if (address < plan.load_address ||
            address >= plan.load_address + plan.file_size ||
            (address & 3u) != 0) {
            continue;
        }
        const std::uint32_t offset = address - plan.load_address;
        if (offset + 4 > plan.file_size) continue;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        const MipsInstructionIr ir =
            build_mips_instruction_ir(address, instruction);
        if (classify_payload_region(address, instruction, true) ==
            PayloadRegionKind::Unknown) {
            continue;
        }
        if (ir.kind == MipsInstructionKind::Load ||
            ir.kind == MipsInstructionKind::Store ||
            ir.kind == MipsInstructionKind::CoprocessorLoad ||
            ir.kind == MipsInstructionKind::CoprocessorStore) {
            plan.native_host_loop_required = true;
        }
        const bool branch = ir.kind == MipsInstructionKind::Branch;
        const bool jump = ir.kind == MipsInstructionKind::Jump;
        const bool jr = ir.kind == MipsInstructionKind::Jr;
        const bool jalr = ir.kind == MipsInstructionKind::Jalr;
        const bool stop = ir.kind == MipsInstructionKind::System;

        if (branch) {
            const std::uint32_t target = ir.target;
            plan.leaders.insert(target);
            if (target >= plan.load_address &&
                target < plan.load_address + plan.file_size &&
                (target & 3u) == 0u) {
                plan.emittable_leaders.insert(target);
            }
            plan.leaders.insert(address + 8u);
            work.push(target);
            work.push(address + 8u);
        } else if (jump) {
            const std::uint32_t target = ir.target;
            if (ir.opcode == 0x03u) {
                ++plan.call_edges;
                if (target < plan.load_address ||
                    target >= plan.load_address + plan.file_size) {
                    ++plan.unresolved_indirect_transfers;
                }
            }
            if ((target & 0xFF000000u) == 0xA0000000u ||
                (target & 0xFF000000u) == 0xB0000000u ||
                (target & 0xFF000000u) == 0xC0000000u) {
                plan.leaders.insert(address + 8u);
                work.push(address + 8u);
            } else {
                plan.leaders.insert(target);
                if (target >= plan.load_address &&
                    target < plan.load_address + plan.file_size &&
                    (target & 3u) == 0u) {
                    plan.emittable_leaders.insert(target);
                }
                work.push(target);
                if (target >= plan.load_address &&
                    target < plan.load_address + plan.file_size &&
                    (target & 3u) == 0u) {
                    const std::uint32_t target_offset = target - plan.load_address;
                    if (target_offset + 4u <= plan.file_size) {
                        const std::uint32_t target_instruction =
                            read_psx32(data, PSX_HEADER_SIZE + target_offset);
                        if (build_mips_instruction_ir(
                                target, target_instruction).supported) {
                            plan.emittable_leaders.insert(target);
                        }
                    }
                }
            }
            if (ir.opcode == 0x03u) {
                plan.leaders.insert(address + 8u);
                work.push(address + 8u);
            }
        } else if (!jr && !jalr && !stop) {
            plan.leaders.insert(address + 4u);
            work.push(address + 4u);
        }

        if (jr || jalr) {
            if (jalr) {
                ++plan.call_edges;
                plan.leaders.insert(address + 8u);
                work.push(address + 8u);
            }
            const std::uint32_t resolved_target =
                resolve_static_indirect_target(
                    data, plan.load_address, plan.file_size, address, ir.rs);
            if (resolved_target >= plan.load_address &&
                resolved_target < plan.load_address + plan.file_size &&
                (resolved_target & 3u) == 0u) {
                plan.leaders.insert(resolved_target);
                plan.emittable_leaders.insert(resolved_target);
                work.push(resolved_target);
            } else {
                if ((resolved_target & 0xFF000000u) == 0xA0000000u ||
                    (resolved_target & 0xFF000000u) == 0xB0000000u ||
                    (resolved_target & 0xFF000000u) == 0xC0000000u ||
                    resolved_target == 0xA0u ||
                    resolved_target == 0xB0u ||
                    resolved_target == 0xC0u) {
                    plan.leaders.insert(address + 8u);
                    work.push(address + 8u);
                }
                const std::uint32_t return_target =
                    resolve_static_indirect_target(
                        data, plan.load_address, plan.file_size,
                        address, 31u);
                if (return_target >= plan.load_address &&
                    return_target < plan.load_address + plan.file_size &&
                    (return_target & 3u) == 0u) {
                    plan.leaders.insert(return_target);
                    work.push(return_target);
                } else {
                    const std::vector<std::uint32_t> table_targets =
                        discover_indirect_table_targets(
                            data, plan.load_address, plan.file_size,
                            address, ir.rs);
                    if (table_targets.empty()) {
                        ++plan.unresolved_indirect_transfers;
                    } else {
                        for (std::uint32_t target : table_targets) {
                            plan.leaders.insert(target);
                            if (target >= plan.load_address &&
                                target < plan.load_address + plan.file_size &&
                                (target & 3u) == 0u) {
                                plan.emittable_leaders.insert(target);
                            }
                            work.push(target);
                        }
                    }
                }
            }
        }
        if (branch || jump || jr || jalr) {
            const std::uint32_t delay_address = address + 4u;
            if (delay_address >= plan.load_address &&
                delay_address < plan.load_address + plan.file_size) {
                plan.delay_slots.insert(delay_address);
                plan.leaders.insert(delay_address);
            }
        }
    }

    std::set<std::uint32_t> boundary_addresses;
    for (std::uint32_t address : plan.leaders) {
        const auto next_leader = plan.leaders.upper_bound(address);
        if (next_leader != plan.leaders.end()) {
            const std::uint32_t block_end = *next_leader;
            if (block_end >= plan.load_address &&
                block_end < plan.load_address + plan.file_size &&
                (block_end & 3u) == 0u) {
                boundary_addresses.insert(block_end);
            }
        }
    }
    for (std::uint32_t address : boundary_addresses) {
        const std::uint32_t offset = address - plan.load_address;
        if (offset + 4u > plan.file_size) continue;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        if (build_mips_instruction_ir(address, instruction).supported) {
            plan.leaders.insert(address);
            plan.emittable_leaders.insert(address);
        }
    }

    for (std::uint32_t address : plan.leaders) {
        if (address < plan.load_address ||
            address >= plan.load_address + plan.file_size) continue;
        const std::uint32_t offset = address - plan.load_address;
        if (offset + 4u > plan.file_size) continue;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        const MipsInstructionIr ir =
            build_mips_instruction_ir(address, instruction);
        const PayloadRegionKind region =
            classify_payload_region(address, instruction, true);
        if (region == PayloadRegionKind::EmbeddedData) {
            ++plan.embedded_data_count;
            continue;
        }
        if (region == PayloadRegionKind::Instruction ||
            ir.supported ||
            ir.kind == MipsInstructionKind::Cop0 ||
            ir.kind == MipsInstructionKind::Cop1 ||
            ir.kind == MipsInstructionKind::Cop2 ||
            ir.kind == MipsInstructionKind::Cop3 ||
            ir.kind == MipsInstructionKind::CoprocessorLoad ||
            ir.kind == MipsInstructionKind::CoprocessorStore ||
            ir.kind == MipsInstructionKind::Unsupported) {
            plan.emittable_leaders.insert(address);
        }
        if (region == PayloadRegionKind::Unknown) {
            ++plan.unknown_region_count;
            continue;
        }
        ++plan.reachable_count;
        if (ir.supported) {
            ++plan.supported_count;
        } else {
            ++plan.unsupported_count;
            const UnsupportedInstruction unsupported =
                classify_unsupported_instruction(instruction);
            plan.unsupported_family_names.insert(unsupported.name);
            if (plan.first_unsupported_address == 0u) {
                plan.first_unsupported_address = address;
                plan.first_unsupported_word = instruction;
                plan.first_unsupported_name = unsupported.name;
            }
        }
    }
    for (;;) {
        bool added = false;
        const std::set<std::uint32_t> current = plan.emittable_leaders;
        for (std::uint32_t address : current) {
            const std::uint32_t next = address + 4u;
            if (next >= plan.load_address + plan.file_size) continue;
            const std::uint32_t offset = next - plan.load_address;
            if (offset + 4u > plan.file_size) continue;
            const std::uint32_t instruction =
                read_psx32(data, PSX_HEADER_SIZE + offset);
            const MipsInstructionIr ir =
                build_mips_instruction_ir(next, instruction);
            const PayloadRegionKind region =
                classify_payload_region(next, instruction, true);
            if (!ir.supported ||
                region == PayloadRegionKind::EmbeddedData ||
                ir.kind == MipsInstructionKind::Branch ||
                ir.kind == MipsInstructionKind::Jump ||
                ir.kind == MipsInstructionKind::Jr ||
                ir.kind == MipsInstructionKind::Jalr ||
                ir.kind == MipsInstructionKind::System) {
                continue;
            }
            if (plan.emittable_leaders.insert(next).second) {
                plan.leaders.insert(next);
                added = true;
            }
        }
        if (!added) break;
    }
    for (std::uint32_t address : plan.emittable_leaders) {
        const std::uint32_t bucket =
            address >> 8u;
        plan.leader_dispatch[bucket].push_back(address);
    }
    constexpr std::size_t EMISSION_CHUNK_SIZE = 512u;
    plan.leader_chunks.reserve(
        (plan.emittable_leaders.size() + EMISSION_CHUNK_SIZE - 1u) /
        EMISSION_CHUNK_SIZE);
    std::vector<std::uint32_t> chunk;
    chunk.reserve(EMISSION_CHUNK_SIZE);
    for (std::uint32_t address : plan.emittable_leaders) {
        chunk.push_back(address);
        if (chunk.size() == EMISSION_CHUNK_SIZE) {
            plan.leader_chunks.push_back(chunk);
            chunk.clear();
        }
    }
    if (!chunk.empty()) {
        plan.leader_chunks.push_back(chunk);
    }
    return plan;
}

}
