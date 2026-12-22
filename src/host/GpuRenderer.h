#ifndef ANYPS1_GPU_RENDERER_H
#define ANYPS1_GPU_RENDERER_H

#include "host/HostTiming.h"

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
    bool read_active = false;
    unsigned copy_size = 0;
    unsigned horizontal_display_start = 0;
    unsigned horizontal_display_end = 2560;
    unsigned vertical_display_start = 16;
    unsigned vertical_display_end = 256;
    bool horizontal_display_range_valid = false;
    bool vertical_display_range_valid = false;
    unsigned scanline = 0;
    unsigned display_cycles = 0;
    unsigned dot_clock_remainder = 0;
    unsigned command_cycles = 0;
    unsigned frame_field = 0;
    unsigned last_hblank_edges = 0;
    unsigned last_dot_clock_edges = 0;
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
    bool dithering = false;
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
    bool polyline_pending = false;
    bool polyline_shaded = false;
    bool polyline_transparent = false;
    bool polyline_waiting_for_color = false;
    unsigned polyline_position = 0;
    unsigned polyline_color = 0;
    unsigned polyline_start_color = 0;
    using DrawCallback = int (*)(
        void*, unsigned, const unsigned*, unsigned);
    DrawCallback draw_callback = nullptr;
    void* draw_callback_context = nullptr;

    unsigned dot_clock_divider() const
    {
        if ((draw_status & 0x00010000u) != 0u) return 7u;
        static constexpr unsigned dividers[] = {10u, 8u, 5u, 4u};
        return dividers[(draw_status >> 17u) & 3u];
    }

    unsigned active_display_width() const
    {
        if (!horizontal_display_range_valid ||
            horizontal_display_end <= horizontal_display_start) {
            return display_width;
        }
        const unsigned range =
            horizontal_display_end - horizontal_display_start;
        const unsigned divider = dot_clock_divider();
        const unsigned width_from_range =
            (range + divider - 1u) / divider;
        return width_from_range == 0u ? display_width : width_from_range;
    }

    unsigned active_display_height() const
    {
        if (!vertical_display_range_valid ||
            vertical_display_end <= vertical_display_start) {
            return display_height;
        }
        const unsigned line_count =
            vertical_display_end - vertical_display_start;
        return line_count < 1u ? 1u : line_count;
    }

    unsigned scanout_height() const
    {
        if (display_height == 240u) return 256u;
        if (display_height == 480u) return 512u;
        return display_height;
    }

    bool in_vblank() const
    {
        const unsigned active =
            display_pal
                ? HostTiming::pal_active_scanlines
                : HostTiming::ntsc_active_scanlines;
        return scanline >= active;
    }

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

    static unsigned dither_color_24_to_15(unsigned color, int x, int y)
    {
        static constexpr int dither[4][4] = {
            {-4, 0, -3, 1},
            {2, -2, 3, -1},
            {-3, 1, -4, 0},
            {3, -1, 2, -2}
        };
        const int adjustment = dither[y & 3][x & 3];
        const unsigned red = clamp_byte(
            static_cast<int>(color & 255u) + adjustment);
        const unsigned green = clamp_byte(
            static_cast<int>((color >> 8) & 255u) + adjustment);
        const unsigned blue = clamp_byte(
            static_cast<int>((color >> 16) & 255u) + adjustment);
        return color_24_to_15(red | (green << 8) | (blue << 16));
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
        unsigned framebuffer_height,
        bool include_full_vram_bank = true) const
    {
        if (!framebuffer || framebuffer_width == 0u ||
            framebuffer_height == 0u) {
            return;
        }
        const unsigned active_width = display_width;
        const unsigned active_height =
            include_full_vram_bank ? scanout_height() : display_height;
        for (unsigned y = 0u; y < framebuffer_height; ++y) {
            for (unsigned x = 0u; x < framebuffer_width; ++x) {
                unsigned pixel = 0xFF000000u;
                if (display_enabled && target_vram) {
                    const unsigned source_x =
                        (display_x +
                         x * active_width / framebuffer_width) & 1023u;
                    unsigned source_y =
                        (display_y +
                         y * active_height / framebuffer_height) & 511u;
                    if (display_interlaced) {
                        source_y =
                            (display_y +
                             ((y * (active_height >> 1u) /
                               framebuffer_height) << 1u) +
                             (frame_field & 1u)) & 511u;
                    }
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

    static unsigned interpolate_color(
        const unsigned color[3],
        int w0,
        int w1,
        int w2,
        int denominator)
    {
        const auto component = [=](unsigned shift) {
            return static_cast<unsigned>(
                (static_cast<long long>(w0) *
                     ((color[0] >> shift) & 255u) +
                 static_cast<long long>(w1) *
                     ((color[1] >> shift) & 255u) +
                 static_cast<long long>(w2) *
                     ((color[2] >> shift) & 255u)) /
                denominator);
        };
        return component(0u) |
            (component(8u) << 8u) |
            (component(16u) << 16u);
    }

    static bool edge_contains(
        int edge_value,
        int ax,
        int ay,
        int bx,
        int by,
        bool positive_winding)
    {
        int dx = bx - ax;
        int dy = by - ay;
        if (!positive_winding) {
            edge_value = -edge_value;
            dx = -dx;
            dy = -dy;
        }
        if (edge_value != 0) return edge_value > 0;
        return dy > 0 || (dy == 0 && dx < 0);
    }

    unsigned blend_texel(unsigned source, unsigned destination) const
    {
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
        return r | (g << 5) | (b << 10);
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
        unsigned value = transparent
            ? blend_texel(color & 0x7fffu, vram[index])
            : (color & 0x7fffu);
        if (draw_mask) value |= 0x8000u;
        else if (!(color & 0x8000u)) value &= 0x7fffu;
        else value |= 0x8000u;
        vram[index] = static_cast<unsigned short>(value);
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

    static bool edges_need_culling(
        const int x[4], const int y[4], unsigned count,
        int offset_x, int offset_y)
    {
        for (unsigned first = 0; first < count; ++first) {
            for (unsigned second = first + 1u; second < count; ++second) {
                const int x0 = sign_11(static_cast<unsigned>(
                    x[first] + offset_x));
                const int x1 = sign_11(static_cast<unsigned>(
                    x[second] + offset_x));
                const int y0 = sign_11(static_cast<unsigned>(
                    y[first] + offset_y));
                const int y1 = sign_11(static_cast<unsigned>(
                    y[second] + offset_y));
                const int dx = x1 - x0;
                const int dy = y1 - y0;
                if (dx <= -1024 || dx >= 1024 ||
                    dy <= -512 || dy >= 512) {
                    return true;
                }
            }
        }
        return false;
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
        const int original_x[3] = {x[0], x[1], x[2]};
        const int original_y[3] = {y[0], y[1], y[2]};
        int all_x[4] = {original_x[0], original_x[1], original_x[2], 0};
        int all_y[4] = {original_y[0], original_y[1], original_y[2], 0};
        if (edges_need_culling(
                all_x, all_y, 3u, draw_offset_x, draw_offset_y)) {
            return;
        }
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
                const bool positive = denominator > 0;
                if (!edge_contains(w0, x1, y1, x2, y2, positive) ||
                    !edge_contains(w1, x2, y2, x0, y0, positive) ||
                    !edge_contains(w2, x0, y0, x1, y1, positive)) {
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
                    const unsigned interpolated =
                        interpolate_color(color, w0, w1, w2, denominator);
                    pixel_color = dithering
                        ? dither_color_24_to_15(interpolated, px, py)
                        : color_24_to_15(interpolated);
                } else {
                    const unsigned tex_u = interpolate(u[0], u[1], u[2]);
                    const unsigned tex_v = interpolate(v[0], v[1], v[2]);
                    bool zero = false;
                    const unsigned texel =
                        texture_texel(tex_u, tex_v, clut, zero);
                    if (zero) continue;
                    const unsigned modulation =
                        interpolate_color(color, w0, w1, w2, denominator);
                    pixel_color =
                        textured_color(texel, modulation, raw_texture);
                    pixel_color |= texel & 0x8000u;
                }
                const bool blend_pixel =
                    transparent && (!textured || (pixel_color & 0x8000u));
                put_pixel(px, py, pixel_color, blend_pixel);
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
        if (edges_need_culling(
                x, y, vertices, draw_offset_x, draw_offset_y)) {
            return;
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
            width_pixels = size & 0x3ffu;
            height_pixels = (size >> 16) & 0x1ffu;
            if (width_pixels == 0u) width_pixels = 0x400u;
            if (height_pixels == 0u) height_pixels = 0x200u;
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
                unsigned pixel = dithering
                    ? dither_color_24_to_15(
                        packet[0],
                        x + static_cast<int>(px),
                        y + static_cast<int>(py))
                    : color_24_to_15(packet[0]);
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
                          pixel, transparent &&
                              (!textured || (pixel & 0x8000u)));
            }
        }
    }

    void draw_line_segment(
        unsigned first_position,
        unsigned second_position,
        unsigned color0,
        unsigned color1,
        bool shaded,
        bool transparent)
    {
        const int x0 = sign_11(first_position) + draw_offset_x;
        const int y0 = sign_11(first_position >> 16) + draw_offset_y;
        const int x1 = sign_11(second_position) + draw_offset_x;
        const int y1 =
            sign_11(second_position >> 16) + draw_offset_y;
        if (sign_11(static_cast<unsigned>(x1)) -
                sign_11(static_cast<unsigned>(x0)) <= -1024 ||
            sign_11(static_cast<unsigned>(x1)) -
                sign_11(static_cast<unsigned>(x0)) >= 1024 ||
            y1 - y0 <= -512 || y1 - y0 >= 512) {
            return;
        }
        const int dx = x1 > x0 ? x1 - x0 : x0 - x1;
        const int sx = x0 < x1 ? 1 : -1;
        const int dy = y1 > y0 ? y0 - y1 : y1 - y0;
        const int sy = y0 < y1 ? 1 : -1;
        int error = dx + dy;
        int x = x0, y = y0;
        const int steps = dx > -dy ? dx : -dy;
        int step = 0;
        for (;;) {
            unsigned color = color0;
            if (shaded && steps != 0) {
                const unsigned blend = static_cast<unsigned>(
                    (static_cast<unsigned long long>(step) << 8u) /
                    static_cast<unsigned>(steps));
                const auto interpolate = [=](unsigned shift) {
                    const unsigned a = (color0 >> shift) & 255u;
                    const unsigned b = (color1 >> shift) & 255u;
                    return (a * (256u - blend) + b * blend) / 256u;
                };
                color = interpolate(0u) |
                    (interpolate(8u) << 8u) |
                    (interpolate(16u) << 16u);
            }
            put_pixel(
                x, y,
                dithering && !transparent
                    ? dither_color_24_to_15(color, x, y)
                    : color_24_to_15(color),
                transparent);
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
            ++step;
        }
    }

    void draw_line(unsigned command)
    {
        const bool transparent = ((command >> 1) & 1u) != 0u;
        const bool shaded = ((command >> 4) & 1u) != 0u;
        const unsigned second_position = shaded ? 3u : 2u;
        draw_line_segment(
            packet[1], packet[second_position], packet[0],
            shaded ? packet[2] : packet[0], shaded, transparent);
        if ((command & 8u) != 0u) {
            polyline_pending = true;
            polyline_shaded = shaded;
            polyline_transparent = transparent;
            polyline_position = packet[second_position];
            polyline_start_color = shaded ? packet[2] : packet[0];
            polyline_waiting_for_color = polyline_shaded;
            polyline_color = polyline_start_color;
        }
    }

    void finish_packet()
    {
        const unsigned command = packet[0] >> 24;
        if (draw_callback != nullptr &&
            command >= 0x20u && command <= 0x7fu &&
            draw_callback(
                draw_callback_context,
                command,
                packet,
                packet_words) != 0) {
            if (command >= 0x20u && command <= 0x3fu) {
                ++gp0_polygon_count;
            } else if (command >= 0x60u && command <= 0x7fu) {
                ++gp0_rectangle_count;
            }
            packet_words = packet_size = 0;
            return;
        }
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
            const unsigned x = packet[1] & 0x3f0u;
            const unsigned y = (packet[1] >> 16) & 0x1ffu;
            const unsigned rectangle_width_raw = packet[2] & 0x3ffu;
            const unsigned rectangle_height_raw = packet[2] >> 16;
            unsigned rectangle_width = rectangle_width_raw == 0u
                ? 0x400u
                : (rectangle_width_raw + 15u) & 0x3f0u;
            unsigned rectangle_height = rectangle_height_raw == 0u
                ? 0x200u
                : rectangle_height_raw & 0x1ffu;
            for (unsigned py = 0; py < rectangle_height; ++py) {
                for (unsigned px = 0; px < rectangle_width; ++px) {
                    const unsigned index =
                        ((y + py) & 511u) * width +
                        ((x + px) & 1023u);
                    if (vram) {
                        vram[index] = static_cast<unsigned short>(
                            color_24_to_15(packet[0]));
                    }
                    ++write_count;
                }
            }
        } else if (command >= 0x80u && command <= 0x9fu) {
            ++gp0_transfer_count;
            const unsigned source_x = packet[1] & 1023u;
            const unsigned source_y = (packet[1] >> 16) & 511u;
            const unsigned destination_x = packet[2] & 1023u;
            const unsigned destination_y =
                (packet[2] >> 16) & 511u;
            const unsigned copy_width =
                (packet[3] & 0x3ffu) == 0u
                    ? 1024u
                    : (packet[3] & 0x3ffu);
            const unsigned copy_height =
                ((packet[3] >> 16) & 0x1ffu) == 0u
                    ? 512u
                    : ((packet[3] >> 16) & 0x1ffu);
            for (unsigned py = 0u; py < copy_height; ++py) {
                unsigned short row[width]{};
                if (vram) {
                    for (unsigned px = 0u; px < copy_width; ++px) {
                        const unsigned source =
                            ((source_y + py) & 511u) * width +
                            ((source_x + px) & 1023u);
                        row[px] = vram[source];
                    }
                }
                for (unsigned px = 0u; px < copy_width; ++px) {
                    if (!vram) continue;
                    const unsigned destination =
                        ((destination_y + py) & 511u) * width +
                        ((destination_x + px) & 1023u);
                    if (!draw_mask_check ||
                        (vram[destination] & 0x8000u) == 0u) {
                        vram[destination] = static_cast<unsigned short>(
                            row[px] | (draw_mask ? 0x8000u : 0u));
                    }
                    ++write_count;
                }
            }
        } else if (command >= 0xa0u && command <= 0xbfu) {
            ++gp0_transfer_count;
            upload_x = packet[1] & 1023u;
            upload_y = (packet[1] >> 16) & 511u;
            upload_width = packet[2] & 0x3ffu;
            if (upload_width == 0u) upload_width = 1024u;
            unsigned upload_height = (packet[2] >> 16) & 0x1ffu;
            if (upload_height == 0u) upload_height = 512u;
            upload_remaining = upload_width * upload_height;
            upload_column = 0;
            command_cycles = 0;
        } else if (command >= 0xc0u && command <= 0xdfu) {
            ++gp0_transfer_count;
            read_x = packet[1] & 1023u;
            read_y = (packet[1] >> 16) & 511u;
            read_width = packet[2] & 0x3ffu;
            read_height = (packet[2] >> 16) & 0x1ffu;
            if (read_width == 0u) read_width = 1024u;
            if (read_height == 0u) read_height = 512u;
            read_cursor = 0;
            read_active = true;
            command_cycles = 0;
        }
        if (command_cycles == 0u) {
            command_cycles = 0u;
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
        if (command == 0x02u ||
            (command >= 0xa0u && command <= 0xdfu)) return 3u;
        if (command >= 0x80u && command <= 0x9fu) return 4u;
        if (command <= 0x1fu ||
            (command >= 0xe0u && command <= 0xefu) ||
            command == 0xffu) {
            return 1u;
        }
        if (command == 0x1fu) return 1u;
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
                const unsigned index = upload_y * width + x;
                if (vram &&
                    (!draw_mask_check ||
                     (vram[index] & 0x8000u) == 0u)) {
                    const unsigned pixel_value =
                        (word >> (pixel * 16u)) & 0xffffu;
                    vram[index] = static_cast<unsigned short>(
                        pixel_value | (draw_mask ? 0x8000u : 0u));
                }
                ++write_count;
                if (++upload_column == upload_width) {
                    upload_column = 0;
                    upload_y = (upload_y + 1u) & 511u;
                }
            }
            upload_remaining -= count;
            if (upload_remaining == 0u) {
                command_cycles = 0;
            }
            return 0;
        }
        if (polyline_pending) {
            if (polyline_shaded && polyline_waiting_for_color) {
                polyline_color = word;
                polyline_waiting_for_color = false;
                return 0;
            }
            if ((word & 0xf000f000u) == 0x50005000u) {
                polyline_pending = false;
                return 0;
            }
            draw_line_segment(
                polyline_position,
                word,
                polyline_start_color,
                polyline_shaded ? polyline_color : polyline_start_color,
                polyline_shaded,
                polyline_transparent);
            polyline_position = word;
            polyline_start_color = polyline_color;
            polyline_waiting_for_color = polyline_shaded;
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
            draw_status =
                (word & 0x7ffu) |
                ((word & 0x800u) << 4u);
            texture_page_x = (word & 15u) * 64u;
            texture_page_y = ((word >> 4) & 1u) * 256u;
            blend_mode = (word >> 5) & 3u;
            texture_depth = (word >> 7) & 3u;
            dithering = (word & 0x200u) != 0u;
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
            draw_status =
                (draw_status & ~0x1800u) |
                ((word & 3u) << 11u);
            packet_words = packet_size = 0;
        } else if (command == 0x01u) {
            packet_words = packet_size = 0;
        } else if (command == 0x1fu) {
            irq_pending = true;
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
            cancel_transfer();
        } else if (command == 0x02u) {
            irq_pending = false;
        } else if (command == 0x03u) {
            display_enabled = (parameter & 1u) == 0u;
        } else if (command == 0x04u) {
            dma_direction = parameter & 3u;
        } else if (command == 0x05u) {
            display_x = parameter & 0x3feu;
            display_y = (parameter >> 10) & 0x1ffu;
        } else if (command == 0x06u) {
            horizontal_display_range_valid = true;
            horizontal_display_start =
                parameter & 0xfffu;
            horizontal_display_end =
                (parameter >> 12) & 0xfffu;
        } else if (command == 0x07u) {
            vertical_display_range_valid = true;
            vertical_display_start = parameter & 0x3ffu;
            vertical_display_end = (parameter >> 10) & 0x3ffu;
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
            draw_status =
                (draw_status & 0x0000ffffu) |
                ((parameter & 0x80u) ? 0x00004000u : 0u) |
                ((parameter & 0x40u) ? 0x00010000u : 0u) |
                ((parameter & 0x03u) << 17u) |
                ((parameter & 0x04u) ? 0x00080000u : 0u) |
                ((parameter & 0x08u) ? 0x00100000u : 0u) |
                ((parameter & 0x10u) ? 0x00200000u : 0u) |
                ((parameter & 0x20u) ? 0x00400000u : 0u);
        } else if (command == 0x10u) {
            if (parameter == 0x02u) {
                gp0_read_value =
                    (texture_window_mask_x / 8u) |
                    ((texture_window_mask_y / 8u) << 5u) |
                    ((texture_window_offset_x / 8u) << 10u) |
                    ((texture_window_offset_y / 8u) << 15u);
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
        if (!vram || !read_active ||
            read_cursor >= read_width * read_height) {
            read_active = false;
            return 0;
        }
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
        if (read_cursor >= read_width * read_height) read_active = false;
        return vram[first_y * width + first_x] | (second << 16);
    }

    unsigned tick(unsigned cycles)
    {
        if (cycles >= command_cycles) command_cycles = 0;
        else command_cycles -= cycles;

        const unsigned dot_clock_cycles =
            dot_clock_remainder + cycles;
        const unsigned dot_divider = dot_clock_divider();
        last_dot_clock_edges = dot_clock_cycles / dot_divider;
        dot_clock_remainder = dot_clock_cycles % dot_divider;
        display_cycles += cycles;
        const unsigned lines = display_pal
            ? HostTiming::pal_scanlines
            : HostTiming::ntsc_scanlines;
        const unsigned line_cycles = display_pal
            ? HostTiming::pal_scanline_cycles
            : HostTiming::ntsc_scanline_cycles;
        const unsigned vblank_start = display_pal
            ? HostTiming::pal_active_scanlines
            : HostTiming::ntsc_active_scanlines;
        const unsigned line_advance = display_cycles / line_cycles;
        last_hblank_edges = line_advance;
        unsigned vblank_edges = 0u;
        if (line_advance != 0u) {
            display_cycles %= line_cycles;
            const unsigned previous_scanline = scanline;
            const unsigned total_lines = scanline + line_advance;
            const unsigned completed_frames =
                total_lines / lines;
            const unsigned remaining_lines =
                total_lines % lines;
            if (total_lines >= vblank_start) {
                vblank_edges =
                    (total_lines - vblank_start) / lines + 1u -
                    (previous_scanline >= vblank_start ? 1u : 0u);
            }
            scanline = remaining_lines;
            if (display_interlaced && (completed_frames & 1u)) {
                frame_field ^= 1u;
            }
        }
        return vblank_edges;
    }

    unsigned status() const
    {
        const bool vblank = in_vblank();
        unsigned result =
            draw_status |
            (dma_direction << 29u) |
            (display_enabled ? 0u : 0x00800000u) |
            (irq_pending ? 0x01000000u : 0u);
        if (command_cycles == 0u &&
            packet_words == 0u &&
            upload_remaining == 0u &&
            !read_active) {
            result |= 0x04000000u;
        }
        if (read_active) result |= 0x08000000u;
        const bool dma_request =
            (dma_direction == 2u &&
             (upload_remaining != 0u ||
              command_cycles == 0u)) ||
            (dma_direction == 3u && read_active);
        if (dma_request) result |= 0x02000000u;
        if (upload_remaining != 0u || command_cycles == 0u) {
            result |= 0x10000000u;
        }
        if ((frame_field & 1u) != 0u) {
            result |= 0x00002000u;
        }
        if (!vblank) {
            const bool line_bit =
                display_interlaced && display_height >= 480u
                    ? (frame_field & 1u) == 0u
                    : (scanline & 1u) != 0u;
            if (line_bit) result |= 0x80000000u;
        }
        return result;
    }

    void reset()
    {
        packet_words = packet_size = upload_remaining = 0;
        draw_status = 0;
        dma_direction = 0;
        irq_pending = false;
        gp0_read_pending = false;
        gp0_read_value = 0;
        read_active = false;
        display_x = display_y = 0;
        display_width = 320;
        display_height = 240;
        display_pal = false;
        display_24bit = false;
        display_interlaced = false;
        display_enabled = false;
        horizontal_display_start = 0x200u;
        horizontal_display_end = 0xc00u;
        vertical_display_start = 0x10u;
        vertical_display_end = 0x100u;
        horizontal_display_range_valid = true;
        vertical_display_range_valid = true;
        scanline = 0;
        display_cycles = 0;
        dot_clock_remainder = 0;
        last_hblank_edges = 0;
        last_dot_clock_edges = 0;
        command_cycles = 0;
        frame_field = 1u;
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
        dithering = false;
        polyline_pending = false;
    }

private:
    void cancel_transfer()
    {
        upload_remaining = 0u;
        upload_column = 0u;
        packet_words = packet_size = 0u;
        polyline_pending = false;
        command_cycles = 0u;
    }
};

}
#endif
