#include "host/SdlHostRuntime.h"
#include "diagnostics/StructuredLog.h"

#include <SDL3/SDL.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
namespace anyps1 {
namespace {

void sdl_log_callback(
    void*,
    int category,
    SDL_LogPriority priority,
    const char* message)
{
    Anyps1LogLevel level = ANYPS1_LOG_INFO;
    switch (priority) {
    case SDL_LOG_PRIORITY_VERBOSE: level = ANYPS1_LOG_TRACE; break;
    case SDL_LOG_PRIORITY_DEBUG: level = ANYPS1_LOG_DEBUG; break;
    case SDL_LOG_PRIORITY_INFO: level = ANYPS1_LOG_INFO; break;
    case SDL_LOG_PRIORITY_WARN: level = ANYPS1_LOG_WARNING; break;
    case SDL_LOG_PRIORITY_ERROR:
    case SDL_LOG_PRIORITY_CRITICAL:
        level = ANYPS1_LOG_ERROR;
        break;
    default: break;
    }
    char event[48];
    std::snprintf(event, sizeof(event), "sdl_category_%d", category);
    anyps1_log_record(
        "sdl", level, event, message, nullptr);
}

}

struct SdlHostRuntime::Impl {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* framebuffer = nullptr;
    std::uint32_t framebuffer_width = 0u;
    std::uint32_t framebuffer_height = 0u;
    SDL_AudioStream* audio = nullptr;
    bool initialized = false;
    bool closed = false;
};

SdlHostRuntime::SdlHostRuntime()
    : impl_(std::make_unique<Impl>())
{
}

SdlHostRuntime::~SdlHostRuntime()
{
    shutdown();

}

bool SdlHostRuntime::initialize(
    const std::string& title,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (impl_->initialized) {
        error.clear();
        return true;
    }
    SDL_SetLogOutputFunction(sdl_log_callback, nullptr);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD |
                  SDL_INIT_EVENTS)) {
        error = "cannot initialize SDL host runtime: " +
            std::string(SDL_GetError());
        return false;
    }
    if (!SDL_SetHint(SDL_HINT_RENDER_DRIVER, "vulkan")) {
        error = "cannot require the Vulkan SDL renderer";
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer(
            title.c_str(),
            static_cast<int>(width),
            static_cast<int>(height),
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN,
            &window,
            &renderer)) {
        error = "cannot create SDL host window: " +
            std::string(SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }
    if (std::strcmp(SDL_GetRendererName(renderer), "vulkan") != 0) {
        error = "SDL selected a non-Vulkan renderer";
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }
    impl_->window = window;
    impl_->renderer = renderer;
    int output_width = 0;
    int output_height = 0;
    if (!SDL_GetRenderOutputSize(
            renderer, &output_width, &output_height)) {
        error = "cannot query SDL render output size: " +
            std::string(SDL_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        impl_->window = nullptr;
        impl_->renderer = nullptr;
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }
    impl_->framebuffer = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_TEXTUREACCESS_STREAMING,
        output_width,
        output_height);
    impl_->framebuffer_width = static_cast<std::uint32_t>(output_width);
    impl_->framebuffer_height = static_cast<std::uint32_t>(output_height);
    if (impl_->framebuffer == nullptr) {
        error = "cannot create framebuffer texture: " +
            std::string(SDL_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        impl_->window = nullptr;
        impl_->renderer = nullptr;
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }

    SDL_AudioSpec spec{};
    spec.freq = 44100;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    impl_->audio = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
        &spec,
        nullptr,
        nullptr);
    if (impl_->audio == nullptr) {
        error = "cannot open SDL audio stream: " +
            std::string(SDL_GetError());
        SDL_DestroyTexture(impl_->framebuffer);
        SDL_DestroyRenderer(impl_->renderer);
        SDL_DestroyWindow(impl_->window);
        impl_->framebuffer = nullptr;
        impl_->renderer = nullptr;
        impl_->window = nullptr;
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }

    impl_->initialized = true;
    impl_->closed = false;
    error.clear();
    return true;
}

bool SdlHostRuntime::poll_events(std::string& error)
{
    if (!impl_->initialized) {
        error = "SDL host runtime is not initialized";
        return false;
    }
    SDL_PumpEvents();
    std::array<SDL_Event, 128u> events{};
    const int count = SDL_PeepEvents(
        events.data(),
        static_cast<int>(events.size()),
        SDL_PEEKEVENT,
        SDL_EVENT_FIRST,
        SDL_EVENT_LAST);
    for (int index = 0; index < count; ++index) {
        if (events[index].type == SDL_EVENT_QUIT) {
            impl_->closed = true;
        }
    }
    error.clear();
    return true;
}

bool SdlHostRuntime::should_close() const
{
    return impl_->closed;
}

bool SdlHostRuntime::render_output_size(
    std::uint32_t& width,
    std::uint32_t& height,
    std::string& error) const
{
    if (!impl_->initialized || impl_->renderer == nullptr) {
        error = "SDL framebuffer runtime is not initialized";
        return false;
    }
    int output_width = 0;
    int output_height = 0;
    if (!SDL_GetRenderOutputSize(
            impl_->renderer, &output_width, &output_height) ||
        output_width <= 0 || output_height <= 0 ||
        static_cast<std::uint64_t>(output_width) *
                static_cast<std::uint64_t>(output_height) >
            0x2000000ull) {
        error = "cannot query SDL framebuffer output size: " +
            std::string(SDL_GetError());
        return false;
    }
    width = static_cast<std::uint32_t>(output_width);
    height = static_cast<std::uint32_t>(output_height);
    error.clear();
    return true;
}

