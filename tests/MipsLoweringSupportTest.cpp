#include "lowering/MipsLoweringSupport.h"
#include "lowering/MipsLowerer.h"
#include "lowering/NativeLoweringIr.h"
#include "lowering/NativeLoweringCommon.h"
#include "host/GuestFileRuntime.h"
#include "host/NativeRuntimeCore.h"
#include "format/PsExe.h"
#include "relinker/Relinker.h"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void write_word(
    std::vector<unsigned char>& data,
    std::uint32_t index,
    std::uint32_t word)
{
    const std::uint32_t offset =
        anyps1::PSX_HEADER_SIZE + index * 4u;
    data[offset] = static_cast<unsigned char>(word);
    data[offset + 1] = static_cast<unsigned char>(word >> 8);
    data[offset + 2] = static_cast<unsigned char>(word >> 16);
    data[offset + 3] = static_cast<unsigned char>(word >> 24);
}

void write_psx_field(
    std::vector<unsigned char>& data,
    std::uint32_t offset,
    std::uint32_t value)
{
    data[offset] = static_cast<unsigned char>(value);
    data[offset + 1] = static_cast<unsigned char>(value >> 8);
    data[offset + 2] = static_cast<unsigned char>(value >> 16);
    data[offset + 3] = static_cast<unsigned char>(value >> 24);
}

}

