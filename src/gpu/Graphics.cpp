#include "gpu/Graphics.h"
#include "diagnostics/StructuredLog.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

namespace anyps1 {

namespace {

constexpr std::uint32_t SPIRV_MAGIC = 0x07230203u;

#include "gpu/GeneratedPrimitiveShaders.inc"

bool select_composite_alpha(
    VkCompositeAlphaFlagsKHR supported,
    VkCompositeAlphaFlagBitsKHR& selected)
{
    const VkCompositeAlphaFlagBitsKHR candidates[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
    };
    for (const VkCompositeAlphaFlagBitsKHR candidate : candidates) {
        if ((supported & candidate) != 0u) {
            selected = candidate;
            return true;
        }
    }
    return false;
}

void require_payload(const std::vector<std::uint32_t>& words,
                     std::size_t index,
                     std::size_t count,
                     const char* command)
{
    if (index + count > words.size()) {
        throw std::runtime_error(std::string("truncated PS1 GPU command: ") + command);
    }
}

GraphicsVertex make_vertex(std::uint32_t position, std::uint32_t color)
{
    GraphicsVertex vertex;
    vertex.x = static_cast<std::int16_t>(position & 0xFFFFu);
    vertex.y = static_cast<std::int16_t>((position >> 16) & 0xFFFFu);
    vertex.color = color & 0x00FFFFFFu;
    return vertex;
}

bool rect_is_valid(const GraphicsRect& rect)
{
    return rect.width <= 1024u && rect.height <= 512u;
}

std::uint16_t transfer_width(std::uint32_t word)
{
    const std::uint16_t width =
        static_cast<std::uint16_t>(word & 0x3FFu);
    return width == 0u ? 1024u : width;
}

std::uint16_t transfer_height(std::uint32_t word)
{
    const std::uint16_t height =
        static_cast<std::uint16_t>((word >> 16) & 0x1FFu);
    return height == 0u ? 512u : height;
}

}

bool decode_ps1_clut4(
    std::uint16_t texel,
    std::uint16_t clut_word,
    std::uint32_t& rgba)
{
    if (texel >= 16u) {
        rgba = 0u;
        return false;
    }
    const std::uint16_t palette_texel =
        static_cast<std::uint16_t>((clut_word >> (texel * 1u)) & 0xFFFFu);
    rgba = ps1_texel_to_rgba(palette_texel, GraphicsTexturePageMode::Direct15,
                             clut_word);
    return rgba != 0u;
}

std::uint32_t ps1_texel_to_rgba(
    std::uint16_t texel,
    GraphicsTexturePageMode mode,
    std::uint16_t clut_word)
{
    (void)mode;
    (void)clut_word;
    if (texel == 0u) return 0u;
    const std::uint32_t red = (texel & 31u) * 255u / 31u;
    const std::uint32_t green = ((texel >> 5) & 31u) * 255u / 31u;
    const std::uint32_t blue = ((texel >> 10) & 31u) * 255u / 31u;
    const std::uint32_t alpha = ((texel >> 15) & 1u) != 0u ? 255u : 128u;
    return (alpha << 24) | (blue << 16) | (green << 8) | red;
}

bool copy_vram_to_host(
    const std::vector<std::uint32_t>& vram,
    GraphicsRect source,
    std::uint32_t vram_width,
    std::vector<std::uint32_t>& host_pixels,
    std::string& error)
{
    if (!rect_is_valid(source) || vram_width == 0u || vram_width > 1024u) {
        error = "invalid PS1 VRAM-to-host transfer";
        return false;
    }
    host_pixels.clear();
    host_pixels.reserve(static_cast<std::size_t>(source.width) * source.height);
    for (std::uint32_t y = 0; y < source.height; ++y) {
        for (std::uint32_t x = 0; x < source.width; ++x) {
            const std::uint32_t vram_x = source.x + x;
            const std::uint32_t vram_y = source.y + y;
            const std::uint32_t offset =
                vram_y * vram_width + vram_x;
            if (offset >= vram.size()) {
                error = "PS1 VRAM-to-host transfer exceeds VRAM";
                host_pixels.clear();
                return false;
            }
            host_pixels.push_back(ps1_texel_to_rgba(
                static_cast<std::uint16_t>(vram[offset] & 0xFFFFu),
                GraphicsTexturePageMode::Direct15, 0u));
        }
    }
    error.clear();
    return true;
}

bool copy_host_to_vram(
    const std::vector<std::uint32_t>& host_pixels,
    GraphicsRect destination,
    std::uint32_t vram_width,
    std::vector<std::uint32_t>& vram,
    std::string& error)
{
    if (!rect_is_valid(destination) || vram_width == 0u || vram_width > 1024u) {
        error = "invalid host-to-PS1-VRAM transfer";
        return false;
    }
    const std::uint32_t pixel_count =
        destination.width * destination.height;
    if (host_pixels.size() < pixel_count) {
        error = "host-to-VRAM transfer payload is shorter than the rectangle";
        return false;
    }
    for (std::uint32_t y = 0; y < destination.height; ++y) {
        for (std::uint32_t x = 0; x < destination.width; ++x) {
            const std::uint32_t vram_x = destination.x + x;
            const std::uint32_t vram_y = destination.y + y;
            const std::uint32_t offset = vram_y * vram_width + vram_x;
            if (offset >= vram.size()) {
                error = "host-to-VRAM transfer exceeds VRAM";
                return false;
            }
            const std::uint32_t rgba =
                host_pixels[y * destination.width + x];
            const std::uint32_t red = ((rgba & 0xFFu) * 31u + 127u) / 255u;
            const std::uint32_t green = (((rgba >> 8) & 0xFFu) * 31u + 127u) / 255u;
            const std::uint32_t blue = (((rgba >> 16) & 0xFFu) * 31u + 127u) / 255u;
            vram[offset] = (red) | (green << 5) | (blue << 10);
        }
    }
    error.clear();
    return true;
}

GraphicsIr lower_gp0_gp1(
    const std::vector<std::uint32_t>& gp0_words,
    const std::vector<std::uint32_t>& gp1_words)
{
    GraphicsIr result;

    for (std::uint32_t word : gp1_words) {
        const std::uint32_t command = (word >> 24) & 0xFFu;
        const std::uint32_t parameter = word & 0x00FFFFFFu;
        GraphicsCommand lowered;

        switch (command) {
        case 0x00:
            lowered.type = GraphicsCommandType::ResetGpu;
            lowered.first = 0u;
            lowered.state = result.state;
            lowered.state.display_enabled = false;
            result.state = lowered.state;
            break;
        case 0x01:
            lowered.type = GraphicsCommandType::ResetCommandBuffer;
            lowered.first = 1u;
            lowered.state = result.state;
            break;
        case 0x02:
            lowered.type = GraphicsCommandType::AcknowledgeInterrupt;
            lowered.first = parameter;
            lowered.state = result.state;
            break;
        case 0x03:
            lowered.type = GraphicsCommandType::SetDisplayEnable;
            lowered.first = parameter == 0u ? 1u : 0u;
            lowered.state = result.state;
            lowered.state.display_enabled = parameter == 0u;
            result.state = lowered.state;
            break;
        case 0x04:
            lowered.type = GraphicsCommandType::SetDmaDirection;
            lowered.first = parameter & 3u;
            lowered.state = result.state;
            lowered.state.dma_direction = parameter & 3u;
            result.state = lowered.state;
            break;
        case 0x05:
            lowered.type = GraphicsCommandType::SetDisplayArea;
            lowered.first = parameter & 0x3FFu;
            lowered.second = (parameter >> 10) & 0x1FFu;
            lowered.rect.x = static_cast<std::uint16_t>(lowered.first);
            lowered.rect.y = static_cast<std::uint16_t>(lowered.second);
            lowered.rect.width = 320u;
            lowered.rect.height = 240u;
            lowered.state = result.state;
            lowered.state.display_area = lowered.rect;
            result.state = lowered.state;
            break;
        case 0x06:
            lowered.type = GraphicsCommandType::SetDisplayMode;
            lowered.first = parameter & 0xFFFu;
            lowered.second = (parameter >> 12) & 0xFFFu;
            lowered.state = result.state;
            break;
        case 0x07:
            lowered.type = GraphicsCommandType::SetDisplayMode;
            lowered.first = parameter;
            lowered.state = result.state;
            break;
        case 0x08:
            lowered.type = GraphicsCommandType::SetDisplayMode;
            lowered.first = parameter;
            lowered.second = word & 0x00FFFFFFu;
            lowered.state = result.state;
            lowered.state.display_mode = parameter;
            if ((parameter & 0x40u) != 0u) {
                result.display_width = 368u;
            } else {
                static constexpr std::uint32_t widths[] = {
                    256u, 320u, 512u, 640u
                };
                result.display_width =
                    widths[parameter & 3u];
            }
            result.display_height =
                (parameter & 0x04u) != 0u ? 480u : 240u;
            lowered.state = result.state;
            result.state = lowered.state;
            break;
        default:
            char buffer[9];
            std::snprintf(buffer, sizeof(buffer), "%08X", word);
            throw std::runtime_error(
                "unsupported PS1 GP1 GPU command 0x" + std::string(buffer));
        }
        result.commands.push_back(lowered);
    }

    for (std::size_t index = 0; index < gp0_words.size();) {
        const std::uint32_t word = gp0_words[index++];
        const std::uint32_t command = (word >> 24) & 0xFFu;
        GraphicsCommand lowered;
        if (command >= 0x20u && command <= 0x3fu) {
            const bool quad = ((command >> 3) & 1u) != 0u;
            const bool textured = ((command >> 2) & 1u) != 0u;
            const bool shaded = ((command >> 4) & 1u) != 0u;
            const std::size_t vertex_count = quad ? 4u : 3u;
            const std::size_t payload =
                vertex_count * (textured ? 2u : 1u) +
                (shaded ? vertex_count - 1u : 0u);
            require_payload(gp0_words, index, payload, "GP0 polygon");
            lowered.type = GraphicsCommandType::Draw;
            lowered.primitive = textured
                ? GraphicsPrimitive::TexturedPolygon
                : GraphicsPrimitive::Polygon;
            lowered.textured = textured;
            lowered.semi_transparent = ((word >> 25) & 1u) != 0u;
            lowered.raw_texture = (word & 1u) != 0u;
            lowered.blend_mode =
                static_cast<GraphicsBlendMode>((word >> 21) & 3u);
            lowered.dithering = result.state.dithering;
            lowered.color_mode =
                ((word >> 24) & 1u) != 0u
                    ? GraphicsColorMode::Rgb16
                    : GraphicsColorMode::Rgb24;
            for (std::size_t vertex_index = 0;
                 vertex_index < vertex_count;
                 ++vertex_index) {
                const std::uint32_t color =
                    shaded && vertex_index != 0u
                        ? gp0_words[index++]
                        : word;
                const std::uint32_t position = gp0_words[index++];
                GraphicsVertex vertex = make_vertex(position, color);
                if (textured) {
                    const std::uint32_t uv = gp0_words[index++];
                    vertex.u = uv & 0xffu;
                    vertex.v = (uv >> 8) & 0xffu;
                    if (vertex_index == 0u) {
                        lowered.clut =
                            static_cast<std::uint16_t>(uv >> 16);
                    }
                    if (vertex_index == 1u) {
                        const std::uint32_t mode =
                            (uv >> 23) & 3u;
                        lowered.texture_mode =
                            mode == 0u
                                ? GraphicsTexturePageMode::Clut4
                                : mode == 1u
                                    ? GraphicsTexturePageMode::Clut8
                                    : GraphicsTexturePageMode::Direct15;
                        result.state.texture_page_x =
                            static_cast<std::uint16_t>(
                                (uv >> 16) & 15u) * 64u;
                        result.state.texture_page_y =
                            static_cast<std::uint16_t>(
                                ((uv >> 20) & 1u) * 256u);
                        result.state.blend_mode =
                            static_cast<GraphicsBlendMode>(
                                (uv >> 21) & 3u);
                    }
                }
                lowered.vertices.push_back(vertex);
            }
            if (textured) {
                result.state.texture_mode = lowered.texture_mode;
            }
            lowered.state = result.state;
            result.commands.push_back(lowered);
            continue;
        }
        if (command >= 0x60u && command <= 0x7fu) {
            const bool textured = ((command >> 2) & 1u) != 0u;
            const bool fixed = (command & 0x18u) != 0u;
            const std::size_t payload = 1u + (textured ? 1u : 0u) +
                                        (fixed ? 0u : 1u);
            require_payload(gp0_words, index, payload, "GP0 rectangle");
            lowered.type = GraphicsCommandType::Draw;
            lowered.primitive = fixed
                ? GraphicsPrimitive::Sprite
                : GraphicsPrimitive::Rectangle;
            lowered.textured = textured;
            lowered.semi_transparent = ((word >> 25) & 1u) != 0u;
            lowered.raw_texture = (word & 1u) != 0u;
            GraphicsVertex vertex = make_vertex(gp0_words[index++], word);
            if (textured) {
                const std::uint32_t uv = gp0_words[index++];
                vertex.u = uv & 0xffu;
                vertex.v = (uv >> 8) & 0xffu;
                lowered.clut = static_cast<std::uint16_t>(uv >> 16);
            }
            lowered.vertices.push_back(vertex);
            if (fixed) {
                const std::uint32_t size =
                    (command >> 3) & 3u;
                lowered.rect.width =
                    static_cast<std::uint16_t>(
                        size == 1u ? 1u : size == 2u ? 8u : 16u);
                lowered.rect.height = lowered.rect.width;
            } else {
                const std::uint32_t size = gp0_words[index++];
                lowered.rect.width =
                    static_cast<std::uint16_t>(size & 0xffffu);
                lowered.rect.height =
                    static_cast<std::uint16_t>(size >> 16);
            }
            lowered.state = result.state;
            result.commands.push_back(lowered);
            continue;
        }

        switch (command) {
        case 0xE1: {
            lowered.type = GraphicsCommandType::SetTextureWindow;
            lowered.first = word & 0xFFFFFFu;
            const std::uint32_t mode = (word >> 7) & 3u;
            lowered.texture_mode =
                mode == 0u ? GraphicsTexturePageMode::Clut4 :
                mode == 1u ? GraphicsTexturePageMode::Clut8 :
                mode == 2u ? GraphicsTexturePageMode::Direct15 :
                             GraphicsTexturePageMode::Raw;
            lowered.semi_transparent = true;
            lowered.blend_mode =
                static_cast<GraphicsBlendMode>((word >> 5) & 3u);
            lowered.state = result.state;
            lowered.state.texture_page_x =
                static_cast<std::uint16_t>((word & 15u) * 64u);
            lowered.state.texture_page_y =
                static_cast<std::uint16_t>(((word >> 4) & 1u) * 256u);
            lowered.state.texture_mode = lowered.texture_mode;
            lowered.state.blend_mode = lowered.blend_mode;
            lowered.state.dithering = ((word >> 9) & 1u) != 0u;
            lowered.state.draw_to_display_area = ((word >> 10) & 1u) != 0u;
            lowered.state.texture_rectangle_disable =
                ((word >> 11) & 1u) != 0u;
            lowered.state.texture_x_flip = ((word >> 12) & 1u) != 0u;
            lowered.state.texture_y_flip = ((word >> 13) & 1u) != 0u;
            result.state = lowered.state;
            break;
        }
        case 0xE2: {
            lowered.type = GraphicsCommandType::SetTextureWindow;
            lowered.first = word & 0xFFFFFFu;
            lowered.state = result.state;
            lowered.rect.x =
                static_cast<std::uint16_t>((word & 31u) * 8u);
            lowered.rect.y =
                static_cast<std::uint16_t>(((word >> 5) & 31u) * 8u);
            lowered.rect.width =
                static_cast<std::uint16_t>(((word >> 10) & 31u) * 8u);
            lowered.rect.height =
                static_cast<std::uint16_t>(((word >> 15) & 31u) * 8u);
            lowered.state.texture_window = lowered.rect;
            result.state = lowered.state;
            break;
        }
        case 0xE3:
        case 0xE4: {
            lowered.type = GraphicsCommandType::SetDrawArea;
            lowered.first = word & 0xFFFFFFu;
            const std::uint16_t x = static_cast<std::uint16_t>(word & 0x3FFu);
            const std::uint16_t y = static_cast<std::uint16_t>((word >> 10) & 0x3FFu);
            lowered.state = result.state;
            if (command == 0xE3) {
                lowered.rect = result.state.draw_area;
                lowered.rect.x = x;
                lowered.rect.y = y;
            } else {
                lowered.rect = result.state.draw_area;
                lowered.rect.width =
                    static_cast<std::uint16_t>(x >= lowered.rect.x
                        ? x - lowered.rect.x + 1u : 0u);
                lowered.rect.height =
                    static_cast<std::uint16_t>(y >= lowered.rect.y
                        ? y - lowered.rect.y + 1u : 0u);
            }
            lowered.state.draw_area = lowered.rect;
            result.state = lowered.state;
            break;
        }
        case 0xE5: {
            lowered.type = GraphicsCommandType::SetDrawOffset;
            lowered.first = word & 0xFFFFFFu;
            const std::int32_t raw_x = static_cast<std::int32_t>(word & 0x7FFu);
            const std::int32_t raw_y =
                static_cast<std::int32_t>((word >> 11) & 0x7FFu);
            const std::int16_t offset_x = static_cast<std::int16_t>(
                (raw_x & 0x400u) != 0u ? raw_x - 0x800 : raw_x);
            const std::int16_t offset_y = static_cast<std::int16_t>(
                (raw_y & 0x400u) != 0u ? raw_y - 0x800 : raw_y);
            lowered.rect = {0u, 0u,
                            static_cast<std::uint16_t>(offset_x),
                            static_cast<std::uint16_t>(offset_y)};
            lowered.state = result.state;
            lowered.state.draw_offset_x = offset_x;
            lowered.state.draw_offset_y = offset_y;
            result.state = lowered.state;
            break;
        }
        case 0xE6:
            lowered.type = GraphicsCommandType::SetTextureWindow;
            lowered.first = word & 0xFFFFFFu;
            lowered.state = result.state;
            lowered.state.set_mask_on_draw = (word & 1u) != 0u;
            lowered.state.check_mask_on_draw = (word & 2u) != 0u;
            result.state = lowered.state;
            break;
        case 0x40:
        case 0x41:
        case 0x42:
        case 0x43:
        case 0x48:
        case 0x49:
        case 0x4A:
        case 0x4B:
        case 0x50:
        case 0x51:
        case 0x52:
        case 0x53:
        case 0x58:
        case 0x59:
        case 0x5A:
        case 0x5B: {
            const bool shaded = (command & 0x10u) != 0u;
            const bool polyline = (command & 0x08u) != 0u;
            require_payload(gp0_words, index, 2u + (shaded ? 1u : 0u),
                            "GP0 line");
            lowered.type = GraphicsCommandType::Draw;
            lowered.primitive = GraphicsPrimitive::Line;
            lowered.semi_transparent = ((word >> 25) & 1u) != 0u;
            lowered.dithering = result.state.dithering;
            lowered.state = result.state;
            lowered.vertices.push_back(
                make_vertex(gp0_words[index++], word));
            if (shaded) {
                const std::uint32_t second_color = gp0_words[index++];
                lowered.vertices.push_back(
                    make_vertex(gp0_words[index++], second_color));
            } else {
                lowered.vertices.push_back(
                    make_vertex(gp0_words[index++], word));
            }
            if (polyline) {
                while (index < gp0_words.size() &&
                       gp0_words[index] != 0x55555555u) {
                    const std::uint32_t color =
                        shaded ? gp0_words[index++] : word;
                    require_payload(gp0_words, index, 1u,
                                    "GP0 polyline");
                    lowered.vertices.push_back(
                        make_vertex(gp0_words[index++], color));
                }
                if (index >= gp0_words.size() ||
                    gp0_words[index] != 0x55555555u) {
                    throw std::runtime_error(
                        "truncated PS1 GPU command: GP0 polyline");
                }
                ++index;
            }
            break;
        }
        case 0xA0: {
            require_payload(gp0_words, index, 2, "GP0 CPU-to-VRAM transfer");
            lowered.type = GraphicsCommandType::VRAMTransfer;
            lowered.transfer_direction = GraphicsVramTransferDirection::HostToVram;
            lowered.first = gp0_words[index++];
            lowered.second = gp0_words[index++];
            const std::uint32_t width = transfer_width(lowered.second);
            const std::uint32_t height = transfer_height(lowered.second);
            const std::uint32_t pixel_words =
                width == 0u || height == 0u
                    ? 0u
                    : ((width * height + 1u) / 2u);
            if (pixel_words != 0u) {
                require_payload(gp0_words, index, pixel_words,
                                "GP0 CPU-to-VRAM payload");
                index += pixel_words;
            }
            lowered.third = pixel_words;
            lowered.rect.x = static_cast<std::uint16_t>(lowered.first & 0xFFFFu);
            lowered.rect.y = static_cast<std::uint16_t>((lowered.first >> 16) & 0xFFFFu);
            lowered.rect.width = static_cast<std::uint16_t>(width);
            lowered.rect.height = static_cast<std::uint16_t>(height);
            break;
        }
        case 0xC0: {
            require_payload(gp0_words, index, 2, "GP0 VRAM-to-CPU transfer");
            lowered.type = GraphicsCommandType::VRAMTransfer;
            lowered.primitive = GraphicsPrimitive::Framebuffer;
            lowered.read_framebuffer = true;
            lowered.transfer_direction = GraphicsVramTransferDirection::VramToHost;
            lowered.first = gp0_words[index++];
            lowered.second = gp0_words[index++];
            const std::uint32_t width = transfer_width(lowered.second);
            const std::uint32_t height = transfer_height(lowered.second);
            lowered.third = (width * height + 1u) / 2u;
            lowered.rect.x = static_cast<std::uint16_t>(lowered.first & 0xFFFFu);
            lowered.rect.y = static_cast<std::uint16_t>((lowered.first >> 16) & 0xFFFFu);
            lowered.rect.width = static_cast<std::uint16_t>(width);
            lowered.rect.height = static_cast<std::uint16_t>(height);
            break;
        }
        case 0x80: {
            require_payload(gp0_words, index, 3, "GP0 VRAM-to-VRAM copy");
            lowered.type = GraphicsCommandType::VRAMTransfer;
            lowered.transfer_direction = GraphicsVramTransferDirection::VramToVram;
            lowered.first = gp0_words[index++];
            lowered.second = gp0_words[index++];
            const std::uint32_t size = gp0_words[index++];
            lowered.rect.width = transfer_width(size);
            lowered.rect.height = transfer_height(size);
            lowered.third = (lowered.rect.width * lowered.rect.height + 1u) / 2u;
            break;
        }
        default: {
            char buffer[9];
            std::snprintf(buffer, sizeof(buffer), "%08X", word);
            throw std::runtime_error(
                "unsupported PS1 GP0 GPU command 0x" + std::string(buffer));
        }
        }
        result.commands.push_back(lowered);
    }

    return result;
}

VulkanResourcePlan lower_graphics_ir_to_vulkan(
    const GraphicsIr& graphics,
    VulkanBackendPlatform platform)
{
    VulkanResourcePlan plan;
    plan.framebuffer_width = graphics.display_width;
    plan.framebuffer_height = graphics.display_height;
    plan.dithering = graphics.state.dithering;
    plan.display_mode = graphics.state.display_mode;
    plan.draw_area = graphics.state.draw_area;
    plan.texture_window = graphics.state.texture_window;

    for (const GraphicsCommand& command : graphics.commands) {
        if (command.type == GraphicsCommandType::Draw) {
            plan.pipeline_primitives.push_back(
                static_cast<std::uint32_t>(command.primitive));
        } else if (command.type == GraphicsCommandType::VRAMTransfer) {
            plan.transfer_word_offsets.push_back(command.first);
            plan.transfer_word_offsets.push_back(command.second);
            plan.transfer_directions.push_back(
                static_cast<std::uint32_t>(command.transfer_direction));
        }
    }

    if (platform != VulkanBackendPlatform::Linux &&
        platform != VulkanBackendPlatform::Windows) {
        throw std::runtime_error("unsupported Vulkan backend platform");
    }
    return plan;
}

VulkanPresentationResourcePlan lower_vulkan_presentation_resources(
    std::uint32_t framebuffer_count)
{
    if (framebuffer_count == 0u) {
        throw std::runtime_error(
            "Vulkan presentation requires at least one framebuffer");
    }
    VulkanPresentationResourcePlan result;
    result.framebuffer_count = framebuffer_count;
    return result;
}

VulkanPrimitiveBatch build_vulkan_primitive_batch(
    const GraphicsCommand& command)
{
    VulkanPrimitiveBatch batch;
    if (command.type != GraphicsCommandType::Draw) {
        return batch;
    }
    const auto coordinate = [](std::int16_t value) {
        unsigned raw = static_cast<std::uint16_t>(value) & 0x7ffu;
        return raw & 0x400u
            ? static_cast<int>(raw) - 0x800
            : static_cast<int>(raw);
    };
    const float offset_x =
        static_cast<float>(command.state.draw_offset_x);
    const float offset_y =
        static_cast<float>(command.state.draw_offset_y);
    const auto make_vertex = [&](std::size_t index, float x_offset = 0.0f,
                                 float y_offset = 0.0f) {
        const GraphicsVertex& vertex = command.vertices[index];
        const std::uint32_t color = vertex.color;
        return VulkanPrimitiveVertex{
            static_cast<float>(coordinate(vertex.x)) + offset_x + x_offset,
            static_cast<float>(coordinate(vertex.y)) + offset_y + y_offset,
            static_cast<float>(color & 255u) / 255.0f,
            static_cast<float>((color >> 8u) & 255u) / 255.0f,
            static_cast<float>((color >> 16u) & 255u) / 255.0f,
            0.0f,
            static_cast<float>(vertex.u) + x_offset,
            static_cast<float>(vertex.v) + y_offset
        };
    };
    if (command.primitive == GraphicsPrimitive::Line) {
        batch.line = true;
        for (std::size_t index = 0; index < command.vertices.size(); ++index) {
            batch.vertices.push_back(make_vertex(index));
        }
        return batch;
    }
    if (command.primitive == GraphicsPrimitive::Rectangle ||
        command.primitive == GraphicsPrimitive::Sprite) {
        if (command.vertices.empty()) return batch;
        const float left =
            static_cast<float>(coordinate(command.vertices.front().x)) +
            offset_x;
        const float top =
            static_cast<float>(coordinate(command.vertices.front().y)) +
            offset_y;
        const float right = left + command.rect.width;
        const float bottom = top + command.rect.height;
        (void)left;
        (void)top;
        (void)right;
        (void)bottom;
        batch.vertices.push_back(make_vertex(0u, 0.0f, 0.0f));
        batch.vertices.push_back(make_vertex(0u, command.rect.width, 0.0f));
        batch.vertices.push_back(make_vertex(0u, 0.0f, command.rect.height));
        batch.vertices.push_back(make_vertex(0u, command.rect.width, 0.0f));
        batch.vertices.push_back(
            make_vertex(0u, command.rect.width, command.rect.height));
        batch.vertices.push_back(make_vertex(0u, 0.0f, command.rect.height));
        return batch;
    }
    if (command.vertices.size() < 3u) return batch;
    if (command.vertices.size() == 4u) {
        batch.vertices.push_back(make_vertex(0u));
        batch.vertices.push_back(make_vertex(1u));
        batch.vertices.push_back(make_vertex(2u));
        batch.vertices.push_back(make_vertex(1u));
        batch.vertices.push_back(make_vertex(2u));
        batch.vertices.push_back(make_vertex(3u));
    } else {
        batch.vertices.push_back(make_vertex(0u));
        batch.vertices.push_back(make_vertex(1u));
        batch.vertices.push_back(make_vertex(2u));
    }
    return batch;
}

bool can_vulkan_render_primitive(const GraphicsCommand& command)
{
    if (command.type != GraphicsCommandType::Draw ||
        command.vertices.empty() ||
        command.state.draw_area.width == 0u ||
        command.state.draw_area.height == 0u) {
        return false;
    }
    return build_vulkan_primitive_batch(command).vertices.size() != 0u;
}

bool validate_spirv_words(const std::vector<std::uint32_t>& words)
{
    if (words.size() < 5) return false;
    return words[0] == SPIRV_MAGIC &&
           words[1] >= 0x00010000u &&
           words[2] >= 1u &&
           words[3] != 0 &&
           words[4] == 0;
}

SpirvShader emit_spirv_shader(
    GraphicsPrimitive primitive,
    bool textured,
    bool blending)
{
    (void)textured;
    (void)blending;
    SpirvShader shader;
    shader.primitive = primitive;

    // Direct-emitted minimal Vulkan fragment shader from glslangValidator.
    // The module performs no title-specific rendering and is independently
    // validatible by SPIR-V tools.
    shader.words = {
        0x07230203u, 0x00010000u, 0x0008000bu, 0x0000000cu, 0x00000000u,
        0x00020011u, 0x00000001u, 0x0006000bu, 0x00000001u, 0x4c534c47u,
        0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu, 0x00000000u,
        0x00000001u, 0x0006000fu, 0x00000004u, 0x00000004u, 0x6e69616du,
        0x00000000u, 0x00000009u, 0x00030010u, 0x00000004u, 0x00000007u,
        0x00030003u, 0x00000002u, 0x000001c2u, 0x00040005u, 0x00000004u,
        0x6e69616du, 0x00000000u, 0x00050005u, 0x00000009u, 0x4375746fu,
        0x726f6c6fu, 0x00000000u, 0x00040047u, 0x00000009u, 0x0000001eu,
        0x00000000u, 0x00020013u, 0x00000002u, 0x00030021u, 0x00000003u,
        0x00000002u, 0x00030016u, 0x00000006u, 0x00000020u, 0x00040017u,
        0x00000007u, 0x00000006u, 0x00000004u, 0x00040020u, 0x00000008u,
        0x00000003u, 0x00000007u, 0x0004003bu, 0x00000008u, 0x00000009u,
        0x00000003u, 0x0004002bu, 0x00000006u, 0x0000000au, 0x3f800000u,
        0x0007002cu, 0x00000007u, 0x0000000bu, 0x0000000au, 0x0000000au,
        0x0000000au, 0x0000000au, 0x00050036u, 0x00000002u, 0x00000004u,
        0x00000000u, 0x00000003u, 0x000200f8u, 0x00000005u, 0x0003003eu,
        0x00000009u, 0x0000000bu, 0x000100fdu, 0x00010038u
    };
    const std::uint32_t primitive_alpha =
        primitive == GraphicsPrimitive::Polygon ? 0x3f800000u :
        primitive == GraphicsPrimitive::TexturedPolygon ? 0x3f000000u :
        primitive == GraphicsPrimitive::Sprite ? 0x3e800000u :
        primitive == GraphicsPrimitive::Rectangle ? 0x3dcccccdu :
        primitive == GraphicsPrimitive::Line ? 0x3ecccccdu :
        0x3e4ccccdu;
    for (std::size_t index = 0; index < shader.words.size(); ++index) {
        if (shader.words[index] == 0x3f800000u) {
            shader.words[index] = primitive_alpha;
            break;
        }
    }
    if (!validate_spirv_words(shader.words)) {
        throw std::runtime_error("failed to construct SPIR-V shader");
    }
    return shader;
}

std::string graphics_primitive_name(GraphicsPrimitive primitive)
{
    switch (primitive) {
    case GraphicsPrimitive::Polygon: return "polygon";
    case GraphicsPrimitive::TexturedPolygon: return "textured-polygon";
    case GraphicsPrimitive::Sprite: return "sprite";
    case GraphicsPrimitive::Rectangle: return "rectangle";
    case GraphicsPrimitive::Line: return "line";
    case GraphicsPrimitive::Framebuffer: return "framebuffer";
    }
    return "unknown";
}

const std::vector<std::uint32_t>& fullscreen_vertex_spirv()
{
    static const std::vector<std::uint32_t> words = {
        0x07230203u, 0x00010000u, 0x0008000bu, 0x00000014u, 0x00000000u,
        0x00020011u, 0x00000001u,
        0x0003000eu, 0x00000000u, 0x00000001u,
        0x0007000fu, 0x00000000u, 0x0000000bu, 0x6e69616du, 0x00000000u,
        0x00000009u, 0x0000000au,
        0x00040047u, 0x00000009u, 0x0000001eu, 0x00000000u,
        0x00040047u, 0x0000000au, 0x0000000bu, 0x00000000u,
        0x00020013u, 0x00000002u,
        0x00030021u, 0x00000003u, 0x00000002u,
        0x00030016u, 0x00000004u, 0x00000020u,
        0x00040017u, 0x00000005u, 0x00000004u, 0x00000002u,
        0x00040017u, 0x00000006u, 0x00000004u, 0x00000004u,
        0x00040020u, 0x00000007u, 0x00000001u, 0x00000005u,
        0x00040020u, 0x00000008u, 0x00000003u, 0x00000006u,
        0x0004003bu, 0x00000007u, 0x00000009u, 0x00000001u,
        0x0004003bu, 0x00000008u, 0x0000000au, 0x00000003u,
        0x0004002bu, 0x00000004u, 0x0000000eu, 0x00000000u,
        0x0004002bu, 0x00000004u, 0x0000000fu, 0x3f800000u,
        0x00050036u, 0x00000002u, 0x0000000bu, 0x00000000u,
        0x00000003u,
        0x000200f8u, 0x0000000cu,
        0x0004003du, 0x00000005u, 0x00000010u, 0x00000009u,
        0x00050051u, 0x00000004u, 0x00000011u, 0x00000010u, 0x00000000u,
        0x00050051u, 0x00000004u, 0x00000012u, 0x00000010u, 0x00000001u,
        0x00070050u, 0x00000006u, 0x00000013u, 0x00000011u, 0x00000012u,
        0x0000000eu, 0x0000000fu,
        0x0003003eu, 0x0000000au, 0x00000013u,
        0x000100fdu,
        0x00010038u
    };
    return words;
}

const std::vector<std::uint32_t>& scanout_fragment_spirv()
{
    static const std::vector<std::uint32_t> words = {
        0x07230203u, 0x00010000u, 0x0008000bu, 0x00000042u, 0x00000000u,
        0x00020011u, 0x00000001u, 0x0006000bu, 0x00000001u, 0x4c534c47u,
        0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu, 0x00000000u,
        0x00000001u, 0x0007000fu, 0x00000004u, 0x00000004u, 0x6e69616du,
        0x00000000u, 0x0000000cu, 0x0000003fu, 0x00030010u, 0x00000004u,
        0x00000007u, 0x00030003u, 0x00000002u, 0x000001c2u, 0x00040005u,
        0x00000004u, 0x6e69616du, 0x00000000u, 0x00030005u, 0x00000009u,
        0x00007675u, 0x00060005u, 0x0000000cu, 0x465f6c67u, 0x43676172u,
        0x64726f6fu, 0x00000000u, 0x00040005u, 0x00000011u, 0x6e616353u,
        0x0074756fu, 0x00060006u, 0x00000011u, 0x00000000u, 0x72756f73u,
        0x735f6563u, 0x00657a69u, 0x00060006u, 0x00000011u, 0x00000001u,
        0x7074756fu, 0x735f7475u, 0x00657a69u, 0x00040005u, 0x00000013u,
        0x6e616373u, 0x0074756fu, 0x00060005u, 0x0000001bu, 0x72756f73u,
        0x705f6563u, 0x6c657869u, 0x00000000u, 0x00040005u, 0x0000002au,
        0x006b636170u, 0x006465u, 0x00050005u, 0x0000002cu, 0x65786950u,
        0x6675426cu, 0x00726765u, 0x00050006u, 0x0000002cu, 0x00000000u,
        0x65786970u, 0x00736cu, 0x00060005u, 0x0000002eu, 0x72756f73u,
        0x705f6563u, 0x6c657869u, 0x00000073u, 0x00050005u, 0x0000003fu,
        0x5f74756fu, 0x6f6c6f63u, 0x00000072u, 0x00040047u, 0x0000000cu,
        0x0000000bu, 0x0000000fu, 0x00030047u, 0x00000011u, 0x00000002u,
        0x00050048u, 0x00000011u, 0x00000000u, 0x00000023u, 0x00000000u,
        0x00050048u, 0x00000011u, 0x00000001u, 0x00000023u, 0x00000008u,
        0x00040047u, 0x0000002bu, 0x00000006u, 0x00000004u, 0x00030047u,
        0x0000002cu, 0x00000003u, 0x00040048u, 0x0000002cu, 0x00000000u,
        0x00000018u, 0x00050048u, 0x0000002cu, 0x00000000u, 0x00000023u,
        0x00000000u, 0x00030047u, 0x0000002eu, 0x00000018u, 0x00040047u,
        0x0000002eu, 0x00000021u, 0x00000000u, 0x00040047u, 0x0000002eu,
        0x00000022u, 0x00000000u, 0x00040047u, 0x0000003fu, 0x0000001eu,
        0x00000000u, 0x00020013u, 0x00000002u, 0x00030021u, 0x00000003u,
        0x00000002u, 0x00030016u, 0x00000006u, 0x00000020u, 0x00040017u,
        0x00000007u, 0x00000006u, 0x00000002u, 0x00040020u, 0x00000008u,
        0x00000007u, 0x00000007u, 0x00040017u, 0x0000000au, 0x00000006u,
        0x00000004u, 0x00040020u, 0x0000000bu, 0x00000001u, 0x0000000au,
        0x0004003bu, 0x0000000bu, 0x0000000cu, 0x00000001u, 0x00040015u,
        0x0000000fu, 0x00000020u, 0x00000001u, 0x00040017u, 0x00000010u,
        0x0000000fu, 0x00000002u, 0x0004001eu, 0x00000011u, 0x00000010u,
        0x00000010u, 0x00040020u, 0x00000012u, 0x00000009u, 0x00000011u,
        0x0004003bu, 0x00000012u, 0x00000013u, 0x00000009u, 0x0004002bu,
        0x0000000fu, 0x00000014u, 0x00000001u, 0x00040020u, 0x00000015u,
        0x00000009u, 0x00000010u, 0x00040020u, 0x0000001au, 0x00000007u,
        0x00000010u, 0x0004002bu, 0x0000000fu, 0x0000001du, 0x00000000u,
        0x0005002cu, 0x00000010u, 0x00000025u, 0x00000014u, 0x00000014u,
        0x00040015u, 0x00000028u, 0x00000020u, 0x00000000u, 0x00040020u,
        0x00000029u, 0x00000007u, 0x00000028u, 0x0003001du, 0x0000002bu,
        0x00000028u, 0x0003001eu, 0x0000002cu, 0x0000002bu, 0x00040020u,
        0x0000002du, 0x00000002u, 0x0000002cu, 0x0004003bu, 0x0000002du,
        0x0000002eu, 0x00000002u, 0x0004002bu, 0x00000028u, 0x0000002fu,
        0x00000001u, 0x00040020u, 0x00000030u, 0x00000007u, 0x0000000fu,
        0x0004002bu, 0x00000028u, 0x00000033u, 0x00000000u, 0x00040020u,
        0x00000034u, 0x00000009u, 0x0000000fu, 0x00040020u, 0x0000003bu,
        0x00000002u, 0x00000028u, 0x00040020u, 0x0000003eu, 0x00000003u,
        0x0000000au, 0x0004003bu, 0x0000003eu, 0x0000003fu, 0x00000003u,
        0x00050036u, 0x00000002u, 0x00000004u, 0x00000000u, 0x00000003u,
        0x000200f8u, 0x00000005u, 0x0004003bu, 0x00000008u, 0x00000009u,
        0x00000007u, 0x0004003bu, 0x0000001au, 0x0000001bu, 0x00000007u,
        0x0004003bu, 0x00000029u, 0x0000002au, 0x00000007u, 0x0004003du,
        0x0000000au, 0x0000000du, 0x0000000cu, 0x0007004fu, 0x00000007u,
        0x0000000eu, 0x0000000du, 0x0000000du, 0x00000000u, 0x00000001u,
        0x00050041u, 0x00000015u, 0x00000016u, 0x00000013u, 0x00000014u,
        0x0004003du, 0x00000010u, 0x00000017u, 0x00000016u, 0x0004006fu,
        0x00000007u, 0x00000018u, 0x00000017u, 0x00050088u, 0x00000007u,
        0x00000019u, 0x0000000eu, 0x00000018u, 0x0003003eu, 0x00000009u,
        0x00000019u, 0x0004003du, 0x00000007u, 0x0000001cu, 0x00000009u,
        0x00050041u, 0x00000015u, 0x0000001eu, 0x00000013u, 0x0000001du,
        0x0004003du, 0x00000010u, 0x0000001fu, 0x0000001eu, 0x0004006fu,
        0x00000007u, 0x00000020u, 0x0000001fu, 0x00050085u, 0x00000007u,
        0x00000021u, 0x0000001cu, 0x00000020u, 0x0004006eu, 0x00000010u,
        0x00000022u, 0x00000021u, 0x00050041u, 0x00000015u, 0x00000023u,
        0x00000013u, 0x0000001du, 0x0004003du, 0x00000010u, 0x00000024u,
        0x00000023u, 0x00050082u, 0x00000010u, 0x00000026u, 0x00000024u,
        0x00000025u, 0x0007000cu, 0x00000010u, 0x00000027u, 0x00000001u,
        0x00000027u, 0x00000022u, 0x00000026u, 0x0003003eu, 0x0000001bu,
        0x00000027u, 0x00050041u, 0x00000030u, 0x00000031u, 0x0000001bu,
        0x0000002fu, 0x0004003du, 0x0000000fu, 0x00000032u, 0x00000031u,
        0x00060041u, 0x00000034u, 0x00000035u, 0x00000013u, 0x0000001du,
        0x00000033u, 0x0004003du, 0x0000000fu, 0x00000036u, 0x00000035u,
        0x00050084u, 0x0000000fu, 0x00000037u, 0x00000032u, 0x00000036u,
        0x00050041u, 0x00000030u, 0x00000038u, 0x0000001bu, 0x00000033u,
        0x0004003du, 0x0000000fu, 0x00000039u, 0x00000038u, 0x00050080u,
        0x0000000fu, 0x0000003au, 0x00000037u, 0x00000039u, 0x00060041u,
        0x0000003bu, 0x0000003cu, 0x0000002eu, 0x0000001du, 0x0000003au,
        0x0004003du, 0x00000028u, 0x0000003du, 0x0000003cu, 0x0003003eu,
        0x0000002au, 0x0000003du, 0x0004003du, 0x00000028u, 0x00000040u,
        0x0000002au, 0x0006000cu, 0x0000000au, 0x00000041u, 0x00000001u,
        0x00000040u, 0x00000040u, 0x0003003eu, 0x0000003fu, 0x00000041u,
        0x000100fdu, 0x00010038u
    };
    return words;
}

const std::vector<std::uint32_t>& primitive_vertex_spirv()
{
    static const std::vector<std::uint32_t> words(
        primitive_vertex_shader_words,
        primitive_vertex_shader_words + primitive_vertex_shader_word_count);
    return words;
}

const std::vector<std::uint32_t>& primitive_fragment_spirv()
{
    static const std::vector<std::uint32_t> words(
        primitive_fragment_shader_words,
        primitive_fragment_shader_words + primitive_fragment_shader_word_count);
    return words;
}

struct VulkanSwapchainRuntime::Impl {
    SDL_Window* window = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkQueue present_queue = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkExtent2D extent{};
    VkDebugUtilsMessengerEXT debug_messenger = VK_NULL_HANDLE;
    PFN_vkCreateDebugUtilsMessengerEXT create_debug_messenger = nullptr;
    PFN_vkDestroyDebugUtilsMessengerEXT destroy_debug_messenger = nullptr;
    VkFormat swapchain_format = VK_FORMAT_UNDEFINED;
    std::vector<VkImageView> image_views;
    std::vector<VkFramebuffer> framebuffers;

