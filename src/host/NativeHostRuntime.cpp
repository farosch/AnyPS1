#include "host/NativeHostRuntime.h"

#include "host/HostServices.h"
#include "host/HostStorage.h"
#include "host/SdlHostRuntime.h"
#include "gpu/Graphics.h"
#include "audio/XaAdpcm.h"
#include "format/PsExe.h"
#include "platform/Environment.h"
#include "host/NativeMediaRuntime.h"
#include "host/GuestFileRuntime.h"
#include "input/ScriptedInput.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <unistd.h>
namespace anyps1 {
namespace {
constexpr std::uint32_t headless_frame_width = 1024u;
constexpr std::uint32_t headless_frame_height = 512u;
constexpr std::uint32_t desktop_frame_width = 640u;
constexpr std::uint32_t desktop_frame_height = 480u;

struct VulkanDrawCallbackContext {
    NativeMediaRuntime* devices = nullptr;
    VulkanSwapchainRuntime* vulkan = nullptr;
    bool* enabled = nullptr;
};
}

HostLoopPlan plan_native_host_loop()
{
    return {
        true,
        true,
        true,
        true,
        true,
        true,
        true,
        true
    };
}

struct NativeHostLoopRuntime::Impl {
    SdlHostRuntime host;
    SdlInputRuntime input;
    NativeFileRuntime files;
    MemoryCardRuntime memory_card;
    DiscImageRuntime disc;
    XaDecoderState xa_decoder;
    XaResamplerState xa_resampler;
    VulkanSwapchainRuntime vulkan;
    std::array<std::uint32_t, 0x200u> spu_registers{};
    std::vector<std::int16_t> spu_output;
    std::vector<std::uint32_t> gpu_vram;
    NativeMediaRuntime devices;
    Ps1InputState input_state;
    std::set<int> guest_file_handles;
    std::uint8_t cd_status_index = 0;
    std::uint8_t cd_irq = 0;
    std::uint8_t cd_mode = 0;
    std::uint32_t cd_lba = 0;
    std::uint8_t cd_parameter_fifo[16]{};
    std::size_t cd_parameter_count = 0;
    std::vector<std::uint8_t> cd_response;
    std::size_t cd_response_read = 0;
    bool cd_read_active = false;
    bool initialized = false;
    bool headless = false;
    bool external_framebuffer = false;
    bool trace_viewport = false;
    bool vulkan_enabled = false;
    VulkanDrawCallbackContext vulkan_draw_context;
    bool headless_closed = false;
    std::uint32_t headless_frames = 0;
    std::uint32_t frame_count = 0;
    std::uint32_t presented_frames = 0;
    std::uint32_t changed_frames = 0;
    std::uint64_t presented_frame_checksum = 2166136261u;
    std::uint64_t queued_audio_samples = 0;
    std::chrono::steady_clock::time_point last_frame_time{};
    std::string window_title;
    std::chrono::steady_clock::time_point fps_window_start{};
    std::uint32_t fps_window_frames = 0;
    std::uint32_t last_rendered_gpu_command_count = 0u;
    std::uint32_t last_rendered_gpu_write_count = 0u;
    bool rendered_initial_frame = false;
    bool record_presented_frame(std::string& error)
    {
        std::uint64_t checksum = 1469598103934665603u;
        for (std::uint32_t pixel : gpu_vram) {
            checksum ^= pixel;
            checksum *= 1099511628211u;
        }
        if (presented_frames > 1u && checksum != presented_frame_checksum) ++changed_frames;
        presented_frame_checksum = checksum;
        if (trace_viewport) {
            std::fprintf(stderr, "runtime_viewport_checksum=0x%08x\n",
                         static_cast<unsigned>(checksum));
        }
        if (headless) {
            error.clear();
            return true;
        }
        ++fps_window_frames;
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - fps_window_start).count();
        if (elapsed_ms < 1000) {
            error.clear();
            return true;
        }
        const std::uint64_t fps =
            static_cast<std::uint64_t>(fps_window_frames) * 1000u /
            static_cast<std::uint64_t>(elapsed_ms);
        fps_window_start = now;
        fps_window_frames = 0;
        return host.set_window_title(
            window_title + " (" + std::to_string(fps) + " FPS)",
            error);
    }
};

static int submit_vulkan_primitive(
    void* context,
    unsigned,
    const unsigned* packet,
    unsigned packet_words)
{
    VulkanDrawCallbackContext* draw =
        static_cast<VulkanDrawCallbackContext*>(context);
    if (draw == nullptr || draw->enabled == nullptr ||
        !*draw->enabled || packet == nullptr ||
        packet_words == 0u) {
        return 0;
    }
    if ((packet[0] >> 24) == 0x48u ||
        (packet[0] >> 24) == 0x49u ||
        (packet[0] >> 24) == 0x4au ||
        (packet[0] >> 24) == 0x4bu ||
        (packet[0] >> 24) == 0x58u ||
        (packet[0] >> 24) == 0x59u ||
        (packet[0] >> 24) == 0x5au ||
        (packet[0] >> 24) == 0x5bu) {
        return 0;
    }
    Ps1GpuRenderer& renderer = draw->devices->gpu_renderer;
    std::vector<std::uint32_t> words{
        0xE1000000u |
            (renderer.texture_page_x / 64u) |
            ((renderer.texture_page_y / 256u) << 4u) |
            (renderer.blend_mode << 5u) |
            (renderer.texture_depth << 7u) |
            (renderer.dithering ? 0x200u : 0u),
        0xE2000000u |
            (renderer.texture_window_mask_x / 8u) |
            ((renderer.texture_window_mask_y / 8u) << 5u) |
            ((renderer.texture_window_offset_x / 8u) << 10u) |
            ((renderer.texture_window_offset_y / 8u) << 15u),
        0xE3000000u |
            renderer.draw_x1 |
            (renderer.draw_y1 << 10u),
        0xE4000000u |
            renderer.draw_x2 |
            (renderer.draw_y2 << 10u),
        0xE5000000u |
            static_cast<unsigned>(renderer.draw_offset_x & 0x7ffu) |
            (static_cast<unsigned>(renderer.draw_offset_y & 0x7ffu) << 11u),
        0xE6000000u |
            (renderer.draw_mask ? 1u : 0u) |
            (renderer.draw_mask_check ? 2u : 0u),
    };
    words.insert(
        words.end(), packet, packet + packet_words);
    try {
        const GraphicsIr ir = lower_gp0_gp1(words, {});
        if (ir.commands.empty() ||
            !can_vulkan_render_primitive(ir.commands.back())) {
            return 0;
        }
        std::string error;
        if (!draw->vulkan->submit_draw(
                ir.commands.back(), renderer.vram, error)) {
            std::fprintf(
                stderr, "runtime_vulkan_draw_error=%s\n",
                error.c_str());
            *draw->enabled = false;
            return 0;
        }
        ++renderer.write_count;
        return 1;
    } catch (const std::exception& error) {
        std::fprintf(
            stderr, "runtime_vulkan_draw_decode_error=%s\n",
            error.what());
        *draw->enabled = false;
        return 0;
    }
}

