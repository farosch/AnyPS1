#ifndef ANYPS1_GPU_RENDERER_H
#define ANYPS1_GPU_RENDERER_H

namespace anyps1 {

struct Ps1GpuRenderer {
    static const unsigned width = 1024u;
    static const unsigned height = 512u;

    unsigned short* vram = nullptr;
    unsigned packet[16]{};
    unsigned packet_words = 0;
    unsigned packet_size = 0;
    unsigned upload_remaining = 0;
    unsigned upload_x = 0;
    unsigned upload_y = 0;
    unsigned upload_width = 0;
    unsigned upload_column = 0;
    unsigned read_x = 0;
    unsigned read_y = 0;
    unsigned read_width = 1;
    unsigned read_height = 1;
    unsigned read_cursor = 0;
    unsigned copy_size = 0;
    unsigned display_x = 0;
    unsigned display_y = 0;
    unsigned display_width = 320;
    unsigned display_height = 240;
    bool display_pal = false;
    bool display_24bit = false;
    bool display_interlaced = false;
    bool display_enabled = true;
    int draw_offset_x = 0;
    int draw_offset_y = 0;
    unsigned draw_x1 = 0;
    unsigned draw_y1 = 0;
    unsigned draw_x2 = 1023;
    unsigned draw_y2 = 511;
    unsigned texture_page_x = 0;
    unsigned texture_page_y = 0;
    unsigned texture_depth = 2;
    unsigned blend_mode = 0;
    unsigned texture_window_mask_x = 0;
    unsigned texture_window_mask_y = 0;
    unsigned texture_window_offset_x = 0;
    unsigned texture_window_offset_y = 0;
    bool draw_mask = false;
    bool draw_mask_check = false;
    unsigned draw_status = 0;
    unsigned dma_direction = 0;
    bool irq_pending = false;
    bool gp0_read_pending = false;
    unsigned gp0_read_value = 0;
    unsigned write_count = 0;
    unsigned gp0_polygon_count = 0;
    unsigned gp0_rectangle_count = 0;
    unsigned gp0_transfer_count = 0;
    unsigned gp1_command_count = 0;

    static int sign_11(unsigned value)
    {
        value &= 0x7ffu;
        return value & 0x400u
            ? static_cast<int>(value) - 0x800
            : static_cast<int>(value);
    }

    static unsigned clamp_byte(int value)
    {
        return static_cast<unsigned>(
            value < 0 ? 0 : value > 255 ? 255 : value);
    }

    static unsigned color_24_to_15(unsigned color)
    {
        return ((color & 0xffu) * 31u / 255u) |
               (((color >> 8) & 0xffu) * 31u / 255u << 5) |
               (((color >> 16) & 0xffu) * 31u / 255u << 10);
    }

    static unsigned texel_to_rgba(unsigned short texel)
    {
        const unsigned red = ((texel & 31u) * 255u + 15u) / 31u;
        const unsigned green =
            (((texel >> 5u) & 31u) * 255u + 15u) / 31u;
        const unsigned blue =
            (((texel >> 10u) & 31u) * 255u + 15u) / 31u;
        return 0xFF000000u |
            (blue << 16u) |
            (green << 8u) |
            red;
    }

    static unsigned read_vram_byte(
        const unsigned short* target_vram,
        unsigned x,
        unsigned y,
        unsigned byte_offset)
    {
        const unsigned offset = x * 2u + byte_offset;
        const unsigned texel =
            target_vram[((y & 511u) * width) + ((offset >> 1u) & 1023u)];
        return (texel >> ((offset & 1u) * 8u)) & 255u;
    }

