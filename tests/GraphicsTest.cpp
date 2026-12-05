#include "gpu/Graphics.h"
#include "host/GpuRenderer.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

int main()
{
    try {
        anyps1::VulkanSwapchainRuntime vulkan_runtime;
        std::string vulkan_error;
        if (vulkan_runtime.present(vulkan_error)) {
            throw std::runtime_error("uninitialized Vulkan swapchain unexpectedly presented");
        }
        const std::vector<std::uint32_t> gp1{
            0x03000000u,
            0x05010040u,
            0x07000000u
        };
        const std::vector<std::uint32_t> gp0{
            0x20FFFFFFu,
            0x00000010u,
            0x00100000u,
            0x00100010u
        };

        const anyps1::GraphicsIr graphics =
            anyps1::lower_gp0_gp1(gp0, gp1);
        if (graphics.commands.size() != 4 ||
            graphics.display_width != 320 ||
            graphics.display_height != 240) {
            throw std::runtime_error("unexpected graphics IR");
        }
        const anyps1::GraphicsIr pal_graphics =
            anyps1::lower_gp0_gp1({}, {0x0800000Bu});
        const anyps1::GraphicsIr ntsc_interlaced_graphics =
            anyps1::lower_gp0_gp1({}, {0x08000036u});
        if (pal_graphics.display_width != 640u ||
            pal_graphics.display_height != 240u ||
            ntsc_interlaced_graphics.display_width != 512u ||
            ntsc_interlaced_graphics.display_height != 480u) {
            throw std::runtime_error(
                "PAL and NTSC GPU display modes lowered incorrectly");
        }
        const anyps1::GraphicsIr primitive_graphics =
            anyps1::lower_gp0_gp1(
                {
                    0x38FF0000u,
                    0x00000000u,
                    0x0000FF00u,
                    0x00000010u,
                    0x00FF0000u,
                    0x00100010u,
                    0x00FFFFFFu,
                    0x00100000u,
                    0x70808080u,
                    0x00200020u
                },
                {});
        if (primitive_graphics.commands.size() != 2u ||
            primitive_graphics.commands[0].primitive !=
                anyps1::GraphicsPrimitive::Polygon ||
            primitive_graphics.commands[0].vertices.size() != 4u ||
            primitive_graphics.commands[1].primitive !=
                anyps1::GraphicsPrimitive::Sprite ||
            primitive_graphics.commands[1].rect.width != 8u ||
            primitive_graphics.commands[1].rect.height != 8u) {
            throw std::runtime_error(
                "GP0 quad/sprite resource plan semantics diverged");
        }

        const anyps1::VulkanResourcePlan plan =
            anyps1::lower_graphics_ir_to_vulkan(
                graphics, anyps1::VulkanBackendPlatform::Linux);
        if (plan.framebuffer_width != 320 ||
            plan.pipeline_primitives.size() != 1) {
            throw std::runtime_error("unexpected Vulkan resource plan");
        }
        const anyps1::VulkanResourcePlan windows_plan =
            anyps1::lower_graphics_ir_to_vulkan(
                graphics, anyps1::VulkanBackendPlatform::Windows);
        if (windows_plan.framebuffer_width != plan.framebuffer_width ||
            windows_plan.framebuffer_height != plan.framebuffer_height ||
            windows_plan.pipeline_primitives != plan.pipeline_primitives ||
            windows_plan.transfer_word_offsets != plan.transfer_word_offsets ||
            windows_plan.transfer_directions != plan.transfer_directions ||
            windows_plan.dithering != plan.dithering ||
            windows_plan.display_mode != plan.display_mode ||
            windows_plan.draw_area.x != plan.draw_area.x ||
            windows_plan.draw_area.y != plan.draw_area.y ||
            windows_plan.draw_area.width != plan.draw_area.width ||
            windows_plan.draw_area.height != plan.draw_area.height ||
            windows_plan.texture_window.x != plan.texture_window.x ||
            windows_plan.texture_window.y != plan.texture_window.y ||
            windows_plan.texture_window.width != plan.texture_window.width ||
            windows_plan.texture_window.height != plan.texture_window.height) {
            throw std::runtime_error(
                "Linux and Windows GPU resource plans differ");
        }
        const anyps1::VulkanPresentationResourcePlan presentation =
            anyps1::lower_vulkan_presentation_resources(3u);
        if (presentation.framebuffer_count != 3u ||
            presentation.shader_stage_count != 2u ||
            presentation.pipeline_count != 1u ||
            presentation.command_pool_count != 1u ||
            presentation.vertex_buffer_count != 1u ||
            presentation.pixel_buffer_count != 1u ||
            presentation.descriptor_set_count != 2u ||
            presentation.primitive_pipeline_count != 2u ||
            presentation.primitive_buffer_count != 2u ||
            presentation.synchronization_object_count != 3u) {
            throw std::runtime_error(
                "Vulkan presentation resource setup plan is incomplete");
        }

        const anyps1::GraphicsPrimitive primitives[] = {
            anyps1::GraphicsPrimitive::Polygon,
            anyps1::GraphicsPrimitive::TexturedPolygon,
            anyps1::GraphicsPrimitive::Sprite,
            anyps1::GraphicsPrimitive::Rectangle,
            anyps1::GraphicsPrimitive::Line,
            anyps1::GraphicsPrimitive::Framebuffer
        };
        std::vector<anyps1::SpirvShader> primitive_shaders;
        for (const anyps1::GraphicsPrimitive primitive : primitives) {
            const anyps1::SpirvShader shader =
                anyps1::emit_spirv_shader(primitive, true, true);
            if (!anyps1::validate_spirv_words(shader.words)) {
                throw std::runtime_error("invalid generated SPIR-V module");
            }
            primitive_shaders.push_back(shader);

            std::filesystem::path spv_directory =
                std::filesystem::temp_directory_path();
            const std::string path =
                (spv_directory /
                 ("anyps1-" + anyps1::graphics_primitive_name(primitive) + ".spv"))
                    .string();
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output.write(
                reinterpret_cast<const char*>(shader.words.data()),
                static_cast<std::streamsize>(shader.words.size() * sizeof(std::uint32_t)));
            if (!output) throw std::runtime_error("cannot write SPIR-V module");
            output.close();

            if (std::system(nullptr) != 0) {
                const char* validator = std::getenv("SPIRV_VAL_EXECUTABLE");
                if (validator != nullptr && validator[0] != '\0'
                    && std::string(validator).find("-NOTFOUND") == std::string::npos) {
                    const std::string validate = std::string("\"") + validator +
                        "\" \"" + path + "\"";
                    if (std::system(validate.c_str()) != 0) {
                        throw std::runtime_error("spirv-val rejected generated shader");
                    }
                }
                const char* optimizer = std::getenv("SPIRV_OPT_EXECUTABLE");
                if (optimizer != nullptr && optimizer[0] != '\0'
                    && std::string(optimizer).find("-NOTFOUND") == std::string::npos) {
                    const std::string optimized =
                        (std::filesystem::temp_directory_path() /
                         ("anyps1-" + anyps1::graphics_primitive_name(primitive) +
                          "-opt.spv"))
                            .string();
                    const std::string optimize = std::string("\"") + optimizer +
                        "\" \"" + path + "\" -O -o \"" + optimized + "\"";
                    if (std::system(optimize.c_str()) != 0) {
                        throw std::runtime_error("spirv-opt failed to optimize generated shader");
                    }
                    std::remove(optimized.c_str());
                }
            }
            std::remove(path.c_str());
        }
        if (primitive_shaders.size() != 6u) {
            throw std::runtime_error("missing primitive-specific SPIR-V modules");
        }
        for (std::size_t index = 1u; index < primitive_shaders.size(); ++index) {
            if (primitive_shaders[index].words ==
                primitive_shaders[index - 1u].words) {
                throw std::runtime_error("primitive SPIR-V modules are identical");
            }
        }

        const anyps1::GraphicsIr state_graphics = anyps1::lower_gp0_gp1(
            {
                0xE2000000u,
                0xE3002000u,
                0xE4000100u,
                0xA0000000u,
                0x00000010u,
                0x00020002u,
                0xFFFFFFFFu,
                0x12345678u,
                0xC0000000u,
                0x00000010u,
                0x00020002u
            },
            {
                0x03000000u,
                0x04000002u,
                0x05010040u,
                0x07000008u
            });
        if (!state_graphics.state.display_enabled ||
            state_graphics.state.dma_direction != 2u ||
            state_graphics.commands.empty()) {
            throw std::runtime_error("GPU state payload lowering failed");
        }
        bool host_to_vram = false;
        bool vram_to_host = false;
        for (const anyps1::GraphicsCommand& command : state_graphics.commands) {
            host_to_vram |=
                command.transfer_direction ==
                anyps1::GraphicsVramTransferDirection::HostToVram;
            vram_to_host |=
                command.transfer_direction ==
                anyps1::GraphicsVramTransferDirection::VramToHost;
        }
        if (!host_to_vram || !vram_to_host) {
            throw std::runtime_error("GPU VRAM transfer directions were not modeled");
        }
        const anyps1::GraphicsIr command_state =
            anyps1::lower_gp0_gp1(
                {
                    0xE1001E81u,
                    0xE2082041u,
                    0xE3001C05u,
                    0xE4002C09u,
                    0xE50007FEu,
                    0xE6000003u
                },
                {});
        if (!command_state.state.dithering ||
            !command_state.state.draw_to_display_area ||
            !command_state.state.texture_rectangle_disable ||
            !command_state.state.texture_x_flip ||
            !command_state.state.set_mask_on_draw ||
            !command_state.state.check_mask_on_draw ||
            command_state.state.texture_window.x != 8u ||
            command_state.state.texture_window.y != 16u ||
            command_state.state.texture_window.width != 64u ||
            command_state.state.texture_window.height != 128u ||
            command_state.state.draw_area.x != 5u ||
            command_state.state.draw_area.y != 7u ||
            command_state.state.draw_area.width != 5u ||
            command_state.state.draw_area.height != 5u ||
            command_state.state.draw_offset_x != -2 ||
            command_state.state.draw_offset_y != 0) {
            throw std::runtime_error(
                "GP0 E1-E6 command state lowering is incorrect");
        }
        const anyps1::GraphicsIr polyline =
            anyps1::lower_gp0_gp1(
                {
                    0x48FF0000u,
                    0x00010000u,
                    0x00020001u,
                    0x00030002u,
                    0x55555555u
                },
                {});
        if (polyline.commands.size() != 1u ||
            polyline.commands[0].primitive !=
                anyps1::GraphicsPrimitive::Line ||
            polyline.commands[0].vertices.size() != 3u) {
            throw std::runtime_error("GP0 polyline IR lowering is incorrect");
        }
        const anyps1::GraphicsIr zero_read =
            anyps1::lower_gp0_gp1(
                {0xC0000000u, 0x00000000u, 0x00000000u}, {});
        const anyps1::GraphicsIr zero_copy =
            anyps1::lower_gp0_gp1(
                {0x80000000u, 0x00000000u, 0x00100010u,
                 0x00000000u}, {});
        if (zero_read.commands[0].rect.width != 1024u ||
            zero_read.commands[0].rect.height != 512u ||
            zero_read.commands[0].third != 262144u ||
            zero_copy.commands[0].rect.width != 1024u ||
            zero_copy.commands[0].rect.height != 512u ||
            zero_copy.commands[0].first != 0u ||
            zero_copy.commands[0].second != 0x00100010u) {
            throw std::runtime_error(
                "GP0 transfer zero-dimension semantics are incorrect");
        }
        const anyps1::GraphicsIr masked_read =
            anyps1::lower_gp0_gp1(
                {0xC0000000u, 0x00000000u, 0xFC000404u}, {});
        const anyps1::GraphicsIr masked_copy =
            anyps1::lower_gp0_gp1(
                {0x80000000u, 0x00000000u, 0x00100010u,
                 0xFE000405u}, {});
        std::vector<std::uint32_t> masked_write_words{
            0xA0000000u, 0x00000000u, 0xFC000404u
        };
        masked_write_words.resize(
            masked_write_words.size() + (4u * 512u + 1u) / 2u, 0u);
        const anyps1::GraphicsIr masked_write =
            anyps1::lower_gp0_gp1(masked_write_words, {});
        if (masked_read.commands[0].rect.width != 4u ||
            masked_read.commands[0].rect.height != 512u ||
            masked_read.commands[0].third != 1024u ||
            masked_copy.commands[0].rect.width != 5u ||
            masked_copy.commands[0].rect.height != 512u ||
            masked_write.commands[0].rect.width != 4u ||
            masked_write.commands[0].rect.height != 512u ||
            masked_write.commands[0].third != 1024u) {
            throw std::runtime_error(
                "GP0 transfer dimension fields were not 10/9-bit masked");

        const anyps1::VulkanPrimitiveBatch triangle_batch =
            anyps1::build_vulkan_primitive_batch(
                primitive_graphics.commands[0u]);
        const anyps1::GraphicsCommand line_command =
            anyps1::lower_gp0_gp1(
                {0x40FF0000u, 0x00010002u, 0x00030004u},
                {}).commands[0u];
        const anyps1::VulkanPrimitiveBatch line_batch =
            anyps1::build_vulkan_primitive_batch(line_command);
        if (triangle_batch.line ||
            triangle_batch.vertices.size() != 6u ||
            !line_batch.line ||
            line_batch.vertices.size() != 2u ||
            triangle_batch.vertices.front().x != 0.0f ||
            triangle_batch.vertices.back().y != 16.0f ||
            line_batch.vertices.front().blue != 1.0f) {
            throw std::runtime_error(
                "Vulkan primitive batch triangulation is incorrect");
        }
        anyps1::GraphicsCommand wrapped_command{};
        wrapped_command.type = anyps1::GraphicsCommandType::Draw;
        wrapped_command.primitive = anyps1::GraphicsPrimitive::Polygon;
        wrapped_command.state.draw_area = {0u, 0u, 1024u, 512u};
        wrapped_command.state.draw_offset_x = 100;
        wrapped_command.vertices = {
            {static_cast<std::int16_t>(0x07ffu), 0, 0, 0, 0x00ff0000u},
            {0, 0, 0, 0, 0x00ff0000u},
            {0, 10, 0, 0, 0x00ff0000u},
            {10, 10, 0, 0, 0x00ff0000u}
        };
        const anyps1::VulkanPrimitiveBatch wrapped_batch =
            anyps1::build_vulkan_primitive_batch(wrapped_command);
        if (wrapped_batch.vertices[0].x != 99.0f ||
            wrapped_batch.vertices[3].x != 100.0f ||
            wrapped_batch.vertices[3].y != 0.0f) {
            throw std::runtime_error(
                "Vulkan primitive coordinates or quad split diverged");
        }
        anyps1::GraphicsCommand direct_command = line_command;
        direct_command.state.draw_area = {0u, 0u, 1024u, 512u};
        if (!anyps1::can_vulkan_render_primitive(direct_command)) {
            throw std::runtime_error(
                "flat opaque primitive did not select Vulkan");
        }
        const anyps1::GraphicsCommand lowered_line =
            anyps1::lower_gp0_gp1(
                {0x40FF0000u, 0x00010002u, 0x00030004u},
                {}).commands[0u];
        anyps1::GraphicsCommand line_with_state =
            anyps1::lower_gp0_gp1(
                {0xE3000000u, 0xE407FFFFu,
                 0x40FF0000u, 0x00010002u, 0x00030004u},
                {}).commands.back();
        if (lowered_line.state.draw_area.width != 0u ||
            line_with_state.state.draw_area.width != 1024u ||
            !anyps1::can_vulkan_render_primitive(line_with_state)) {
            throw std::runtime_error(
                "line draw did not preserve Vulkan drawing state");
        }
        anyps1::GraphicsCommand extended_command = direct_command;
        extended_command.textured = true;
        extended_command.semi_transparent = true;
        extended_command.state.dithering = true;
        extended_command.state.set_mask_on_draw = true;
        extended_command.state.check_mask_on_draw = true;
        if (!anyps1::can_vulkan_render_primitive(extended_command)) {
            throw std::runtime_error(
                "extended PS1 shading did not select Vulkan");
        }
        const anyps1::GraphicsCommand textured =
            anyps1::lower_gp0_gp1(
                {0xE3000000u, 0xE407FFFFu,
                 0x24008080u,
                 0x00000000u, 0x12340000u,
                 0x00000010u, 0x00800100u,
                 0x00100010u, 0x00002222u},
                {}).commands.back();
        const anyps1::VulkanPrimitiveBatch textured_batch =
            anyps1::build_vulkan_primitive_batch(textured);
        if (!textured.textured ||
            textured.clut != 0x1234u ||
            textured.state.texture_page_x != 0u ||
            textured.state.texture_mode !=
                anyps1::GraphicsTexturePageMode::Clut8 ||
            textured_batch.vertices.size() != 3u ||
            textured_batch.vertices[1].v != 1.0f ||
            textured_batch.vertices[1].u != 0.0f) {
            throw std::runtime_error(
                "Vulkan textured primitive attributes were not lowered");
        }
        }

        anyps1::Ps1GpuRenderer renderer;
        std::array<std::uint16_t, 1024u * 512u> native_vram{};
        native_vram[0] = 0x0201u;
        native_vram[1] = 0x0403u;
        native_vram[2] = 0x0605u;
        if (renderer.write_gp1(0x08000036u) != 0 ||
            !renderer.display_24bit ||
            !renderer.display_interlaced ||
            renderer.display_pal ||
            renderer.display_width != 512u ||
            renderer.display_height != 480u) {
            throw std::runtime_error(
                "GPU 512x480 24-bit display mode was not latched");
        }
        renderer.display_width = 2u;
        std::array<std::uint32_t, 2u> scanout{};
        renderer.render_scanout(
            native_vram.data(), scanout.data(), 2u, 1u);
        if (scanout[0] != 0xFF030201u ||
            scanout[1] != 0xFF060504u) {
            throw std::runtime_error("GPU 24-bit scanout failed");
        }
        if (renderer.write_gp1(0x0800000Bu) != 0 ||
            renderer.display_24bit ||
            renderer.display_interlaced ||
            !renderer.display_pal ||
            renderer.display_width != 640u ||
            renderer.display_height != 240u) {
            throw std::runtime_error(
                "GPU 640x240 15-bit PAL display mode was not latched");
        }
        renderer.display_width = 2u;
        if (renderer.write_gp0(native_vram.data(), 0u) != 0 ||
            renderer.display_24bit ||
            renderer.display_width != 2u ||
            renderer.display_height != 240u ||
            !renderer.display_pal) {
            throw std::runtime_error(
                "GP0 NOP unexpectedly reset display state");
        }
        renderer.write_gp1(0x08000036u);
        renderer.display_width = 2u;
        native_vram[1024u + 0u] = 0x0908u;
        native_vram[1024u + 1u] = 0x0B0Au;
        native_vram[1024u + 2u] = 0x0D0Cu;
        renderer.display_height = 4u;
        renderer.frame_field = 0u;
        std::array<std::uint32_t, 2u * 4u> interlaced{};
        renderer.render_scanout(
            native_vram.data(), interlaced.data(), 2u, 4u);
        if (interlaced[0] != 0xFF030201u ||
            interlaced[1] != 0xFF060504u ||
            interlaced[2] != 0xFF030201u ||
            interlaced[3] != 0xFF060504u ||
            interlaced[4] != 0xFF000000u ||
            interlaced[5] != 0xFF000000u ||
            interlaced[6] != 0xFF000000u ||
            interlaced[7] != 0xFF000000u) {
            throw std::runtime_error(
                "GPU interlaced scanout did not select the even field");
        }
        renderer.frame_field = 1u;
        renderer.render_scanout(
            native_vram.data(), interlaced.data(), 2u, 4u);
        if (interlaced[0] != 0xFF0A0908u ||
            interlaced[1] != 0xFF0D0C0Bu ||
            interlaced[2] != 0xFF0A0908u ||
            interlaced[3] != 0xFF0D0C0Bu ||
            interlaced[4] != 0xFF000000u ||
            interlaced[5] != 0xFF000000u ||
            interlaced[6] != 0xFF000000u ||
            interlaced[7] != 0xFF000000u) {
            throw std::runtime_error(
                "GPU interlaced scanout did not select the odd field");
        }

        std::vector<std::uint32_t> vram(1024u * 512u, 0u);
        const anyps1::GraphicsRect destination{16u, 16u, 2u, 2u};
        const std::vector<std::uint32_t> rgba{0xFF0000FFu, 0xFF00FF00u,
                                              0xFFFF0000u, 0xFFFFFFFFu};
        std::string transfer_error;
        if (!anyps1::copy_host_to_vram(rgba, destination, 1024u, vram,
                                       transfer_error)) {
            throw std::runtime_error("host-to-VRAM copy failed: " +
                                     transfer_error);
        }
        std::vector<std::uint32_t> host_pixels;
        if (!anyps1::copy_vram_to_host(vram, destination, 1024u,
                                       host_pixels, transfer_error) ||
            host_pixels.size() != 4u) {
            throw std::runtime_error("VRAM-to-host copy failed: " +
                                     transfer_error);
        }

        try {
            anyps1::lower_gp0_gp1({0x01000000u}, {});
            throw std::runtime_error("unsupported GP0 command unexpectedly accepted");
        } catch (const std::runtime_error& error) {
            if (std::string(error.what()).find("unsupported PS1 GP0") ==
                std::string::npos) {
                throw;
            }
        }
        try {
            anyps1::lower_gp0_gp1({}, {0x09000000u});
            throw std::runtime_error("unsupported GP1 command unexpectedly accepted");
        } catch (const std::runtime_error& error) {
            if (std::string(error.what()).find("unsupported PS1 GP1") ==
                std::string::npos) {
                throw;
            }
        }
        try {
            anyps1::lower_gp0_gp1({0x20FFFFFFu, 0x00000010u}, {});
            throw std::runtime_error("truncated GP0 polygon unexpectedly accepted");
        } catch (const std::runtime_error& error) {
            if (std::string(error.what()).find("truncated PS1 GPU command") ==
                std::string::npos) {
                throw;
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Graphics test failed: " << error.what() << "\n";
        return 1;
    }
}