static bool open_configured_memory_cards(
    MemoryCardRuntime& cards,
    JoyPort& joy,
    std::string& error)
{
    std::string card_path =
        environment_value("ANYPS1_MEMORY_CARD_1");
    if (card_path.empty()) card_path = "anyps1-card1.mcd";
    if (!cards.open_slot(0, card_path, error)) return false;
    const bool card1_writable =
        environment_value("ANYPS1_MEMORY_CARD_1_READONLY").empty();
    cards.set_writable(0, card1_writable);
    joy.attach_card(
        0, cards.data(0), cards.present(0), card1_writable);
    card_path = environment_value("ANYPS1_MEMORY_CARD_2");
    if (card_path.empty()) card_path = "anyps1-card2.mcd";
    if (!cards.open_slot(1, card_path, error)) return false;
    const bool card2_writable =
        environment_value("ANYPS1_MEMORY_CARD_2_READONLY").empty();
    cards.set_writable(1, card2_writable);
    joy.attach_card(
        1, cards.data(1), cards.present(1), card2_writable);
    error.clear();
    return true;
}

static bool open_configured_disc(
    DiscImageRuntime& disc,
    CdStatusPort& cd_port,
    std::string& error)
{
    const auto configure = [&]() {
        std::array<std::uint32_t, 100u> starts{};
        const std::uint32_t first = disc.first_track();
        const std::uint32_t last = disc.last_track();
        for (std::uint32_t track = first; track <= last; ++track) {
            starts[track - first] = disc.track_sector(track);
        }
        cd_port.configure_tracks(
            first, last, starts.data(), last - first + 1u,
            disc.sector_count());
        return true;
    };
    const std::string raw_track =
        environment_value("ANYPS1_CD_RAW_TRACK");
    if (!raw_track.empty()) {
        if (!disc.open_disc(raw_track, true, error)) return false;
        return configure();
    }
    const std::string disc_image =
        environment_value("ANYPS1_DISC_IMAGE");
    if (!disc_image.empty()) {
        if (!disc.open_disc(disc_image, false, error)) return false;
        return configure();
    }
    unsigned disc_number = 1u;
    const std::string selected =
        environment_value("ANYPS1_DISC_NUMBER");
    if (!selected.empty()) {
        try {
            disc_number = std::stoul(selected);
        } catch (const std::exception&) {
            error = "invalid ANYPS1_DISC_NUMBER";
            return false;
        }
    }
    const std::string directory = "disc" + std::to_string(disc_number);
    std::vector<std::filesystem::path> roots{
        std::filesystem::current_path(),
    };
    std::array<char, 4096u> executable_path{};
    const ssize_t executable_length =
        ::readlink(
            "/proc/self/exe",
            executable_path.data(),
            executable_path.size() - 1u);
    if (executable_length > 0) {
        roots.push_back(
            std::filesystem::path(
                std::string(
                    executable_path.data(),
                    static_cast<std::size_t>(executable_length)))
                .parent_path());
    }
    std::vector<std::pair<std::filesystem::path, bool>> candidates;
    for (const auto& root : roots) {
        candidates.emplace_back(
            root / "game.anyps1" / directory / "disc.cue", false);
        candidates.emplace_back(root / directory / "disc.cue", false);
        candidates.emplace_back(
            root / "game.anyps1" / directory / "disc.bin", true);
        candidates.emplace_back(root / directory / "disc.bin", true);
        candidates.emplace_back(root / "disc.bin", false);
    }
    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate.first)) {
            if (!disc.open_disc(
                    candidate.first.string(), candidate.second, error)) {
                return false;
            }
            return configure();
        }
    }
    error.clear();
    return true;
}

NativeHostLoopRuntime::NativeHostLoopRuntime()
    : impl_(std::make_unique<Impl>())
{
    impl_->vulkan_draw_context.devices = &impl_->devices;
    impl_->vulkan_draw_context.vulkan = &impl_->vulkan;
    impl_->vulkan_draw_context.enabled = &impl_->vulkan_enabled;
    impl_->devices.gpu_renderer.draw_callback_context =
        &impl_->vulkan_draw_context;
    impl_->devices.gpu_renderer.draw_callback =
        &submit_vulkan_primitive;
}

NativeHostLoopRuntime::~NativeHostLoopRuntime()
{
    shutdown();

}

