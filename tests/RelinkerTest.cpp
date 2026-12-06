#include "relinker/Relinker.h"
#include "lowering/MipsLowerer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <iterator>
#include <vector>
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#else
#include <process.h>
#endif

int main(int argc, char** argv)
{
    const bool overlay_provenance_only =
        argc == 3 &&
        std::string(argv[1]) == "--overlay-provenance";
    if (!overlay_provenance_only && argc != 2) {
        std::cerr << "Usage: anyps1_relinker_test "
                     "[--overlay-provenance] <generated-fixture.ps-exe>\n";
        return 1;
    }
    const char* fixture_path =
        overlay_provenance_only ? argv[2] : argv[1];
    const std::filesystem::path fixture(fixture_path);
#ifdef _WIN32
    const long process_id = _getpid();
#else
    const long process_id = static_cast<long>(getpid());
#endif
    const std::filesystem::path game_root =
        std::filesystem::temp_directory_path() /
        ("anyps1-relinker-test-" +
         fixture.stem().string() + "-" +
         std::to_string(process_id));
    const std::filesystem::path input =
        game_root / "SCUS_941.63";
    const std::filesystem::path output =
        game_root / "game.elf";
    const std::filesystem::path windows_output =
        game_root / "game.exe";
    const std::string input_path = input.string();
    const std::string output_path = output.string();
    const std::string windows_output_path = windows_output.string();
    const std::string game_root_path = game_root.string();
    std::error_code remove_error;
    try {
        if (!std::filesystem::is_regular_file(fixture_path)) {
            throw std::runtime_error("missing relinker fixture");
        }
        std::filesystem::remove_all(game_root, remove_error);
        std::filesystem::create_directories(game_root);
        std::filesystem::copy_file(fixture_path, input);
        std::ofstream system_cnf(std::filesystem::path(game_root) / "SYSTEM.CNF");
        system_cnf << "BOOT=cdrom:\\SCUS_941.63;1\n";
        system_cnf.close();
        if (std::string(fixture_path).find(
                "native-bios-overlay.ps-exe") != std::string::npos) {
            const std::filesystem::path overlay =
                std::filesystem::path(fixture_path).parent_path() /
                "native-bios-overlay-data.bin";
            std::filesystem::copy_file(
                overlay,
                std::filesystem::path(game_root) / "OVERLAY.BIN",
                std::filesystem::copy_options::overwrite_existing);
            std::filesystem::copy_file(
                overlay,
                std::filesystem::path(game_root) / "UNRELATED.X",
                std::filesystem::copy_options::overwrite_existing);
            anyps1::RelinkOptions overlay_options;
            overlay_options.input = game_root_path;
            overlay_options.target = anyps1::TargetPlatform::Windows;
            std::ifstream primary(input_path, std::ios::binary);
            const std::vector<unsigned char> primary_data{
                std::istreambuf_iterator<char>(primary),
                std::istreambuf_iterator<char>()
            };
            const anyps1::MipsExecutablePlan overlay_plan =
                anyps1::build_mips_executable_plan(
                    overlay_options, primary_data);
            if (overlay_plan.overlays.size() != 1u ||
                std::filesystem::path(
                    overlay_plan.overlays.front().source_path).filename() !=
                    "OVERLAY.BIN" ||
                overlay_plan.overlays.front().cfg.leaders.empty() ||
                overlay_plan.overlays.front().cfg.emittable_leaders.empty() ||
                overlay_plan.overlays.front().cfg.reachable_count == 0u) {
                throw std::runtime_error(
                    "unreferenced executable-shaped file was discovered as an overlay");
            }
            if (overlay_provenance_only) {
                const std::filesystem::path raw_overlay =
                    std::filesystem::path(fixture_path).parent_path() /
                    "native-relocated-overlay-data.bin";
                std::filesystem::copy_file(
                    raw_overlay,
                    std::filesystem::path(game_root) / "RAW.DAT",
                    std::filesystem::copy_options::overwrite_existing);
                const anyps1::MipsExecutablePlan raw_plan =
                    anyps1::build_mips_executable_plan(
                        overlay_options, primary_data);
                const auto raw = std::find_if(
                    raw_plan.overlays.begin(),
                    raw_plan.overlays.end(),
                    [](const anyps1::MipsExecutableOverlay& candidate) {
                        return candidate.raw_relocated;
                    });
                if (raw == raw_plan.overlays.end() ||
                    raw->load_address != 0x80080000u ||
                    raw_plan.emittable_leaders.find(0x80080500u) ==
                        raw_plan.emittable_leaders.end()) {
                    throw std::runtime_error(
                        "relocated raw overlay was not lowered for Windows");
                }
                overlay_options.target = anyps1::TargetPlatform::Linux;
                const anyps1::MipsExecutablePlan linux_raw_plan =
                    anyps1::build_mips_executable_plan(
                        overlay_options, primary_data);
                const auto linux_raw = std::find_if(
                    linux_raw_plan.overlays.begin(),
                    linux_raw_plan.overlays.end(),
                    [](const anyps1::MipsExecutableOverlay& candidate) {
                        return candidate.raw_relocated;
                    });
                if (linux_raw == linux_raw_plan.overlays.end() ||
                    linux_raw->load_address != 0x80080000u ||
                    linux_raw_plan.emittable_leaders.find(0x80080500u) ==
                        linux_raw_plan.emittable_leaders.end()) {
                    throw std::runtime_error(
                        "relocated raw overlay was not lowered for Linux");
                }
                std::filesystem::remove_all(game_root, remove_error);
                return 0;
            }
        } else if (overlay_provenance_only) {
            throw std::runtime_error(
                "overlay provenance test requires an overlay fixture");
        }

        {
            anyps1::RelinkOptions missing_target_options;
            missing_target_options.input = game_root_path;
            try {
                anyps1::relink(missing_target_options);
                throw std::runtime_error("relink unexpectedly accepted a missing target");
            } catch (const std::exception& error) {
                if (std::string(error.what()).find("target platform must be set explicitly") ==
                    std::string::npos) {
                    throw;
                }
            }
        }
        for (const anyps1::TargetArchitecture architecture :
             {anyps1::TargetArchitecture::ELF32,
              anyps1::TargetArchitecture::ARM64}) {
            anyps1::RelinkOptions unsupported_architecture;
            unsupported_architecture.input = game_root_path;
            unsupported_architecture.target = anyps1::TargetPlatform::Linux;
            unsupported_architecture.architecture = architecture;
            try {
                anyps1::relink(unsupported_architecture);
                throw std::runtime_error(
                    "relink unexpectedly accepted an unsupported architecture");
            } catch (const std::exception& error) {
                if (std::string(error.what()).find(
                        "native architecture lowering is not implemented") ==
                    std::string::npos) {
                    throw;
                }
            }
        }

        if (std::string(fixture_path).find("native-bios-vector.ps-exe") != std::string::npos) {
#ifdef _WIN32
            anyps1::RelinkOptions bios_windows_options;
            bios_windows_options.input = game_root_path;
            bios_windows_options.target = anyps1::TargetPlatform::Windows;
            if (!anyps1::relink(bios_windows_options)) {
                throw std::runtime_error("partial BIOS-vector fixture Windows relink failed");
            }
            std::ifstream bios_pe(windows_output_path, std::ios::binary);
            char bios_magic[2]{};
            bios_pe.read(bios_magic, 2);
            if (bios_pe.gcount() != 2 || bios_magic[0] != 'M' || bios_magic[1] != 'Z') {
                throw std::runtime_error("BIOS-vector fixture produced invalid Windows PE");
            }
            bios_pe.close();
            std::filesystem::remove_all(game_root, remove_error);
            return 0;
#else
            anyps1::RelinkOptions bios_options;
            bios_options.input = game_root;
            bios_options.target = anyps1::TargetPlatform::Linux;
            if (!anyps1::relink(bios_options)) {
                throw std::runtime_error("partial BIOS-vector fixture relink failed");
            }
            std::filesystem::remove_all(game_root, remove_error);
            return 0;
#endif
        }

        {
            std::ifstream candidate(input_path, std::ios::binary);
            std::vector<unsigned char> bytes{
                std::istreambuf_iterator<char>(candidate),
                std::istreambuf_iterator<char>()
            };
            bool malformed = bytes.size() < 2048
                || std::memcmp(bytes.data(), "PS-X EXE", 8) != 0;
            if (!malformed && bytes.size() >= 0x20) {
                const std::uint32_t declared =
                    static_cast<std::uint32_t>(bytes[0x1C])
                    | (static_cast<std::uint32_t>(bytes[0x1D]) << 8)
                    | (static_cast<std::uint32_t>(bytes[0x1E]) << 16)
                    | (static_cast<std::uint32_t>(bytes[0x1F]) << 24);
                malformed = 2048ULL + declared > bytes.size();
            }
            if (malformed) {
                candidate.close();
                anyps1::RelinkOptions malformed_options;
                malformed_options.input = game_root_path;
                malformed_options.target = anyps1::TargetPlatform::Linux;
                try {
                    anyps1::relink(malformed_options);
                    throw std::runtime_error("malformed fixture unexpectedly relinked");
                } catch (const std::exception& error) {
                    if (std::string(error.what()).find("unsupported") == std::string::npos
                        && std::string(error.what()).find("truncated") == std::string::npos
                        && std::string(error.what()).find("invalid") == std::string::npos
                        && std::string(error.what()).find("shorter") == std::string::npos
                        && std::string(error.what()).find("declared size") == std::string::npos) {
                        throw;
                    }
                }
                anyps1::RelinkOptions malformed_windows_options;
                malformed_windows_options.input = game_root_path;
                malformed_windows_options.target = anyps1::TargetPlatform::Windows;
                try {
                    anyps1::relink(malformed_windows_options);
                    throw std::runtime_error("malformed fixture unexpectedly relinked for Windows");
                } catch (const std::exception& error) {
                    if (std::string(error.what()).find("unsupported") == std::string::npos
                        && std::string(error.what()).find("truncated") == std::string::npos
                        && std::string(error.what()).find("invalid") == std::string::npos
                        && std::string(error.what()).find("shorter") == std::string::npos
                        && std::string(error.what()).find("declared size") == std::string::npos) {
                        throw;
                    }
                }
                std::filesystem::remove_all(game_root, remove_error);
                return 0;
            }
        }

#ifndef _WIN32
        const std::filesystem::path package_disc =
            game_root / "game.anyps1" / "disc1";
        std::filesystem::create_directories(package_disc / "media");
        const std::filesystem::path raw_fixture =
            std::filesystem::path(__FILE__).parent_path() /
                "fixtures" / "cue" / "discs" / "Disc1.bin";
        std::filesystem::copy_file(
            raw_fixture,
            package_disc / "media" / "residual-sectors.bin",
            std::filesystem::copy_options::overwrite_existing);
        std::ofstream package_manifest(package_disc / "manifest.json");
        package_manifest
            << "{\"format\":\"AnyPS1 extracted disc\",\"version\":2,"
            << "\"sectorCount\":"
            << (std::filesystem::file_size(raw_fixture) / 2352u)
            << ",\"tracks\":[{\"number\":1,"
            << "\"mode\":\"MODE2/2352\",\"start_lba\":0}],"
            << "\"extents\":[{\"startLba\":0,\"sectorCount\":"
            << (std::filesystem::file_size(raw_fixture) / 2352u)
            << ",\"kind\":\"raw\","
            << "\"source\":\"media/residual-sectors.bin\","
            << "\"sourceOffset\":0,\"payloadOffset\":0,"
            << "\"payloadSize\":2352,\"overheadStride\":0}]}";
        package_manifest.close();
        anyps1::RelinkOptions options;
        options.input = game_root_path;
        options.target = anyps1::TargetPlatform::Linux;
        if (!anyps1::relink(options)) {
            throw std::runtime_error("native relink failed");
        }
        for (const auto& entry :
             std::filesystem::directory_iterator(game_root)) {
            if (entry.is_regular_file() &&
                entry.path().filename() != output.filename() &&
                entry.path().filename() != windows_output.filename()) {
                std::filesystem::copy_file(
                    entry.path(),
                    package_disc / entry.path().filename(),
                    std::filesystem::copy_options::overwrite_existing);
            }
        }
        std::ifstream artifact(output_path, std::ios::binary);
        std::array<unsigned char, 4> elf_magic{};
        artifact.read(reinterpret_cast<char*>(elf_magic.data()), elf_magic.size());
        if (elf_magic[0] != 0x7F || elf_magic[1] != 'E'
            || elf_magic[2] != 'L' || elf_magic[3] != 'F') {
            throw std::runtime_error("invalid native ELF output");
        }
        const std::string readelf_command =
            "readelf -h -l -S -d \"" + output_path + "\"";
        FILE* elf_header = popen(readelf_command.c_str(), "r");
        if (elf_header == nullptr) {
            throw std::runtime_error("cannot inspect generated ELF");
        }
        std::string elf_diagnostics;
        std::array<char, 256> elf_capture{};
        while (std::fgets(elf_capture.data(), static_cast<int>(elf_capture.size()), elf_header) != nullptr) {
            elf_diagnostics += elf_capture.data();
        }
        const int elf_status = pclose(elf_header);
        if (elf_status != 0) {
            throw std::runtime_error("readelf rejected generated ELF");
        }
        if (elf_diagnostics.find("ELF64") == std::string::npos
            || elf_diagnostics.find("Advanced Micro Devices X86-64") == std::string::npos
            || elf_diagnostics.find("Start of program headers:") == std::string::npos
            || elf_diagnostics.find("Start of section headers:") == std::string::npos) {
            throw std::runtime_error("generated ELF lacks valid host-native metadata");
        }
        const std::string run_command =
            "timeout -k 1s 3s \"" + output_path +
            "\" --log-level info --log-stdout";
        FILE* executable = popen(run_command.c_str(), "r");
        if (executable == nullptr) {
            throw std::runtime_error("cannot start native ELF artifact");
        }
        std::string terminal_output;
        std::array<char, 256> capture{};
        while (std::fgets(capture.data(), static_cast<int>(capture.size()), executable) != nullptr) {
            terminal_output += capture.data();
        }
        const int capture_status = pclose(executable);
        const int exit_status =
            WIFEXITED(capture_status) ? WEXITSTATUS(capture_status) : -1;
#ifndef NDEBUG
        if (terminal_output.find("ANYPS1_DEBUG_REPORT=") ==
                std::string::npos ||
            terminal_output.find("\"overlays\":") ==
                std::string::npos) {
            throw std::runtime_error(
                "debug native ELF did not emit its embedded JSON report");
        }
#endif
        const bool partial_fixture =
            std::string(fixture_path).find("native-unsupported.ps-exe") != std::string::npos
            || std::string(fixture_path).find("coprocessor-coverage.ps-exe") != std::string::npos
            || std::string(fixture_path).find("native-reserved-special-2d.ps-exe") !=
                std::string::npos;
        const bool host_unsupported_fixture =
            std::string(fixture_path).find("native-host-integration.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-device-timer.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-mmio-frame-tick.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-dynamic-jalr.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-cop1.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-cop2-transfers.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("load-family-delay.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-windows-host-loop.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-dma-register-sequence.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-cop0-lwc0.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-break-continuation.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-bios-next-blockers.ps-exe") !=
            std::string::npos ||
            std::string(fixture_path).find("native-startup-loop.ps-exe") !=
            std::string::npos;
        const bool memory_boundary_fixture =
            std::string(fixture_path).find("memory-boundary.ps-exe") !=
            std::string::npos;
        if (!host_unsupported_fixture && exit_status != 0 &&
            !(partial_fixture && exit_status == 16)) {
            if (memory_boundary_fixture && exit_status == 13) {
                std::filesystem::remove(output, remove_error);
                std::filesystem::remove(windows_output, remove_error);
                std::error_code remove_error;
#ifdef _WIN32
                _putenv_s("ANYPS1_KEEP_ASSEMBLY", "");
#else
                unsetenv("ANYPS1_KEEP_ASSEMBLY");
#endif
                std::filesystem::remove_all(game_root, remove_error);
                return 0;
            }
            throw std::runtime_error(
                "native ELF artifact did not exit successfully (" +
                std::to_string(exit_status) + "): " +
                terminal_output);
        }
        if (terminal_output.find("AnyPS1 native executable diagnostics") == std::string::npos
            || terminal_output.find("target=linux") == std::string::npos
            || terminal_output.find("entry_point=0x") == std::string::npos) {
            throw std::runtime_error("native ELF artifact lacks comprehensive diagnostics");
        }
        if (partial_fixture &&
            (terminal_output.find("unsupported_instructions=") == std::string::npos ||
             terminal_output.find("first_unsupported_gap=0x") == std::string::npos)) {
            throw std::runtime_error("partial native ELF lacks unsupported lowering diagnostics");
        }
        if (std::string(fixture_path).find("native-windows-host-loop.ps-exe") !=
                std::string::npos &&
            terminal_output.find("unsupported_instructions=0") == std::string::npos) {
            throw std::runtime_error(
                "Windows host-loop fixture lacked zero-gap lowering diagnostics");
        }
        if (std::string(fixture_path).find("native-break-continuation.ps-exe") !=
                std::string::npos &&
            (exit_status != 17 ||
             terminal_output.find("unsupported_instructions=0") == std::string::npos)) {
            throw std::runtime_error(
                "BREAK continuation fixture did not report its continuation status");
        }
        if (std::string(fixture_path).find("native-startup-loop.ps-exe") !=
                std::string::npos &&
            (terminal_output.find("unsupported_instructions=0") == std::string::npos ||
             terminal_output.find("lowered_coverage_percent=") == std::string::npos)) {
            throw std::runtime_error(
                "startup loop fixture lacked lowering coverage diagnostics");
        }
        if (std::string(fixture_path).find("delay-slot-data-boundary.ps-exe") !=
                std::string::npos &&
            (terminal_output.find("unsupported_instructions=0\n") ==
                 std::string::npos ||
             terminal_output.find("first_unsupported_gap=none") ==
                 std::string::npos)) {
            throw std::runtime_error(
                "delay-slot fall-through incorrectly reached embedded data");
        }
        if (std::string(fixture_path).find(
                "native-dma-register-sequence.ps-exe") !=
            std::string::npos) {
            (void)terminal_output;
        }
        if (std::string(fixture_path).find(
                "native-audio-timing.ps-exe") != std::string::npos &&
            terminal_output.find("unsupported_instructions=0") ==
                std::string::npos) {
            throw std::runtime_error(
                "audio timing fixture lacked zero-gap lowering coverage");
        }
        if (terminal_output.find("lowered_coverage_percent=") == std::string::npos ||
            terminal_output.find("call_edges=") == std::string::npos ||
            terminal_output.find("unresolved_indirect_transfers=") == std::string::npos ||
            terminal_output.find("reachable_words=") == std::string::npos ||
            terminal_output.find("supported_reachable_words=") == std::string::npos ||
            terminal_output.find("embedded_data_words=") == std::string::npos ||
            terminal_output.find("unknown_region_words=") == std::string::npos ||
            terminal_output.find("host_loop input=1") == std::string::npos) {
            throw std::runtime_error("native ELF lacks CFG coverage diagnostics");
        }
#endif

        anyps1::RelinkOptions windows_options;
        windows_options.input = game_root_path;
        windows_options.target = anyps1::TargetPlatform::Windows;
#ifdef _WIN32
        _putenv_s("ANYPS1_KEEP_ASSEMBLY", "1");
#else
        setenv("ANYPS1_KEEP_ASSEMBLY", "1", 1);
#endif
        if (!anyps1::relink(windows_options)) {
            throw std::runtime_error("Windows PE relink failed");
        }
        const std::filesystem::path native_source =
            std::filesystem::path(windows_output_path).string() +
            ".native-pe.0.cpp";
        std::ifstream source(native_source);
        if (!source) {
            throw std::runtime_error(
                "Windows PE relink did not preserve a native source chunk");
        }
        std::ifstream pe(windows_output_path, std::ios::binary);
        std::vector<unsigned char> pe_bytes{
            std::istreambuf_iterator<char>(pe),
            std::istreambuf_iterator<char>()
        };
        pe.close();
#ifndef NDEBUG
        const std::string debug_prefix = "ANYPS1_DEBUG_REPORT=";
        if (std::search(
                pe_bytes.begin(),
                pe_bytes.end(),
                debug_prefix.begin(),
                debug_prefix.end()) == pe_bytes.end()) {
            throw std::runtime_error(
                "debug Windows PE lacks the embedded JSON report");
        }
#endif
        if (pe_bytes.size() < 392
            || pe_bytes[0] != 'M'
            || pe_bytes[1] != 'Z') {
            throw std::runtime_error("invalid Windows PE DOS signature");
        }
        const std::uint32_t pe_offset =
            static_cast<std::uint32_t>(pe_bytes[0x3C])
            | (static_cast<std::uint32_t>(pe_bytes[0x3D]) << 8)
            | (static_cast<std::uint32_t>(pe_bytes[0x3E]) << 16)
            | (static_cast<std::uint32_t>(pe_bytes[0x3F]) << 24);
        if (pe_offset + 24 > pe_bytes.size()
            || pe_bytes[pe_offset] != 'P'
            || pe_bytes[pe_offset + 1] != 'E'
            || pe_bytes[pe_offset + 2] != '\0'
            || pe_bytes[pe_offset + 3] != '\0') {
            throw std::runtime_error("invalid Windows PE signature");
        }
        const std::uint16_t optional_magic =
            static_cast<std::uint16_t>(pe_bytes[pe_offset + 24])
            | (static_cast<std::uint16_t>(pe_bytes[pe_offset + 25]) << 8);
        if (optional_magic != 0x20B) {
            throw std::runtime_error("Windows PE output is not PE32+");
        }
        const std::uint32_t optional_offset = pe_offset + 24;
        const std::uint16_t machine =
            static_cast<std::uint16_t>(pe_bytes[pe_offset + 4])
            | (static_cast<std::uint16_t>(pe_bytes[pe_offset + 5]) << 8);
        if (machine != 0x8664) {
            throw std::runtime_error("Windows PE output is not AMD64");
        }
        const std::uint32_t entry_rva =
            static_cast<std::uint32_t>(pe_bytes[optional_offset + 16])
            | (static_cast<std::uint32_t>(pe_bytes[optional_offset + 17]) << 8)
            | (static_cast<std::uint32_t>(pe_bytes[optional_offset + 18]) << 16)
            | (static_cast<std::uint32_t>(pe_bytes[optional_offset + 19]) << 24);
        if (entry_rva < 0x1000) {
            throw std::runtime_error("Windows PE output has invalid entry RVA");
        }
        const std::uint32_t number_of_rva =
            static_cast<std::uint32_t>(pe_bytes[optional_offset + 108])
            | (static_cast<std::uint32_t>(pe_bytes[optional_offset + 109]) << 8)
            | (static_cast<std::uint32_t>(pe_bytes[optional_offset + 110]) << 16)
            | (static_cast<std::uint32_t>(pe_bytes[optional_offset + 111]) << 24);
        if (number_of_rva != 16) {
            throw std::runtime_error("Windows PE output has invalid RVA directory count");
        }
        const std::uint16_t section_count =
            static_cast<std::uint16_t>(pe_bytes[pe_offset + 6])
            | (static_cast<std::uint16_t>(pe_bytes[pe_offset + 7]) << 8);
        if (section_count < 2 || section_count > 32) {
            throw std::runtime_error("Windows PE output has invalid section count");
        }

        std::filesystem::remove(output, remove_error);
        std::filesystem::remove(windows_output, remove_error);
        std::filesystem::remove_all(game_root, remove_error);
        return 0;
    } catch (const std::exception& error) {
        std::filesystem::remove(output, remove_error);
        std::filesystem::remove(windows_output, remove_error);
        std::filesystem::remove_all(game_root, remove_error);
        std::cerr << "Relinker test failed: " << error.what() << "\n";
        return 1;
    }
}
