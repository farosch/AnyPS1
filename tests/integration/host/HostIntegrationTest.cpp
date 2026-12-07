#include "gpu/Graphics.h"
#include "host/HostServices.h"
#include "host/BiosTableRuntime.h"
#include "host/BiosEventRuntime.h"
#include "host/GuestFileRuntime.h"
#include "host/GuestMemoryRuntime.h"
#include "host/HostTiming.h"
#include "host/NativeMediaRuntime.h"
#include "host/NativeHostAbi.h"
#include "host/NativeHostRuntime.h"
#include "input/ScriptedInput.h"
#include "host/InterruptRuntime.h"
#include "input/Input.h"
#include "audio/XaAdpcm.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <filesystem>
#include <vector>
#include <cstdlib>
#include <sstream>
#include <string>

namespace {

void write_locator_package(
    const std::filesystem::path& root,
    const std::filesystem::path& raw_source)
{
    std::filesystem::create_directories(root / "media");
    std::filesystem::copy_file(
        raw_source,
        root / "media" / "residual-sectors.bin",
        std::filesystem::copy_options::overwrite_existing);
    const std::size_t sectors =
        std::filesystem::file_size(raw_source) / 2352u;
    std::ofstream manifest(root / "manifest.json");
    manifest
        << "{\"format\":\"AnyPS1 extracted disc\",\"version\":2,"
        << "\"sectorCount\":" << sectors << ",\"tracks\":["
        << "{\"number\":1,\"mode\":\"MODE2/2352\","
        << "\"start_lba\":0}],\"extents\":["
        << "{\"startLba\":0,\"sectorCount\":" << sectors
        << ",\"kind\":\"raw\","
        << "\"source\":\"media/residual-sectors.bin\","
        << "\"sourceOffset\":0,\"payloadOffset\":0,"
        << "\"payloadSize\":2352,\"overheadStride\":0}]}";
}


}