bool NativeHostLoopRuntime::initialize(
    const std::string& title,
    std::uint32_t width,
    std::uint32_t height,
    const std::string& input_config_path,
    std::string& error)
{
    if (impl_->initialized) {
        error.clear();
        return true;
    }
    impl_->trace_viewport = !environment_value("ANYPS1_TRACE_VIEWPORT").empty();
    impl_->devices.cd_port.enable = CdStatusPort::executable_entry_enable;
    if (!environment_value("ANYPS1_TEST_HEADLESS").empty()) {
        impl_->headless = true;
        impl_->gpu_vram.assign(
            headless_frame_width * headless_frame_height, 0u);
        impl_->last_frame_time = std::chrono::steady_clock::now();
        std::string storage_error;
        if (!open_configured_memory_cards(
                impl_->memory_card,
                impl_->devices.joy_port,
                storage_error)) {
            error = storage_error;
            return false;
        }
        if (!open_configured_disc(
                impl_->disc, impl_->devices.cd_port, storage_error)) {
            error = storage_error;
            return false;
        }
        impl_->initialized = true;
        error.clear();
        return true;
    }
    if (environment_value("DISPLAY").empty() &&
        environment_value("WAYLAND_DISPLAY").empty()) {
        impl_->headless = true;
        impl_->gpu_vram.assign(
            headless_frame_width * headless_frame_height, 0u);
        impl_->last_frame_time = std::chrono::steady_clock::now();
        std::string storage_error;
        if (!open_configured_memory_cards(
                impl_->memory_card,
                impl_->devices.joy_port,
                storage_error)) {
            error = storage_error;
            return false;
        }
        if (!open_configured_disc(
                impl_->disc, impl_->devices.cd_port, storage_error)) {
            error = storage_error;
            return false;
        }
        impl_->initialized = true;
        error.clear();
        return true;
    }
    if (!impl_->host.initialize(title, width, height, error)) {
        return false;
    }
    const InputConfig input_config =
        load_input_config_or_default(input_config_path, error);
    if (!impl_->input.initialize(input_config, error)) {
        impl_->host.shutdown();
        return false;
    }
    std::string storage_error;
    if (!open_configured_memory_cards(
            impl_->memory_card,
            impl_->devices.joy_port,
            storage_error)) {
        impl_->host.shutdown();
        impl_->input.shutdown();
        error = storage_error;
        return false;
    }
    if (!open_configured_disc(
            impl_->disc, impl_->devices.cd_port, storage_error)) {
        impl_->host.shutdown();
        impl_->input.shutdown();
        error = storage_error;
        return false;
    }
    impl_->gpu_vram.assign(
        desktop_frame_width * desktop_frame_height, 0u);
    impl_->initialized = true;
    impl_->last_frame_time = std::chrono::steady_clock::now();
    impl_->fps_window_start = impl_->last_frame_time;
    impl_->window_title = title;
    if (!impl_->headless) {
        std::string presentation_error;
        (void)impl_->host.present_framebuffer(
            impl_->gpu_vram.data(),
            desktop_frame_width,
            desktop_frame_height,
            presentation_error);
    }
    error.clear();
    return true;
}

bool NativeHostLoopRuntime::poll(Ps1InputState& input, std::string& error)
{
    if (!impl_->initialized) {
        error = "native host loop runtime is not initialized";
        return false;
    }
    if (impl_->headless) {
        impl_->input_state = input;
        ++impl_->headless_frames;
        ++impl_->frame_count;
        ++impl_->presented_frames;
        const bool press_cross =
            impl_->headless &&
            environment_value("ANYPS1_TEST_PRESS_CROSS").empty() == false;
        impl_->input_state.buttons = update_scripted_cross(
            impl_->input_state.buttons, impl_->headless_frames, press_cross);
        unsigned headless_limit = press_cross ? 600u : 1u;
        const std::string configured_limit =
            environment_value("ANYPS1_TEST_HEADLESS_FRAMES");
        if (!configured_limit.empty()) {
            headless_limit =
                static_cast<unsigned>(std::stoul(configured_limit));
        }
        if (impl_->headless_frames >= headless_limit) {
            impl_->headless_closed = true;
        }
        error.clear();
        return true;
    }
    if (!impl_->host.poll_events(error)) return false;
    if (impl_->host.should_close()) {
        error.clear();
        return true;
    }
    if (!impl_->input.poll(input, error)) return false;
    impl_->input_state = input;
    if (impl_->external_framebuffer) {
        error.clear();
        return true;
    }
    impl_->gpu_vram.assign(
        desktop_frame_width * desktop_frame_height, 0u);
    impl_->devices.render_framebuffer(
        impl_->gpu_vram.data(),
        desktop_frame_width,
        desktop_frame_height);
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now - impl_->last_frame_time);
    if (elapsed.count() >= 16) {
        std::string presentation_error;
        if (!impl_->host.present_framebuffer(
                impl_->gpu_vram.data(),
                desktop_frame_width,
                desktop_frame_height,
                presentation_error)) {
            error = presentation_error;
            return false;
        }
        ++impl_->frame_count;
        ++impl_->presented_frames;
        impl_->last_frame_time = now;
        if (!impl_->record_presented_frame(presentation_error)) {
            error = presentation_error;
            return false;
        }
    }
    return true;
}

bool NativeHostLoopRuntime::present_framebuffer(
    const std::uint32_t* pixels,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (!impl_->initialized) {
        error = "native host loop runtime is not initialized";
        return false;
    }
    if (impl_->headless) {
        if (pixels == nullptr) {
            error = "SDL framebuffer pixels are null";
            return false;
        }
        const std::size_t pixel_count =
            std::min<std::size_t>(
                impl_->gpu_vram.size(),
                static_cast<std::size_t>(width) *
                    static_cast<std::size_t>(height));
        std::copy(
            pixels,
            pixels + pixel_count,
            impl_->gpu_vram.data());
        ++impl_->presented_frames;
        ++impl_->frame_count;
        return impl_->record_presented_frame(error);
    }
    if (!impl_->host.present_framebuffer(
            pixels, width, height, error)) {
        return false;
    }
    ++impl_->presented_frames;
    ++impl_->frame_count;
    return impl_->record_presented_frame(error);
}

void NativeHostLoopRuntime::set_external_framebuffer(bool enabled)
{
    impl_->external_framebuffer = enabled;
}

bool NativeHostLoopRuntime::queue_audio(
    const std::int16_t* samples,
    std::size_t sample_count,
    std::string& error)
{
    if (!impl_->initialized) {
        error = "native host loop runtime is not initialized";
        return false;
    }
    if (impl_->headless) {
        if (samples == nullptr && sample_count != 0) {
            error = "SDL audio samples are null";
            return false;
        }
        impl_->queued_audio_samples += sample_count;
        error.clear();
        return true;
    }
    if (impl_->host.audio_queue_full()) {
        error.clear();
        return true;
    }
    if (!impl_->host.queue_audio(samples, sample_count, error)) {
        return false;
    }
    impl_->queued_audio_samples += sample_count;
    return true;
}

bool NativeHostLoopRuntime::should_close() const
{
    if (impl_->headless_closed) return true;
    return impl_->initialized && impl_->host.should_close();
}

