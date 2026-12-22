#include "host/GpuDma.h"
#include "host/GpuRenderer.h"
#include "host/DmaRuntime.h"

#include <algorithm>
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
    std::uint64_t remainder = 0u;
    require(anyps1::HostTiming::cpu_cycles_for_milliseconds(
                1u, remainder) == 33868u &&
                remainder == 800u &&
            anyps1::HostTiming::cpu_cycles_for_milliseconds(
                1u, remainder) == 33869u &&
                remainder == 600u,
            "millisecond wall time did not preserve PS1 CPU cycle cadence");
    remainder = 0u;
    require(anyps1::HostTiming::video_cycles_for_milliseconds(
                1u, remainder) == 53857u &&
                remainder == 140u,
            "millisecond wall time did not preserve PS1 video cadence");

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

    anyps1::Ps1GpuRenderer ntsc_timing;
    require(ntsc_timing.tick(
                anyps1::HostTiming::ntsc_scanline_cycles *
                anyps1::HostTiming::ntsc_active_scanlines) == 1u &&
                ntsc_timing.in_vblank() &&
                ntsc_timing.tick(
                    anyps1::HostTiming::ntsc_scanline_cycles *
                    (anyps1::HostTiming::ntsc_scanlines -
                     anyps1::HostTiming::ntsc_active_scanlines)) == 0u,
            "NTSC VBlank was coupled to presentation cadence");
    anyps1::Ps1GpuRenderer pal_timing;
    require(pal_timing.write_gp1(0x08000008u) == 0 &&
                pal_timing.tick(
                    anyps1::HostTiming::pal_scanline_cycles *
                    anyps1::HostTiming::pal_active_scanlines) == 1u &&
                pal_timing.in_vblank(),
            "PAL CRTC cadence did not enter VBlank on its active scanline");

    renderer.write_gp1(0x08000001u);
    renderer.write_gp1(0x060C80280u);
    renderer.write_gp1(0x07040010u);
    require(renderer.active_display_width() == 320u &&
                renderer.active_display_height() == 240u,
            "GP1 display ranges were not applied to scanout dimensions");
    require(renderer.scanout_height() == 256u,
            "240-line mode did not retain the full 256-line framebuffer bank");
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

void test_scanout_scaling()
{
    std::array<std::uint16_t, 1024u * 512u> vram{};
    std::array<std::uint32_t, 640u * 512u> framebuffer{};
    anyps1::Ps1GpuRenderer renderer;
    renderer.display_enabled = true;
    renderer.display_width = 320u;
    renderer.display_height = 240u;
    renderer.horizontal_display_range_valid = true;
    renderer.horizontal_display_start = 0x260u;
    renderer.horizontal_display_end = 0xA60u;
    renderer.vertical_display_range_valid = true;
    renderer.vertical_display_start = 0x20u;
    renderer.vertical_display_end = 0x110u;
    vram[0] = 0x001fu;
    vram[319] = 0x03e0u;
    vram[255u * 1024u] = 0x7c00u;
    vram[255u * 1024u + 319u] = 0x7fffu;
    renderer.render_scanout(
        vram.data(), framebuffer.data(), 640u, 512u);
    const auto red = renderer.texel_to_rgba(0x001fu);
    const auto green = renderer.texel_to_rgba(0x03e0u);
    const auto blue = renderer.texel_to_rgba(0x7c00u);
    const auto white = renderer.texel_to_rgba(0x7fffu);
    require(framebuffer[0] == red &&
                framebuffer[639] == green &&
                framebuffer[511u * 640u] == blue &&
                framebuffer.back() == white,
            "scanout cropped the display-mode framebuffer to the CRTC range");
}