    PFN_vkCreateInstance create_instance = nullptr;
    PFN_vkDestroyInstance destroy_instance = nullptr;
    PFN_vkDestroySurfaceKHR destroy_surface = nullptr;
    PFN_vkGetDeviceProcAddr get_device_proc_addr = nullptr;
    PFN_vkEnumeratePhysicalDevices enumerate_physical_devices = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties get_queue_family_properties = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR get_surface_support = nullptr;
    PFN_vkCreateDevice create_device = nullptr;
    PFN_vkDestroyDevice destroy_device = nullptr;
    PFN_vkGetDeviceQueue get_device_queue = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR get_surface_capabilities = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR get_surface_formats = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR get_surface_present_modes = nullptr;
    PFN_vkCreateSwapchainKHR create_swapchain = nullptr;
    PFN_vkDestroySwapchainKHR destroy_swapchain = nullptr;
    PFN_vkGetSwapchainImagesKHR get_swapchain_images = nullptr;
    PFN_vkCreateImageView create_image_view = nullptr;
    PFN_vkDestroyImageView destroy_image_view = nullptr;
    PFN_vkAcquireNextImageKHR acquire_next_image = nullptr;
    PFN_vkQueuePresentKHR queue_present = nullptr;
    PFN_vkCreatePipelineLayout create_pipeline_layout = nullptr;
    PFN_vkDestroyPipelineLayout destroy_pipeline_layout = nullptr;
    PFN_vkCreateRenderPass create_render_pass = nullptr;
    PFN_vkDestroyRenderPass destroy_render_pass = nullptr;
    PFN_vkCreateGraphicsPipelines create_graphics_pipelines = nullptr;
    PFN_vkDestroyPipeline destroy_pipeline = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties get_memory_properties = nullptr;
    PFN_vkCreateShaderModule create_shader_module = nullptr;
    PFN_vkDestroyShaderModule destroy_shader_module = nullptr;
    PFN_vkCreateFramebuffer create_framebuffer = nullptr;
    PFN_vkDestroyFramebuffer destroy_framebuffer = nullptr;
    PFN_vkCreateImage create_image = nullptr;
    PFN_vkDestroyImage destroy_image = nullptr;
    PFN_vkGetImageMemoryRequirements get_image_memory_requirements = nullptr;
    PFN_vkBindImageMemory bind_image_memory = nullptr;
    PFN_vkCreateCommandPool create_command_pool = nullptr;
    PFN_vkDestroyCommandPool destroy_command_pool = nullptr;
    PFN_vkAllocateCommandBuffers allocate_command_buffers = nullptr;
    PFN_vkFreeCommandBuffers free_command_buffers = nullptr;
    PFN_vkBeginCommandBuffer begin_command_buffer = nullptr;
    PFN_vkEndCommandBuffer end_command_buffer = nullptr;
    PFN_vkResetCommandBuffer reset_command_buffer = nullptr;
    PFN_vkCmdBeginRenderPass cmd_begin_render_pass = nullptr;
    PFN_vkCmdEndRenderPass cmd_end_render_pass = nullptr;
    PFN_vkCmdBindPipeline cmd_bind_pipeline = nullptr;
    PFN_vkCmdBindVertexBuffers cmd_bind_vertex_buffers = nullptr;
    PFN_vkCmdDraw cmd_draw = nullptr;
    PFN_vkCmdPipelineBarrier cmd_pipeline_barrier = nullptr;
    PFN_vkCmdCopyBufferToImage cmd_copy_buffer_to_image = nullptr;
    PFN_vkCmdCopyImageToBuffer cmd_copy_image_to_buffer = nullptr;
    PFN_vkCmdSetScissor cmd_set_scissor = nullptr;
    PFN_vkCmdSetViewport cmd_set_viewport = nullptr;
    PFN_vkCreateBuffer create_buffer = nullptr;
    PFN_vkDestroyBuffer destroy_buffer = nullptr;
    PFN_vkGetBufferMemoryRequirements get_buffer_memory_requirements = nullptr;
    PFN_vkAllocateMemory allocate_memory = nullptr;
    PFN_vkFreeMemory free_memory = nullptr;
    PFN_vkBindBufferMemory bind_buffer_memory = nullptr;
    PFN_vkMapMemory map_memory = nullptr;
    PFN_vkUnmapMemory unmap_memory = nullptr;
    PFN_vkCreateSemaphore create_semaphore = nullptr;
    PFN_vkDestroySemaphore destroy_semaphore = nullptr;
    PFN_vkCreateFence create_fence = nullptr;
    PFN_vkDestroyFence destroy_fence = nullptr;
    PFN_vkWaitForFences wait_for_fences = nullptr;
    PFN_vkResetFences reset_fences = nullptr;
    PFN_vkQueueSubmit queue_submit = nullptr;
    PFN_vkQueueWaitIdle queue_wait_idle = nullptr;
    PFN_vkCreateDescriptorSetLayout create_descriptor_set_layout = nullptr;
    PFN_vkDestroyDescriptorSetLayout destroy_descriptor_set_layout = nullptr;
    PFN_vkCreateDescriptorPool create_descriptor_pool = nullptr;
    PFN_vkDestroyDescriptorPool destroy_descriptor_pool = nullptr;
    PFN_vkAllocateDescriptorSets allocate_descriptor_sets = nullptr;
    PFN_vkUpdateDescriptorSets update_descriptor_sets = nullptr;
    PFN_vkCmdBindDescriptorSets cmd_bind_descriptor_sets = nullptr;
    PFN_vkCmdPushConstants cmd_push_constants = nullptr;
    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkRenderPass primitive_render_pass = VK_NULL_HANDLE;
    VkPipelineLayout primitive_pipeline_layout = VK_NULL_HANDLE;
    VkPipeline primitive_triangle_pipeline = VK_NULL_HANDLE;
    VkPipeline primitive_offscreen_line_pipeline = VK_NULL_HANDLE;
    VkImage primitive_image = VK_NULL_HANDLE;
    VkDeviceMemory primitive_image_memory = VK_NULL_HANDLE;
    VkImageView primitive_image_view = VK_NULL_HANDLE;
    VkFramebuffer primitive_framebuffer = VK_NULL_HANDLE;
    VkShaderModule vertex_shader = VK_NULL_HANDLE;
    VkShaderModule primitive_vertex_shader = VK_NULL_HANDLE;
    VkShaderModule fragment_shader = VK_NULL_HANDLE;
    VkShaderModule primitive_fragment_shader = VK_NULL_HANDLE;
    VkCommandPool command_pool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> command_buffers;
    VkCommandBuffer primitive_command_buffer = VK_NULL_HANDLE;
    VkBuffer vertex_buffer = VK_NULL_HANDLE;
    VkDeviceMemory vertex_memory = VK_NULL_HANDLE;
    void* vertex_mapping = nullptr;
    static constexpr VkDeviceSize vertex_capacity =
        static_cast<VkDeviceSize>(6u + 262144u) *
        sizeof(VulkanPrimitiveVertex);
    VkSemaphore image_available = VK_NULL_HANDLE;
    VkSemaphore render_finished = VK_NULL_HANDLE;
    VkFence in_flight = VK_NULL_HANDLE;
    bool submission_pending = false;
    VkDescriptorSetLayout descriptor_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    VkDescriptorSet primitive_descriptor_set = VK_NULL_HANDLE;
    VkBuffer pixel_buffer = VK_NULL_HANDLE;
    VkDeviceMemory pixel_memory = VK_NULL_HANDLE;
    VkDeviceSize pixel_capacity = 0;
    void* pixel_mapping = nullptr;
    VkBuffer raw_vram_buffer = VK_NULL_HANDLE;
    VkDeviceMemory raw_vram_memory = VK_NULL_HANDLE;
    void* raw_vram_mapping = nullptr;
    bool primitive_image_initialized = false;
};

VKAPI_ATTR VkBool32 VKAPI_CALL vulkan_debug_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT types,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void*)
{
    Anyps1LogLevel level = ANYPS1_LOG_INFO;
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0u) {
        level = ANYPS1_LOG_ERROR;
    } else if (
        (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0u) {
        level = ANYPS1_LOG_WARNING;
    } else if (
        (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT) != 0u) {
        level = ANYPS1_LOG_TRACE;
    }
    char fields[128];
    std::snprintf(
        fields,
        sizeof(fields),
        "{\"messageId\":%d,\"messageTypes\":%u}",
        data == nullptr ? 0 : data->messageIdNumber,
        static_cast<unsigned>(types));
    anyps1_log_record(
        "vulkan",
        level,
        data == nullptr || data->pMessageIdName == nullptr
            ? "debug_message"
            : data->pMessageIdName,
        data == nullptr ? "" : data->pMessage,
        fields);
    return VK_FALSE;
}

