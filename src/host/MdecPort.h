#ifndef ANYPS1_MDEC_PORT_H
#define ANYPS1_MDEC_PORT_H

namespace anyps1 {

struct MdecPort {
    unsigned status = 0x80040000u;

    void write_control(unsigned value)
    {
        // Empty output FIFO, idle command unit. DMA1 enable is not BUSY.
        status = 0x80040000u | ((value & 0x40000000u) >> 2);
    }
};

}
#endif