    void render_scanout(
        const unsigned short* target_vram,
        unsigned* framebuffer,
        unsigned framebuffer_width,
        unsigned framebuffer_height) const
    {
        if (!framebuffer || framebuffer_width == 0u ||
            framebuffer_height == 0u) {
            return;
        }
        const unsigned active_width = display_width ? display_width : 320u;
        const unsigned active_height = display_height ? display_height : 240u;
        const unsigned source_height =
            display_interlaced ? (active_height + 1u) / 2u : active_height;
        for (unsigned y = 0u; y < framebuffer_height; ++y) {
            for (unsigned x = 0u; x < framebuffer_width; ++x) {
                unsigned pixel = 0xFF000000u;
                if (display_enabled && target_vram) {
                    const unsigned source_x =
                        (display_x +
                         x * active_width / framebuffer_width) & 1023u;
                    const unsigned source_y =
                        (display_y +
                         y * source_height / framebuffer_height) & 511u;
                    if (display_24bit) {
                        const unsigned pixel_byte = x * active_width /
                            framebuffer_width * 3u;
                        const unsigned red =
                            read_vram_byte(
                                target_vram, display_x, source_y, pixel_byte);
                        const unsigned green =
                            read_vram_byte(
                                target_vram, display_x, source_y,
                                pixel_byte + 1u);
                        const unsigned blue =
                            read_vram_byte(
                                target_vram, display_x, source_y,
                                pixel_byte + 2u);
                        pixel = 0xFF000000u |
                            (blue << 16u) |
                            (green << 8u) |
                            red;
                    } else {
                        pixel = texel_to_rgba(
                            target_vram[source_y * width + source_x]);
                    }
                }
                framebuffer[y * framebuffer_width + x] = pixel;
            }
        }
    }

    static int edge(int ax, int ay, int bx, int by, int x, int y)
    {
        return (x - ax) * (by - ay) - (y - ay) * (bx - ax);
    }

    unsigned blend_texel(unsigned source, unsigned destination) const
    {
        if (!draw_mask && !draw_mask_check) {
            const unsigned sr = source & 31u;
            const unsigned sg = (source >> 5) & 31u;
            const unsigned sb = (source >> 10) & 31u;
            const unsigned dr = destination & 31u;
            const unsigned dg = (destination >> 5) & 31u;
            const unsigned db = (destination >> 10) & 31u;
            unsigned r = sr, g = sg, b = sb;
            if (blend_mode == 0u) {
                r = (sr + dr) / 2u;
                g = (sg + dg) / 2u;
                b = (sb + db) / 2u;
            } else if (blend_mode == 1u) {
                r = sr + dr > 31u ? 31u : sr + dr;
                g = sg + dg > 31u ? 31u : sg + dg;
                b = sb + db > 31u ? 31u : sb + db;
            } else if (blend_mode == 2u) {
                r = dr > sr ? dr - sr : 0u;
                g = dg > sg ? dg - sg : 0u;
                b = db > sb ? db - sb : 0u;
            } else {
                r = sr + dr / 4u > 31u ? 31u : sr + dr / 4u;
                g = sg + dg / 4u > 31u ? 31u : sg + dg / 4u;
                b = sb + db / 4u > 31u ? 31u : sb + db / 4u;
            }
            return r | (g << 5) | (b << 10) |
                   (source & 0x8000u);
        }
        return source;
    }

    void put_pixel(int x, int y, unsigned color, bool transparent)
    {
        if (!vram || x < 0 || y < 0 ||
            static_cast<unsigned>(x) < draw_x1 ||
            static_cast<unsigned>(x) > draw_x2 ||
            static_cast<unsigned>(y) < draw_y1 ||
            static_cast<unsigned>(y) > draw_y2 ||
            static_cast<unsigned>(x) >= width ||
            static_cast<unsigned>(y) >= height) {
            return;
        }
        const unsigned index =
            static_cast<unsigned>(y) * width +
            static_cast<unsigned>(x);
        if (draw_mask_check && (vram[index] & 0x8000u) != 0u) return;
        const unsigned value = transparent
            ? blend_texel(color & 0x7fffu, vram[index])
            : (color & 0x7fffu);
        vram[index] = static_cast<unsigned short>(
            value | (draw_mask ? 0x8000u : 0u));
        ++write_count;
    }