bool NativeHostLoopRuntime::open_memory_card(
    int slot,
    const std::string& file_path,
    std::string& error)
{
    if (!impl_->memory_card.open_slot(slot, file_path, error)) {
        return false;
    }
    const bool writable = slot == 0
        ? environment_value(
            "ANYPS1_MEMORY_CARD_1_READONLY").empty()
        : environment_value(
            "ANYPS1_MEMORY_CARD_2_READONLY").empty();
    impl_->memory_card.set_writable(slot, writable);
    impl_->devices.joy_port.attach_card(
        static_cast<unsigned>(slot),
        impl_->memory_card.data(slot),
        impl_->memory_card.present(slot),
        writable);
    return true;
}

bool NativeHostLoopRuntime::read_memory_card(
    int slot,
    std::uint32_t block,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    return impl_->memory_card.read_block(slot, block, data, size, error);
}

bool NativeHostLoopRuntime::write_memory_card(
    int slot,
    std::uint32_t block,
    const std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    return impl_->memory_card.write_block(slot, block, data, size, error);
}

void NativeHostLoopRuntime::close_memory_card(int slot)
{
    impl_->devices.joy_port.attach_card(
        static_cast<unsigned>(slot), nullptr, false);
    impl_->memory_card.close_slot(slot);
}

int NativeHostLoopRuntime::memory_card_bios(
    std::uint32_t function,
    const std::uint32_t* registers,
    std::uint32_t* ram)
{
    if (registers == nullptr || ram == nullptr) return 0;
    switch (function) {
    case 0x4au:
        return impl_->devices.joy_port.bios_init(registers[4]);
    case 0x4bu:
        return impl_->devices.joy_port.bios_start();
    case 0x4cu:
        return impl_->devices.joy_port.bios_stop();
    case 0x4du:
        return impl_->devices.joy_port.bios_info(registers[4]);
    case 0x4eu: {
        const std::uint32_t address = registers[6] & 0x1fffffffu;
        if (address > 0x00200000u - 128u) return 0;
        return impl_->devices.joy_port.bios_write(
            registers[4], registers[5],
            reinterpret_cast<const std::uint8_t*>(ram) + address,
            128u);
    }
    case 0x4fu: {
        const std::uint32_t address = registers[6] & 0x1fffffffu;
        if (address > 0x00200000u - 128u) return 0;
        return impl_->devices.joy_port.bios_read(
            registers[4], registers[5],
            reinterpret_cast<std::uint8_t*>(ram) + address,
            128u);
    }
    case 0x50u:
        impl_->devices.joy_port.bios_allow_new();
        return 0;
    case 0x5cu:
        return static_cast<int>(
            impl_->devices.joy_port.bios_status(
                registers[4] & 1u));
    case 0x5du:
        return static_cast<int>(
            impl_->devices.joy_port.bios_wait(
                registers[4] & 1u));
    default:
        return 0;
    }
}

static bool resolve_guest_file_path(
    const std::uint32_t* ram,
    std::uint32_t address,
    std::string& path)
{
    address &= 0x1FFFFFFFu;
    if (ram == nullptr || address >= 0x00200000u) return false;
    const auto* bytes =
        reinterpret_cast<const std::uint8_t*>(ram);
    std::string raw;
    for (std::uint32_t index = 0u;
         address + index < 0x00200000u && index < 4096u;
         ++index) {
        const char character =
            static_cast<char>(bytes[address + index]);
        if (character == '\0') break;
        raw.push_back(character);
    }
    if (raw.empty() || raw.size() == 4096u) return false;
    const auto starts_with = [](const std::string& text,
                                const char* prefix) {
        std::size_t index = 0u;
        for (; prefix[index] != '\0'; ++index) {
            if (index >= text.size() ||
                std::tolower(static_cast<unsigned char>(text[index])) !=
                    static_cast<unsigned char>(prefix[index])) {
                return false;
            }
        }
        return true;
    };
    if (starts_with(raw, "sim:")) {
        raw.erase(0u, 4u);
    } else if (starts_with(raw, "cdrom:")) {
        raw.erase(0u, 6u);
    } else {
        return false;
    }
    for (char& character : raw) {
        if (character == '\\') character = '/';
    }
    while (!raw.empty() && raw.front() == '/') raw.erase(raw.begin());
    if (raw.size() >= 2u && raw[1] == ':') raw.erase(0u, 2u);
    while (!raw.empty() && raw.front() == '/') raw.erase(raw.begin());
    const std::size_t version = raw.find(';');
    if (version != std::string::npos) raw.resize(version);
    std::replace(raw.begin(), raw.end(), ':', '/');
    path = raw;
    return !path.empty();
}

static std::string resolve_case_insensitive_file(const std::string& path)
{
    std::filesystem::path candidate(path);
    if (std::filesystem::is_regular_file(candidate)) {
        return candidate.string();
    }
    const std::string filename = candidate.filename().string();
    unsigned disc_number = 1u;
    const std::string selected =
        environment_value("ANYPS1_DISC_NUMBER");
    try {
        if (!selected.empty()) disc_number = std::stoul(selected);
    } catch (const std::exception&) {
        disc_number = 1u;
    }
    const std::string disc_directory =
        "disc" + std::to_string(disc_number);
    std::vector<std::filesystem::path> roots = {
        std::filesystem::current_path(),
        std::filesystem::current_path() / "game.anyps1" /
            disc_directory,
        std::filesystem::current_path() / "game.anyps1" /
            disc_directory / candidate.parent_path(),
        std::filesystem::current_path() / disc_directory,
        std::filesystem::current_path() / disc_directory /
            candidate.parent_path(),
        std::filesystem::current_path() / candidate.parent_path(),
        std::filesystem::current_path() / "bin",
    };
    std::array<char, 4096u> executable_path{};
    const ssize_t executable_length =
        ::readlink(
            "/proc/self/exe",
            executable_path.data(),
            executable_path.size() - 1u);
    if (executable_length > 0) {
        const std::filesystem::path executable_directory =
            std::filesystem::path(
                std::string(
                    executable_path.data(),
                    static_cast<std::size_t>(executable_length)))
                .parent_path();
        roots.push_back(
            executable_directory / "game.anyps1" / disc_directory);
        roots.push_back(
            executable_directory / "game.anyps1" / disc_directory /
            candidate.parent_path());
        roots.push_back(executable_directory / disc_directory);
        roots.push_back(
            executable_directory / disc_directory /
            candidate.parent_path());
        roots.push_back(executable_directory);
    }
    for (const std::filesystem::path& root : roots) {
        std::error_code filesystem_error;
        std::filesystem::directory_iterator iterator(
            root, filesystem_error);
        const std::filesystem::directory_iterator end;
        if (filesystem_error) continue;
        for (; iterator != end; iterator.increment(filesystem_error)) {
            if (filesystem_error) break;
            const auto& entry = *iterator;
            if (!entry.is_regular_file(filesystem_error)) {
                if (filesystem_error) break;
                continue;
            }
            const std::string entry_name = entry.path().filename().string();
            if (std::equal(
                    entry_name.begin(),
                    entry_name.end(),
                    filename.begin(),
                    filename.end(),
                    [](char left, char right) {
                        return std::tolower(
                                   static_cast<unsigned char>(left)) ==
                               std::tolower(
                                   static_cast<unsigned char>(right));
                    })) {
                return entry.path().string();
            }
        }
    }
    return path;
}