VulkanSwapchainRuntime::VulkanSwapchainRuntime()
    : impl_(std::make_unique<Impl>())
{
}

VulkanSwapchainRuntime::~VulkanSwapchainRuntime()
{
    shutdown();
}

bool VulkanSwapchainRuntime::initialize(
    const std::string& title,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
        error = "cannot load Vulkan library: " + std::string(SDL_GetError());
        return false;
    }
    impl_->window = SDL_CreateWindow(
        title.c_str(),
        static_cast<int>(width),
        static_cast<int>(height),
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (impl_->window == nullptr) {
        error = "cannot create Vulkan window: " + std::string(SDL_GetError());
        SDL_Vulkan_UnloadLibrary();
        return false;
    }

    const auto get_instance_proc =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            SDL_Vulkan_GetVkGetInstanceProcAddr());
    if (get_instance_proc == nullptr) {
        error = "cannot obtain vkGetInstanceProcAddr";
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
        SDL_Vulkan_UnloadLibrary();
        return false;
    }
    impl_->create_instance =
        reinterpret_cast<PFN_vkCreateInstance>(get_instance_proc(nullptr, "vkCreateInstance"));
    impl_->destroy_instance =
        reinterpret_cast<PFN_vkDestroyInstance>(get_instance_proc(nullptr, "vkDestroyInstance"));
    impl_->destroy_surface =
        reinterpret_cast<PFN_vkDestroySurfaceKHR>(
            get_instance_proc(nullptr, "vkDestroySurfaceKHR"));
    impl_->enumerate_physical_devices =
        reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(get_instance_proc(nullptr, "vkEnumeratePhysicalDevices"));
    if (impl_->create_instance == nullptr ||
        impl_->destroy_instance == nullptr ||
        impl_->enumerate_physical_devices == nullptr) {
        error = "cannot obtain Vulkan instance entry points";
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
        SDL_Vulkan_UnloadLibrary();
        return false;
    }

    std::uint32_t extension_count = 0;
    const char* const* sdl_extensions =
        SDL_Vulkan_GetInstanceExtensions(&extension_count);
    if (sdl_extensions == nullptr || extension_count == 0) {
        error = "cannot obtain Vulkan instance extensions";
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
        SDL_Vulkan_UnloadLibrary();
        return false;
    }

    VkApplicationInfo application_info{};
    application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application_info.pApplicationName = "AnyPS1";
    application_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    application_info.pEngineName = "AnyPS1";
    application_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    application_info.apiVersion = VK_API_VERSION_1_0;

    std::vector<const char*> enabled_extensions(
        sdl_extensions, sdl_extensions + extension_count);
    std::vector<const char*> enabled_layers;
    VkDebugUtilsMessengerCreateInfoEXT debug_info{};
    if (anyps1_log_enabled("vulkan", ANYPS1_LOG_DEBUG)) {
        const auto enumerate_extensions =
            reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
                get_instance_proc(
                    nullptr, "vkEnumerateInstanceExtensionProperties"));
        const auto enumerate_layers =
            reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(
                get_instance_proc(
                    nullptr, "vkEnumerateInstanceLayerProperties"));
        bool debug_extension_available = false;
        bool validation_layer_available = false;
        if (enumerate_extensions != nullptr) {
            std::uint32_t count = 0u;
            enumerate_extensions(nullptr, &count, nullptr);
            std::vector<VkExtensionProperties> available(count);
            enumerate_extensions(nullptr, &count, available.data());
            for (const VkExtensionProperties& extension : available) {
                if (std::strcmp(
                        extension.extensionName,
                        VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0) {
                    debug_extension_available = true;
                    break;
                }
            }
        }
        if (enumerate_layers != nullptr) {
            std::uint32_t count = 0u;
            enumerate_layers(&count, nullptr);
            std::vector<VkLayerProperties> available(count);
            enumerate_layers(&count, available.data());
            for (const VkLayerProperties& layer : available) {
                if (std::strcmp(
                        layer.layerName,
                        "VK_LAYER_KHRONOS_validation") == 0) {
                    validation_layer_available = true;
                    break;
                }
            }
        }
        if (debug_extension_available && validation_layer_available) {
            enabled_extensions.push_back(
                VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            enabled_layers.push_back("VK_LAYER_KHRONOS_validation");
            debug_info.sType =
                VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            debug_info.messageSeverity =
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            debug_info.messageType =
                VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            debug_info.pfnUserCallback = vulkan_debug_callback;
        } else {
            anyps1_log_record(
                "vulkan",
                ANYPS1_LOG_WARNING,
                "validation_unavailable",
                "Vulkan validation logging requested but unavailable",
                nullptr);
        }
    }

    VkInstanceCreateInfo instance_info{};
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &application_info;
    instance_info.enabledExtensionCount =
        static_cast<std::uint32_t>(enabled_extensions.size());
    instance_info.ppEnabledExtensionNames = enabled_extensions.data();
    instance_info.enabledLayerCount =
        static_cast<std::uint32_t>(enabled_layers.size());
    instance_info.ppEnabledLayerNames = enabled_layers.data();
    if (!enabled_layers.empty()) instance_info.pNext = &debug_info;
    if (impl_->create_instance(&instance_info, nullptr, &impl_->instance) != VK_SUCCESS) {
        error = "cannot create Vulkan instance";
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
        SDL_Vulkan_UnloadLibrary();
        return false;
    }
    if (!enabled_layers.empty()) {
        impl_->create_debug_messenger =
            reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                get_instance_proc(
                    impl_->instance,
                    "vkCreateDebugUtilsMessengerEXT"));
        impl_->destroy_debug_messenger =
            reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                get_instance_proc(
                    impl_->instance,
                    "vkDestroyDebugUtilsMessengerEXT"));
        if (impl_->create_debug_messenger != nullptr &&
            impl_->create_debug_messenger(
                impl_->instance,
                &debug_info,
                nullptr,
                &impl_->debug_messenger) != VK_SUCCESS) {
            impl_->debug_messenger = VK_NULL_HANDLE;
            anyps1_log_record(
                "vulkan",
                ANYPS1_LOG_WARNING,
                "debug_messenger_failed",
                "cannot create Vulkan debug messenger",
                nullptr);
        }
    }

    if (!SDL_Vulkan_CreateSurface(
            impl_->window,
            impl_->instance,
            nullptr,
            &impl_->surface)) {
        error = "cannot create Vulkan surface: " + std::string(SDL_GetError());
        impl_->destroy_instance(impl_->instance, nullptr);
        impl_->instance = VK_NULL_HANDLE;
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
        SDL_Vulkan_UnloadLibrary();
        return false;
    }

    impl_->get_queue_family_properties =
        reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(get_instance_proc(impl_->instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
    impl_->get_surface_support =
        reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceSupportKHR>(get_instance_proc(impl_->instance, "vkGetPhysicalDeviceSurfaceSupportKHR"));
    impl_->create_device =
        reinterpret_cast<PFN_vkCreateDevice>(get_instance_proc(impl_->instance, "vkCreateDevice"));
    impl_->destroy_device =
        reinterpret_cast<PFN_vkDestroyDevice>(get_instance_proc(impl_->instance, "vkDestroyDevice"));
    impl_->get_surface_capabilities =
        reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(get_instance_proc(impl_->instance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"));
    impl_->get_surface_formats =
        reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(get_instance_proc(impl_->instance, "vkGetPhysicalDeviceSurfaceFormatsKHR"));
    impl_->get_surface_present_modes =
        reinterpret_cast<PFN_vkGetPhysicalDeviceSurfacePresentModesKHR>(get_instance_proc(impl_->instance, "vkGetPhysicalDeviceSurfacePresentModesKHR"));

    std::uint32_t physical_count = 0;
    if (impl_->enumerate_physical_devices(impl_->instance, &physical_count, nullptr) != VK_SUCCESS ||
        physical_count == 0) {
        error = "no Vulkan physical devices";
        shutdown();
        return false;
    }
    std::vector<VkPhysicalDevice> physical_devices(physical_count);
    if (impl_->enumerate_physical_devices(
            impl_->instance,
            &physical_count,
            physical_devices.data()) != VK_SUCCESS) {
        error = "cannot enumerate Vulkan physical devices";
        shutdown();
        return false;
    }

    bool queue_found = false;
    for (VkPhysicalDevice candidate : physical_devices) {
        std::uint32_t family_count = 0;
        impl_->get_queue_family_properties(candidate, &family_count, nullptr);
        std::vector<VkQueueFamilyProperties> families(family_count);
        impl_->get_queue_family_properties(candidate, &family_count, families.data());
        for (std::uint32_t family = 0; family < family_count; ++family) {
            VkBool32 present_supported = VK_FALSE;
            impl_->get_surface_support(
                candidate,
                family,
                impl_->surface,
                &present_supported);
            if (present_supported == VK_TRUE &&
                (families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
                impl_->physical_device = candidate;
                impl_->queue_family = family;
                queue_found = true;
                break;
            }
        }
        if (queue_found) break;
    }
    if (!queue_found) {
        error = "no Vulkan graphics/present queue";
        shutdown();
        return false;
    }

    const float queue_priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = impl_->queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &queue_priority;
    const char* device_extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo device_info{};
    device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    device_info.enabledExtensionCount = 1;
    device_info.ppEnabledExtensionNames = device_extensions;
    if (impl_->create_device(
            impl_->physical_device,
            &device_info,
            nullptr,
            &impl_->device) != VK_SUCCESS) {
        error = "cannot create Vulkan device";
        shutdown();
        return false;
    }
    impl_->get_device_proc_addr =
        reinterpret_cast<PFN_vkGetDeviceProcAddr>(
            get_instance_proc(impl_->instance, "vkGetDeviceProcAddr"));
    if (impl_->get_device_proc_addr == nullptr) {
        error = "cannot obtain vkGetDeviceProcAddr";
        shutdown();
        return false;
    }
    impl_->get_device_queue =
        reinterpret_cast<PFN_vkGetDeviceQueue>(
            impl_->get_device_proc_addr(impl_->device, "vkGetDeviceQueue"));
    if (impl_->get_device_queue == nullptr) {
        error = "cannot obtain vkGetDeviceQueue";
        shutdown();
        return false;
    }
    impl_->get_device_queue(
        impl_->device,
        impl_->queue_family,
        0,
        &impl_->present_queue);
    impl_->create_swapchain =
        reinterpret_cast<PFN_vkCreateSwapchainKHR>(
            impl_->get_device_proc_addr(impl_->device, "vkCreateSwapchainKHR"));
    impl_->destroy_swapchain =
        reinterpret_cast<PFN_vkDestroySwapchainKHR>(
            impl_->get_device_proc_addr(impl_->device, "vkDestroySwapchainKHR"));
    impl_->get_swapchain_images =
        reinterpret_cast<PFN_vkGetSwapchainImagesKHR>(
            impl_->get_device_proc_addr(impl_->device, "vkGetSwapchainImagesKHR"));
    impl_->create_image_view =
        reinterpret_cast<PFN_vkCreateImageView>(
            impl_->get_device_proc_addr(impl_->device, "vkCreateImageView"));
    impl_->destroy_image_view =
        reinterpret_cast<PFN_vkDestroyImageView>(
            impl_->get_device_proc_addr(impl_->device, "vkDestroyImageView"));
    impl_->acquire_next_image =
        reinterpret_cast<PFN_vkAcquireNextImageKHR>(
            impl_->get_device_proc_addr(impl_->device, "vkAcquireNextImageKHR"));
    impl_->queue_present =
        reinterpret_cast<PFN_vkQueuePresentKHR>(
            impl_->get_device_proc_addr(impl_->device, "vkQueuePresentKHR"));
    impl_->create_pipeline_layout =
        reinterpret_cast<PFN_vkCreatePipelineLayout>(
            impl_->get_device_proc_addr(impl_->device, "vkCreatePipelineLayout"));
    impl_->destroy_pipeline_layout =
        reinterpret_cast<PFN_vkDestroyPipelineLayout>(
            impl_->get_device_proc_addr(impl_->device, "vkDestroyPipelineLayout"));
    impl_->create_render_pass =
        reinterpret_cast<PFN_vkCreateRenderPass>(
            impl_->get_device_proc_addr(impl_->device, "vkCreateRenderPass"));
    impl_->destroy_render_pass =
        reinterpret_cast<PFN_vkDestroyRenderPass>(
            impl_->get_device_proc_addr(impl_->device, "vkDestroyRenderPass"));
    impl_->create_graphics_pipelines =
        reinterpret_cast<PFN_vkCreateGraphicsPipelines>(
            impl_->get_device_proc_addr(impl_->device, "vkCreateGraphicsPipelines"));
    impl_->destroy_pipeline =
        reinterpret_cast<PFN_vkDestroyPipeline>(
            impl_->get_device_proc_addr(impl_->device, "vkDestroyPipeline"));
    impl_->get_memory_properties =
        reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
            get_instance_proc(impl_->instance, "vkGetPhysicalDeviceMemoryProperties"));
#define LOAD_DEVICE_ENTRY(field, type, name) \
    impl_->field = reinterpret_cast<type>( \
        impl_->get_device_proc_addr(impl_->device, name))
    LOAD_DEVICE_ENTRY(create_shader_module, PFN_vkCreateShaderModule,
                      "vkCreateShaderModule");
    LOAD_DEVICE_ENTRY(destroy_shader_module, PFN_vkDestroyShaderModule,
                      "vkDestroyShaderModule");
    LOAD_DEVICE_ENTRY(create_framebuffer, PFN_vkCreateFramebuffer,
                      "vkCreateFramebuffer");
    LOAD_DEVICE_ENTRY(destroy_framebuffer, PFN_vkDestroyFramebuffer,
                      "vkDestroyFramebuffer");
    LOAD_DEVICE_ENTRY(create_image, PFN_vkCreateImage, "vkCreateImage");
    LOAD_DEVICE_ENTRY(destroy_image, PFN_vkDestroyImage, "vkDestroyImage");
    LOAD_DEVICE_ENTRY(get_image_memory_requirements,
                      PFN_vkGetImageMemoryRequirements,
                      "vkGetImageMemoryRequirements");
    LOAD_DEVICE_ENTRY(bind_image_memory, PFN_vkBindImageMemory,
                      "vkBindImageMemory");
    LOAD_DEVICE_ENTRY(create_command_pool, PFN_vkCreateCommandPool,
                      "vkCreateCommandPool");
    LOAD_DEVICE_ENTRY(destroy_command_pool, PFN_vkDestroyCommandPool,
                      "vkDestroyCommandPool");
    LOAD_DEVICE_ENTRY(allocate_command_buffers, PFN_vkAllocateCommandBuffers,
                      "vkAllocateCommandBuffers");
    LOAD_DEVICE_ENTRY(free_command_buffers, PFN_vkFreeCommandBuffers,
                      "vkFreeCommandBuffers");
    LOAD_DEVICE_ENTRY(begin_command_buffer, PFN_vkBeginCommandBuffer,
                      "vkBeginCommandBuffer");
    LOAD_DEVICE_ENTRY(end_command_buffer, PFN_vkEndCommandBuffer,
                      "vkEndCommandBuffer");
    LOAD_DEVICE_ENTRY(reset_command_buffer, PFN_vkResetCommandBuffer,
                      "vkResetCommandBuffer");
    LOAD_DEVICE_ENTRY(cmd_begin_render_pass, PFN_vkCmdBeginRenderPass,
                      "vkCmdBeginRenderPass");
    LOAD_DEVICE_ENTRY(cmd_end_render_pass, PFN_vkCmdEndRenderPass,
                      "vkCmdEndRenderPass");
    LOAD_DEVICE_ENTRY(cmd_bind_pipeline, PFN_vkCmdBindPipeline,
                      "vkCmdBindPipeline");
    LOAD_DEVICE_ENTRY(cmd_bind_vertex_buffers, PFN_vkCmdBindVertexBuffers,
                      "vkCmdBindVertexBuffers");
    LOAD_DEVICE_ENTRY(cmd_draw, PFN_vkCmdDraw, "vkCmdDraw");
    LOAD_DEVICE_ENTRY(cmd_pipeline_barrier, PFN_vkCmdPipelineBarrier,
                      "vkCmdPipelineBarrier");
    LOAD_DEVICE_ENTRY(cmd_copy_buffer_to_image, PFN_vkCmdCopyBufferToImage,
                      "vkCmdCopyBufferToImage");
    LOAD_DEVICE_ENTRY(cmd_copy_image_to_buffer, PFN_vkCmdCopyImageToBuffer,
                      "vkCmdCopyImageToBuffer");
    LOAD_DEVICE_ENTRY(cmd_set_scissor, PFN_vkCmdSetScissor,
                      "vkCmdSetScissor");
    LOAD_DEVICE_ENTRY(cmd_set_viewport, PFN_vkCmdSetViewport,
                      "vkCmdSetViewport");
    LOAD_DEVICE_ENTRY(create_buffer, PFN_vkCreateBuffer, "vkCreateBuffer");
    LOAD_DEVICE_ENTRY(destroy_buffer, PFN_vkDestroyBuffer, "vkDestroyBuffer");
    LOAD_DEVICE_ENTRY(get_buffer_memory_requirements,
                      PFN_vkGetBufferMemoryRequirements,
                      "vkGetBufferMemoryRequirements");
    LOAD_DEVICE_ENTRY(allocate_memory, PFN_vkAllocateMemory, "vkAllocateMemory");
    LOAD_DEVICE_ENTRY(free_memory, PFN_vkFreeMemory, "vkFreeMemory");
    LOAD_DEVICE_ENTRY(bind_buffer_memory, PFN_vkBindBufferMemory,
                      "vkBindBufferMemory");
    LOAD_DEVICE_ENTRY(map_memory, PFN_vkMapMemory, "vkMapMemory");
    LOAD_DEVICE_ENTRY(unmap_memory, PFN_vkUnmapMemory, "vkUnmapMemory");
    LOAD_DEVICE_ENTRY(create_semaphore, PFN_vkCreateSemaphore,
                      "vkCreateSemaphore");
    LOAD_DEVICE_ENTRY(destroy_semaphore, PFN_vkDestroySemaphore,
                      "vkDestroySemaphore");
    LOAD_DEVICE_ENTRY(create_fence, PFN_vkCreateFence, "vkCreateFence");
    LOAD_DEVICE_ENTRY(destroy_fence, PFN_vkDestroyFence, "vkDestroyFence");
    LOAD_DEVICE_ENTRY(wait_for_fences, PFN_vkWaitForFences, "vkWaitForFences");
    LOAD_DEVICE_ENTRY(reset_fences, PFN_vkResetFences, "vkResetFences");
    LOAD_DEVICE_ENTRY(queue_submit, PFN_vkQueueSubmit, "vkQueueSubmit");
    LOAD_DEVICE_ENTRY(queue_wait_idle, PFN_vkQueueWaitIdle,
                      "vkQueueWaitIdle");
    LOAD_DEVICE_ENTRY(create_descriptor_set_layout,
                      PFN_vkCreateDescriptorSetLayout,
                      "vkCreateDescriptorSetLayout");
    LOAD_DEVICE_ENTRY(destroy_descriptor_set_layout,
                      PFN_vkDestroyDescriptorSetLayout,
                      "vkDestroyDescriptorSetLayout");
    LOAD_DEVICE_ENTRY(create_descriptor_pool,
                      PFN_vkCreateDescriptorPool,
                      "vkCreateDescriptorPool");
    LOAD_DEVICE_ENTRY(destroy_descriptor_pool,
                      PFN_vkDestroyDescriptorPool,
                      "vkDestroyDescriptorPool");
    LOAD_DEVICE_ENTRY(allocate_descriptor_sets, PFN_vkAllocateDescriptorSets,
                      "vkAllocateDescriptorSets");
    LOAD_DEVICE_ENTRY(update_descriptor_sets, PFN_vkUpdateDescriptorSets,
                      "vkUpdateDescriptorSets");
    LOAD_DEVICE_ENTRY(cmd_bind_descriptor_sets, PFN_vkCmdBindDescriptorSets,
                      "vkCmdBindDescriptorSets");
    LOAD_DEVICE_ENTRY(cmd_push_constants, PFN_vkCmdPushConstants,
                      "vkCmdPushConstants");
#undef LOAD_DEVICE_ENTRY
    if (impl_->create_swapchain == nullptr ||
        impl_->destroy_swapchain == nullptr ||
        impl_->get_swapchain_images == nullptr ||
        impl_->create_image_view == nullptr ||
        impl_->destroy_image_view == nullptr ||
        impl_->acquire_next_image == nullptr ||
        impl_->queue_present == nullptr ||
        impl_->create_pipeline_layout == nullptr ||
        impl_->destroy_pipeline_layout == nullptr ||
        impl_->create_render_pass == nullptr ||
        impl_->destroy_render_pass == nullptr ||
        impl_->create_graphics_pipelines == nullptr ||
        impl_->destroy_pipeline == nullptr ||
        impl_->get_memory_properties == nullptr ||
        impl_->create_shader_module == nullptr ||
        impl_->destroy_shader_module == nullptr ||
        impl_->create_framebuffer == nullptr ||
        impl_->destroy_framebuffer == nullptr ||
        impl_->create_image == nullptr ||
        impl_->destroy_image == nullptr ||
        impl_->get_image_memory_requirements == nullptr ||
        impl_->bind_image_memory == nullptr ||
        impl_->create_command_pool == nullptr ||
        impl_->destroy_command_pool == nullptr ||
        impl_->allocate_command_buffers == nullptr ||
        impl_->free_command_buffers == nullptr ||
        impl_->begin_command_buffer == nullptr ||
        impl_->end_command_buffer == nullptr ||
        impl_->reset_command_buffer == nullptr ||
        impl_->cmd_begin_render_pass == nullptr ||
        impl_->cmd_end_render_pass == nullptr ||
        impl_->cmd_bind_pipeline == nullptr ||
        impl_->cmd_bind_vertex_buffers == nullptr ||
        impl_->cmd_draw == nullptr ||
        impl_->cmd_pipeline_barrier == nullptr ||
        impl_->cmd_copy_buffer_to_image == nullptr ||
        impl_->cmd_copy_image_to_buffer == nullptr ||
        impl_->cmd_set_scissor == nullptr ||
        impl_->cmd_set_viewport == nullptr ||
        impl_->create_buffer == nullptr ||
        impl_->destroy_buffer == nullptr ||
        impl_->get_buffer_memory_requirements == nullptr ||
        impl_->allocate_memory == nullptr ||
        impl_->free_memory == nullptr ||
        impl_->bind_buffer_memory == nullptr ||
        impl_->map_memory == nullptr ||
        impl_->unmap_memory == nullptr ||
        impl_->create_semaphore == nullptr ||
        impl_->destroy_semaphore == nullptr ||
        impl_->create_fence == nullptr ||
        impl_->destroy_fence == nullptr ||
        impl_->wait_for_fences == nullptr ||
        impl_->reset_fences == nullptr ||
        impl_->queue_submit == nullptr ||
        impl_->queue_wait_idle == nullptr ||
        impl_->create_descriptor_set_layout == nullptr ||
        impl_->destroy_descriptor_set_layout == nullptr ||
        impl_->create_descriptor_pool == nullptr ||
        impl_->destroy_descriptor_pool == nullptr ||
        impl_->allocate_descriptor_sets == nullptr ||
        impl_->update_descriptor_sets == nullptr ||
        impl_->cmd_bind_descriptor_sets == nullptr ||
        impl_->cmd_push_constants == nullptr) {
        error = "cannot obtain Vulkan swapchain entry points";
        shutdown();
        return false;
    }

    VkSurfaceCapabilitiesKHR capabilities{};
    if (impl_->get_surface_capabilities(
            impl_->physical_device,
            impl_->surface,
            &capabilities) != VK_SUCCESS) {
        error = "cannot query Vulkan surface capabilities";
        shutdown();
        return false;
    }
    std::uint32_t format_count = 0;
    impl_->get_surface_formats(
        impl_->physical_device,
        impl_->surface,
        &format_count,
        nullptr);
    std::vector<VkSurfaceFormatKHR> formats(format_count);
    impl_->get_surface_formats(
        impl_->physical_device,
        impl_->surface,
        &format_count,
        formats.data());
    if (formats.empty()) {
        error = "no Vulkan surface formats";
        shutdown();
        return false;
    }
    std::uint32_t present_mode_count = 0;
    impl_->get_surface_present_modes(
        impl_->physical_device,
        impl_->surface,
        &present_mode_count,
        nullptr);
    std::vector<VkPresentModeKHR> present_modes(present_mode_count);
    impl_->get_surface_present_modes(
        impl_->physical_device,
        impl_->surface,
        &present_mode_count,
        present_modes.data());
    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;

    VkExtent2D extent = capabilities.currentExtent;
    if (extent.width == 0xFFFFFFFFu) {
        extent.width = width;
        extent.height = height;
    }
    impl_->extent = extent;
    impl_->swapchain_format = formats[0].format;
    std::uint32_t image_count = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 &&
        image_count > capabilities.maxImageCount) {
        image_count = capabilities.maxImageCount;
    }
    VkCompositeAlphaFlagBitsKHR composite_alpha =
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!select_composite_alpha(
            capabilities.supportedCompositeAlpha,
            composite_alpha)) {
        error = "Vulkan surface supports no composite alpha mode";
        shutdown();
        return false;
    }
    VkSwapchainCreateInfoKHR swapchain_info{};
    swapchain_info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swapchain_info.surface = impl_->surface;
    swapchain_info.minImageCount = image_count;
    swapchain_info.imageFormat = formats[0].format;
    swapchain_info.imageColorSpace = formats[0].colorSpace;
    swapchain_info.imageExtent = extent;
    swapchain_info.imageArrayLayers = 1;
    swapchain_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swapchain_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swapchain_info.preTransform = capabilities.currentTransform;
    swapchain_info.compositeAlpha = composite_alpha;
    swapchain_info.presentMode = present_mode;
    swapchain_info.clipped = VK_TRUE;
    if (impl_->create_swapchain(
            impl_->device,
            &swapchain_info,
            nullptr,
            &impl_->swapchain) != VK_SUCCESS) {
        error = "cannot create Vulkan swapchain";
        shutdown();
        return false;
    }

    std::uint32_t swapchain_image_count = 0;
    if (impl_->get_swapchain_images(
            impl_->device,
            impl_->swapchain,
            &swapchain_image_count,
            nullptr) != VK_SUCCESS) {
        error = "cannot enumerate Vulkan swapchain images";
        shutdown();
        return false;
    }
    std::vector<VkImage> images(swapchain_image_count);
    impl_->get_swapchain_images(
        impl_->device,
        impl_->swapchain,
        &swapchain_image_count,
        images.data());
    impl_->image_views.reserve(swapchain_image_count);
    for (VkImage image : images) {
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = formats[0].format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.baseMipLevel = 0;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.baseArrayLayer = 0;
        view_info.subresourceRange.layerCount = 1;
        VkImageView view = VK_NULL_HANDLE;
        if (impl_->create_image_view(
                impl_->device,
                &view_info,
                nullptr,
                &view) != VK_SUCCESS) {
            error = "cannot create Vulkan swapchain image view";
            shutdown();
            return false;
        }
        impl_->image_views.push_back(view);
    }
    VkAttachmentDescription attachment{};
    attachment.format = formats[0].format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference color_reference{};
    color_reference.attachment = 0;
    color_reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_reference;
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.srcAccessMask = 0;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo render_pass_info{};
    render_pass_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    render_pass_info.attachmentCount = 1;
    render_pass_info.pAttachments = &attachment;
    render_pass_info.subpassCount = 1;
    render_pass_info.pSubpasses = &subpass;
    render_pass_info.dependencyCount = 1;
    render_pass_info.pDependencies = &dependency;
    if (impl_->create_render_pass(
            impl_->device,
            &render_pass_info,
            nullptr,
            &impl_->render_pass) != VK_SUCCESS) {
        error = "cannot create Vulkan PS1 render pass";
        shutdown();
        return false;
    }
    const VulkanPresentationResourcePlan resource_plan =
        lower_vulkan_presentation_resources(swapchain_image_count);
    for (std::size_t image_index = 0;
         image_index < resource_plan.framebuffer_count; ++image_index) {
        VkFramebufferCreateInfo framebuffer_info{};
        framebuffer_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebuffer_info.renderPass = impl_->render_pass;
        framebuffer_info.attachmentCount = 1;
        framebuffer_info.pAttachments = &impl_->image_views[image_index];
        framebuffer_info.width = extent.width;
        framebuffer_info.height = extent.height;
        framebuffer_info.layers = 1;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        if (impl_->create_framebuffer(
                impl_->device, &framebuffer_info, nullptr, &framebuffer) !=
            VK_SUCCESS) {
            error = "cannot create Vulkan framebuffer";
            shutdown();
            return false;
        }
        impl_->framebuffers.push_back(framebuffer);
    }
    const std::vector<std::uint32_t>& fragment = scanout_fragment_spirv();
    VkShaderModuleCreateInfo vertex_shader_info{};
    vertex_shader_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    vertex_shader_info.codeSize = fullscreen_vertex_spirv().size() *
        sizeof(std::uint32_t);
    vertex_shader_info.pCode = fullscreen_vertex_spirv().data();
    VkShaderModuleCreateInfo fragment_shader_info{};
    fragment_shader_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    fragment_shader_info.codeSize =
        fragment.size() * sizeof(std::uint32_t);
    fragment_shader_info.pCode = fragment.data();
    VkShaderModuleCreateInfo primitive_fragment_shader_info{};
    primitive_fragment_shader_info.sType =
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    primitive_fragment_shader_info.codeSize =
        primitive_fragment_spirv().size() * sizeof(std::uint32_t);
    primitive_fragment_shader_info.pCode =
        primitive_fragment_spirv().data();
    VkShaderModuleCreateInfo primitive_vertex_shader_info{};
    primitive_vertex_shader_info.sType =
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    primitive_vertex_shader_info.codeSize =
        primitive_vertex_spirv().size() * sizeof(std::uint32_t);
    primitive_vertex_shader_info.pCode = primitive_vertex_spirv().data();
    if (impl_->create_shader_module(
            impl_->device, &vertex_shader_info, nullptr,
            &impl_->vertex_shader) != VK_SUCCESS ||
        impl_->create_shader_module(
            impl_->device, &fragment_shader_info, nullptr,
            &impl_->fragment_shader) != VK_SUCCESS ||
        impl_->create_shader_module(
            impl_->device, &primitive_fragment_shader_info, nullptr,
            &impl_->primitive_fragment_shader) != VK_SUCCESS ||
        impl_->create_shader_module(
            impl_->device, &primitive_vertex_shader_info, nullptr,
            &impl_->primitive_vertex_shader) != VK_SUCCESS) {
        error = "cannot create Vulkan presentation shaders";
        shutdown();
        return false;
    }
    VkDescriptorSetLayoutBinding pixel_binding{};
    pixel_binding.binding = 0;
    pixel_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    pixel_binding.descriptorCount = 1;
    pixel_binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo descriptor_layout_info{};
    descriptor_layout_info.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptor_layout_info.bindingCount = 1;
    descriptor_layout_info.pBindings = &pixel_binding;
    if (impl_->create_descriptor_set_layout(
            impl_->device, &descriptor_layout_info, nullptr,
            &impl_->descriptor_set_layout) != VK_SUCCESS) {
        error = "cannot create Vulkan scanout descriptor layout";
        shutdown();
        return false;
    }
    VkPushConstantRange push_constants{};
    push_constants.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    push_constants.offset = 0;
    push_constants.size = 4 * sizeof(std::int32_t);
    VkPipelineLayoutCreateInfo pipeline_layout_info{};
    pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &impl_->descriptor_set_layout;
    pipeline_layout_info.pushConstantRangeCount = 1;
    pipeline_layout_info.pPushConstantRanges = &push_constants;
    if (impl_->create_pipeline_layout(
            impl_->device,
            &pipeline_layout_info,
            nullptr,
            &impl_->pipeline_layout) != VK_SUCCESS) {
        error = "cannot create Vulkan PS1 pipeline layout";
        shutdown();
        return false;
    }
    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = extent;
    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.pViewports = &viewport;
    viewport_state.scissorCount = 1;
    viewport_state.pScissors = &scissor;
    VkPipelineRasterizationStateCreateInfo rasterization{};
    rasterization.sType =
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.rasterizerDiscardEnable = VK_FALSE;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = VK_CULL_MODE_NONE;
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_attachment;
    VkVertexInputBindingDescription vertex_binding{};
    vertex_binding.binding = 0;
    vertex_binding.stride = 2 * sizeof(float);
    vertex_binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription vertex_attribute{};
    vertex_attribute.location = 0;
    vertex_attribute.binding = 0;
    vertex_attribute.format = VK_FORMAT_R32G32_SFLOAT;
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType =
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &vertex_binding;
    vertex_input.vertexAttributeDescriptionCount = 1;
    vertex_input.pVertexAttributeDescriptions = &vertex_attribute;
    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType =
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    const VkPipelineShaderStageCreateInfo stages[] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
         VK_SHADER_STAGE_VERTEX_BIT, impl_->vertex_shader, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
         VK_SHADER_STAGE_FRAGMENT_BIT, impl_->fragment_shader, "main", nullptr}
    };
    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = stages;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport_state;
    pipeline_info.pRasterizationState = &rasterization;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pColorBlendState = &blend;
    pipeline_info.layout = impl_->pipeline_layout;
    pipeline_info.renderPass = impl_->render_pass;
    pipeline_info.subpass = 0;
    if (impl_->create_graphics_pipelines(
            impl_->device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
            &impl_->pipeline) != VK_SUCCESS) {
        error = "cannot create Vulkan presentation pipeline";
        shutdown();
        return false;
    }
    VkBufferCreateInfo vertex_buffer_info{};
    vertex_buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    vertex_buffer_info.size = impl_->vertex_capacity;
    vertex_buffer_info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    vertex_buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (impl_->create_buffer(
            impl_->device, &vertex_buffer_info, nullptr,
            &impl_->vertex_buffer) != VK_SUCCESS) {
        error = "cannot create Vulkan vertex buffer";
        shutdown();
        return false;
    }
    VkMemoryRequirements vertex_requirements{};
    impl_->get_buffer_memory_requirements(
        impl_->device, impl_->vertex_buffer, &vertex_requirements);
    VkPhysicalDeviceMemoryProperties memory_properties{};
    impl_->get_memory_properties(
        impl_->physical_device, &memory_properties);
    std::uint32_t memory_type = UINT32_MAX;
    for (std::uint32_t index = 0;
         index < memory_properties.memoryTypeCount; ++index) {
        if ((vertex_requirements.memoryTypeBits & (1u << index)) != 0u &&
            (memory_properties.memoryTypes[index].propertyFlags &
             (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            memory_type = index;
            break;
        }
    }
    if (memory_type == UINT32_MAX) {
        error = "no host-visible coherent Vulkan vertex memory";
        shutdown();
        return false;
    }
    VkMemoryAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocate_info.allocationSize = vertex_requirements.size;
    allocate_info.memoryTypeIndex = memory_type;
    if (impl_->allocate_memory(
            impl_->device, &allocate_info, nullptr,
            &impl_->vertex_memory) != VK_SUCCESS ||
        impl_->bind_buffer_memory(
            impl_->device, impl_->vertex_buffer, impl_->vertex_memory, 0) !=
            VK_SUCCESS) {
        error = "cannot allocate Vulkan vertex buffer memory";
        shutdown();
        return false;
    }
    if (impl_->map_memory(
            impl_->device, impl_->vertex_memory, 0,
            vertex_buffer_info.size, 0,
            &impl_->vertex_mapping) != VK_SUCCESS) {
        error = "cannot map Vulkan vertex buffer";
        shutdown();
        return false;
    }
    const VulkanPrimitiveVertex vertices[] = {
        {-1.0f, -1.0f}, {3.0f, -1.0f}, {-1.0f, 3.0f}
    };
    std::memcpy(impl_->vertex_mapping, vertices, sizeof(vertices));

    impl_->pixel_capacity =
        static_cast<VkDeviceSize>(1024u) * 512u * sizeof(std::uint32_t);
    VkBufferCreateInfo pixel_buffer_info{};
    pixel_buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    pixel_buffer_info.size = impl_->pixel_capacity;
    pixel_buffer_info.usage =
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
        VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    pixel_buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (impl_->create_buffer(
            impl_->device, &pixel_buffer_info, nullptr,
            &impl_->pixel_buffer) != VK_SUCCESS) {
        error = "cannot create Vulkan scanout pixel buffer";
        shutdown();
        return false;
    }
    VkMemoryRequirements pixel_requirements{};
    impl_->get_buffer_memory_requirements(
        impl_->device, impl_->pixel_buffer, &pixel_requirements);
    memory_type = UINT32_MAX;
    for (std::uint32_t index = 0;
         index < memory_properties.memoryTypeCount; ++index) {
        if ((pixel_requirements.memoryTypeBits & (1u << index)) != 0u &&
            (memory_properties.memoryTypes[index].propertyFlags &
             (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            memory_type = index;
            break;
        }
    }
    if (memory_type == UINT32_MAX) {
        error = "no host-visible coherent Vulkan scanout memory";
        shutdown();
        return false;
    }
    allocate_info.allocationSize = pixel_requirements.size;
    allocate_info.memoryTypeIndex = memory_type;
    if (impl_->allocate_memory(
            impl_->device, &allocate_info, nullptr,
            &impl_->pixel_memory) != VK_SUCCESS ||
        impl_->bind_buffer_memory(
            impl_->device, impl_->pixel_buffer, impl_->pixel_memory, 0) !=
            VK_SUCCESS ||
        impl_->map_memory(
            impl_->device, impl_->pixel_memory, 0, impl_->pixel_capacity, 0,
            &impl_->pixel_mapping) != VK_SUCCESS) {
        error = "cannot allocate Vulkan scanout pixel memory";
        shutdown();
        return false;
    }

    VkBufferCreateInfo raw_vram_buffer_info = pixel_buffer_info;
    raw_vram_buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (impl_->create_buffer(
            impl_->device, &raw_vram_buffer_info, nullptr,
            &impl_->raw_vram_buffer) != VK_SUCCESS) {
        error = "cannot create Vulkan primitive VRAM buffer";
        shutdown();
        return false;
    }
    VkMemoryRequirements raw_vram_requirements{};
    impl_->get_buffer_memory_requirements(
        impl_->device, impl_->raw_vram_buffer, &raw_vram_requirements);
    allocate_info.allocationSize = raw_vram_requirements.size;
    memory_type = UINT32_MAX;
    for (std::uint32_t index = 0;
         index < memory_properties.memoryTypeCount; ++index) {
        if ((raw_vram_requirements.memoryTypeBits & (1u << index)) != 0u &&
            (memory_properties.memoryTypes[index].propertyFlags &
             (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            memory_type = index;
            break;
        }
    }
    allocate_info.memoryTypeIndex = memory_type;
    if (memory_type == UINT32_MAX ||
        impl_->allocate_memory(
            impl_->device, &allocate_info, nullptr,
            &impl_->raw_vram_memory) != VK_SUCCESS ||
        impl_->bind_buffer_memory(
            impl_->device, impl_->raw_vram_buffer,
            impl_->raw_vram_memory, 0) != VK_SUCCESS ||
        impl_->map_memory(
            impl_->device, impl_->raw_vram_memory, 0, impl_->pixel_capacity,
            0, &impl_->raw_vram_mapping) != VK_SUCCESS) {
        error = "cannot allocate Vulkan primitive VRAM memory";
        shutdown();
        return false;
    }

    VkImageCreateInfo primitive_image_info{};
    primitive_image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    primitive_image_info.imageType = VK_IMAGE_TYPE_2D;
    primitive_image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    primitive_image_info.extent = {1024u, 512u, 1u};
    primitive_image_info.mipLevels = 1;
    primitive_image_info.arrayLayers = 1;
    primitive_image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    primitive_image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    primitive_image_info.usage =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
        VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    primitive_image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    primitive_image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (impl_->create_image(
            impl_->device, &primitive_image_info, nullptr,
            &impl_->primitive_image) != VK_SUCCESS) {
        error = "cannot create Vulkan VRAM render target";
        shutdown();
        return false;
    }
    VkMemoryRequirements primitive_image_requirements{};
    impl_->get_image_memory_requirements(
        impl_->device, impl_->primitive_image,
        &primitive_image_requirements);
    memory_type = UINT32_MAX;
    for (std::uint32_t index = 0;
         index < memory_properties.memoryTypeCount; ++index) {
        if ((primitive_image_requirements.memoryTypeBits &
             (1u << index)) != 0u &&
            (memory_properties.memoryTypes[index].propertyFlags &
             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0u) {
            memory_type = index;
            break;
        }
    }
    if (memory_type == UINT32_MAX) {
        error = "no device-local Vulkan VRAM render target memory";
        shutdown();
        return false;
    }
    allocate_info.allocationSize = primitive_image_requirements.size;
    allocate_info.memoryTypeIndex = memory_type;
    if (impl_->allocate_memory(
            impl_->device, &allocate_info, nullptr,
            &impl_->primitive_image_memory) != VK_SUCCESS ||
        impl_->bind_image_memory(
            impl_->device, impl_->primitive_image,
            impl_->primitive_image_memory, 0) != VK_SUCCESS) {
        error = "cannot allocate Vulkan VRAM render target memory";
        shutdown();
        return false;
    }
    VkImageViewCreateInfo primitive_view_info{};
    primitive_view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    primitive_view_info.image = impl_->primitive_image;
    primitive_view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    primitive_view_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    primitive_view_info.subresourceRange.aspectMask =
        VK_IMAGE_ASPECT_COLOR_BIT;
    primitive_view_info.subresourceRange.levelCount = 1;
    primitive_view_info.subresourceRange.layerCount = 1;
    if (impl_->create_image_view(
            impl_->device, &primitive_view_info, nullptr,
            &impl_->primitive_image_view) != VK_SUCCESS) {
        error = "cannot create Vulkan VRAM render target view";
        shutdown();
        return false;
    }
    VkAttachmentDescription primitive_attachment{};
    primitive_attachment.format = VK_FORMAT_R8G8B8A8_UNORM;
    primitive_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    primitive_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    primitive_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    primitive_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    primitive_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    primitive_attachment.initialLayout =
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    primitive_attachment.finalLayout =
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference primitive_color_reference{};
    primitive_color_reference.attachment = 0;
    primitive_color_reference.layout =
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription primitive_subpass{};
    primitive_subpass.pipelineBindPoint =
        VK_PIPELINE_BIND_POINT_GRAPHICS;
    primitive_subpass.colorAttachmentCount = 1;
    primitive_subpass.pColorAttachments = &primitive_color_reference;
    VkRenderPassCreateInfo primitive_render_pass_info{};
    primitive_render_pass_info.sType =
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    primitive_render_pass_info.attachmentCount = 1;
    primitive_render_pass_info.pAttachments = &primitive_attachment;
    primitive_render_pass_info.subpassCount = 1;
    primitive_render_pass_info.pSubpasses = &primitive_subpass;
    if (impl_->create_render_pass(
            impl_->device, &primitive_render_pass_info, nullptr,
            &impl_->primitive_render_pass) != VK_SUCCESS) {
        error = "cannot create Vulkan VRAM render pass";
        shutdown();
        return false;
    }
    VkFramebufferCreateInfo primitive_framebuffer_info{};
    primitive_framebuffer_info.sType =
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    primitive_framebuffer_info.renderPass = impl_->primitive_render_pass;
    primitive_framebuffer_info.attachmentCount = 1;
    primitive_framebuffer_info.pAttachments =
        &impl_->primitive_image_view;
    primitive_framebuffer_info.width = 1024u;
    primitive_framebuffer_info.height = 512u;
    primitive_framebuffer_info.layers = 1;
    if (impl_->create_framebuffer(
            impl_->device, &primitive_framebuffer_info, nullptr,
            &impl_->primitive_framebuffer) != VK_SUCCESS) {
        error = "cannot create Vulkan VRAM framebuffer";
        shutdown();
        return false;
    }
    VkPushConstantRange primitive_push{};
    primitive_push.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    primitive_push.size = sizeof(std::int32_t) * 15u;
    VkPipelineLayoutCreateInfo primitive_layout_info{};
    primitive_layout_info.sType =
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    primitive_layout_info.setLayoutCount = 1;
    primitive_layout_info.pSetLayouts = &impl_->descriptor_set_layout;
    primitive_layout_info.pushConstantRangeCount = 1;
    primitive_layout_info.pPushConstantRanges = &primitive_push;
    if (impl_->create_pipeline_layout(
            impl_->device, &primitive_layout_info, nullptr,
            &impl_->primitive_pipeline_layout) != VK_SUCCESS) {
        error = "cannot create Vulkan primitive pipeline layout";
        shutdown();
        return false;
    }
    VkDynamicState primitive_dynamic_states[] = {
        VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
    };
    VkPipelineDynamicStateCreateInfo primitive_dynamic{};
    primitive_dynamic.sType =
        VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    primitive_dynamic.dynamicStateCount = 2;
    primitive_dynamic.pDynamicStates = primitive_dynamic_states;
    VkViewport primitive_viewport{};
    primitive_viewport.width = 1024.0f;
    primitive_viewport.height = 512.0f;
    primitive_viewport.maxDepth = 1.0f;
    VkRect2D primitive_scissor{};
    primitive_scissor.extent = {1024u, 512u};
    VkPipelineViewportStateCreateInfo primitive_viewport_state{};
    primitive_viewport_state.sType =
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    primitive_viewport_state.viewportCount = 1;
    primitive_viewport_state.pViewports = &primitive_viewport;
    primitive_viewport_state.scissorCount = 1;
    primitive_viewport_state.pScissors = &primitive_scissor;
    VkPipelineShaderStageCreateInfo primitive_stages[] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
         VK_SHADER_STAGE_VERTEX_BIT, impl_->primitive_vertex_shader, "main",
         nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
         VK_SHADER_STAGE_FRAGMENT_BIT, impl_->primitive_fragment_shader,
         "main", nullptr}
    };
    VkVertexInputBindingDescription primitive_vertex_binding{};
    primitive_vertex_binding.binding = 0;
    primitive_vertex_binding.stride = sizeof(VulkanPrimitiveVertex);
    primitive_vertex_binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription primitive_attributes[] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(VulkanPrimitiveVertex, x))},
        {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(VulkanPrimitiveVertex, red))},
        {2, 0, VK_FORMAT_R32G32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(VulkanPrimitiveVertex, u))}
    };
    VkPipelineVertexInputStateCreateInfo primitive_vertex_input{};
    primitive_vertex_input.sType =
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    primitive_vertex_input.vertexBindingDescriptionCount = 1;
    primitive_vertex_input.pVertexBindingDescriptions =
        &primitive_vertex_binding;
    primitive_vertex_input.vertexAttributeDescriptionCount = 3;
    primitive_vertex_input.pVertexAttributeDescriptions =
        primitive_attributes;
    VkGraphicsPipelineCreateInfo primitive_pipeline_info = pipeline_info;
    primitive_pipeline_info.pStages = primitive_stages;
    primitive_pipeline_info.pVertexInputState = &primitive_vertex_input;
    primitive_pipeline_info.pViewportState = &primitive_viewport_state;
    primitive_pipeline_info.pDynamicState = &primitive_dynamic;
    primitive_pipeline_info.layout = impl_->primitive_pipeline_layout;
    primitive_pipeline_info.renderPass = impl_->primitive_render_pass;
    if (impl_->create_graphics_pipelines(
            impl_->device, VK_NULL_HANDLE, 1, &primitive_pipeline_info,
            nullptr, &impl_->primitive_triangle_pipeline) != VK_SUCCESS) {
        error = "cannot create Vulkan triangle pipeline";
        shutdown();
        return false;
    }
    VkPipelineInputAssemblyStateCreateInfo primitive_line_assembly =
        input_assembly;
    primitive_line_assembly.topology =
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    primitive_pipeline_info.pInputAssemblyState =
        &primitive_line_assembly;
    if (impl_->create_graphics_pipelines(
            impl_->device, VK_NULL_HANDLE, 1, &primitive_pipeline_info,
            nullptr, &impl_->primitive_offscreen_line_pipeline) !=
        VK_SUCCESS) {
        error = "cannot create Vulkan line pipeline";
        shutdown();
        return false;
    }

    VkDescriptorPoolSize descriptor_pool_size{};
    descriptor_pool_size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    descriptor_pool_size.descriptorCount = 2;
    VkDescriptorPoolCreateInfo descriptor_pool_info{};
    descriptor_pool_info.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    descriptor_pool_info.maxSets = 2;
    descriptor_pool_info.poolSizeCount = 1;
    descriptor_pool_info.pPoolSizes = &descriptor_pool_size;
    if (impl_->create_descriptor_pool(
            impl_->device, &descriptor_pool_info, nullptr,
            &impl_->descriptor_pool) != VK_SUCCESS) {
        error = "cannot create Vulkan scanout descriptor pool";
        shutdown();
        return false;
    }
    VkDescriptorSetAllocateInfo descriptor_allocate{};
    descriptor_allocate.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptor_allocate.descriptorPool = impl_->descriptor_pool;
    VkDescriptorSetLayout descriptor_layouts[] = {
        impl_->descriptor_set_layout, impl_->descriptor_set_layout
    };
    VkDescriptorSet descriptor_sets[] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    descriptor_allocate.descriptorSetCount = 2;
    descriptor_allocate.pSetLayouts = descriptor_layouts;
    if (impl_->allocate_descriptor_sets(
            impl_->device, &descriptor_allocate,
            descriptor_sets) != VK_SUCCESS) {
        error = "cannot allocate Vulkan scanout descriptor set";
        shutdown();
        return false;
    }
    impl_->descriptor_set = descriptor_sets[0];
    impl_->primitive_descriptor_set = descriptor_sets[1];
    VkDescriptorBufferInfo pixel_descriptor{};
    pixel_descriptor.buffer = impl_->pixel_buffer;
    pixel_descriptor.offset = 0;
    pixel_descriptor.range = impl_->pixel_capacity;
    VkWriteDescriptorSet pixel_write{};
    pixel_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    pixel_write.dstSet = impl_->descriptor_set;
    pixel_write.dstBinding = 0;
    pixel_write.descriptorCount = 1;
    pixel_write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    pixel_write.pBufferInfo = &pixel_descriptor;
    impl_->update_descriptor_sets(
        impl_->device, 1, &pixel_write, 0, nullptr);
    VkDescriptorBufferInfo raw_vram_descriptor{};
    raw_vram_descriptor.buffer = impl_->raw_vram_buffer;
    raw_vram_descriptor.offset = 0;
    raw_vram_descriptor.range = impl_->pixel_capacity;
    VkWriteDescriptorSet raw_vram_write = pixel_write;
    raw_vram_write.dstSet = impl_->primitive_descriptor_set;
    raw_vram_write.pBufferInfo = &raw_vram_descriptor;
    impl_->update_descriptor_sets(
        impl_->device, 1, &raw_vram_write, 0, nullptr);

    VkCommandPoolCreateInfo command_pool_info{};
    command_pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    command_pool_info.queueFamilyIndex = impl_->queue_family;
    command_pool_info.flags =
        VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (impl_->create_command_pool(
            impl_->device, &command_pool_info, nullptr,
            &impl_->command_pool) != VK_SUCCESS) {
        error = "cannot create Vulkan command pool";
        shutdown();
        return false;
    }
    impl_->command_buffers.resize(swapchain_image_count);
    VkCommandBufferAllocateInfo command_allocate{};
    command_allocate.sType =
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_allocate.commandPool = impl_->command_pool;
    command_allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_allocate.commandBufferCount = swapchain_image_count;
    if (impl_->allocate_command_buffers(
            impl_->device, &command_allocate,
            impl_->command_buffers.data()) != VK_SUCCESS) {
        error = "cannot allocate Vulkan presentation command buffers";
        shutdown();
        return false;
    }
    VkCommandBufferAllocateInfo primitive_command_allocate =
        command_allocate;
    primitive_command_allocate.commandBufferCount = 1;
    if (impl_->allocate_command_buffers(
            impl_->device, &primitive_command_allocate,
            &impl_->primitive_command_buffer) != VK_SUCCESS) {
        error = "cannot allocate Vulkan primitive command buffer";
        shutdown();
        return false;
    }
    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    if (impl_->create_semaphore(
            impl_->device, &semaphore_info, nullptr,
            &impl_->image_available) != VK_SUCCESS ||
        impl_->create_semaphore(
            impl_->device, &semaphore_info, nullptr,
            &impl_->render_finished) != VK_SUCCESS ||
        impl_->create_fence(
            impl_->device, &fence_info, nullptr,
            &impl_->in_flight) != VK_SUCCESS) {
        error = "cannot create Vulkan presentation synchronization";
        shutdown();
        return false;
    }
    error.clear();
    return true;
}