    unsigned texture_texel(
        unsigned u,
        unsigned v,
        unsigned clut,
        bool& transparent) const
    {
        if (!vram) {
            transparent = true;
            return 0;
        }
        u = (u & 255u);
        v = (v & 255u);
        if (texture_window_mask_x != 0u || texture_window_mask_y != 0u) {
            u = (u & ~texture_window_mask_x) |
                (texture_window_offset_x & texture_window_mask_x);
            v = (v & ~texture_window_mask_y) |
                (texture_window_offset_y & texture_window_mask_y);
        }
        unsigned texel = 0u;
        if (texture_depth == 0u) {
            const unsigned x =
                (texture_page_x + (u >> 2)) & 1023u;
            const unsigned source =
                vram[((texture_page_y + v) & 511u) * width + x];
            const unsigned index = source >> ((u & 3u) * 4u);
            const unsigned clut_x = (clut & 63u) * 16u + (index & 15u);
            const unsigned clut_y = ((clut >> 6) & 511u);
            texel = vram[clut_y * width + clut_x];
        } else if (texture_depth == 1u) {
            const unsigned x =
                (texture_page_x + (u >> 1)) & 1023u;
            const unsigned source =
                vram[((texture_page_y + v) & 511u) * width + x];
            const unsigned index = source >> ((u & 1u) * 8u);
            const unsigned clut_x = (clut & 63u) * 16u + (index & 255u);
            const unsigned clut_y = ((clut >> 6) & 511u);
            texel = vram[clut_y * width + (clut_x & 1023u)];
        } else {
            texel = vram[
                ((texture_page_y + v) & 511u) * width +
                ((texture_page_x + u) & 1023u)];
        }
        transparent = texel == 0u;
        return texel;
    }

    unsigned textured_color(
        unsigned texel,
        unsigned modulation,
        bool raw_texture) const
    {
        if (raw_texture) return texel;
        const unsigned mr = (modulation & 0xffu);
        const unsigned mg = (modulation >> 8) & 0xffu;
        const unsigned mb = (modulation >> 16) & 0xffu;
        const unsigned tr = texel & 31u;
        const unsigned tg = (texel >> 5) & 31u;
        const unsigned tb = (texel >> 10) & 31u;
        const unsigned r = tr * mr / 128u;
        const unsigned g = tg * mg / 128u;
        const unsigned b = tb * mb / 128u;
        return (r > 31u ? 31u : r) |
               ((g > 31u ? 31u : g) << 5) |
               ((b > 31u ? 31u : b) << 10) |
               (texel & 0x8000u);
    }

    void raster_triangle(
        const int x[4],
        const int y[4],
        const unsigned color[4],
        const unsigned u[4],
        const unsigned v[4],
        unsigned clut,
        bool textured,
        bool transparent,
        bool raw_texture)
    {
        const int x0 = x[0] + draw_offset_x;
        const int y0 = y[0] + draw_offset_y;
        const int x1 = x[1] + draw_offset_x;
        const int y1 = y[1] + draw_offset_y;
        const int x2 = x[2] + draw_offset_x;
        const int y2 = y[2] + draw_offset_y;
        const int denominator = edge(x0, y0, x1, y1, x2, y2);
        if (denominator == 0) return;
        int min_x = x0 < x1 ? x0 : x1;
        if (x2 < min_x) min_x = x2;
        int max_x = x0 > x1 ? x0 : x1;
        if (x2 > max_x) max_x = x2;
        int min_y = y0 < y1 ? y0 : y1;
        if (y2 < min_y) min_y = y2;
        int max_y = y0 > y1 ? y0 : y1;
        if (y2 > max_y) max_y = y2;
        if (min_x < static_cast<int>(draw_x1))
            min_x = static_cast<int>(draw_x1);
        if (max_x > static_cast<int>(draw_x2))
            max_x = static_cast<int>(draw_x2);
        if (min_y < static_cast<int>(draw_y1))
            min_y = static_cast<int>(draw_y1);
        if (max_y > static_cast<int>(draw_y2))
            max_y = static_cast<int>(draw_y2);
        for (int py = min_y; py <= max_y; ++py) {
            for (int px = min_x; px <= max_x; ++px) {
                const int w0 = edge(x1, y1, x2, y2, px, py);
                const int w1 = edge(x2, y2, x0, y0, px, py);
                const int w2 = denominator - w0 - w1;
                if ((denominator > 0 && (w0 < 0 || w1 < 0 || w2 < 0)) ||
                    (denominator < 0 && (w0 > 0 || w1 > 0 || w2 > 0))) {
                    continue;
                }
                const auto interpolate = [=](unsigned value0,
                                             unsigned value1,
                                             unsigned value2) {
                    return static_cast<unsigned>(
                        (static_cast<long long>(w0) * value0 +
                         static_cast<long long>(w1) * value1 +
                         static_cast<long long>(w2) * value2) /
                        denominator);
                };
                unsigned pixel_color = color[0];
                if (!textured) {
                    pixel_color =
                        interpolate(color[0] & 255u,
                                    color[1] & 255u,
                                    color[2] & 255u) |
                        (interpolate((color[0] >> 8) & 255u,
                                     (color[1] >> 8) & 255u,
                                     (color[2] >> 8) & 255u) << 8) |
                        (interpolate((color[0] >> 16) & 255u,
                                     (color[1] >> 16) & 255u,
                                     (color[2] >> 16) & 255u) << 16);
                    pixel_color = color_24_to_15(pixel_color);
                } else {
                    const unsigned tex_u = interpolate(u[0], u[1], u[2]);
                    const unsigned tex_v = interpolate(v[0], v[1], v[2]);
                    bool zero = false;
                    const unsigned texel =
                        texture_texel(tex_u, tex_v, clut, zero);
                    if (zero) continue;
                    pixel_color = textured_color(
                        texel, interpolate(color[0], color[1], color[2]),
                        raw_texture);
                    pixel_color |= texel & 0x8000u;
                }
                put_pixel(px, py, pixel_color, transparent);
            }
        }
    }