int main()
{
    try {
        std::vector<anyps1::WatchedRamRange> watched_ranges;
        if (!anyps1::parse_watched_ram_ranges(
                "0x80100000,0x80100010..0x80100020",
                watched_ranges) ||
            watched_ranges.size() != 2u ||
            watched_ranges[0].first != 0x00100000u ||
            watched_ranges[0].last != 0x00100000u ||
            watched_ranges[1].first != 0x00100010u ||
            watched_ranges[1].last != 0x00100020u ||
            anyps1::parse_watched_ram_ranges(
                "0x80100020..0x80100010", watched_ranges)) {
            throw std::runtime_error(
                "RAM diagnostic watch ranges were not parsed");
        }
        std::vector<unsigned char> sparse_data(
            anyps1::PSX_HEADER_SIZE + 520u);
        write_psx_field(sparse_data, 0x10u, 0x80010000u);
        write_psx_field(sparse_data, 0x18u, 0x80010000u);
        write_psx_field(sparse_data, 0x1Cu, 520u);
        write_word(sparse_data, 0u, 0u);
        write_word(sparse_data, 128u, 0x10000000u);
        anyps1::RelinkOptions sparse_options;
        const anyps1::MipsExecutablePlan sparse_plan =
            anyps1::build_mips_executable_plan(
                sparse_options,
                sparse_data);
        if (sparse_plan.leader_dispatch.size() < 2u) {
            throw std::runtime_error(
                "sparse leader dispatch did not span address buckets");
        }
        if (sparse_plan.leader_chunks.empty()) {
            throw std::runtime_error(
                "native lowering chunks were not created");
        }
        const anyps1::NativeLoweringIr native_ir =
            anyps1::build_native_lowering_ir(
                anyps1::TargetPlatform::Windows,
                sparse_plan,
                sparse_data);
        if (native_ir.blocks.empty() ||
            native_ir.target != anyps1::TargetPlatform::Windows) {
            throw std::runtime_error(
                "shared native lowering IR was not populated");
        }
        const anyps1::MipsInstructionIr* entry_instruction =
            anyps1::find_native_instruction(
                native_ir,
                0x80010000u);
        if (entry_instruction == nullptr ||
            entry_instruction->kind != anyps1::MipsInstructionKind::Nop) {
            throw std::runtime_error(
                "shared native lowering IR did not index decoded instructions");
        }
        for (const std::vector<std::uint32_t>& chunk :
             sparse_plan.leader_chunks) {
            if (chunk.size() > 512u) {
                throw std::runtime_error(
                    "native lowering chunk exceeds 512 leaders");
            }
        }
        const anyps1::MipsInstructionIr nop =
            anyps1::build_mips_instruction_ir(0x80010000u, 0u);
        if (nop.kind != anyps1::MipsInstructionKind::Nop) {
            throw std::runtime_error("NOP was not decoded into the instruction IR");
        }
        const anyps1::MipsInstructionIr branch =
            anyps1::build_mips_instruction_ir(
                0x80010000u,
                0x10000002u);
        if (branch.kind != anyps1::MipsInstructionKind::Branch ||
            branch.target != 0x8001000Cu ||
            !anyps1::mips_is_control_transfer(branch) ||
            !anyps1::mips_has_delay_slot(branch) ||
            !anyps1::mips_ends_native_block(branch)) {
            throw std::runtime_error("branch was not decoded into the instruction IR");
        }
        if (anyps1::classify_native_mmio(0x1F801810u) !=
                anyps1::NativeMmioDevice::Gpu ||
            anyps1::classify_native_mmio(0x1F801C00u) !=
                anyps1::NativeMmioDevice::Spu ||
            anyps1::NativeRuntimeCadence::device_cycles(false, false) !=
                1024u) {
            throw std::runtime_error(
                "shared native runtime policy classified devices incorrectly");
        }
        const std::uint8_t path_memory[] =
            "CdRom:\\PSX\\DATA\\LEVEL;1";
        char normalized_path[64]{};
        if (!anyps1::GuestFileRuntime::normalize_path(
                path_memory,
                0x80000000u,
                sizeof(path_memory),
                normalized_path,
                sizeof(normalized_path),
                '\\') ||
            std::strcmp(normalized_path, "PSX\\DATA\\LEVEL") != 0) {
            throw std::runtime_error(
                "shared guest file path normalization failed");
        }
        const std::uint8_t package_path[] =
            "CdRom:\\DISCS\\BIN\\PSX\\DATA\\LEVEL;1";
        if (!anyps1::GuestFileRuntime::normalize_path(
                package_path,
                0x80000000u,
                sizeof(package_path),
                normalized_path,
                sizeof(normalized_path),
                '\\')) {
            throw std::runtime_error(
                "package guest file path normalization failed");
        }
        anyps1::GuestFileRuntime::ResolutionCandidate candidates[3]{};
        const std::size_t candidate_count =
            anyps1::GuestFileRuntime::resolution_candidates(
                normalized_path,
                candidates,
                sizeof(candidates) / sizeof(candidates[0]));
        if (candidate_count != 3u ||
            std::string(
                candidates[0].path, candidates[0].length) !=
                "DISCS\\BIN\\PSX\\DATA\\LEVEL" ||
            std::string(
                candidates[1].path, candidates[1].length) !=
                "PSX\\DATA\\LEVEL" ||
            std::string(
                candidates[2].path, candidates[2].length) !=
                "LEVEL") {
            throw std::runtime_error(
                "guest file resolution candidates were not normalized");
        }
        const std::uint8_t traversal_path[] =
            "CdRom:\\PSX\\..\\LEVEL;1";
        if (anyps1::GuestFileRuntime::normalize_path(
                traversal_path,
                0x80000000u,
                sizeof(traversal_path),
                normalized_path,
                sizeof(normalized_path),
                '\\')) {
            throw std::runtime_error(
                "guest file path traversal was not rejected");
        }
        if (anyps1::GuestFileRuntime::normalize_result(-2) !=
                0xffffffffu ||
            anyps1::GuestFileRuntime::normalize_result(7) != 7u) {
            throw std::runtime_error(
                "guest file result normalization failed");
        }
        std::vector<unsigned char> executable_header(2048u);
        std::memcpy(executable_header.data(), "PS-X EXE", 8u);
        write_psx_field(
            executable_header, 0x10u, 0x80010000u);
        write_psx_field(
            executable_header, 0x14u, 0x80020000u);
        write_psx_field(
            executable_header, 0x18u, 0x80010000u);
        write_psx_field(executable_header, 0x1Cu, 4u);
        write_psx_field(executable_header, 0x30u, 0x801FFF00u);
        write_psx_field(executable_header, 0x34u, 0x40u);
        anyps1::GuestFileRuntime::ExecutableHeader parsed_header{};
        if (!anyps1::GuestFileRuntime::parse_executable_header(
                executable_header.data(),
                executable_header.size(),
                0x00200000u,
                parsed_header) ||
            parsed_header.entry != 0x80010000u ||
            parsed_header.gp != 0x80020000u ||
            parsed_header.load_address != 0x10000u ||
            parsed_header.file_size != 4u ||
            parsed_header.stack_pointer != 0x801FFF40u) {
            throw std::runtime_error(
                "shared PS-X EXE header parsing failed");
        }
        executable_header[0] = 'P' + 1u;
        if (anyps1::GuestFileRuntime::parse_executable_header(
                executable_header.data(),
                executable_header.size(),
                0x00200000u,
                parsed_header)) {
            throw std::runtime_error(
                "invalid PS-X EXE magic was accepted");
        }
        executable_header[0] = 'P';
        write_psx_field(
            executable_header, 0x18u, 0x801FFFFCu);
        write_psx_field(executable_header, 0x1Cu, 8u);
        if (anyps1::GuestFileRuntime::parse_executable_header(
                executable_header.data(),
                executable_header.size(),
                0x00200000u,
                parsed_header)) {
            throw std::runtime_error(
                "out-of-range PS-X EXE payload was accepted");
        }
        const anyps1::MipsInstructionIr load =
            anyps1::build_mips_instruction_ir(
                0x80010000u,
                0x8D020020u);
        if (load.kind != anyps1::MipsInstructionKind::Load ||
            load.size != 4u ||
            load.rs != 8u ||
            load.rt != 2u ||
            !load.supported) {
            throw std::runtime_error("load was not decoded into the instruction IR");
        }
        const anyps1::MipsInstructionIr jalr =
            anyps1::build_mips_instruction_ir(
                0x80011110u,
                0x0040F809u);
        if (jalr.kind != anyps1::MipsInstructionKind::Jalr ||
            jalr.rs != 2u ||
            jalr.rd != 31u ||
            !jalr.supported) {
            throw std::runtime_error(
                "RAM-loaded JALR was not decoded into the instruction IR");
        }
        const anyps1::MipsInstructionIr addu =
            anyps1::build_mips_instruction_ir(
                0x80010000u,
                0x00651821u);
        if (addu.kind != anyps1::MipsInstructionKind::Arithmetic ||
            addu.rs != 3u ||
            addu.rt != 5u ||
            addu.rd != 3u ||
            addu.overflow_check ||
            !addu.supported) {
            throw std::runtime_error(
                "ADDU was not decoded into the instruction IR");
        }
        const anyps1::MipsInstructionIr add =
            anyps1::build_mips_instruction_ir(
                0x80010000u,
                0x00651820u);
        const anyps1::MipsInstructionIr addi =
            anyps1::build_mips_instruction_ir(
                0x80010000u,
                0x2063FFFFu);
        if (!add.overflow_check || !addi.overflow_check ||
            add.kind != anyps1::MipsInstructionKind::Arithmetic ||
            addi.kind != anyps1::MipsInstructionKind::Immediate) {
            throw std::runtime_error(
                "signed ADD/ADDI did not retain overflow semantics");
        }
        const anyps1::MipsInstructionIr srlv =
            anyps1::build_mips_instruction_ir(
                0x80010000u,
                0x00621806u);
        if (srlv.kind != anyps1::MipsInstructionKind::Shift ||
            srlv.rs != 3u ||
            srlv.rt != 2u ||
            srlv.rd != 3u ||
            !srlv.supported) {
            throw std::runtime_error(
                "SRLV was not decoded into the instruction IR");
        }
        const std::uint32_t unaligned_opcodes[] = {
            0x88220000u, 0x98260000u, 0xA82A0000u, 0xB82E0000u
        };
        for (const std::uint32_t word : unaligned_opcodes) {
            const anyps1::MipsInstructionIr unaligned =
                anyps1::build_mips_instruction_ir(
                    0x80010000u,
                    word);
            if (!unaligned.supported ||
                unaligned.size != 4u ||
                (unaligned.kind != anyps1::MipsInstructionKind::Load &&
                 unaligned.kind != anyps1::MipsInstructionKind::Store)) {
                throw std::runtime_error(
                    "unaligned MIPS load/store was not decoded consistently");
            }
        }
        const anyps1::MipsInstructionIr reserved =
            anyps1::build_mips_instruction_ir(
                0x80010000u,
                0x004236ADu);
        if (reserved.supported ||
            reserved.kind != anyps1::MipsInstructionKind::Unsupported) {
            throw std::runtime_error(
                "reserved SPECIAL 0x2D was silently treated as supported");
        }
        const anyps1::MipsInstructionIr nop_ir =
            anyps1::build_mips_instruction_ir(0x80010000u, 0u);
        if (!nop_ir.supported ||
            nop_ir.kind != anyps1::MipsInstructionKind::Nop) {
            throw std::runtime_error(
                "NOP support was not represented consistently");
        }
        constexpr std::uint32_t load_address = 0x80010000u;
        constexpr std::uint32_t file_size = 112u;
        std::vector<unsigned char> data(
            anyps1::PSX_HEADER_SIZE + file_size);
        write_word(data, 0, 0x3C088001u);
        write_word(data, 1, 0x35080020u);
        const std::uint32_t resolved =
            anyps1::resolve_static_indirect_target(
                data,
                load_address,
                file_size,
                load_address + 8u,
                8u);
        if (resolved != load_address + 0x20u) {
            throw std::runtime_error("constant target was not resolved");
        }

        write_word(data, 0, 0x240800A0u);
        const std::uint32_t zero_based =
            anyps1::resolve_static_indirect_target(
                data,
                load_address,
                file_size,
                load_address + 4u,
                8u);
        if (zero_based != 0xA0u) {
            throw std::runtime_error(
                "zero-based immediate target was not resolved");
        }
        write_word(data, 0, 0x3C088001u);

        write_word(data, 2, 0x8D084000u);
        write_word(data, 3, 0x01000008u);
        const std::uint32_t overwritten =
            anyps1::resolve_static_indirect_target(
                data,
                load_address,
                file_size,
                load_address + 12u,
                8u);
        if (overwritten != 0) {
            throw std::runtime_error(
                "constant target survived an intervening register load");
        }

        write_word(data, 1, 0u);
        write_word(data, 2, 0x8D080020u);
        write_word(data, 8, load_address + 28u);
        const std::uint32_t loaded =
            anyps1::resolve_static_indirect_target(
                data,
                load_address,
                file_size,
                load_address + 12u,
                8u);
        if (loaded != load_address + 28u) {
            throw std::runtime_error("payload-loaded target was not resolved");
        }

        write_word(data, 8, 0x34028001u);
        write_word(data, 9, 0x8C420020u);
        write_word(data, 10, 0x24420004u);
        write_word(data, 11, 0u);
        write_word(data, 12, 0x3C048001u);
        write_word(data, 13, 0x24840040u);
        write_word(data, 14, 0x24840004u);
        write_word(data, 15, 0u);
        write_word(data, 16, 0x34048001u);
        write_word(data, 17, 0xAC840000u);
        write_word(data, 18, 0x3C048001u);
        write_word(data, 19, 0u);
        write_word(data, 20, load_address + 32u);
        write_word(data, 21, load_address + 48u);
        write_word(data, 22, load_address + 64u);
        write_word(data, 23, load_address + 32u);
        write_word(data, 24, load_address + 48u);
        write_word(data, 25, load_address + 64u);
        write_word(data, 26, load_address + 32u);
        write_word(data, 27, load_address + 48u);
        write_psx_field(data, 0x10u, load_address);
        write_psx_field(data, 0x18u, load_address);
        write_psx_field(data, 0x1Cu, file_size);
        const std::vector<std::uint32_t> pointer_targets =
            anyps1::discover_payload_pointer_targets(
                data,
                load_address,
                file_size);
        if (pointer_targets.size() != 3u ||
            pointer_targets[0] != load_address + 32u ||
            pointer_targets[1] != load_address + 48u ||
            pointer_targets[2] != load_address + 64u) {
            throw std::runtime_error(
                "contiguous payload pointer table was not discovered");
        }
        anyps1::RelinkOptions pointer_options;
        const anyps1::MipsExecutablePlan pointer_plan =
            anyps1::build_mips_executable_plan(pointer_options, data);
        if (pointer_plan.ram_pointer_initializers.empty()) {
            throw std::runtime_error(
                "payload pointer table did not produce RAM initializers");
        }
        write_word(data, 8, load_address + 32u);
        write_word(data, 9, load_address + 48u);
        write_word(data, 10, 0xE2F5F4A0u);
        write_word(data, 11, 0u);
        write_word(data, 12, 0x01000008u);
        const std::vector<std::uint32_t> filtered_targets =
            anyps1::discover_indirect_table_targets(
                data,
                load_address,
                file_size,
                load_address + 12u,
                8u);
        if (filtered_targets.size() != 2u ||
            filtered_targets[0] != load_address + 32u ||
            filtered_targets[1] != load_address + 48u) {
            throw std::runtime_error(
                "indirect jump table retained unsupported target words");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "MIPS lowering support test failed: "
                  << error.what() << "\n";
        return 1;
    }
}