bool VulkanSwapchainRuntime::present(std::string& error)
{
    error = "Vulkan presentation requires RGBA framebuffer input";
    return false;
}

bool VulkanSwapchainRuntime::submit_draw(
    const GraphicsCommand& command,
    std::uint16_t* vram,
    std::string& error)
{
    VulkanPrimitiveBatch batch = build_vulkan_primitive_batch(command);
    if (!can_vulkan_render_primitive(command) ||
        impl_->primitive_command_buffer == VK_NULL_HANDLE ||
        impl_->pixel_mapping == nullptr ||
        impl_->raw_vram_mapping == nullptr ||
        impl_->vertex_mapping == nullptr ||
        vram == nullptr) {
        error = "Vulkan direct rasterization unsupported for primitive";
        return false;
    }
    if (impl_->wait_for_fences(
            impl_->device, 1, &impl_->in_flight, VK_TRUE, UINT64_MAX) !=
        VK_SUCCESS) {
        error = "cannot synchronize Vulkan before primitive draw";
        return false;
    }
    std::uint32_t* upload =
        static_cast<std::uint32_t*>(impl_->pixel_mapping);
    for (std::size_t index = 0; index < 1024u * 512u; ++index) {
        const std::uint16_t pixel = vram[index];
        upload[index] =
            ((pixel & 31u) * 255u / 31u) |
            ((((pixel >> 5u) & 31u) * 255u / 31u) << 8u) |
            ((((pixel >> 10u) & 31u) * 255u / 31u) << 16u) |
            ((pixel & 0x8000u) != 0u ? 0xff000000u : 0u);
    }
    std::uint32_t* raw_upload =
        static_cast<std::uint32_t*>(impl_->raw_vram_mapping);
    for (std::size_t index = 0; index < 1024u * 512u; index += 2u) {
        raw_upload[index / 2u] =
            static_cast<std::uint32_t>(vram[index]) |
            (static_cast<std::uint32_t>(vram[index + 1u]) << 16u);
    }
    VulkanPrimitiveVertex* vertices =
        static_cast<VulkanPrimitiveVertex*>(impl_->vertex_mapping) + 3u;
    for (std::size_t index = 0; index < batch.vertices.size(); ++index) {
        vertices[index] = batch.vertices[index];
        vertices[index].x = vertices[index].x / 512.0f - 1.0f;
        vertices[index].y = vertices[index].y / 256.0f - 1.0f;
    }
    VkCommandBuffer command_buffer = impl_->primitive_command_buffer;
    if (impl_->reset_command_buffer(command_buffer, 0) != VK_SUCCESS) {
        error = "cannot reset Vulkan primitive command buffer";
        return false;
    }
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (impl_->begin_command_buffer(command_buffer, &begin_info) !=
        VK_SUCCESS) {
        error = "cannot begin Vulkan primitive command buffer";
        return false;
    }
    const VkImageSubresourceRange color_range = {
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1
    };
    VkImageMemoryBarrier upload_barrier{};
    upload_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    upload_barrier.srcAccessMask =
        impl_->primitive_image_initialized
            ? VK_ACCESS_TRANSFER_READ_BIT : 0u;
    upload_barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    upload_barrier.oldLayout =
        impl_->primitive_image_initialized
            ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
            : VK_IMAGE_LAYOUT_UNDEFINED;
    upload_barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    upload_barrier.image = impl_->primitive_image;
    upload_barrier.subresourceRange = color_range;
    impl_->cmd_pipeline_barrier(
        command_buffer,
        impl_->primitive_image_initialized
            ? VK_PIPELINE_STAGE_TRANSFER_BIT
            : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
        1, &upload_barrier);
    VkBufferImageCopy upload_copy{};
    upload_copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    upload_copy.imageSubresource.layerCount = 1;
    upload_copy.imageExtent = {1024u, 512u, 1u};
    impl_->cmd_copy_buffer_to_image(
        command_buffer, impl_->pixel_buffer, impl_->primitive_image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &upload_copy);
    VkImageMemoryBarrier draw_barrier = upload_barrier;
    draw_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    draw_barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    draw_barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    draw_barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    impl_->cmd_pipeline_barrier(
        command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr,
        0, nullptr, 1, &draw_barrier);
    VkRenderPassBeginInfo render_begin{};
    render_begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    render_begin.renderPass = impl_->primitive_render_pass;
    render_begin.framebuffer = impl_->primitive_framebuffer;
    render_begin.renderArea.extent = {1024u, 512u};
    impl_->cmd_begin_render_pass(
        command_buffer, &render_begin, VK_SUBPASS_CONTENTS_INLINE);
    impl_->cmd_bind_pipeline(
        command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
        batch.line
            ? impl_->primitive_offscreen_line_pipeline
            : impl_->primitive_triangle_pipeline);
    impl_->cmd_bind_descriptor_sets(
        command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
        impl_->primitive_pipeline_layout, 0, 1,
        &impl_->primitive_descriptor_set, 0, nullptr);
    const auto texture_mode =
        command.state.texture_mode == GraphicsTexturePageMode::Clut4 ? 0 :
        command.state.texture_mode == GraphicsTexturePageMode::Clut8 ? 1 :
        command.state.texture_mode == GraphicsTexturePageMode::Direct15 ? 2 :
        static_cast<std::int32_t>(0);
    const std::int32_t draw_state[] = {
        texture_mode,
        command.state.texture_page_x,
        command.state.texture_page_y,
        command.clut,
        static_cast<std::int32_t>(command.state.blend_mode),
        command.state.check_mask_on_draw ? 1 : 0,
        command.state.set_mask_on_draw ? 1 : 0,
        command.textured ? 1 : 0,
        command.raw_texture ? 1 : 0,
        command.state.dithering ? 1 : 0,
        static_cast<std::int32_t>(command.state.texture_window.x),
        static_cast<std::int32_t>(command.state.texture_window.y),
        static_cast<std::int32_t>(command.state.texture_window.width),
        static_cast<std::int32_t>(command.state.texture_window.height),
        command.semi_transparent ? 1 : 0
    };
    impl_->cmd_push_constants(
        command_buffer, impl_->primitive_pipeline_layout,
        VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(draw_state), draw_state);
    const VkDeviceSize vertex_offset = 3u * sizeof(VulkanPrimitiveVertex);
    impl_->cmd_bind_vertex_buffers(
        command_buffer, 0, 1, &impl_->vertex_buffer, &vertex_offset);
    const VkViewport viewport = {
        0.0f, 0.0f, 1024.0f, 512.0f, 0.0f, 1.0f
    };
    impl_->cmd_set_viewport(command_buffer, 0, 1, &viewport);
    VkRect2D scissor{};
    scissor.offset = {
        static_cast<std::int32_t>(command.state.draw_area.x),
        static_cast<std::int32_t>(command.state.draw_area.y)
    };
    scissor.extent = {
        command.state.draw_area.width, command.state.draw_area.height
    };
    impl_->cmd_set_scissor(command_buffer, 0, 1, &scissor);
    impl_->cmd_draw(
        command_buffer, static_cast<std::uint32_t>(batch.vertices.size()),
        1, 0, 0);
    impl_->cmd_end_render_pass(command_buffer);
    VkImageMemoryBarrier readback_barrier = draw_barrier;
    readback_barrier.srcAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    readback_barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    readback_barrier.oldLayout =
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    readback_barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    impl_->cmd_pipeline_barrier(
        command_buffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
        1, &readback_barrier);
    VkBufferImageCopy readback_copy{};
    readback_copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    readback_copy.imageSubresource.layerCount = 1;
    readback_copy.imageExtent = {1024u, 512u, 1u};
    impl_->cmd_copy_image_to_buffer(
        command_buffer, impl_->primitive_image,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, impl_->pixel_buffer,
        1, &readback_copy);
    if (impl_->end_command_buffer(command_buffer) != VK_SUCCESS) {
        error = "cannot end Vulkan primitive command buffer";
        return false;
    }
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command_buffer;
    if (impl_->queue_submit(
            impl_->present_queue, 1, &submit, VK_NULL_HANDLE) != VK_SUCCESS ||
        impl_->queue_wait_idle(impl_->present_queue) != VK_SUCCESS) {
        error = "cannot execute Vulkan primitive draw";
        return false;
    }
    impl_->primitive_image_initialized = true;
    for (std::size_t index = 0; index < 1024u * 512u; ++index) {
        const std::uint32_t pixel = upload[index];
        const std::uint16_t r =
            static_cast<std::uint16_t>(((pixel & 255u) + 4u) * 31u / 255u);
        const std::uint16_t g =
            static_cast<std::uint16_t>((((pixel >> 8u) & 255u) + 4u) *
                                       31u / 255u);
        const std::uint16_t b =
            static_cast<std::uint16_t>((((pixel >> 16u) & 255u) + 4u) *
                                       31u / 255u);
        vram[index] = static_cast<std::uint16_t>(
            r | (g << 5u) | (b << 10u) |
            ((pixel & 0xff000000u) >= 0x80000000u ? 0x8000u : 0u));
    }
    error.clear();
    return true;
}