    void draw_polygon(unsigned command)
    {
        int x[4]{};
        int y[4]{};
        unsigned u[4]{};
        unsigned v[4]{};
        unsigned color[4]{};
        const bool quad = ((command >> 3) & 1u) != 0u;
        const bool textured = ((command >> 2) & 1u) != 0u;
        const bool shaded = ((command >> 4) & 1u) != 0u;
        const bool transparent = ((command >> 1) & 1u) != 0u;
        const bool raw_texture = ((command >> 0) & 1u) != 0u;
        const unsigned vertices = quad ? 4u : 3u;
        unsigned clut = 0;
        unsigned index = 1;
        for (unsigned vertex = 0; vertex < vertices; ++vertex) {
            if (vertex == 0u || !shaded) color[vertex] = packet[0];
            else color[vertex] = packet[index++];
            const unsigned position = packet[index++];
            x[vertex] = sign_11(position);
            y[vertex] = sign_11(position >> 16);
            if (textured) {
                const unsigned uv = packet[index++];
                u[vertex] = uv & 255u;
                v[vertex] = (uv >> 8) & 255u;
                if (vertex == 0u) clut = (uv >> 16) & 0xffffu;
                if (vertex == 1u) {
                    texture_page_x =
                        ((uv >> 16) & 15u) * 64u;
                    texture_page_y =
                        ((uv >> 20) & 1u) * 256u;
                    texture_depth = ((uv >> 23) & 3u);
                    blend_mode = ((uv >> 21) & 3u);
                }
            }
        }
        raster_triangle(x, y, color, u, v, clut, textured,
                        transparent, raw_texture);
        if (quad) {
            x[0] = x[1];
            y[0] = y[1];
            u[0] = u[1];
            v[0] = v[1];
            color[0] = color[1];
            x[1] = x[2];
            y[1] = y[2];
            u[1] = u[2];
            v[1] = v[2];
            color[1] = color[2];
            x[2] = x[3];
            y[2] = y[3];
            u[2] = u[3];
            v[2] = v[3];
            color[2] = color[3];
            raster_triangle(x, y, color, u, v, clut, textured,
                            transparent, raw_texture);
        }
    }

    void draw_rectangle(unsigned command)
    {
        const bool textured = ((command >> 2) & 1u) != 0u;
        const bool transparent = ((command >> 1) & 1u) != 0u;
        const bool raw_texture = (command & 1u) != 0u;
        const int x = sign_11(packet[1]) + draw_offset_x;
        const int y = sign_11(packet[1] >> 16) + draw_offset_y;
        unsigned width_pixels = 0, height_pixels = 0, uv = 0;
        if ((command & 0x18u) == 0u) {
            const unsigned size = packet[textured ? 3u : 2u];
            width_pixels = size & 0xffffu;
            height_pixels = size >> 16;
            if (textured) uv = packet[2];
        } else {
            const unsigned size = (command >> 3) & 3u;
            width_pixels = size == 1u ? 1u : size == 2u ? 8u : 16u;
            height_pixels = width_pixels;
            if (textured) uv = packet[2];
        }
        const unsigned clut = uv >> 16;
        for (unsigned py = 0; py < height_pixels; ++py) {
            for (unsigned px = 0; px < width_pixels; ++px) {
                unsigned pixel = color_24_to_15(packet[0]);
                if (textured) {
                    bool zero = false;
                    const unsigned texel = texture_texel(
                        (uv & 255u) + px, ((uv >> 8) & 255u) + py,
                        clut, zero);
                    if (zero) continue;
                    pixel = textured_color(texel, packet[0], raw_texture);
                    pixel |= texel & 0x8000u;
                }
                put_pixel(x + static_cast<int>(px),
                          y + static_cast<int>(py),
                          pixel, transparent);
            }
        }
    }