void test_texture_sampling()
{
    std::array<std::uint16_t, 1024u * 512u> vram{};
    anyps1::Ps1GpuRenderer renderer;
    renderer.vram = vram.data();
    renderer.texture_page_x = 64u;
    renderer.texture_page_y = 32u;
    renderer.texture_depth = 0u;
    vram[(32u * 1024u) + 64u] = 0xA981u;
    constexpr unsigned clut = (16u << 6u) | 2u;
    vram[(16u * 1024u) + 32u + 1u] = 0x1234u;
    bool transparent = false;
    require(renderer.texture_texel(
                0u, 0u, clut, transparent) == 0x1234u &&
                !transparent,
            "4-bit texture sampling did not address its CLUT");

    renderer.texture_depth = 1u;
    vram[(32u * 1024u) + 64u] = 0xBBAAu;
    vram[(16u * 1024u) + 32u + 0xAAu] = 0x5678u;
    require(renderer.texture_texel(
                0u, 0u, clut, transparent) == 0x5678u &&
                !transparent,
            "8-bit texture sampling did not address its CLUT");

    std::fill(vram.begin(), vram.end(), 0u);
    constexpr unsigned command_clut = clut;
    vram[(256u * 1024u) + 64u] = 0xA981u;
    vram[(16u * 1024u) + 32u + 1u] = 0x1234u;
    vram[(16u * 1024u) + 32u + 9u] = 0x1234u;
    require(gpu_words(
                renderer, vram.data(),
                {0x25808080u,
                 0u,
                 static_cast<std::uint32_t>(command_clut << 16u),
                 0x00080008u,
                 0x00110001u,
                 0x00080000u,
                 0x00000000u}) == 0,
            "textured polygon command failed");
    bool textured_pixel_drawn = false;
    for (unsigned y = 0u; y <= 8u && !textured_pixel_drawn; ++y) {
        for (unsigned x = 0u; x <= 8u; ++x) {
            if (vram[y * 1024u + x] == 0x1234u) {
                textured_pixel_drawn = true;
                break;
            }

        }
    }
    require(textured_pixel_drawn,
            "textured polygon did not preserve texture page and CLUT state");

    const unsigned gouraud_colors[3] = {
        0x00808080u, 0x0000FF00u, 0x00FF0000u
    };
    const unsigned interpolated_gouraud =
        anyps1::Ps1GpuRenderer::interpolate_color(
            gouraud_colors, -8, -8, -48, -64);
    require(interpolated_gouraud == 0x00CF2F10u,
            "packed Gouraud RGB interpolation corrupted texture channels");
}

void test_rectangle_size_masking()
{
    std::array<std::uint16_t, 1024u * 512u> vram{};
    anyps1::Ps1GpuRenderer renderer;
    renderer.vram = vram.data();
    renderer.draw_x2 = 1023u;
    renderer.draw_y2 = 511u;
    vram[0] = 1u;
    vram[1] = 0x1234u;
    const auto writes_before = renderer.write_count;
    require(gpu_words(
                renderer, vram.data(),
                {
                    0x64FFFFFFu,
                    0x00100010u,
                    0x00000000u,
                    0xffff0008u,
                }) == 0,
            "variable textured rectangle command failed");
    require(renderer.write_count - writes_before <= 8u * 512u,
            "variable rectangle size used unmapped upper bits");
}