int NativeHostLoopRuntime::open_guest_file(
    const std::uint32_t* ram,
    std::uint32_t address,
    bool write)
{
    std::string path;
    if (!resolve_guest_file_path(ram, address, path)) return -2;
    path = resolve_case_insensitive_file(path);
    std::string error;
    const int handle =
        impl_->files.open(path, write, false, error);
    if (handle >= 0) impl_->guest_file_handles.insert(handle);
    return handle;
}

int NativeHostLoopRuntime::load_guest_executable(
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t stack_base,
    std::uint32_t stack_offset,
    std::uint32_t* entry,
    std::uint32_t* gp,
    std::uint32_t* sp)
{
    std::string path;
    if (ram == nullptr || entry == nullptr || gp == nullptr || sp == nullptr ||
        !resolve_guest_file_path(ram, address, path)) {
        return -2;
    }
    path = resolve_case_insensitive_file(path);
    std::ifstream executable(path, std::ios::binary);
    if (!executable) return -1;
    std::array<std::uint8_t, PSX_HEADER_SIZE> header{};
    executable.read(
        reinterpret_cast<char*>(header.data()),
        static_cast<std::streamsize>(header.size()));
    if (executable.gcount() !=
            static_cast<std::streamsize>(header.size()) ||
        std::memcmp(header.data(), "PS-X EXE", 8u) != 0) {
        return -1;
    }
    const auto read_header_u32 = [&](std::size_t offset) {
        return static_cast<std::uint32_t>(header[offset]) |
               (static_cast<std::uint32_t>(header[offset + 1u]) << 8) |
               (static_cast<std::uint32_t>(header[offset + 2u]) << 16) |
               (static_cast<std::uint32_t>(header[offset + 3u]) << 24);
    };
    *entry = read_header_u32(0x10u);
    *gp = read_header_u32(0x14u);
    const std::uint32_t load =
        read_header_u32(0x18u) & 0x1FFFFFFFu;
    const std::uint32_t size = read_header_u32(0x1Cu);
    const std::uint32_t header_sp =
        read_header_u32(0x30u) + read_header_u32(0x34u);
    *sp = stack_base != 0u ? stack_base + stack_offset : header_sp;
    if (size == 0u || size % 4u != 0u ||
        load >= 0x00200000u || size > 0x00200000u - load ||
        *entry < (load | 0x80000000u) ||
        *entry >= (load | 0x80000000u) + size ||
        (*entry & 3u) != 0u) {
        return -1;
    }
    executable.read(
        reinterpret_cast<char*>(
            reinterpret_cast<std::uint8_t*>(ram) + load),
        static_cast<std::streamsize>(size));
    return executable.gcount() ==
            static_cast<std::streamsize>(size)
        ? 0
        : -1;
}

int NativeHostLoopRuntime::read_guest_file(
    int handle,
    std::uint32_t* ram,
    std::uint32_t address,
    std::size_t size)
{
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    address &= 0x1FFFFFFFu;
    if (ram == nullptr || address >= 0x00200000u ||
        size > 0x00200000u - address) {
        return -1;
    }
    std::string error;
    return impl_->files.read(
        handle,
        reinterpret_cast<std::uint8_t*>(ram) + address,
        size,
        error);
}

int NativeHostLoopRuntime::write_guest_file(
    int handle,
    const std::uint32_t* ram,
    std::uint32_t address,
    std::size_t size)
{
    std::uint32_t physical = 0u;
    if (ram == nullptr ||
        !GuestFileRuntime::normalize_buffer(
            address, size, 0x00200000u, physical)) {
        return -1;
    }
    if (GuestFileRuntime::is_standard_output(
            static_cast<std::uint32_t>(handle))) {
        FILE* output = handle == 1 ? stdout : stderr;
        const std::size_t written =
            std::fwrite(
                reinterpret_cast<const std::uint8_t*>(ram) + physical,
                1u,
                size,
                output);
        if (std::fflush(output) != 0) {
            return -1;
        }
        return static_cast<int>(written);
    }
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    std::string error;
    return impl_->files.write(
        handle,
        reinterpret_cast<const std::uint8_t*>(ram) + physical,
        size,
        error);
}

long NativeHostLoopRuntime::seek_guest_file(
    int handle,
    long offset,
    int origin)
{
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    std::string error;
    return impl_->files.seek(handle, offset, origin, error);
}

int NativeHostLoopRuntime::close_guest_file(int handle)
{
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    std::string error;
    const bool result = impl_->files.close(handle, error);
    impl_->guest_file_handles.erase(handle);
    return result ? 0 : -1;
}

bool NativeHostLoopRuntime::open_disc(
    const std::string& bin_path,
    bool mode2,
    std::string& error)
{
    if (!impl_->disc.open_disc(bin_path, mode2, error)) return false;
    impl_->xa_decoder = {};
    impl_->xa_resampler = {};
    std::array<std::uint32_t, 100u> starts{};
    const std::uint32_t first = impl_->disc.first_track();
    const std::uint32_t last = impl_->disc.last_track();
    for (std::uint32_t track = first; track <= last; ++track) {
        starts[track - first] =
            impl_->disc.track_sector(track);
    }
    impl_->devices.cd_port.configure_tracks(
        first, last, starts.data(), last - first + 1u,
        impl_->disc.sector_count());
    return true;
}

bool NativeHostLoopRuntime::read_disc(
    std::uint32_t lba,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    return impl_->disc.read_sector(lba, data, size, error);
}

void NativeHostLoopRuntime::close_disc()
{
    impl_->disc.close_disc();
    impl_->xa_decoder = {};
    impl_->xa_resampler = {};
}

