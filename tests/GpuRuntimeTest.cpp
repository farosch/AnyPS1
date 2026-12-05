#include "host/GpuDma.h"
#include "host/GpuRenderer.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

int gpu_words(
    anyps1::Ps1GpuRenderer& renderer,
    std::uint16_t* vram,
    std::initializer_list<std::uint32_t> words)
{
    for (const std::uint32_t word : words) {
        const int status = renderer.write_gp0(vram, word);
        if (status != 0) return status;
    }
    return 0;
}

void test_status_and_timing()
{
    anyps1::Ps1GpuRenderer renderer;
    require(renderer.status() & 0x04000000u,
            "GPU did not initially report idle");
    require(gpu_words(renderer, nullptr, {0x1F000000u}) == 0,
            "GP0 IRQ command failed");
    require(renderer.status() & 0x01000000u,
            "GP0(1Fh) did not request GPU IRQ");
    require(renderer.write_gp1(0x02000000u) == 0,
            "GP1 IRQ acknowledgement failed");
    require(!(renderer.status() & 0x01000000u),
            "GP1 IRQ acknowledgement did not clear IRQ");
    require(renderer.write_gp1(0x06001234u) == 0 &&
                renderer.write_gp1(0x07820056u) == 0,
            "GP1 display range command failed");
    require(renderer.horizontal_display_start == 0x234u &&
                renderer.horizontal_display_end == 0x001u &&
                renderer.vertical_display_start == 0x056u &&
                renderer.vertical_display_end == 0x080u,
            "GP1 display ranges were not latched");
    require(renderer.write_gp1(0x08000020u) == 0,
            "GP1 interlace command failed");
    renderer.tick(3413u * 263u);
    require(renderer.frame_field == 1u,
            "GPU field did not advance after one frame");
    require((renderer.status() & 0x2000u) != 0u,
            "GPUSTAT field flag did not advance");
    renderer.tick(3413u * 263u);
    require(renderer.frame_field == 0u,
            "GPU field did not alternate across consecutive frames");

    renderer.write_gp1(0x08000001u);
    renderer.write_gp1(0x060C80280u);
    renderer.write_gp1(0x07040010u);
    require(renderer.active_display_width() == 320u &&
                renderer.active_display_height() == 240u,
            "GP1 display ranges were not applied to scanout dimensions");
}

void test_polyline_and_masking()
{
    std::array<std::uint16_t, 1024u * 512u> vram{};
    anyps1::Ps1GpuRenderer renderer;
    require(gpu_words(
                renderer, vram.data(),
                {
                    0x48FFFFFFu,
                    0x00000000u,
                    0x00000002u,
                    0x00020002u,
                    0x55555555u
                }) == 0,
            "polyline command failed");
    require(vram[0] != 0u && vram[2] != 0u &&
                vram[2u * 1024u + 2u] != 0u,
            "polyline segments were not rasterized");

    require(gpu_words(
                renderer, vram.data(),
                {0xE6000003u, 0x60F08080u,
                 0x00000010u, 0x00010001u}) == 0,
            "masked rectangle command failed");
    const unsigned target = 1024u * 0u + 1u;
    require((vram[target] & 0x8000u) != 0u ||
                vram[target] != 0u,
            "mask write did not preserve or check pixel state");
}

void test_draw_callback()
{
    anyps1::Ps1GpuRenderer renderer;
    struct CallbackState {
        unsigned command = 0u;
        unsigned words = 0u;
    } state;
    renderer.draw_callback_context = &state;
    renderer.draw_callback =
        [](void* context, unsigned command, const unsigned*, unsigned words) {
            CallbackState& callback =
                *static_cast<CallbackState*>(context);
            callback.command = command;
            callback.words = words;
            return 1;
        };
    std::array<std::uint16_t, 1024u * 512u> vram{};
    require(gpu_words(
                renderer, vram.data(),
                {0x20FF0000u, 0u, 0x00100000u, 0x00100010u}) == 0 &&
                state.command == 0x20u &&
                state.words == 4u,
            "completed GP0 draw did not reach Vulkan submission callback");
    renderer.write_gp1(0x00000000u);
    require(renderer.draw_callback != nullptr &&
                renderer.packet_words == 0u,
            "GP1 reset discarded Vulkan draw callback");
}