    void draw_line(unsigned command)
    {
        const bool transparent = ((command >> 1) & 1u) != 0u;
        const int x0 = sign_11(packet[1]) + draw_offset_x;
        const int y0 = sign_11(packet[1] >> 16) + draw_offset_y;
        const unsigned second_position =
            ((command >> 4) & 1u) != 0u ? 3u : 2u;
        const int x1 = sign_11(packet[second_position]) + draw_offset_x;
        const int y1 =
            sign_11(packet[second_position] >> 16) + draw_offset_y;
        const int dx = x1 > x0 ? x1 - x0 : x0 - x1;
        const int sx = x0 < x1 ? 1 : -1;
        const int dy = y1 > y0 ? y0 - y1 : y1 - y0;
        const int sy = y0 < y1 ? 1 : -1;
        int error = dx + dy;
        int x = x0, y = y0;
        for (;;) {
            put_pixel(x, y, color_24_to_15(packet[0]), transparent);
            if (x == x1 && y == y1) break;
            const int twice = error * 2;
            if (twice >= dy) {
                error += dy;
                x += sx;
            }
            if (twice <= dx) {
                error += dx;
                y += sy;
            }
        }
    }

    void finish_packet()
    {
        const unsigned command = packet[0] >> 24;
        if (command >= 0x20u && command <= 0x3fu) {
            ++gp0_polygon_count;
            draw_polygon(command);
        } else if (command >= 0x40u && command <= 0x5fu) {
            draw_line(command);
        } else if (command >= 0x60u && command <= 0x7fu) {
            ++gp0_rectangle_count;
            draw_rectangle(command);
        } else if (command == 0x02u) {
            ++gp0_transfer_count;
            const unsigned x = packet[1] & 0xffffu;
            const unsigned y = (packet[1] >> 16) & 0xffffu;
            const unsigned rectangle_width = packet[2] & 0xffffu;
            const unsigned rectangle_height = packet[2] >> 16;
            for (unsigned py = 0; py < rectangle_height; ++py) {
                for (unsigned px = 0; px < rectangle_width; ++px) {
                    const unsigned index =
                        ((y + py) & 511u) * width +
                        ((x + px) & 1023u);
                    if (vram) vram[index] =
                        static_cast<unsigned short>(
                            color_24_to_15(packet[0]));
                    ++write_count;
                }
            }
        } else if (command == 0x80u) {
            ++gp0_transfer_count;
            const unsigned source_x = packet[1] & 1023u;
            const unsigned source_y = (packet[1] >> 16) & 511u;
            const unsigned destination_x = packet[2] & 1023u;
            const unsigned destination_y =
                (packet[2] >> 16) & 511u;
            const unsigned copy_width = packet[3] & 0xffffu;
            const unsigned copy_height = packet[3] >> 16;
            for (unsigned py = 0u; py < copy_height; ++py) {
                for (unsigned px = 0u; px < copy_width; ++px) {
                    if (!vram) continue;
                    const unsigned source =
                        ((source_y + py) & 511u) * width +
                        ((source_x + px) & 1023u);
                    const unsigned destination =
                        ((destination_y + py) & 511u) * width +
                        ((destination_x + px) & 1023u);
                    vram[destination] = vram[source];
                    ++write_count;
                }
            }
        } else if (command == 0xa0u) {
            ++gp0_transfer_count;
            upload_x = packet[1] & 1023u;
            upload_y = (packet[1] >> 16) & 511u;
            upload_width = packet[2] & 0xffffu;
            if (upload_width == 0u) upload_width = 1u;
            unsigned upload_height = packet[2] >> 16;
            if (upload_height == 0u) upload_height = 1u;
            upload_remaining = upload_width * upload_height;
            upload_column = 0;
        } else if (command == 0xc0u) {
            ++gp0_transfer_count;
            read_x = packet[1] & 1023u;
            read_y = (packet[1] >> 16) & 511u;
            read_width = packet[2] & 0xffffu;
            read_height = packet[2] >> 16;
            if (read_width == 0u) read_width = 1u;
            if (read_height == 0u) read_height = 1u;
            read_cursor = 0;
        }
        packet_words = packet_size = 0;
    }