void test_axis_aligned_textured_quad()
{
    std::array<std::uint16_t, 1024u * 512u> vram{};
    anyps1::Ps1GpuRenderer renderer;
    renderer.vram = vram.data();
    renderer.draw_x2 = 1023u;
    renderer.draw_y2 = 511u;
    for (unsigned y = 432u; y < 448u; ++y)
        for (unsigned x = 704u; x < 768u; ++x)
            vram[y * 1024u + x] = 0x0101u;
    vram[500u * 1024u + 512u + 1u] = 0x001fu;
    require(gpu_words(
                renderer, vram.data(),
                {
                    0x2c808080u,
                    0x00e600c0u,
                    0x7d20b000u,
                    0x00e60140u,
                    0x009bb080u,
                    0x00f600c0u,
                    0xff35c000u,
                    0x00f60140u,
                    0xc0e0c080u,
                }) == 0,
            "axis-aligned font quad command failed");
    bool transparent = false;
    const unsigned sampled =
        renderer.texture_texel(64u, 176u, 0x7d20u, transparent);
    if (sampled != 0x001fu || transparent) {
        throw std::runtime_error(
            "font CLUT fixture sampled incorrectly: " +
            std::to_string(sampled) + ", page " +
            std::to_string(renderer.texture_page_x) + "," +
            std::to_string(renderer.texture_page_y) + "," +
            std::to_string(renderer.texture_depth) + ", source " +
            std::to_string(vram[432u * 1024u + 704u + 32u]) +
            ", clut " +
            std::to_string(vram[500u * 1024u + 512u + 1u]));
    }
    if (vram[238u * 1024u + 256u] != 0x001fu) {
        throw std::runtime_error(
            "axis-aligned font quad sampled the wrong CLUT texels: " +
            std::to_string(vram[238u * 1024u + 256u]) + ", writes " +
            std::to_string(renderer.write_count));
    }
    if (renderer.write_count == 0u) {
        throw std::runtime_error("axis-aligned font quad wrote no pixels");
    }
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

    std::fill(vram.begin(), vram.end(), 0u);
    require(gpu_words(
                renderer, vram.data(),
                {0xA0000000u, 0x00010004u, 0x00020003u,
                 0x22221111u}) == 0 &&
                vram[4u + 1024u] == 0x1111u &&
                vram[5u + 1024u] == 0x2222u,
            "A0 upload did not retain its partial first row");
    const unsigned partial_column = renderer.upload_column;
    require(renderer.write_gp1(0x01000000u) == 0 &&
                renderer.upload_remaining == 0u &&
                renderer.upload_column == 0u &&
                partial_column == 2u &&
                vram[5u + 1024u] == 0x2222u &&
                gpu_words(
                    renderer, vram.data(),
                    {0xE1000000u}) == 0,
            "GP1 cancellation lost partial-row data or leaked a held halfword");

    require(gpu_words(
                renderer, vram.data(),
                {0xA0000000u, 0x00020008u, 0x00010003u,
                 0x44443333u, 0x66665555u}) == 0 &&
                vram[8u + 2u * 1024u] == 0x3333u &&
                vram[9u + 2u * 1024u] == 0x4444u &&
                vram[10u + 2u * 1024u] == 0x5555u &&
                vram[11u + 2u * 1024u] == 0u,
            "odd A0 upload wrote its unused held halfword");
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
    unsigned address = 0u;
    unsigned bcr = 0u;
    anyps1::GpuDmaTransfer transfer;
    unsigned nodes = 0u;
    require(anyps1::begin_gpu_dma(
                transfer, address, bcr, control) == 0 &&
            (control & 0x01000000u) != 0u,
            "resumable linked-list GPU DMA did not start");
    require(anyps1::step_gpu_dma(
                ram.data(), transfer, address, bcr, control,
                anyps1::gpu_dma_words_per_slice,
                anyps1::gpu_dma_nodes_per_slice,
                true, nodes,
                [&words](unsigned word) {
                    words.push_back(word);
                    return 0;
                }) == 0,
            "linked-list GPU DMA failed");
    require(transfer.words == 2u && transfer.nodes == 1u &&
                words.size() == 2u,
            "linked-list GPU DMA payload was truncated");
    require((control & 0x11000000u) == 0u,
            "completed GPU DMA retained busy bits");

    control = (1u << 24u) | (2u << 9u) | 1u;
    address = 0x00ffffffu;
    transfer.reset();
    require(anyps1::begin_gpu_dma(
                transfer, address, bcr, control) == 0 &&
                !transfer.active &&
                transfer.words == 0u &&
                (control & 0x11000000u) == 0u,
            "empty 0xFFFFFF linked list did not complete");

    address = 0u;
    bcr = 0u;
    control = (1u << 24u) | (2u << 9u) | 1u;
    require(anyps1::begin_gpu_dma(
                transfer, address, bcr, control) == 0 &&
            anyps1::step_gpu_dma(
                ram.data(), transfer, address, bcr, control,
                1u, 1u, false, nodes,
                [](unsigned) { return 17; }) == 0 &&
                transfer.active &&
                transfer.words == 0u,
            "GPU DMA advanced without DREQ");

    control = (1u << 24u) | (3u << 9u) | 1u;
    address = 2u;
    require(anyps1::begin_gpu_dma(
                transfer, address, bcr, control) == 17 &&
                !transfer.active,
            "malformed GPU DMA state was not rejected explicitly");

    ram.fill(0);
    for (unsigned index = 0u; index < 100u; ++index)
        ram[index] = 0xE1000000u + index;
    std::vector<std::uint32_t> block_words;
    address = 0u;
    bcr = 100u;
    control = (1u << 24u) | (0u << 9u) | 1u;
    require(anyps1::begin_gpu_dma(
                transfer, address, bcr, control) == 0,
            "GPU block DMA did not start");
    const int block_status = anyps1::step_gpu_dma(
                ram.data(), transfer, address, bcr, control,
                64u, 1u, true, nodes,
                [&block_words](unsigned word) {
                    block_words.push_back(word);
                    return 0;
                });
    require(block_status == 0 &&
                transfer.active,
            "first resumable GPU DMA slice did not remain active");
    require(
                transfer.words == 64u &&
                address == 64u * 4u &&
                bcr == 100u - 64u &&
                (control & 0x01000000u) != 0u,
            "GPU block DMA did not preserve resumable register state");
    require(anyps1::step_gpu_dma(
                ram.data(), transfer, address, bcr, control,
                64u, 1u, true, nodes,
                [&block_words](unsigned word) {
                    block_words.push_back(word);
                    return 0;
                }) == 0 &&
                !transfer.active &&
                transfer.words == 100u &&
                block_words.size() == 100u &&
                (control & 0x11000000u) == 0u,
            "GPU block DMA did not finish at an exact slice boundary");

    address = 0u;
    bcr = 2u;
    control = (1u << 24u) | 1u;
    require(anyps1::begin_gpu_dma(
                transfer, address, bcr, control) == 0 &&
            anyps1::step_gpu_dma(
                ram.data(), transfer, address, bcr, control,
                2u, 0u, true, nodes,
                [](unsigned) { return 0; }) == 0 &&
                !transfer.active &&
                transfer.words == 2u,
            "block GPU DMA incorrectly consumed the linked-list budget");

    std::array<std::uint16_t, 1024u * 512u> vram{};
    anyps1::Ps1GpuRenderer renderer;
    renderer.write_gp1(0x04000002u);
    require(gpu_words(
                renderer, vram.data(), {0x20FF0000u}) == 0 &&
                renderer.packet_words == 1u &&
                (renderer.status() & 0x02000000u) != 0u,
            "DREQ deasserted between resumable DMA GP0 packet words");

    anyps1::DmaRuntime dma;
    std::uint32_t interrupt_status = 0u;
    dma.write_interrupt_control(
        (1u << 23u) | (1u << 18u), interrupt_status);
    dma.complete(2u, interrupt_status);
    require(dma.dma_channel_completed[2u] &&
                dma.read_interrupt_control() & 0x84000000u &&
                interrupt_status & 8u &&
                dma.dma_channel_words[2u] == 0u,
            "DICR GPU completion did not preserve IRQ and count state");
    anyps1::GpuDmaTransfer active_reset;
    control = (1u << 24u) | (2u << 9u) | 1u;
    address = 0u;
    require(anyps1::begin_gpu_dma(
                active_reset, address, bcr, control) == 0 &&
                active_reset.active,
            "GPU DMA reset test did not start");
    dma.gpu_dma_transfer = active_reset;
    dma.dma_channel_chcr[2u] = control;
    dma.cancel(2u);
    require(!dma.gpu_dma_transfer.active &&
                (dma.dma_channel_chcr[2u] & 0x11000000u) == 0u,
            "GPU reset did not cancel active DMA state");
}

}

int main()
{
    try {
        test_status_and_timing();
        test_scanout_scaling();
        test_texture_sampling();
        test_rectangle_size_masking();
        test_axis_aligned_textured_quad();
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