void test_transfer_semantics()
{
    std::array<std::uint16_t, 1024u * 512u> vram{};
    anyps1::Ps1GpuRenderer renderer;
    require(gpu_words(
                renderer, vram.data(),
                {0xA0000000u, 0x00000000u, 0x00000000u}) == 0,
            "zero-sized CPU-to-VRAM command failed");
    require(renderer.upload_width == 1024u &&
                renderer.upload_remaining == 1024u * 512u,
            "zero transfer dimensions were not expanded to maximum");
    require(renderer.write_gp1(0x04000002u) == 0 &&
                (renderer.status() & 0x02000000u) != 0u &&
                (renderer.status() & 0x10000000u) != 0u,
            "CPU-to-GPU DMA request deasserted during VRAM upload");
    renderer.upload_remaining = 0;

    vram[0] = 1u;
    vram[1] = 2u;
    vram[2] = 3u;
    require(gpu_words(
                renderer, vram.data(),
                {0x80000000u, 0x00000000u,
                 0x00000001u, 0x00020003u}) == 0,
            "VRAM-to-VRAM command failed");
    require(vram[1] == 1u && vram[2] == 2u && vram[3] == 3u,
            "overlapping VRAM copy did not use row snapshot semantics");

    require(gpu_words(
                renderer, vram.data(),
                {0x0200FF00u, 0x00010003u, 0x00010001u}) == 0,
            "fill command failed");
    require(vram[1024u + 0u] != 0u &&
                vram[1024u + 1u] != 0u &&
                vram[1024u + 15u] != 0u,
            "fill width was not rounded to a 16-pixel boundary");

    require(gpu_words(
                renderer, vram.data(),
                {0xC0000000u, 0x00000000u, 0x00010001u}) == 0,
            "VRAM-to-CPU command failed");
    require((renderer.status() & 0x08000000u) != 0u,
            "VRAM read was not reported ready");
    require((renderer.status() & 0x04000000u) == 0u &&
                (renderer.status() & 0x10000000u) != 0u,
            "C0 read did not separate idle and command-ready status");
    renderer.read_gp0();
    require(!(renderer.status() & 0x08000000u),
            "VRAM read readiness remained after completion");
    require((renderer.status() & 0x04000000u) != 0u,
            "C0 read did not restore idle after the final word");

    require(gpu_words(
                renderer, vram.data(),
                {0xA0000000u, 0u, 0x00010003u, 0x22221111u}) == 0 &&
                renderer.upload_remaining == 1u &&
                renderer.write_gp1(0x01000000u) == 0 &&
                renderer.upload_remaining == 0u &&
                renderer.write_gp0(vram.data(), 0xE1000000u) == 0,
            "GP1 FIFO clear did not terminate an incomplete A0 upload");
}

void test_status_reset_and_mode()
{
    anyps1::Ps1GpuRenderer renderer;
    require(renderer.write_gp1(0x00000000u) == 0,
            "GP1 reset failed");
    require(!renderer.display_enabled &&
                (renderer.status() & 0x14802000u) == 0x14802000u,
            "GP1 reset did not restore the hardware status baseline");
    require(renderer.write_gp1(0x080000ffu) == 0,
            "GP1 display mode failed");
    const unsigned status = renderer.status();
    require((status & 0x007f4000u) == 0x007f4000u,
            "GP1 display mode was not reflected in GPUSTAT");
}

void test_gpu_dma()
{
    std::array<std::uint32_t, 1024u * 512u> ram{};
    ram[0] = 0x02800003u;
    ram[1] = 0xE1000000u;
    ram[2] = 0xE3000000u;
    std::vector<std::uint32_t> words;
    unsigned control = (1u << 24u) | (2u << 9u) | 1u;
    unsigned transferred = 0;
    unsigned nodes = 0;
    require(anyps1::transfer_gpu_dma(
                ram.data(), 0u, 0u, control, transferred,
                [&words](unsigned word) {
                    words.push_back(word);
                    return 0;
                },
                &nodes) == 0,
            "linked-list GPU DMA failed");
    require(transferred == 2u && nodes == 1u &&
                words.size() == 2u,
            "linked-list GPU DMA payload was truncated");
    require((control & 0x11000000u) == 0u,
            "completed GPU DMA retained busy bits");

    control = (1u << 24u) | (2u << 9u) | 1u;
    transferred = 0u;
    require(anyps1::transfer_gpu_dma(
                ram.data(), 0x00ffffffu, 0u, control, transferred,
                [](unsigned) { return 17; }) == 0 &&
                transferred == 0u &&
                (control & 0x11000000u) == 0u,
            "empty 0xFFFFFF linked list did not complete");
}

}

int main()
{
    try {
        test_status_and_timing();
        test_polyline_and_masking();
        test_draw_callback();
        test_transfer_semantics();
        test_status_reset_and_mode();
        test_gpu_dma();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "GPU runtime test failed: " << error.what() << "\n";
        return 1;
    }
}