    static unsigned command_size(unsigned word)
    {
        const unsigned command = word >> 24;
        if (command >= 0x20u && command <= 0x3fu) {
            const bool quad = ((command >> 3) & 1u) != 0u;
            const bool textured = ((command >> 2) & 1u) != 0u;
            const bool shaded = ((command >> 4) & 1u) != 0u;
            const unsigned vertices = quad ? 4u : 3u;
            return 1u + vertices * (1u + (textured ? 1u : 0u)) +
                (shaded ? vertices - 1u : 0u);
        }
        if (command >= 0x40u && command <= 0x5fu) {
            return ((command >> 4) & 1u) != 0u ? 4u : 3u;
        }
        if (command >= 0x60u && command <= 0x7fu) {
            if ((command & 0x18u) != 0u)
                return ((command >> 2) & 1u) != 0u ? 3u : 2u;
            return ((command >> 2) & 1u) != 0u ? 4u : 3u;
        }
        if (command == 0x02u || command == 0xa0u ||
            command == 0xc0u) return 3u;
        if (command == 0x80u) return 4u;
        if (command == 0x00u || command == 0x01u ||
            command == 0xe1u || command == 0xe2u ||
            command == 0xe3u || command == 0xe4u ||
            command == 0xe5u || command == 0xe6u) {
            return 1u;
        }
        return 0u;
    }

    int write_gp0(unsigned short* target_vram, unsigned word)
    {
        vram = target_vram;
        if (upload_remaining == 0u &&
            packet_words == 0u &&
            word == 0xffffffffu) {
            packet_size = 0u;
            return 0;
        }
        if (upload_remaining != 0u) {
            const unsigned count = upload_remaining < 2u
                ? upload_remaining : 2u;
            for (unsigned pixel = 0; pixel < count; ++pixel) {
                const unsigned x =
                    (upload_x + upload_column) & 1023u;
                if (vram) vram[upload_y * width + x] =
                    static_cast<unsigned short>(word >> (pixel * 16u));
                ++write_count;
                if (++upload_column == upload_width) {
                    upload_column = 0;
                    upload_y = (upload_y + 1u) & 511u;
                }
            }
            upload_remaining -= count;
            return 0;
        }
        if (packet_words == 0u) {
            packet_size = command_size(word);
            if (packet_size == 0u) return 17;
        }
        if (packet_words >= 16u) return 17;
        packet[packet_words++] = word;
        if (packet_words < packet_size) return 0;
        const unsigned command = packet[0] >> 24;
        if (command == 0xe1u) {
            draw_status = word & 0x7ffu;
            texture_page_x = (word & 15u) * 64u;
            texture_page_y = ((word >> 4) & 1u) * 256u;
            blend_mode = (word >> 5) & 3u;
            texture_depth = (word >> 7) & 3u;
            packet_words = packet_size = 0;
        } else if (command == 0xe2u) {
            texture_window_mask_x = (word & 31u) * 8u;
            texture_window_mask_y = ((word >> 5) & 31u) * 8u;
            texture_window_offset_x = ((word >> 10) & 31u) * 8u;
            texture_window_offset_y = ((word >> 15) & 31u) * 8u;
            packet_words = packet_size = 0;
        } else if (command == 0xe3u) {
            draw_x1 = word & 1023u;
            draw_y1 = (word >> 10) & 511u;
            packet_words = packet_size = 0;
        } else if (command == 0xe4u) {
            draw_x2 = word & 1023u;
            draw_y2 = (word >> 10) & 511u;
            packet_words = packet_size = 0;
        } else if (command == 0xe5u) {
            draw_offset_x = sign_11(word);
            draw_offset_y = sign_11(word >> 11);
            packet_words = packet_size = 0;
        } else if (command == 0xe6u) {
            draw_mask = (word & 1u) != 0u;
            draw_mask_check = (word & 2u) != 0u;
            packet_words = packet_size = 0;
        } else if (command == 0x01u) {
            packet_words = packet_size = 0;
        } else if (command == 0x00u) {
            packet_words = packet_size = 0;
        } else {
            finish_packet();
        }
        return 0;
    }