int main()
{
    try {
        std::string host_error;
        if (anyps1::host_exit_log(anyps1::HostExitCode::UnsupportedHostService)
                != "host_exit=17 unsupported_host_service") {
            throw std::runtime_error("structured host exit diagnostics are invalid");
        }

        anyps1::SdlHostRuntime sdl;
        if (sdl.should_close()) {
            throw std::runtime_error("uninitialized SDL host runtime reported closed");
        }
        if (sdl.poll_events(host_error)) {
            throw std::runtime_error("uninitialized SDL host runtime unexpectedly polled");
        }

        anyps1::Ps1InputState input;
        anyps1::apply_input_binding(input, anyps1::Ps1Button::Cross, true);
        if (!input.is_pressed(anyps1::Ps1Button::Cross)) {
            throw std::runtime_error("host input mapping did not lower PS1 input");
        }
        anyps1::NativeHostLoopRuntime loop;
        if (loop.should_close()) {
            throw std::runtime_error("uninitialized native host loop reported closed");
        }
        if (loop.poll(input, host_error)) {
            throw std::runtime_error("uninitialized native host loop unexpectedly polled");
        }
        const anyps1::HostLoopPlan host_loop =
            anyps1::plan_native_host_loop();
        if (!host_loop.input_polling ||
            !host_loop.window_events ||
            !host_loop.audio ||
            !host_loop.framebuffer ||
            !host_loop.vulkan ||
            !host_loop.memory_card ||
            !host_loop.disc ||
            !host_loop.vblank_scheduling) {
            throw std::runtime_error("native host loop plan is incomplete");
        }

        const anyps1::HostServiceMapping console =
            anyps1::map_host_service(anyps1::HostServiceKind::Console);
        const anyps1::HostServiceMapping file =
            anyps1::map_host_service(anyps1::HostServiceKind::File);
        const anyps1::HostServiceMapping host_input =
            anyps1::map_host_service(anyps1::HostServiceKind::Input);
        if (!console.implemented || !file.implemented || !host_input.implemented) {
            throw std::runtime_error("required host mapping is not implemented");
        }
        if (anyps1::anyps1_host_loop_controller_state() != 0xFFFFu) {
            throw std::runtime_error("uninitialized controller state is invalid");
        }
        if (anyps1::anyps1_host_loop_spu_read(0x1F801C00u) != 0u) {
            throw std::runtime_error("uninitialized SPU state is invalid");
        }
        if (anyps1::anyps1_host_loop_spu_write(0x1F801C00u, 0x1234u) != 18) {
            throw std::runtime_error("uninitialized SPU write did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_gpu_write(0x1F801810u, 0u) != 18) {
            throw std::runtime_error("uninitialized GPU write did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_memory_card_open(
                0,
                "card-test.mcd") != 18) {
            throw std::runtime_error("uninitialized memory-card open did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_disc_open(
                "disc-test.bin",
                0) != 18) {
            throw std::runtime_error("uninitialized disc open did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_tick(1024) != 18) {
            throw std::runtime_error("uninitialized host tick did not report runtime error");
        }
        {
            std::filesystem::remove_all(
                std::filesystem::current_path() / "game.anyps1");
            anyps1::NativeHostLoopRuntime missing_package_runtime;
            if (missing_package_runtime.initialize(
                    "AnyPS1 missing package", 320, 240, "", host_error) ||
                host_error.find("embedded disc locator is missing") ==
                    std::string::npos) {
                throw std::runtime_error(
                    "missing extracted disc package did not fail explicitly");
            }
            const std::filesystem::path package_disc =
                std::filesystem::current_path() /
                "game.anyps1" / "disc1";
            write_locator_package(
                package_disc,
                std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                    "fixtures" / "cue" / "discs" / "Disc1.bin");
            anyps1::NativeHostLoopRuntime runtime;
            std::ifstream embedded_manifest_stream(
                package_disc / "manifest.json");
            std::ostringstream embedded_manifest;
            embedded_manifest << embedded_manifest_stream.rdbuf();
            runtime.install_disc_manifest(
                1u, embedded_manifest.str());
            if (!runtime.initialize(
                    "AnyPS1 headless",
                    320,
                    240,
                    "",
                    host_error)) {
                throw std::runtime_error(
                    host_error.empty()
                        ? "native host loop initialization failed"
                        : host_error);
            }
#ifdef _WIN32
            _putenv_s("ANYPS1_TEST_PRESS_CROSS", "1");
#else
            setenv("ANYPS1_TEST_PRESS_CROSS", "1", 1);
#endif
            for (std::uint32_t tick = 0u; tick < 299u; ++tick) {
                if (runtime.tick(0u) != 0) {
                    throw std::runtime_error(
                        "scripted Cross pre-press tick failed");
                }
            }
            if ((runtime.controller_state() & (1u << 14u)) == 0u ||
                runtime.tick(0u) != 0 ||
                (runtime.controller_state() & (1u << 14u)) != 0u) {
                throw std::runtime_error(
                    "scripted Cross did not enter its active-low window");
            }
            for (std::uint32_t tick = 0u; tick < 29u; ++tick) {
                if (runtime.tick(0u) != 0) {
                    throw std::runtime_error(
                        "scripted Cross press-window tick failed");
                }
            }
            if (runtime.tick(0u) != 0 ||
                (runtime.controller_state() & (1u << 14u)) == 0u) {
                throw std::runtime_error(
                    "scripted Cross did not release after its pulse");
            }
#ifdef _WIN32
            _putenv_s("ANYPS1_TEST_PRESS_CROSS", "");
#else
            unsetenv("ANYPS1_TEST_PRESS_CROSS");
#endif
            if (runtime.tick(anyps1::HostTiming::native_frame_cycles) != 0 ||
                runtime.vblank_count() == 0u) {
                throw std::runtime_error("native host tick did not progress VBlank");
            }
            if (runtime.spu_write(0x1F801C00u, 0x4567u) != 0) {
                throw std::runtime_error("native SPU write failed");
            }
            if (anyps1::update_scripted_cross(
                    0xFFFFFFFFu, 299u, true) != 0xFFFFFFFFu ||
                anyps1::update_scripted_cross(
                    0xFFFFFFFFu, 300u, true) != 0xFFFFBFFFu ||
                anyps1::update_scripted_cross(
                    0xFFFFBFFFu, 330u, true) != 0xFFFFFFFFu) {
                throw std::runtime_error(
                    "scripted Cross boundaries diverged");
            }
            if (runtime.gpu_write(0x1F801810u, 0x20FFFFFFu) != 0) {
                throw std::runtime_error("native GPU write failed");
            }
            if (runtime.gpu_command_count() != 1u ||
                runtime.spu_write_count() != 1u) {
                throw std::runtime_error(
                    "native GPU/SPU activity counters did not progress");
            }
            if (runtime.frame_count() == 0u ||
                runtime.vblank_count() == 0u) {
                throw std::runtime_error(
                    "native frame/DMA/VBlank live-loop state did not progress");
            }
            runtime.set_external_framebuffer(true);
            const std::uint32_t frames_before_external_tick =
                runtime.frame_count();
            if (runtime.tick(0u) != 0 ||
                runtime.frame_count() != frames_before_external_tick) {
                throw std::runtime_error(
                    "external-framebuffer host tick presented its internal GPU state");
            }
            runtime.set_external_framebuffer(false);
            std::vector<std::uint32_t> first_frame(1024u * 512u, 0u);
            first_frame[0] = 0xFF0000FFu;
            if (!runtime.present_framebuffer(
                    first_frame.data(),
                    1024u,
                    512u,
                    host_error)) {
                throw std::runtime_error(
                    "native first frame presentation failed: " + host_error);
            }
            const std::uint64_t first_checksum =
                runtime.presented_frame_checksum();
            first_frame[0] = 0xFF00FF00u;
            if (!runtime.present_framebuffer(
                    first_frame.data(),
                    1024u,
                    512u,
                    host_error) ||
                runtime.changed_frame_count() == 0u ||
                runtime.presented_frame_checksum() == first_checksum) {
                throw std::runtime_error(
                    "native changed-frame checksum did not progress");
            }
            const std::filesystem::path package_track =
                std::filesystem::current_path() /
                "game.anyps1" / "disc1" / "manifest.json";
            if (!runtime.open_disc(
                    package_track.string(), true, host_error)) {
                throw std::runtime_error(
                    "native host package reopen failed");
            }
            write_locator_package(
                package_track.parent_path(),
                std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                    "fixtures" / "cue" / "discs" / "Disc1.bin");
            runtime.close_disc();
            const std::filesystem::path raw_track =
                std::filesystem::current_path() /
                "game.anyps1" / "disc1" / "manifest.json";
            if (!runtime.open_disc(raw_track.string(), true, host_error)) {
                throw std::runtime_error(
                    "native host raw disc open failed: " + host_error);
            }
            std::array<std::uint8_t, 2048u> host_raw_payload{};
            if (!runtime.read_disc(
                    0u,
                    host_raw_payload.data(),
                    host_raw_payload.size(),
                    host_error)) {
                throw std::runtime_error(
                    "native host raw payload preflight failed: " +
                    host_error);
            }
            if (runtime.mmio_write(0x1F801801u, 0x06u) != 0)
                throw std::runtime_error("native host ReadN command failed");
            if (runtime.tick(40000u) != 0) {
                throw std::runtime_error(
                    "native host ReadN acknowledgement tick failed");
            }
            if (runtime.mmio_read(0x1F801801u) != 0x22u)
                throw std::runtime_error("native host ReadN acknowledgement failed");
            if (runtime.mmio_write(0x1F801800u, 1u) != 0 ||
                runtime.mmio_write(0x1F801803u, 7u) != 0 ||
                runtime.mmio_write(0x1F801800u, 0u) != 0) {
                throw std::runtime_error(
                    "native host ReadN interrupt acknowledgement failed");
            }
            const int read_tick_status =
                runtime.tick(anyps1::HostTiming::native_frame_cycles);
            if (read_tick_status != 0) {
                throw std::runtime_error(
                    "native host ReadN staging failed: status=" +
                    std::to_string(read_tick_status));
            }
            if (runtime.mmio_read(0x1F801801u) != 0x22u)
                throw std::runtime_error(
                    "native host ReadN data-ready response failed");
            if (runtime.mmio_write(0x1F801800u, 1u) != 0 ||
                runtime.mmio_write(0x1F801803u, 1u) != 0 ||
                runtime.mmio_write(0x1F801800u, 0u) != 0 ||
                runtime.mmio_write(0x1F801803u, 0x80u) != 0 ||
                (runtime.mmio_read(0x1F801800u) & 0x40u) == 0u) {
                throw std::runtime_error(
                    "native host ReadN request did not expose CD data");
            }
            std::vector<std::uint32_t> host_cd_ram(524288u, 0u);
            if (runtime.mmio_write(
                    0x1F8010B0u, 0x400u, host_cd_ram.data()) != 0 ||
                runtime.mmio_write(
                    0x1F8010B4u, 1u, host_cd_ram.data()) != 0 ||
                runtime.mmio_write(
                    0x1F8010B8u,
                    0x11000000u,
                    host_cd_ram.data()) != 0) {
                throw std::runtime_error(
                    "native host CD sector did not complete DMA3");
            }
            runtime.close_disc();
            anyps1::Ps1InputState polled_input;
            if (!runtime.poll(polled_input, host_error) ||
                runtime.frame_count() == 0 ||
                runtime.presented_frame_count() == 0 ||
                runtime.vblank_count() != 2) {
                throw std::runtime_error(
                    "host frame polling, presentation, or VBlank progression failed");
            }
            std::vector<std::uint32_t> framebuffer(
                1024u * 512u, 0u);
            if (!runtime.present_framebuffer(
                    framebuffer.data(), 1024u, 512u, host_error) ||
                runtime.presented_frame_count() < 2) {
                throw std::runtime_error(
                    host_error.empty()
                        ? "native framebuffer presentation failed"
                        : host_error);
            }
            const std::int16_t audio[32]{};
            if (!runtime.queue_audio(audio, 32u, host_error) ||
                runtime.queued_audio_samples() < 32u) {
                throw std::runtime_error(
                    host_error.empty()
                        ? "native audio queue failed"
                        : host_error);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Host integration test failed: " << error.what() << "\n";
        return 1;
    }
}
