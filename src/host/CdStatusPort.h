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
    unsigned char response_fifo[16]{};
    unsigned response_count = 0;
    unsigned response_cursor = 0;
    unsigned completing_command = 0;
    bool muted = false;
    bool reading = false;
    unsigned next_lba = 0;
    unsigned xa_file_filter = 0;
    unsigned xa_channel_filter = 0;
    bool xa_filter_set = false;
    bool read_stream = false;
    unsigned char sector[2340]{};
    unsigned char fifo[2340]{};
    unsigned staged_size = 0;
    unsigned sector_size = 0;
    unsigned cursor = 0;
    bool data_requested = false;
    unsigned read_delay_cycles = 0;
    unsigned first_track = 1;
    unsigned last_track = 1;
    unsigned track_starts[100]{};
    unsigned disc_sector_count = 0;

    static unsigned to_bcd(unsigned value)
    {
        return ((value / 10u) << 4u) | (value % 10u);
    }

    static bool from_bcd(unsigned value, unsigned& decoded)
    {
        const unsigned high = value >> 4u;
        const unsigned low = value & 0x0Fu;
        if (high > 9u || low > 9u) return false;
        decoded = high * 10u + low;
        return true;
    }

    void configure_tracks(
        unsigned first,
        unsigned last,
        const unsigned* starts,
        unsigned start_count,
        unsigned sectors)
    {
        first_track = first ? first : 1u;
        last_track = last >= first_track ? last : first_track;
        disc_sector_count = sectors;
        const unsigned capacity =
            static_cast<unsigned>(
                sizeof(track_starts) / sizeof(track_starts[0]));
        for (unsigned track = first_track;
             track <= last_track && track - first_track < capacity;
             ++track) {
            const unsigned index = track - first_track;
            track_starts[index] =
                index < start_count ? starts[index] : 0u;
        }
    }

    static bool parse_manifest_number(
        const char* text,
        unsigned size,
        const char* key,
        unsigned start,
        unsigned& position,
        unsigned& value)
    {
        position = start;
        unsigned key_length = 0u;
        while (key[key_length]) ++key_length;
        for (position = start; position + key_length + 2u <= size;
             ++position) {
            bool matches = true;
            for (unsigned index = 0u; index < key_length; ++index) {
                if (text[position + index] != key[index]) {
                    matches = false;
                    break;
                }
            }
            if (!matches) continue;
            unsigned cursor = position + key_length;
            while (cursor < size &&
                   (text[cursor] == ' ' || text[cursor] == '\t' ||
                    text[cursor] == '\r' || text[cursor] == '\n')) {
                ++cursor;
            }
            if (cursor >= size || text[cursor++] != ':') continue;
            while (cursor < size &&
                   (text[cursor] == ' ' || text[cursor] == '\t')) {
                ++cursor;
            }
            unsigned parsed = 0u;
            bool digits = false;
            while (cursor < size &&
                   text[cursor] >= '0' && text[cursor] <= '9') {
                parsed = parsed * 10u + (unsigned)(text[cursor] - '0');
                ++cursor;
                digits = true;
            }
            if (digits) {
                value = parsed;
                position = cursor;
                return true;
            }
        }
        return false;
    }

    void configure_tracks_from_manifest(
        const char* text,
        unsigned size)
    {
        if (!text || size == 0u) return;
        unsigned first = 0u;
        unsigned last = 0u;
        unsigned starts[100]{};
        unsigned tracks_key = 0u;
        unsigned unused = 0u;
        if (!parse_manifest_number(
                text, size, "\"sector_count\"", 0u,
                tracks_key, unused)) {
            unused = disc_sector_count;
        }
        unsigned position = 0u;
        unsigned tracks_marker = 0u;
        const char tracks_key_text[] = "\"tracks\"";
        for (; position + 8u <= size; ++position) {
            bool matches = true;
            for (unsigned index = 0u; index < 8u; ++index) {
                if (text[position + index] != tracks_key_text[index]) {
                    matches = false;
                    break;
                }
            }
            if (matches) {
                tracks_marker = position + 8u;
                break;
            }
        }
        position = tracks_marker;
        while (position < size) {
            unsigned number_position = 0u;
            unsigned number = 0u;
            if (!parse_manifest_number(
                    text, size, "\"number\"", position,
                    number_position, number)) {
                break;
            }
            unsigned next_number_position = 0u;
            unsigned next_number = 0u;
            const bool has_next =
                parse_manifest_number(
                    text, size, "\"number\"", number_position,
                    next_number_position, next_number);
            unsigned lba_position = 0u;
            unsigned lba = 0u;
            if (!parse_manifest_number(
                    text, size, "\"start_lba\"", number_position,
                    lba_position, lba) ||
                (has_next && lba_position > next_number_position)) {
                position = number_position;
                continue;
            }
            if (number != 0u && number <= 100u) {
                starts[number - 1u] = lba;
                first = first == 0u ? number :
                    (number < first ? number : first);
                last = number > last ? number : last;
            }
            position = lba_position;
        }
        if (first != 0u && last >= first) {
            unsigned compact[100]{};
            for (unsigned track = first; track <= last; ++track) {
                compact[track - first] = starts[track - 1u];
            }
            configure_tracks(
                first, last, compact, last - first + 1u, unused);
        }
    }

    void queue_response(unsigned first)
    {
        response_fifo[0] = static_cast<unsigned char>(first);
        response_count = 1u;
        response_cursor = 0u;
        response = first;
        response_pending = true;
    }

    void queue_response(unsigned first, unsigned second, unsigned third)
    {
        response_fifo[0] = static_cast<unsigned char>(first);
        response_fifo[1] = static_cast<unsigned char>(second);
        response_fifo[2] = static_cast<unsigned char>(third);
        response_count = 3u;
        response_cursor = 0u;
        response = first;
        response_pending = true;
    }

    void queue_response_values(
        const unsigned char* values,
        unsigned count)
    {
        response_count =
            count < sizeof(response_fifo) / sizeof(response_fifo[0])
                ? count
                : sizeof(response_fifo) / sizeof(response_fifo[0]);
        for (unsigned index = 0u; index < response_count; ++index) {
            response_fifo[index] = values[index];
        }
        response_cursor = 0u;
        response = response_count ? response_fifo[0] : 0u;
        response_pending = response_count != 0u;
    }

    unsigned track_start_lba(unsigned track) const
    {
        if (track < first_track || track > last_track ||
            track - first_track >=
                sizeof(track_starts) / sizeof(track_starts[0])) {
            return 0u;
        }
        return track_starts[track - first_track];
    }

    unsigned current_location_frame() const
    {
        return reading && next_lba != 0u
            ? next_lba - 1u + 150u
            : location_frames;
    }

    void remove()
    {
        flags = parameters = cursor = sector_size = staged_size = 0;
        response_pending = completing_command = 0;
        response_count = response_cursor = 0;
        drive_status = response = 0;
        read_delay_cycles = 0;
        xa_file_filter = xa_channel_filter = 0;
        xa_filter_set = false;
        read_stream = false;
        reading = data_requested = false;
    }

    bool accepts_audio_sector(
        unsigned file,
        unsigned channel) const
    {
        return !xa_filter_set ||
            (file == xa_file_filter && channel == xa_channel_filter);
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
        queue_response(drive_status);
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
        const unsigned payload_size =
            ((mode & 0x20u) != 0u || xa_filter_set || read_stream) &&
                    sector_size >= 2060u
                ? 2060u
                : sector_size;
        if (cursor == payload_size) {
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
        queue_response(drive_status);
        flags = 2u; // INT2: command completed.
        if (flags & enable) interrupt_status |= 4u;
    }

    unsigned read(unsigned port)
    {
        switch (port) {
        case 0: return index | (parameters == 0 ? 8u : 0u) |
                       (parameters < 16 ? 16u : 0u) |
                       (response_pending ? 32u : 0u) |
                       (staged_size || sector_size ? 64u : 0u);
        case 1: {
            if (!response_pending || response_cursor >= response_count) {
                response_pending = false;
                response_count = response_cursor = 0;
                return response;
            }
            const unsigned value = response_fifo[response_cursor++];
            response_pending = response_cursor < response_count;
            return value;
        }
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
            } else if (value == 6u || value == 0x15u ||
                       value == 0x1bu) {
                read_stream = value == 0x1bu;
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
            } else if (value == 0x0du) {
                if (parameters != 2u) return 17;
                xa_file_filter = parameter_fifo[0];
                xa_channel_filter = parameter_fifo[1];
                xa_filter_set = true;
                parameters = 0;
            } else if (value == 0x0fu) {
                if (parameters) return 17;
                const unsigned char values[] = {
                    static_cast<unsigned char>(drive_status),
                    static_cast<unsigned char>(mode),
                    static_cast<unsigned char>(xa_file_filter),
                    static_cast<unsigned char>(xa_channel_filter),
                    0u,
                };
                queue_response_values(
                    values, static_cast<unsigned>(sizeof(values)));
                parameters = 0;
            } else if (value == 0x10u) {
                if (parameters) return 17;
                const unsigned absolute = current_location_frame();
                const bool has_sector_header =
                    staged_size != 0u || sector_size != 0u;
                const unsigned char values[] = {
                    static_cast<unsigned char>(drive_status),
                    static_cast<unsigned char>(has_sector_header
                        ? sector[0] : to_bcd(
                            (absolute / 75u) / 60u)),
                    static_cast<unsigned char>(has_sector_header
                        ? sector[1] : to_bcd(
                            (absolute / 75u) % 60u)),
                    static_cast<unsigned char>(has_sector_header
                        ? sector[2] : to_bcd(absolute % 75u)),
                    static_cast<unsigned char>(
                        has_sector_header ? sector[3] :
                            (mode ? 2u : 0u)),
                    static_cast<unsigned char>(
                        has_sector_header ? sector[4] : xa_file_filter),
                    static_cast<unsigned char>(
                        has_sector_header ? sector[5] : xa_channel_filter),
                    static_cast<unsigned char>(
                        has_sector_header ? sector[6] : 0u),
                    static_cast<unsigned char>(
                        has_sector_header ? sector[7] : 0u),
                };
                queue_response_values(
                    values, static_cast<unsigned>(sizeof(values)));
                parameters = 0;
            } else if (value == 0x11u) {
                if (parameters) return 17;
                const unsigned absolute = current_location_frame();
                const unsigned char values[] = {
                    static_cast<unsigned char>(drive_status),
                    static_cast<unsigned char>(to_bcd(1u)),
                    1u,
                    static_cast<unsigned char>(
                        to_bcd((absolute / 75u) / 60u)),
                    static_cast<unsigned char>(
                        to_bcd((absolute / 75u) % 60u)),
                    static_cast<unsigned char>(
                        to_bcd(absolute % 75u)),
                    static_cast<unsigned char>(
                        to_bcd((absolute / 75u) / 60u)),
                    static_cast<unsigned char>(
                        to_bcd((absolute / 75u) % 60u)),
                    static_cast<unsigned char>(
                        to_bcd(absolute % 75u)),
                };
                queue_response_values(
                    values, static_cast<unsigned>(sizeof(values)));
                parameters = 0;
            } else if (value == 0x13u) {
                if (parameters) return 17;
                queue_response(drive_status, to_bcd(first_track),
                               to_bcd(last_track));
            } else if (value == 0x14u) {
                if (parameters != 1u) return 17;
                unsigned track = 0u;
                if (!from_bcd(parameter_fifo[0], track)) return 17;
                unsigned lba = 0u;
                if (track == 0u || track == last_track + 1u) {
                    lba = disc_sector_count;
                } else {
                    if (track < first_track || track > last_track) {
                        return 17;
                    }
                    lba = track_start_lba(track);
                }
                const unsigned absolute = lba + 150u;
                queue_response(
                    drive_status,
                    to_bcd((absolute / 75u) / 60u),
                    to_bcd((absolute / 75u) % 60u));
                parameters = 0;
            } else if ((value != 0u && value != 1u && value != 8u && value != 9u && value != 0x0au && value != 0x0bu &&
                        value != 0x0cu && value != 0x0du && value != 0x13u &&
                        value != 0x0fu && value != 0x10u &&
                        value != 0x11u &&
                        value != 0x1bu) ||
                       parameters) return 17;
            if (value == 9u || value == 0x0au) completing_command = value;
            if (value == 0x0bu || value == 0x0cu) muted = value == 0x0bu;
            response = drive_status;
            if (value == 6u || value == 0x15u || value == 0x1bu)
                drive_status = 0x22u;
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