    int write_gp1(unsigned word)
    {
        const unsigned command = word >> 24;
        const unsigned parameter = word & 0x00ffffffu;
        if (command == 0x00u) {
            reset();
        } else if (command == 0x01u) {
            packet_words = packet_size = upload_remaining = 0;
        } else if (command == 0x02u) {
            irq_pending = false;
        } else if (command == 0x03u) {
            display_enabled = (parameter & 1u) == 0u;
        } else if (command == 0x04u) {
            dma_direction = parameter & 3u;
        } else if (command == 0x05u) {
            display_x = parameter & 0x3ffu;
            display_y = (parameter >> 10) & 0x1ffu;
        } else if (command == 0x06u) {
        } else if (command == 0x07u) {
        } else if (command == 0x08u) {
            display_pal = (parameter & 0x08u) != 0u;
            display_24bit = (parameter & 0x10u) != 0u;
            display_interlaced = (parameter & 0x20u) != 0u;
            if ((parameter & 0x40u) != 0u) {
                display_width = 368u;
            } else {
                static constexpr unsigned widths[] = {
                    256u, 320u, 512u, 640u
                };
                display_width = widths[parameter & 3u];
            }
            display_height = (parameter & 0x04u) ? 480u : 240u;
        } else if (command == 0x10u) {
            if (parameter == 0x02u) {
                gp0_read_value =
                    texture_window_mask_x |
                    (texture_window_mask_y << 5u) |
                    (texture_window_offset_x << 10u) |
                    (texture_window_offset_y << 15u);
            } else if (parameter == 0x03u) {
                gp0_read_value = draw_x1 | (draw_y1 << 10u);
            } else if (parameter == 0x04u) {
                gp0_read_value = draw_x2 | (draw_y2 << 10u);
            } else if (parameter == 0x05u) {
                gp0_read_value =
                    static_cast<unsigned>(draw_offset_x & 0x7ffu) |
                    (static_cast<unsigned>(draw_offset_y & 0x7ffu) << 11u);
            } else if (parameter == 0x07u) {
                gp0_read_value = 2u;
            } else {
                gp0_read_value = 0u;
            }
            gp0_read_pending = true;
        } else {
            return 17;
        }
        ++gp1_command_count;
        return 0;
    }

    unsigned read_gp0()
    {
        if (gp0_read_pending) {
            gp0_read_pending = false;
            return gp0_read_value;
        }
        if (!vram || read_cursor >= read_width * read_height) return 0;
        const unsigned first = read_cursor++;
        const unsigned first_x = (read_x + first % read_width) & 1023u;
        const unsigned first_y =
            (read_y + first / read_width) & 511u;
        unsigned second = 0;
        if (read_cursor < read_width * read_height) {
            const unsigned index = read_cursor++;
            const unsigned second_x =
                (read_x + index % read_width) & 1023u;
            const unsigned second_y =
                (read_y + index / read_width) & 511u;
            second = vram[second_y * width + second_x];
        }
        return vram[first_y * width + first_x] | (second << 16);
    }

    void reset()
    {
        packet_words = packet_size = upload_remaining = 0;
        draw_status = 0;
        dma_direction = 0;
        irq_pending = false;
        gp0_read_pending = false;
        gp0_read_value = 0;
        display_x = display_y = 0;
        display_width = 320;
        display_height = 240;
        display_pal = false;
        display_24bit = false;
        display_interlaced = false;
        display_enabled = true;
        draw_offset_x = draw_offset_y = 0;
        draw_x1 = draw_y1 = 0;
        draw_x2 = 1023;
        draw_y2 = 511;
        texture_page_x = texture_page_y = 0;
        texture_depth = 2;
        blend_mode = 0;
        texture_window_mask_x = texture_window_mask_y = 0;
        texture_window_offset_x = texture_window_offset_y = 0;
        draw_mask = draw_mask_check = false;
    }
};

}
#endif
