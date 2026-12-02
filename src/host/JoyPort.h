#ifndef ANYPS1_JOY_PORT_H
#define ANYPS1_JOY_PORT_H

namespace anyps1 {

struct JoyPort {
    unsigned buttons = 0xffffu;
    unsigned mode = 0u;
    unsigned control = 0u;
    unsigned baud = 0u;
    unsigned transaction = 0u;
    unsigned received = 0xffu;
    bool receive_pending = false;
    bool acknowledged = false;
    bool irq_pending = false;

    static bool handles(unsigned address)
    {
        return address >= 0x1f801040u && address < 0x1f801050u;
    }

    void reset()
    {
        transaction = 0u;
        received = 0xffu;
        receive_pending = false;
        acknowledged = false;
        irq_pending = false;
    }

    void set_controller_buttons(unsigned value)
    {
        buttons = value & 0xffffu;
    }

    unsigned read(unsigned address)
    {
        if (address == 0x1f801040u) {
            receive_pending = false;
            return received;
        }
        if (address == 0x1f801044u) {
            unsigned status = 0x5u;
            if (receive_pending) status |= 0x2u;
            if (acknowledged) status |= 0x80u;
            if (irq_pending) status |= 0x200u;
            return status;
        }
        if (address == 0x1f801048u) return mode;
        if (address == 0x1f80104au) return control;
        if (address == 0x1f80104eu) return baud;
        return 0u;
    }

    int write(unsigned address, unsigned value)
    {
        if (address == 0x1f801040u) {
            const unsigned byte = value & 0xffu;
            if (byte == 0x01u) {
                transaction = 1u;
                received = 0xffu;
            } else if (transaction == 1u && byte == 0x42u) {
                transaction = 2u;
                received = 0x41u;
            } else if (transaction == 2u) {
                transaction = 3u;
                received = 0x5au;
            } else if (transaction == 3u) {
                transaction = 4u;
                received = buttons & 0xffu;
            } else if (transaction == 4u) {
                transaction = 5u;
                received = (buttons >> 8u) & 0xffu;
            } else {
                transaction = 0u;
                received = 0xffu;
            }
            receive_pending = true;
            acknowledged = true;
            irq_pending = (control & 0x1c00u) != 0u;
            return 0;
        }
        if (address == 0x1f801048u) {
            mode = value & 0xffffu;
            return 0;
        }
        if (address == 0x1f80104au) {
            control = value & 0xffffu;
            if ((control & 0x0040u) != 0u) reset();
            if ((control & 0x0010u) != 0u) {
                acknowledged = false;
                irq_pending = false;
            }
            return 0;
        }
        if (address == 0x1f80104eu) {
            baud = value & 0xffffu;
            return 0;
        }
        return 17;
    }
};

}
#endif
