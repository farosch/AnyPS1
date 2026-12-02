#ifndef ANYPS1_CD_STATUS_PORT_H
#define ANYPS1_CD_STATUS_PORT_H

namespace anyps1 {

struct CdStatusPort {
    // At PS-X EXE handoff the firmware CD driver has enabled INT1 through INT5.
    static constexpr unsigned executable_entry_enable = 0x1fu;
    static constexpr unsigned double_speed_sector_tick_cycles = 131072u;
    unsigned index = 0;
    unsigned enable = 0;
    unsigned flags = 0;
    unsigned parameters = 0;
    unsigned parameter_fifo[16]{};
    unsigned location_frames = 150;
    unsigned mode = 0;
    unsigned last_command = 0;
    unsigned drive_status = 0;
    unsigned response = 0;
    bool response_pending = false;
    unsigned completing_command = 0;
    bool muted = false;
    bool reading = false;
    unsigned next_lba = 0;
    unsigned char sector[2340]{};
    unsigned char fifo[2340]{};
    unsigned staged_size = 0;
    unsigned sector_size = 0;
    unsigned cursor = 0;
    bool data_requested = false;
    unsigned read_delay_cycles = 0;

    void remove()
    {
        flags = parameters = cursor = sector_size = staged_size = 0;
        response_pending = completing_command = 0;
        drive_status = response = 0;
        read_delay_cycles = 0;
        reading = data_requested = false;
    }

    template<class ReadSector>
    int advance_read(unsigned& irq, ReadSector read_sector)
    {
        if (!reading || flags || response_pending || staged_size ||
            sector_size) return 0;
        const unsigned size = (mode & 0x20u) ? 2340u : 2048u;
        if (!read_sector(next_lba, sector, size)) return 17;
        ++next_lba;
        staged_size = size;
        response = drive_status;
        response_pending = true;
        flags = 1u;
        if (flags & enable) irq |= 4u;
        return 0;
    }

    template<class ReadSector>
    int advance_read_timed(
        unsigned cycles,
        unsigned& irq,
        ReadSector read_sector)
    {
        if (read_delay_cycles) {
            const unsigned elapsed =
                cycles < read_delay_cycles ? cycles : read_delay_cycles;
            read_delay_cycles -= elapsed;
        }
        if (read_delay_cycles) return 0;
        return advance_read(irq, read_sector);
    }

    unsigned sector_interval_cycles() const
    {
        return (mode & 0x80u) != 0u
            ? double_speed_sector_tick_cycles
            : double_speed_sector_tick_cycles * 2u;
    }

    unsigned read_data()
    {
        if (!data_requested || !sector_size) return 0;
        const unsigned byte = fifo[cursor++];
        if (cursor == sector_size) {
            sector_size = cursor = 0;
            data_requested = false;
            read_delay_cycles = sector_interval_cycles();
        }
        return byte;
    }

    void advance(unsigned& interrupt_status)
    {
        if (!completing_command || flags || response_pending) return;
        if (completing_command == 0x0au) mode = 0x20u;
        completing_command = 0;
        drive_status = 2u; // Motor on; neither seeking nor reading.
        response = drive_status;
        response_pending = true;
        flags = 2u; // INT2: command completed.
        if (flags & enable) interrupt_status |= 4u;
    }

    unsigned read(unsigned port)
    {
        switch (port) {
        case 0: return index | (parameters == 0 ? 8u : 0u) |
                       (parameters < 16 ? 16u : 0u) | (response_pending ? 32u : 0u) |
                       (sector_size && data_requested ? 64u : 0u);
        case 1:
            response_pending = false;
            return response;
        case 3: return 0xe0u | (index == 1u ? flags : enable);
        case 2: return read_data();
        default: return 0;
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
        } else if (index == 1u && port == 2) {
            enable = value & 31u;
        } else if (index == 0 && port == 3) {
            if (data_requested && !(value & 128u)) {
                const bool discarded = sector_size != 0u;
                sector_size = cursor = 0;
                if (discarded) read_delay_cycles = sector_interval_cycles();
            }
            data_requested = (value & 128u) != 0;
            if (data_requested && !sector_size && staged_size) {
                for (unsigned i = 0; i < staged_size; ++i) fifo[i] = sector[i];
                sector_size = staged_size;
                staged_size = cursor = 0;
            }
        } else if (index == 1u && port == 3) {
            flags &= ~(value & 31u);
            if (value & 64u) parameters = 0;
        } else if (index == 0 && port == 1) {
            last_command = value;
            if (flags || completing_command) return 17;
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
            } else if (value == 6u || value == 0x15u) {
                if (parameters || location_frames < 150u) return 17;
                if (!reading) {
                    next_lba = location_frames - 150u;
                    reading = true;
                    read_delay_cycles = 0;
                    staged_size = sector_size = cursor = 0;
                    data_requested = false;
                }
            } else if (value == 0x0eu) {
                if (parameters != 1u) return 17;
                mode = parameter_fifo[0];
                parameters = 0;
            } else if ((value != 0u && value != 1u && value != 8u && value != 9u && value != 0x0au && value != 0x0bu &&
                        value != 0x0cu && value != 0x13u) ||
                       parameters) return 17;
            if (value == 9u || value == 0x0au) completing_command = value;
            if (value == 0x0bu || value == 0x0cu) muted = value == 0x0bu;
            response = drive_status;
            if (value == 6u || value == 0x15u) drive_status = 0x22u;
            if (value == 8u || value == 9u) reading = false;
            if (value == 8u || value == 0x0au) {
                reading = data_requested = false;
                staged_size = sector_size = cursor = 0;
            }
            response_pending = true;
            flags = 3; // INT3: command acknowledged.
        }
        if (!previous_irq && (flags & enable)) interrupt_status |= 4u;
        return 0;
    }
};

}
#endif