std::uint32_t NativeHostLoopRuntime::disc_first_track() const
{
    return impl_->disc.first_track();
}

std::uint32_t NativeHostLoopRuntime::disc_last_track() const
{
    return impl_->disc.last_track();
}

std::uint32_t NativeHostLoopRuntime::disc_track_sector(
    std::uint32_t track) const
{
    return impl_->disc.track_sector(track);
}

std::uint32_t NativeHostLoopRuntime::disc_sector_count() const
{
    return impl_->disc.sector_count();
}

std::string NativeHostLoopRuntime::structured_exit_log(
    HostExitCode code) const
{
    return host_exit_log(code);
}

std::uint32_t NativeHostLoopRuntime::controller_state() const
{
    return impl_->initialized
        ? static_cast<std::uint32_t>(impl_->input_state.buttons)
        : 0xFFFFu;
}


void NativeHostLoopRuntime::set_controller_state(std::uint32_t buttons)
{
    impl_->devices.set_controller_state(buttons);
    impl_->input_state.buttons =
        static_cast<std::uint16_t>(buttons);
}

int NativeHostLoopRuntime::initialize_pad(
    std::uint32_t buffer1,
    std::uint32_t size1,
    std::uint32_t buffer2,
    std::uint32_t size2)
{
    return impl_->devices.pad_runtime.initialize(
        buffer1, size1, buffer2, size2);
}

void NativeHostLoopRuntime::start_pad()
{
    impl_->devices.pad_runtime.start();
}

void NativeHostLoopRuntime::stop_pad()
{
    impl_->devices.pad_runtime.stop();
}

int NativeHostLoopRuntime::update_pad(std::uint32_t* ram)
{
    if (ram == nullptr) return 17;
    return impl_->devices.pad_runtime.update(
        reinterpret_cast<std::uint8_t*>(ram),
        impl_->devices.controller_buttons);
}

std::uint32_t NativeHostLoopRuntime::call_bios_event(
    std::uint32_t function,
    std::uint32_t argument0,
    std::uint32_t argument1,
    std::uint32_t argument2,
    std::uint32_t argument3)
{
    BiosEventRuntime& events = impl_->devices.bios_events;
    switch (function) {
    case 0x07u:
        return events.deliver_event(argument0, argument1);
    case 0x08u:
        return events.open_event(
            argument0, argument1, argument2, argument3);
    case 0x09u:
        return events.close_event(argument0);
    case 0x0Au:
        return events.test_event(argument0);
    case 0x0Bu:
        return events.test_event(argument0);
    case 0x0Cu:
        return events.enable_event(argument0);
    case 0x0Du:
        return events.disable_event(argument0);
    case 0x20u:
        return events.undeliver_event(argument0, argument1);
    default:
        return 0u;
    }
}

std::uint32_t NativeHostLoopRuntime::take_bios_event_callback(
    std::uint32_t event_class,
    std::uint32_t spec)
{
    return impl_->devices.bios_events.take_event_callback(
        event_class, spec);
}

std::uint32_t
NativeHostLoopRuntime::take_pending_bios_event_callback()
{
    return impl_->devices.bios_events.take_pending_event_callback();
}

std::uint32_t NativeHostLoopRuntime::read(std::uint32_t address)
{
    return address >= 0x1F801C00u && address < 0x1F801E00u
        ? spu_read(address)
        : mmio_read(address);
}

int NativeHostLoopRuntime::write(std::uint32_t address, std::uint32_t value)
{
    if (address >= 0x1F801C00u && address < 0x1F801E00u) {
        return spu_write(address, value);
    }
    return mmio_write(address, value, nullptr);
}

int NativeHostLoopRuntime::spu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    impl_->spu_registers[(address & 0x1FFFu) & 0x1FFu] = value;
    return impl_->devices.spu_write(address, value);
}

std::uint32_t NativeHostLoopRuntime::spu_read(std::uint32_t address)
{
    impl_->spu_registers[(address & 0x1FFFu) & 0x1FFu] =
        impl_->devices.spu_read(address);
    return impl_->spu_registers[(address & 0x1FFFu) & 0x1FFu];
}

int NativeHostLoopRuntime::gpu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    return impl_->devices.gpu_write(address, value);
}

std::uint32_t NativeHostLoopRuntime::mmio_read(std::uint32_t address)
{
    return address >= 0x1F801C00u && address < 0x1F801E00u
        ? spu_read(address)
        : impl_->devices.read(address);
}

int NativeHostLoopRuntime::mmio_write(
    std::uint32_t address,
    std::uint32_t value,
    std::uint32_t* ram,
    std::uint32_t* scratchpad)
{
    if (address >= 0x1F801C00u && address < 0x1F801E00u) {
        return spu_write(address, value);
    }
    if (address == 0x1F801801u && impl_->devices.cd_port.index == 0u) {
        const std::uint32_t command = value & 0xFFu;
        const int status = impl_->devices.write(address, value);
        if (!status) {
            if (command == 0x06u || command == 0x15u ||
                command == 0x1Bu) {
                impl_->cd_read_active = true;
                impl_->cd_lba = impl_->devices.cd_port.next_lba;
            } else if (command == 0x08u || command == 0x09u) {
                impl_->cd_read_active = false;
            }
        }
        return status;
    }
    return impl_->devices.write(address, value, ram, scratchpad);
}