bool VulkanSwapchainRuntime::present(
    const std::uint32_t* rgba,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (impl_->device == VK_NULL_HANDLE ||
        impl_->swapchain == VK_NULL_HANDLE ||
        impl_->present_queue == VK_NULL_HANDLE) {
        error = "Vulkan swapchain is not initialized";
        return false;
    }
    if (rgba == nullptr || width == 0u || height == 0u) {
        error = "Vulkan presentation framebuffer is empty";
        return false;
    }
    const std::uint64_t pixel_count =
        static_cast<std::uint64_t>(width) * height;
    const std::uint64_t byte_count = pixel_count * sizeof(std::uint32_t);
    if (byte_count > impl_->pixel_capacity ||
        impl_->pixel_mapping == nullptr) {
        error = "Vulkan presentation framebuffer exceeds pixel buffer";
        return false;
    }
    if (impl_->wait_for_fences(
            impl_->device, 1, &impl_->in_flight, VK_TRUE, UINT64_MAX) !=
        VK_SUCCESS) {
        error = "cannot synchronize Vulkan presentation";
        return false;
    }
    impl_->submission_pending = false;
    std::memcpy(impl_->pixel_mapping, rgba,
                static_cast<std::size_t>(byte_count));
    std::uint32_t image_index = 0;
    VkResult acquire = impl_->acquire_next_image(
        impl_->device,
        impl_->swapchain,
        UINT64_MAX,
        impl_->image_available,
        VK_NULL_HANDLE,
        &image_index);
    if (acquire != VK_SUCCESS &&
        acquire != VK_SUBOPTIMAL_KHR) {
        error = "cannot acquire Vulkan swapchain image";
        return false;
    }
    if (image_index >= impl_->command_buffers.size() ||
        image_index >= impl_->framebuffers.size()) {
        error = "Vulkan swapchain image index is out of range";
        return false;
    }
    VkCommandBuffer command_buffer = impl_->command_buffers[image_index];
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (impl_->begin_command_buffer(command_buffer, &begin_info) != VK_SUCCESS) {
        error = "cannot begin Vulkan presentation command buffer";
        return false;
    }
    VkClearValue clear_value{};
    clear_value.color = {{0.015f, 0.015f, 0.03f, 1.0f}};
    VkRenderPassBeginInfo render_begin{};
    render_begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    render_begin.renderPass = impl_->render_pass;
    render_begin.framebuffer = impl_->framebuffers[image_index];
    render_begin.renderArea.extent = impl_->extent;
    render_begin.clearValueCount = 1;
    render_begin.pClearValues = &clear_value;
    impl_->cmd_begin_render_pass(
        command_buffer, &render_begin, VK_SUBPASS_CONTENTS_INLINE);
    impl_->cmd_bind_pipeline(
        command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->pipeline);
    impl_->cmd_bind_descriptor_sets(
        command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
        impl_->pipeline_layout, 0, 1, &impl_->descriptor_set, 0, nullptr);
    const std::int32_t scanout[] = {
        static_cast<std::int32_t>(width),
        static_cast<std::int32_t>(height),
        static_cast<std::int32_t>(impl_->extent.width),
        static_cast<std::int32_t>(impl_->extent.height)
    };
    impl_->cmd_push_constants(
        command_buffer, impl_->pipeline_layout,
        VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(scanout), scanout);
    const VkDeviceSize offset = 0;
    impl_->cmd_bind_vertex_buffers(
        command_buffer, 0, 1, &impl_->vertex_buffer, &offset);
    impl_->cmd_draw(command_buffer, 3, 1, 0, 0);
    impl_->cmd_end_render_pass(command_buffer);
    if (impl_->end_command_buffer(command_buffer) != VK_SUCCESS) {
        error = "cannot end Vulkan presentation command buffer";
        return false;
    }
    const VkPipelineStageFlags wait_stage =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &impl_->image_available;
    submit.pWaitDstStageMask = &wait_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command_buffer;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &impl_->render_finished;
    if (impl_->reset_fences(
            impl_->device, 1, &impl_->in_flight) != VK_SUCCESS) {
        error = "cannot reset Vulkan presentation fence";
        return false;
    }
    if (impl_->queue_submit(
            impl_->present_queue, 1, &submit, impl_->in_flight) !=
        VK_SUCCESS) {
        error = "cannot submit Vulkan presentation commands";
        return false;
    }
    impl_->submission_pending = true;
    VkPresentInfoKHR present_info{};
    present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present_info.swapchainCount = 1;
    present_info.pSwapchains = &impl_->swapchain;
    present_info.pImageIndices = &image_index;
    present_info.waitSemaphoreCount = 1;
    present_info.pWaitSemaphores = &impl_->render_finished;
    VkResult present = impl_->queue_present(
        impl_->present_queue,
        &present_info);
    if (present != VK_SUCCESS &&
        present != VK_SUBOPTIMAL_KHR) {
        error = "cannot present Vulkan swapchain image";
        return false;
    }
    error.clear();
    return true;
}