bool SdlHostRuntime::present_framebuffer(
    const std::uint32_t* pixels,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (!impl_->initialized || impl_->renderer == nullptr ||
        impl_->framebuffer == nullptr) {
        error = "SDL framebuffer runtime is not initialized";
        return false;
    }
    if (pixels == nullptr) {
        error = "SDL framebuffer pixels are null";
        return false;
    }
    if (width != impl_->framebuffer_width ||
        height != impl_->framebuffer_height) {
        SDL_Texture* replacement = SDL_CreateTexture(
            impl_->renderer,
            SDL_PIXELFORMAT_ABGR8888,
            SDL_TEXTUREACCESS_STREAMING,
            static_cast<int>(width),
            static_cast<int>(height));
        if (replacement == nullptr) {
            error = "cannot resize framebuffer texture: " +
                std::string(SDL_GetError());
            return false;
        }
        SDL_DestroyTexture(impl_->framebuffer);
        impl_->framebuffer = replacement;
        impl_->framebuffer_width = width;
        impl_->framebuffer_height = height;
    }
    if (!SDL_UpdateTexture(
            impl_->framebuffer,
            nullptr,
            pixels,
            static_cast<int>(width * sizeof(std::uint32_t)))) {
        error = "cannot update framebuffer texture: " +
            std::string(SDL_GetError());
        return false;
    }
    if (!SDL_RenderClear(impl_->renderer)) {
        error = "cannot clear SDL framebuffer: " +
            std::string(SDL_GetError());
        return false;
    }
    int output_width = 0;
    int output_height = 0;
    if (!SDL_GetRenderOutputSize(
            impl_->renderer, &output_width, &output_height)) {
        error = "cannot query SDL framebuffer output size: " +
            std::string(SDL_GetError());
        return false;
    }
    const float width_scale =
        static_cast<float>(output_width) / static_cast<float>(width);
    const float height_scale =
        static_cast<float>(output_height) / static_cast<float>(height);
    const float scale =
        width_scale < height_scale ? width_scale : height_scale;
    const SDL_FRect destination{
        (static_cast<float>(output_width) -
         static_cast<float>(width) * scale) / 2.0f,
        (static_cast<float>(output_height) -
         static_cast<float>(height) * scale) / 2.0f,
        static_cast<float>(width) * scale,
        static_cast<float>(height) * scale
    };
    if (!SDL_RenderTexture(
            impl_->renderer,
            impl_->framebuffer,
            nullptr,
            &destination)) {
        error = "cannot render SDL framebuffer: " +
            std::string(SDL_GetError());
        return false;
    }
    if (!SDL_RenderPresent(impl_->renderer)) {
        error = "cannot present SDL framebuffer: " +
            std::string(SDL_GetError());
        return false;
    }
    (void)height;
    error.clear();
    return true;
}

bool SdlHostRuntime::set_window_title(
    const std::string& title,
    std::string& error)
{
    if (!impl_->initialized || impl_->window == nullptr) {
        error = "SDL window is not initialized";
        return false;
    }
    if (!SDL_SetWindowTitle(impl_->window, title.c_str())) {
        error = "cannot set SDL window title: " +
            std::string(SDL_GetError());
        return false;
    }
    error.clear();
    return true;
}

bool SdlHostRuntime::queue_audio(
    const std::int16_t* samples,
    std::size_t sample_count,
    std::string& error)
{
    if (!impl_->initialized || impl_->audio == nullptr) {
        error = "SDL audio runtime is not initialized";
        return false;
    }
    if (samples == nullptr && sample_count != 0) {
        error = "SDL audio samples are null";
        return false;
    }
    if (sample_count == 0) {
        error.clear();
        return true;
    }
    constexpr int maximum_queued_bytes =
        44100 * 4;
    const int queued =
        SDL_GetAudioStreamQueued(impl_->audio);
    if (queued >= maximum_queued_bytes) {
        error.clear();
        return true;
    }
    if (!SDL_PutAudioStreamData(
            impl_->audio,
            samples,
            static_cast<int>(sample_count * sizeof(std::int16_t)))) {
        error = "cannot queue SDL audio samples: " +
            std::string(SDL_GetError());
        return false;
    }
    SDL_ResumeAudioStreamDevice(impl_->audio);
    error.clear();
    return true;
}

bool SdlHostRuntime::audio_queue_full() const
{
    return impl_->initialized &&
        impl_->audio != nullptr &&
        SDL_GetAudioStreamQueued(impl_->audio) >= 44100 * 4;
}

void SdlHostRuntime::shutdown()
{
    if (impl_ == nullptr) return;
    if (impl_->audio != nullptr) {
        SDL_DestroyAudioStream(impl_->audio);
        impl_->audio = nullptr;
    }
    if (impl_->framebuffer != nullptr) {
        SDL_DestroyTexture(impl_->framebuffer);
        impl_->framebuffer = nullptr;
    }
    if (impl_->renderer != nullptr) {
        SDL_DestroyRenderer(impl_->renderer);
        impl_->renderer = nullptr;
    }
    if (impl_->window != nullptr) {
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
    }
    if (impl_->initialized) {
        SDL_Quit();
        impl_->initialized = false;
    }
}

}