int NativeHostLoopRuntime::tick(std::uint32_t cycles)
{
    if (!impl_->initialized) return 18;
    if (impl_->headless &&
        !environment_value("ANYPS1_TEST_PRESS_CROSS").empty()) {
        ++impl_->headless_frames;
        impl_->input_state.buttons = update_scripted_cross(
            impl_->input_state.buttons, impl_->headless_frames, true);
    }
    impl_->devices.set_controller_state(
        static_cast<std::uint32_t>(impl_->input_state.buttons));
    impl_->devices.tick(cycles);
    for (int slot = 0; slot < 2; ++slot) {
        if (impl_->devices.joy_port.take_card_dirty(
                static_cast<unsigned>(slot))) {
            impl_->memory_card.mark_dirty(slot);
            std::string storage_error;
            if (!impl_->memory_card.flush_slot(slot, storage_error)) {
                std::fprintf(
                    stderr,
                    "runtime_memory_card_write_error=%s\n",
                    storage_error.c_str());
                return 18;
            }
        }
    }
    if (impl_->devices.cd_port.reading ||
        impl_->devices.cd_port.playing) {
        const std::uint32_t staged_lba =
            impl_->devices.cd_port.next_lba;
        impl_->devices.cd_port.next_sector_audio =
            impl_->disc.is_audio_track(staged_lba);
        const std::uint32_t previous_flags =
            impl_->devices.cd_port.flags;
        std::string disc_error;
        const int cd_status =
            impl_->devices.cd_port.advance_read_timed(
                cycles,
                impl_->devices.interrupt_status,
                [&](std::uint32_t lba,
                    std::uint8_t* data,
                    unsigned size) {
                    return impl_->disc.read_sector(
                        lba, data, size, disc_error);
                });
        if (cd_status != 0) {
            std::fprintf(
                stderr,
                "runtime_cd_read_error=%s\n",
                disc_error.empty() ? "CD state rejected read" :
                                     disc_error.c_str());
            impl_->disc.close_disc();
            return cd_status;
        }
        if (impl_->devices.cd_port.flags != previous_flags &&
            impl_->devices.cd_port.flags != 0u) {
            impl_->devices.deliver_cd_interrupt(
                impl_->devices.cd_port.flags);
        }
        if (impl_->devices.cd_port.next_lba != staged_lba &&
            impl_->devices.cd_port.audio_sector_pending &&
            impl_->disc.is_open()) {
            impl_->cd_lba = staged_lba;
            std::array<std::uint8_t, 2352u> sector{};
            const std::size_t disc_sector_size =
                impl_->disc.sector_size(impl_->cd_lba);
            if (impl_->disc.read_sector(
                    impl_->cd_lba,
                    sector.data(),
                    disc_sector_size,
                    disc_error)) {
                std::int16_t left[4704]{};
                std::int16_t right[4704]{};
                std::size_t frame_count = 0u;
                if (impl_->devices.cd_port.audio_sector_xa &&
                    impl_->devices.cd_port.accepts_audio_sector(
                        impl_->devices.cd_port.audio_file,
                        impl_->devices.cd_port.audio_channel)) {
                    impl_->devices.note_xa_sector();
                    XaAudioFormat format{};
                    const std::size_t decoded_frames =
                        decode_xa_adpcm_sector_stateful(
                            sector.data(),
                            sector.size(),
                            left,
                            right,
                            4704u,
                            format,
                            impl_->xa_decoder);
                    frame_count = resample_audio_stereo_stateful(
                        left,
                        right,
                        decoded_frames,
                        format.sample_rate,
                        44100u,
                        4704u,
                        impl_->xa_resampler);
                } else if (disc_sector_size == 2352u) {
                    impl_->devices.note_cd_da_sector();
                    const std::size_t stride =
                        (impl_->devices.cd_port.mode &
                         0x80u) != 0u ? 2u : 1u;
                    frame_count = disc_sector_size / 4u / stride;
                    if (frame_count > 735u) frame_count = 735u;
                    for (std::size_t frame = 0u;
                         frame < frame_count;
                         ++frame) {
                        const std::size_t offset =
                            frame * 4u * stride;
                        left[frame] = static_cast<std::int16_t>(
                            sector[offset] |
                            (sector[offset + 1u] << 8));
                        right[frame] = static_cast<std::int16_t>(
                            sector[offset + 2u] |
                            (sector[offset + 3u] << 8));
                    }
                }
                if (impl_->devices.cd_port.audio_sector_xa)
                    impl_->devices.submit_xa_audio(
                        left, right, frame_count);
                else
                    impl_->devices.submit_cd_audio(
                        left, right, frame_count);
                impl_->devices.cd_port.release_audio_sector();
                ++impl_->cd_lba;
            } else {
                std::fprintf(
                    stderr,
                    "runtime_cd_audio_error=%s\n",
                    disc_error.c_str());
                impl_->devices.cd_port.release_audio_sector();
            }
        }
    }
    const std::size_t audio_frames =
        impl_->devices.spu_sample_capacity_for_cycles(cycles);
    std::vector<std::int16_t> left_samples(audio_frames);
    std::vector<std::int16_t> right_samples(audio_frames);
    (void)
        impl_->devices.mix_spu(
            left_samples.data(),
            right_samples.data(),
            audio_frames);
    if (audio_frames) {
        impl_->spu_output.assign(audio_frames * 2u, 0);
        for (std::size_t frame = 0; frame < audio_frames; ++frame) {
            impl_->spu_output[frame * 2u] = left_samples[frame];
            impl_->spu_output[frame * 2u + 1u] = right_samples[frame];
        }
        std::string audio_error;
        if (!queue_audio(
                impl_->spu_output.data(),
                impl_->spu_output.size(),
                audio_error)) {
            return 18;
        }
    }
    if (impl_->external_framebuffer) {
        if (!impl_->headless) {
            std::string host_error;
            if (!impl_->host.poll_events(host_error)) return 18;
            Ps1InputState input;
            if (!impl_->input.poll(input, host_error)) return 18;
            impl_->input_state = input;
            impl_->devices.set_controller_state(
                static_cast<std::uint32_t>(impl_->input_state.buttons));
        }
        return should_close() ? 1 : 0;
    }
    const std::uint32_t gpu_command_count =
        impl_->devices.gpu_command_count_value();
    const std::uint32_t gpu_write_count =
        impl_->devices.gpu_vram_write_count_value();
    const bool gpu_frame_dirty =
        !impl_->rendered_initial_frame ||
        gpu_command_count != impl_->last_rendered_gpu_command_count ||
        gpu_write_count != impl_->last_rendered_gpu_write_count;
    if (!gpu_frame_dirty && impl_->headless) {
        return should_close() ? 1 : 0;
    }
    const std::uint32_t framebuffer_width =
        impl_->headless ? headless_frame_width : desktop_frame_width;
    const std::uint32_t framebuffer_height =
        impl_->headless ? headless_frame_height : desktop_frame_height;
    impl_->gpu_vram.assign(
        framebuffer_width * framebuffer_height, 0u);
    impl_->devices.render_framebuffer(
        impl_->gpu_vram.data(), framebuffer_width, framebuffer_height);
    impl_->last_rendered_gpu_command_count = gpu_command_count;
    impl_->last_rendered_gpu_write_count = gpu_write_count;
    impl_->rendered_initial_frame = true;
    if (impl_->headless) {
        ++impl_->frame_count;
        ++impl_->presented_frames;
        std::string presentation_error;
        if (!impl_->record_presented_frame(presentation_error)) return 18;
    } else {
        std::string host_error;
        if (!impl_->host.poll_events(host_error)) return 18;
        Ps1InputState input;
        if (!impl_->input.poll(input, host_error)) return 18;
        impl_->input_state = input;
        impl_->devices.set_controller_state(
            static_cast<std::uint32_t>(impl_->input_state.buttons));
        std::string presentation_error;
        if (!impl_->host.present_framebuffer(
                impl_->gpu_vram.data(),
                framebuffer_width,
                framebuffer_height,
                presentation_error)) {
            return 18;
        }
        ++impl_->frame_count;
        ++impl_->presented_frames;
        if (!impl_->record_presented_frame(presentation_error)) return 18;
    }
    return should_close() ? 1 : 0;
}

