#ifndef ANYPS1_GPU_UPLOAD_H
#define ANYPS1_GPU_UPLOAD_H

namespace anyps1 {

struct GpuUpload {
    unsigned origin_x = 0, y = 0, column = 0, width = 0, remaining = 0;

    void begin(unsigned x, unsigned start_y, unsigned size)
    {
        origin_x = x & 1023u;
        y = start_y & 511u;
        column = 0;
        width = ((size - 1u) & 1023u) + 1u;
        remaining = width * ((((size >> 16) - 1u) & 511u) + 1u);
    }

    unsigned write(unsigned short* vram, unsigned word)
    {
        const unsigned count = remaining < 2u ? remaining : 2u;
        for (unsigned i = 0; i < count; ++i) {
            vram[y * 1024u + ((origin_x + column) & 1023u)] =
                static_cast<unsigned short>(word >> (16u * i));
            if (++column == width) {
                column = 0;
                y = (y + 1u) & 511u;
            }
        }
        remaining -= count;
        return count;
    }
};

}
#endif
