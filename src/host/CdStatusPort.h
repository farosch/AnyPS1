#ifndef ANYPS1_CD_STATUS_PORT_H
#define ANYPS1_CD_STATUS_PORT_H

namespace anyps1 {

// The startup status handshake is independent of sector and audio delivery.
struct CdStatusPort {
    // At PS-X EXE handoff the firmware CD driver has enabled INT1 through INT5.
    static constexpr unsigned executable_entry_enable = 0x1fu;
    unsigned index = 0;
    unsigned enable = 0;
    unsigned flags = 0;
    unsigned parameters = 0;
    unsigned parameter_fifo[16]{};
    unsigned location_frames = 0;
    unsigned mode = 0;
    unsigned last_command = 0;
    unsigned drive_status = 0;
    unsigned response = 0;
    bool response_pending = false;
    bool init_completing = false;
    bool muted = false;

    void advance(unsigned& interrupt_status)
    {
        if (!init_completing || flags || response_pending) return;
        init_completing = false;
        mode = 0x20u;
        drive_status = 2u; // Motor on; neither seeking nor reading.
        response = drive_status;
        response_pending = true;
        flags = 2u; // INT2: initialization completed.
        if (flags & enable) interrupt_status |= 4u;
    }

    unsigned read(unsigned port)
    {
        switch (port) {
        case 0: return index | (parameters == 0 ? 8u : 0u) |
                       (parameters < 16 ? 16u : 0u) | (response_pending ? 32u : 0u);
        case 1:
            response_pending = false;
            return response;
        case 3: return 0xe0u | ((index & 1u) ? flags : enable);
        default: return 0; // No sector in the data FIFO.
        }
    }

    int write(unsigned port, unsigned value, unsigned& interrupt_status)
    {
        const unsigned previous_irq = flags & enable;
        value &= 0xffu;
        if (port == 0) {
            index = value & 3u;
        } else if (index == 0 && port == 2) {
            if (parameters >= 16) return 17;
            parameter_fifo[parameters++] = value;
        } else if (index == 1 && port == 2) {
            enable = value & 31u;
        } else if (index == 1 && port == 3) {
            flags &= ~(value & 31u);
            if (value & 64u) parameters = 0;
        } else if (index == 0 && port == 1) {
            last_command = value;
            if (flags || response_pending || init_completing) return 17;
            if (value == 2u) {
                if (parameters != 3u) return 17;
                unsigned msf[3]{};
                for (unsigned i = 0; i < 3; ++i) {
                    const unsigned bcd = parameter_fifo[i];
                    if ((bcd >> 4) > 9 || (bcd & 15u) > 9) return 17;
                    msf[i] = (bcd >> 4) * 10u + (bcd & 15u);
                }
                if (msf[1] >= 60 || msf[2] >= 75) return 17;
                location_frames = (msf[0] * 60u + msf[1]) * 75u + msf[2];
                parameters = 0;
            } else if (value == 0x0eu) {
                if (parameters != 1u) return 17;
                mode = parameter_fifo[0];
                parameters = 0;
            } else if ((value != 1u && value != 0x0au && value != 0x0bu && value != 0x0cu) ||
                       parameters) return 17;
            init_completing = value == 0x0au;
            if (value == 0x0bu || value == 0x0cu) muted = value == 0x0bu;
            response = drive_status;
            response_pending = true;
            flags = 3; // INT3: command acknowledged.
        }
        if (!previous_irq && (flags & enable)) interrupt_status |= 4u;
        return 0;
    }
};

}
#endif