std::uint32_t NativeHostLoopRuntime::frame_count() const
{
    return impl_->frame_count;
}

std::uint32_t NativeHostLoopRuntime::presented_frame_count() const
{
    return impl_->presented_frames;
}

std::uint32_t NativeHostLoopRuntime::changed_frame_count() const
{
    return impl_->changed_frames;
}

std::uint64_t NativeHostLoopRuntime::presented_frame_checksum() const
{
    return impl_->presented_frame_checksum;
}

std::uint32_t NativeHostLoopRuntime::vblank_count() const
{
    return impl_->devices.presented_vblank_count;
}

std::uint64_t NativeHostLoopRuntime::queued_audio_samples() const
{
    return impl_->queued_audio_samples;
}

std::uint32_t NativeHostLoopRuntime::gpu_command_count() const
{
    return impl_->devices.gpu_command_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_polygon_count() const
{
    return impl_->devices.gpu_polygon_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_rectangle_count() const
{
    return impl_->devices.gpu_rectangle_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_transfer_count() const
{
    return impl_->devices.gpu_transfer_count_value();
}

std::uint32_t NativeHostLoopRuntime::gp1_command_count() const
{
    return impl_->devices.gp1_command_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_dma_block_words() const
{
    return impl_->devices.gpu_dma_block_words_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_dma_linked_nodes() const
{
    return impl_->devices.gpu_dma_linked_nodes_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_vram_nonzero() const
{
    return impl_->devices.gpu_vram_nonzero_value();
}

std::uint64_t NativeHostLoopRuntime::gpu_vram_checksum() const
{
    return impl_->devices.gpu_vram_checksum_value();
}

std::uint32_t NativeHostLoopRuntime::dma_write_count() const
{
    return impl_->devices.dma_write_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_vram_write_count() const
{
    return impl_->devices.gpu_vram_write_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_display_x() const
{
    return impl_->devices.gpu_display_x;
}

std::uint32_t NativeHostLoopRuntime::gpu_display_y() const
{
    return impl_->devices.gpu_display_y;
}

std::uint32_t NativeHostLoopRuntime::gpu_display_width() const
{
    return impl_->devices.gpu_display_width;
}

std::uint32_t NativeHostLoopRuntime::gpu_display_height() const
{
    return impl_->devices.gpu_display_height;
}

std::uint32_t NativeHostLoopRuntime::spu_write_count() const
{
    return impl_->devices.spu_write_count_value();
}

std::uint32_t NativeHostLoopRuntime::cd_write_count() const
{
    return impl_->devices.cd_write_count_value();
}

std::uint64_t NativeHostLoopRuntime::audio_output_frame_count() const
{
    return impl_->devices.audio_output_frame_count_value();
}

std::uint64_t NativeHostLoopRuntime::audio_output_checksum() const
{
    return impl_->devices.audio_output_checksum_value();
}

std::uint32_t NativeHostLoopRuntime::audio_output_peak() const
{
    return impl_->devices.audio_output_peak_value();
}

std::uint64_t NativeHostLoopRuntime::spu_dma_word_count() const
{
    return impl_->devices.spu_dma_word_count_value();
}

std::uint32_t NativeHostLoopRuntime::active_spu_voice_count() const
{
    return impl_->devices.active_spu_voice_count_value();
}

std::uint32_t NativeHostLoopRuntime::timer_current_value(
    std::uint32_t timer) const
{
    return impl_->devices.timer_current_value(timer);
}

std::uint32_t NativeHostLoopRuntime::timer_mode_value(
    std::uint32_t timer) const
{
    return impl_->devices.timer_mode_value(timer);
}

std::uint32_t NativeHostLoopRuntime::timer_target_value(
    std::uint32_t timer) const
{
    return impl_->devices.timer_target_value(timer);
}

void NativeHostLoopRuntime::remove_cd()
{
    impl_->cd_read_active = false;
    impl_->devices.cd_port.remove();
    impl_->xa_decoder = {};
    impl_->xa_resampler = {};
}

int NativeHostLoopRuntime::vulkan_init(
    const std::string& title,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    impl_->vulkan_enabled =
        impl_->vulkan.initialize(title, width, height, error);
    return impl_->vulkan_enabled ? 0 : 18;
}

int NativeHostLoopRuntime::vulkan_present(std::string& error)
{
    if (!impl_->vulkan_enabled) {
        error = "Vulkan swapchain is not initialized";
        return 18;
    }
    impl_->gpu_vram.assign(
        desktop_frame_width * desktop_frame_height, 0u);
    impl_->devices.render_framebuffer(
        impl_->gpu_vram.data(),
        desktop_frame_width,
        desktop_frame_height);
    return impl_->vulkan.present(
               impl_->gpu_vram.data(),
               desktop_frame_width,
               desktop_frame_height,
               error)
        ? 0 : 18;
}

void NativeHostLoopRuntime::shutdown()
{
    if (impl_ == nullptr) return;
    std::string storage_error;
    if (!impl_->memory_card.flush_all(storage_error) &&
        impl_->initialized) {
        std::fprintf(
            stderr,
            "runtime_memory_card_flush_error=%s\n",
            storage_error.c_str());
    }
    impl_->vulkan.shutdown();
    impl_->input.shutdown();
    impl_->host.shutdown();
    impl_->initialized = false;
}
}