void VulkanSwapchainRuntime::shutdown()
{
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->in_flight != VK_NULL_HANDLE &&
        impl_->wait_for_fences != nullptr &&
        impl_->submission_pending) {
        impl_->wait_for_fences(
            impl_->device, 1, &impl_->in_flight, VK_TRUE, UINT64_MAX);
    }
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->destroy_semaphore != nullptr) {
        if (impl_->image_available != VK_NULL_HANDLE) {
            impl_->destroy_semaphore(
                impl_->device, impl_->image_available, nullptr);
        }
        if (impl_->render_finished != VK_NULL_HANDLE) {
            impl_->destroy_semaphore(
                impl_->device, impl_->render_finished, nullptr);
        }
    }
    impl_->image_available = VK_NULL_HANDLE;
    impl_->render_finished = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->in_flight != VK_NULL_HANDLE &&
        impl_->destroy_fence != nullptr) {
        impl_->destroy_fence(impl_->device, impl_->in_flight, nullptr);
    }
    impl_->in_flight = VK_NULL_HANDLE;
    impl_->submission_pending = false;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->command_pool != VK_NULL_HANDLE &&
        impl_->free_command_buffers != nullptr &&
        !impl_->command_buffers.empty()) {
        impl_->free_command_buffers(
            impl_->device, impl_->command_pool,
            static_cast<std::uint32_t>(impl_->command_buffers.size()),
            impl_->command_buffers.data());
    }
    impl_->command_buffers.clear();
    if (impl_->primitive_command_buffer != VK_NULL_HANDLE &&
        impl_->command_pool != VK_NULL_HANDLE &&
        impl_->free_command_buffers != nullptr &&
        impl_->device != VK_NULL_HANDLE) {
        impl_->free_command_buffers(
            impl_->device, impl_->command_pool, 1,
            &impl_->primitive_command_buffer);
    }
    impl_->primitive_command_buffer = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->command_pool != VK_NULL_HANDLE &&
        impl_->destroy_command_pool != nullptr) {
        impl_->destroy_command_pool(
            impl_->device, impl_->command_pool, nullptr);
    }
    impl_->command_pool = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->descriptor_pool != VK_NULL_HANDLE &&
        impl_->destroy_descriptor_pool != nullptr) {
        impl_->destroy_descriptor_pool(
            impl_->device, impl_->descriptor_pool, nullptr);
    }
    impl_->descriptor_pool = VK_NULL_HANDLE;
    impl_->descriptor_set = VK_NULL_HANDLE;
    impl_->primitive_descriptor_set = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->raw_vram_buffer != VK_NULL_HANDLE &&
        impl_->destroy_buffer != nullptr) {
        if (impl_->raw_vram_mapping != nullptr &&
            impl_->unmap_memory != nullptr) {
            impl_->unmap_memory(impl_->device, impl_->raw_vram_memory);
        }
        impl_->destroy_buffer(
            impl_->device, impl_->raw_vram_buffer, nullptr);
    }
    impl_->raw_vram_mapping = nullptr;
    impl_->raw_vram_buffer = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->raw_vram_memory != VK_NULL_HANDLE &&
        impl_->free_memory != nullptr) {
        impl_->free_memory(impl_->device, impl_->raw_vram_memory, nullptr);
    }
    impl_->raw_vram_memory = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->pixel_buffer != VK_NULL_HANDLE &&
        impl_->destroy_buffer != nullptr) {
        if (impl_->pixel_mapping != nullptr &&
            impl_->unmap_memory != nullptr) {
            impl_->unmap_memory(impl_->device, impl_->pixel_memory);
        }
        impl_->destroy_buffer(impl_->device, impl_->pixel_buffer, nullptr);
    }
    impl_->pixel_mapping = nullptr;
    impl_->pixel_buffer = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->pixel_memory != VK_NULL_HANDLE &&
        impl_->free_memory != nullptr) {
        impl_->free_memory(impl_->device, impl_->pixel_memory, nullptr);
    }
    impl_->pixel_memory = VK_NULL_HANDLE;
    impl_->pixel_capacity = 0;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->vertex_buffer != VK_NULL_HANDLE &&
        impl_->destroy_buffer != nullptr) {
        impl_->destroy_buffer(impl_->device, impl_->vertex_buffer, nullptr);
    }
    impl_->vertex_buffer = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->vertex_memory != VK_NULL_HANDLE &&
        impl_->free_memory != nullptr) {
        impl_->free_memory(impl_->device, impl_->vertex_memory, nullptr);
    }
    impl_->vertex_memory = VK_NULL_HANDLE;
    impl_->vertex_mapping = nullptr;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->destroy_pipeline != nullptr) {
        if (impl_->pipeline != VK_NULL_HANDLE) {
            impl_->destroy_pipeline(impl_->device, impl_->pipeline, nullptr);
        }
        if (impl_->primitive_triangle_pipeline != VK_NULL_HANDLE) {
            impl_->destroy_pipeline(
                impl_->device, impl_->primitive_triangle_pipeline, nullptr);
        }
        if (impl_->primitive_offscreen_line_pipeline != VK_NULL_HANDLE) {
            impl_->destroy_pipeline(
                impl_->device, impl_->primitive_offscreen_line_pipeline,
                nullptr);
        }
    }
    impl_->pipeline = VK_NULL_HANDLE;
    impl_->primitive_triangle_pipeline = VK_NULL_HANDLE;
    impl_->primitive_offscreen_line_pipeline = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->destroy_shader_module != nullptr) {
        if (impl_->vertex_shader != VK_NULL_HANDLE) {
            impl_->destroy_shader_module(
                impl_->device, impl_->vertex_shader, nullptr);
        }
        if (impl_->fragment_shader != VK_NULL_HANDLE) {
            impl_->destroy_shader_module(
                impl_->device, impl_->fragment_shader, nullptr);
        }
        if (impl_->primitive_fragment_shader != VK_NULL_HANDLE) {
            impl_->destroy_shader_module(
                impl_->device, impl_->primitive_fragment_shader, nullptr);
        }
        if (impl_->primitive_vertex_shader != VK_NULL_HANDLE) {
            impl_->destroy_shader_module(
                impl_->device, impl_->primitive_vertex_shader, nullptr);
        }
    }
    impl_->vertex_shader = VK_NULL_HANDLE;
    impl_->fragment_shader = VK_NULL_HANDLE;
    impl_->primitive_fragment_shader = VK_NULL_HANDLE;
    impl_->primitive_vertex_shader = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->pipeline_layout != VK_NULL_HANDLE &&
        impl_->destroy_pipeline_layout != nullptr) {
        impl_->destroy_pipeline_layout(
            impl_->device, impl_->pipeline_layout, nullptr);
    }
    impl_->pipeline_layout = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->primitive_pipeline_layout != VK_NULL_HANDLE &&
        impl_->destroy_pipeline_layout != nullptr) {
        impl_->destroy_pipeline_layout(
            impl_->device, impl_->primitive_pipeline_layout, nullptr);
    }
    impl_->primitive_pipeline_layout = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->descriptor_set_layout != VK_NULL_HANDLE &&
        impl_->destroy_descriptor_set_layout != nullptr) {
        impl_->destroy_descriptor_set_layout(
            impl_->device, impl_->descriptor_set_layout, nullptr);
    }
    impl_->descriptor_set_layout = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->destroy_framebuffer != nullptr) {
        for (VkFramebuffer framebuffer : impl_->framebuffers) {
            impl_->destroy_framebuffer(
                impl_->device, framebuffer, nullptr);
        }
        if (impl_->primitive_framebuffer != VK_NULL_HANDLE) {
            impl_->destroy_framebuffer(
                impl_->device, impl_->primitive_framebuffer, nullptr);
        }
    }
    impl_->framebuffers.clear();
    impl_->primitive_framebuffer = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->render_pass != VK_NULL_HANDLE &&
        impl_->destroy_render_pass != nullptr) {
        impl_->destroy_render_pass(
            impl_->device, impl_->render_pass, nullptr);
    }
    impl_->render_pass = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->primitive_render_pass != VK_NULL_HANDLE &&
        impl_->destroy_render_pass != nullptr) {
        impl_->destroy_render_pass(
            impl_->device, impl_->primitive_render_pass, nullptr);
    }
    impl_->primitive_render_pass = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->primitive_image_view != VK_NULL_HANDLE &&
        impl_->destroy_image_view != nullptr) {
        impl_->destroy_image_view(
            impl_->device, impl_->primitive_image_view, nullptr);
    }
    impl_->primitive_image_view = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->primitive_image != VK_NULL_HANDLE &&
        impl_->destroy_image != nullptr) {
        impl_->destroy_image(
            impl_->device, impl_->primitive_image, nullptr);
    }
    impl_->primitive_image = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->primitive_image_memory != VK_NULL_HANDLE &&
        impl_->free_memory != nullptr) {
        impl_->free_memory(
            impl_->device, impl_->primitive_image_memory, nullptr);
    }
    impl_->primitive_image_memory = VK_NULL_HANDLE;
    impl_->primitive_image_initialized = false;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->destroy_image_view != nullptr) {
        for (VkImageView view : impl_->image_views) {
            impl_->destroy_image_view(impl_->device, view, nullptr);
        }
    }
    impl_->image_views.clear();
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->swapchain != VK_NULL_HANDLE &&
        impl_->destroy_swapchain != nullptr) {
        impl_->destroy_swapchain(impl_->device, impl_->swapchain, nullptr);
    }
    impl_->swapchain = VK_NULL_HANDLE;
    if (impl_->device != VK_NULL_HANDLE &&
        impl_->destroy_device != nullptr) {
        impl_->destroy_device(impl_->device, nullptr);
    }
    impl_->device = VK_NULL_HANDLE;
    if (impl_->instance != VK_NULL_HANDLE &&
        impl_->surface != VK_NULL_HANDLE &&
        impl_->destroy_surface != nullptr) {
        impl_->destroy_surface(
            impl_->instance,
            impl_->surface,
            nullptr);
    }
    impl_->surface = VK_NULL_HANDLE;
    if (impl_->instance != VK_NULL_HANDLE &&
        impl_->debug_messenger != VK_NULL_HANDLE &&
        impl_->destroy_debug_messenger != nullptr) {
        impl_->destroy_debug_messenger(
            impl_->instance, impl_->debug_messenger, nullptr);
    }
    impl_->debug_messenger = VK_NULL_HANDLE;
    if (impl_->instance != VK_NULL_HANDLE &&
        impl_->destroy_instance != nullptr) {
        impl_->destroy_instance(impl_->instance, nullptr);
    }
    impl_->instance = VK_NULL_HANDLE;
    if (impl_->window != nullptr) {
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
    }
    SDL_Vulkan_UnloadLibrary();
}

}
