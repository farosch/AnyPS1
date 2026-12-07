#ifndef ANYPS1_CD_STATUS_PORT_H
#define ANYPS1_CD_STATUS_PORT_H

namespace anyps1 {

struct CdStatusPort {
    static constexpr unsigned executable_entry_enable = 0x1fu;
    static constexpr unsigned double_speed_sector_tick_cycles = 225792u;

    struct QueuedResponse {
        unsigned interrupt = 0u;
        unsigned char values[16]{};
        unsigned count = 0u;
    };

    unsigned index = 0;
    unsigned enable = 0;
    unsigned flags = 0;
    unsigned parameters = 0;
    unsigned parameter_fifo[16]{};
    unsigned location_frames = 150u;
    bool setloc_pending = false;
    unsigned mode = 0x20u;
    unsigned last_command = 0;
    unsigned drive_status = 0u;
    unsigned response = 0;
    bool response_pending = false;
    unsigned char response_fifo[16]{};
    unsigned response_count = 0;
    unsigned response_cursor = 0;
    QueuedResponse response_queue[4]{};
    unsigned queued_response_count = 0u;
    unsigned dropped_response_count = 0u;
    unsigned completing_command = 0;
    unsigned command_delay_cycles = 0u;
    bool command_ack_pending = false;
    unsigned command_ack_delay_cycles = 0u;
    bool muted = false;
    unsigned cd_volume_left_to_left = 0u;
    unsigned cd_volume_right_to_left = 0u;
    unsigned cd_volume_right_to_right = 0u;
    unsigned cd_volume_left_to_right = 0u;
    unsigned cd_volume_write_mask = 0u;
    bool reading = false;
    bool playing = false;
    bool media_present = true;
    bool shell_open = false;
    unsigned next_lba = 0;
    unsigned xa_file_filter = 0;
    unsigned xa_channel_filter = 0;
    bool xa_filter_set = false;
    bool read_stream = false;
    unsigned char sector[2352]{};
    unsigned char fifo[2340]{};
    unsigned char cached_header[8]{};
    bool cached_header_valid = false;
    unsigned staged_size = 0;
    unsigned sector_size = 0;
    unsigned cursor = 0;
    bool data_requested = false;
    bool audio_sector_pending = false;
    bool audio_sector_xa = false;
    bool next_sector_audio = false;
    unsigned audio_file = 0u;
    unsigned audio_channel = 0u;
    unsigned read_delay_cycles = 0;
    unsigned first_track = 1;
    unsigned last_track = 1;
    unsigned track_starts[100]{};
    unsigned disc_sector_count = 0;
    unsigned last_error = 0u;
    unsigned delivered_sector_count = 0u;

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
            sizeof(track_starts) / sizeof(track_starts[0]);
        for (unsigned track = first_track;
             track <= last_track && track - first_track < capacity;
             ++track) {
            const unsigned slot = track - first_track;
            track_starts[slot] =
                slot < start_count ? starts[slot] : 0u;
        }
        media_present = sectors != 0u;
        if (media_present) shell_open = false;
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
            for (unsigned offset = 0u; offset < key_length; ++offset) {
                if (text[position + offset] != key[offset]) {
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
                parsed = parsed * 10u + (text[cursor] - '0');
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

    void configure_tracks_from_manifest(const char* text, unsigned size)
    {
        if (!text || size == 0u) return;
        unsigned first = 0u;
        unsigned last = 0u;
        unsigned starts[100]{};
        unsigned sector_count = disc_sector_count;
        const auto retain_largest_manifest_number =
            [&](const char* key) {
                unsigned search_position = 0u;
                for (;;) {
                    unsigned number_position = 0u;
                    unsigned candidate = 0u;
                    if (!parse_manifest_number(
                            text, size, key, search_position,
                            number_position, candidate)) {
                        break;
                    }
                    if (candidate > sector_count) sector_count = candidate;
                    search_position = number_position;
                }
            };
        retain_largest_manifest_number("\"sector_count\"");
        retain_largest_manifest_number("\"sectorCount\"");
        unsigned position = 0u;
        const char tracks_key[] = "\"tracks\"";
        unsigned tracks_marker = 0u;
        for (position = 0u; position + 8u <= size; ++position) {
            bool matches = true;
            for (unsigned offset = 0u; offset < 8u; ++offset) {
                if (text[position + offset] != tracks_key[offset]) {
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
                first = first == 0u || number < first ? number : first;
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
                first, last, compact, last - first + 1u, sector_count);
        }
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

    unsigned track_for_lba(unsigned lba) const
    {
        unsigned track = first_track;
        for (unsigned candidate = first_track;
             candidate <= last_track;
             ++candidate) {
            const unsigned start = track_start_lba(candidate);
            if (start > lba) break;
            track = candidate;
        }
        return track;
    }

    unsigned current_location_frame() const
    {
        return reading && next_lba != 0u
            ? next_lba - 1u + 150u
            : location_frames;
    }

    void activate_response(const QueuedResponse& queued)
    {
        response_count = queued.count;
        response_cursor = 0u;
        for (unsigned i = 0u; i < queued.count; ++i) {
            response_fifo[i] = queued.values[i];
        }
        response = queued.count ? queued.values[0] : 0u;
        response_pending = queued.count != 0u;
        flags = queued.interrupt;
    }

    void enqueue_response(
        const unsigned char* values,
        unsigned count,
        unsigned interrupt,
        unsigned& interrupt_status)
    {
        QueuedResponse queued{};
        queued.interrupt = interrupt;
        queued.count = count < 16u ? count : 16u;
        for (unsigned i = 0u; i < queued.count; ++i) {
            queued.values[i] = values[i];
        }
        if (flags == 0u && !response_pending) {
            activate_response(queued);
        } else if (queued_response_count <
                   sizeof(response_queue) / sizeof(response_queue[0])) {
            response_queue[queued_response_count++] = queued;
        } else if (interrupt == 1u) {
            response_queue[queued_response_count - 1u] = queued;
            ++dropped_response_count;
        } else {
            ++dropped_response_count;
        }
        if (flags & enable) interrupt_status |= 4u;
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
        for (unsigned i = 0u; i < response_count; ++i) {
            response_fifo[i] = values[i];
        }
        response_cursor = 0u;
        response = response_count ? response_fifo[0] : 0u;
        response_pending = response_count != 0u;
    }

    void promote_response(unsigned& interrupt_status)
    {
        if (flags != 0u || queued_response_count == 0u) return;
        const QueuedResponse queued = response_queue[0];
        for (unsigned i = 1u; i < queued_response_count; ++i) {
            response_queue[i - 1u] = response_queue[i];
        }
        --queued_response_count;
        activate_response(queued);
        if (flags & enable) interrupt_status |= 4u;
    }

    void error_response(unsigned reason, unsigned& interrupt_status)
    {
        const unsigned char values[] = {
            static_cast<unsigned char>(
                drive_status | (reason == 0x10u ? 1u : 0u)),
            static_cast<unsigned char>(reason),
        };
        parameters = 0u;
        last_error = reason;
        enqueue_response(values, 2u, 5u, interrupt_status);
    }

    void status_response(unsigned interrupt, unsigned& interrupt_status)
    {
        const unsigned char values[] = {
            static_cast<unsigned char>(drive_status),
        };
        enqueue_response(values, 1u, interrupt, interrupt_status);
    }

    void command_response(
        const unsigned char* values,
        unsigned count,
        unsigned& interrupt_status)
    {
        enqueue_response(values, count, 3u, interrupt_status);
    }

    void remove()
    {
        flags = parameters = cursor = sector_size = staged_size = 0;
        response_pending = false;
        response_count = response_cursor = 0;
        queued_response_count = 0u;
        drive_status = response = 0;
        completing_command = command_delay_cycles = 0;
        command_ack_pending = false;
        command_ack_delay_cycles = 0u;
        setloc_pending = false;
        xa_file_filter = xa_channel_filter = 0;
        xa_filter_set = false;
        read_stream = false;
        reading = playing = data_requested = false;
        audio_sector_pending = false;
        next_sector_audio = false;
        cached_header_valid = false;
        // BIOS CdRemove detaches the CD driver; it does not eject the disc.
    }

    bool accepts_audio_sector(unsigned file, unsigned channel) const
    {
        return !(mode & 0x08u) || !xa_filter_set ||
            (file == xa_file_filter && channel == xa_channel_filter);
    }

    bool data_ready() const
    {
        return data_requested && sector_size != 0u;
    }

    bool is_raw_sector_read() const
    {
        return (mode & 0x20u) != 0u;
    }

    template<class ReadSector>
    int advance_read(unsigned& irq, ReadSector read_sector)
    {
        if ((!reading && !playing) || audio_sector_pending) {
            return 0;
        }
        if (!media_present || shell_open) {
            reading = false;
            drive_status = shell_open ? 0x10u : 0x02u;
            error_response(shell_open ? 0x08u : 0x80u, irq);
            return 0;
        }
        const unsigned size = next_sector_audio
            ? 2352u
            : is_raw_sector_read() ? 2340u : 2048u;
        if (next_lba >= disc_sector_count) {
            reading = false;
            drive_status = 0x02u;
            status_response(4u, irq);
            return 0;
        }
        if (!read_sector(next_lba, sector, size)) {
            reading = false;
            error_response(0x80u, irq);
            return 0;
        }
        ++next_lba;
        if (size >= 8u && is_raw_sector_read() &&
            !next_sector_audio) {
            for (unsigned i = 0u; i < 8u; ++i) {
                cached_header[i] = sector[i];
            }
            cached_header_valid = true;
        } else {
            const unsigned absolute = next_lba - 1u + 150u;
            cached_header[0] =
                static_cast<unsigned char>(to_bcd((absolute / 75u) / 60u));
            cached_header[1] =
                static_cast<unsigned char>(to_bcd((absolute / 75u) % 60u));
            cached_header[2] =
                static_cast<unsigned char>(to_bcd(absolute % 75u));
            cached_header[3] = 2u;
            for (unsigned i = 4u; i < 8u; ++i) cached_header[i] = 0u;
            cached_header_valid = true;
        }
        const bool xa_audio =
            (mode & 0x40u) != 0u && size == 2340u &&
            sector[3] == 2u &&
            (sector[6] & 0x04u) != 0u &&
            (sector[6] & 0x40u) != 0u;
        if (xa_audio || next_sector_audio) {
            audio_sector_pending = true;
            audio_sector_xa = xa_audio;
            audio_file = sector[4];
            audio_channel = sector[5];
            staged_size = size;
            next_sector_audio = false;
            if ((sector[6] & 0x80u) != 0u) {
                xa_file_filter = xa_channel_filter = 0u;
                xa_filter_set = false;
            }
            if (xa_audio &&
                !accepts_audio_sector(audio_file, audio_channel)) {
                audio_sector_pending = false;
                staged_size = 0u;
                read_delay_cycles = sector_interval_cycles();
            }
            return 0;
        }
        audio_sector_pending = false;
        audio_sector_xa = false;
        next_sector_audio = false;
        staged_size = size;
        if (data_requested) {
            for (unsigned i = 0u; i < size; ++i) fifo[i] = sector[i];
            sector_size = size;
            cursor = 0u;
        }
        read_delay_cycles = sector_interval_cycles();
        response = drive_status;
        status_response(1u, irq);
        ++delivered_sector_count;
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

    void release_audio_sector()
    {
        audio_sector_pending = false;
        audio_sector_xa = false;
        staged_size = 0u;
        sector_size = cursor = 0u;
        read_delay_cycles = sector_interval_cycles();
    }

    unsigned sector_interval_cycles() const
    {
        return (mode & 0x80u) != 0u
            ? double_speed_sector_tick_cycles
            : double_speed_sector_tick_cycles * 2u;
    }

    unsigned read_data()
    {
        if (!data_ready()) return 0u;
        const unsigned value =
            cursor < sector_size ? fifo[cursor] : 0u;
        ++cursor;
        if (cursor >= sector_size) {
            sector_size = cursor = 0;
            staged_size = 0u;
            data_requested = false;
            read_delay_cycles = sector_interval_cycles();
        }
        return value;
    }

    void advance(unsigned& interrupt_status, unsigned cycles = ~0u)
    {
        if (flags || response_pending) return;
        if (command_ack_pending) {
            const unsigned elapsed =
                cycles < command_ack_delay_cycles
                    ? cycles : command_ack_delay_cycles;
            command_ack_delay_cycles -= elapsed;
            if (command_ack_delay_cycles) return;
            command_ack_pending = false;
            status_response(3u, interrupt_status);
            return;
        }
        if (!completing_command) return;
        if (command_delay_cycles) {
            const unsigned elapsed =
                cycles < command_delay_cycles
                    ? cycles : command_delay_cycles;
            command_delay_cycles -= elapsed;
        }
        if (command_delay_cycles) return;
        const unsigned command = completing_command;
        completing_command = 0u;
        if (command == 0x0au) {
            mode = 0x20u;
            drive_status = 2u;
        } else if (command == 0x08u) {
            reading = playing = false;
            drive_status = 2u;
        } else if (command == 0x09u) {
            reading = playing = false;
            drive_status = 2u;
        } else if (command == 0x15u || command == 0x16u ||
                   command == 0x07u) {
            drive_status = 2u;
        } else if (command == 0x1au) {
            const unsigned char values[] = {
                static_cast<unsigned char>(drive_status),
                0x00u,
                0x20u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
            };
            enqueue_response(values, 9u, 2u, interrupt_status);
            return;
        }
        status_response(2u, interrupt_status);
    }

    unsigned read(unsigned port)
    {
        switch (port) {
        case 0:
            return index | (parameters == 0 ? 8u : 0u) |
                (parameters < 16 ? 16u : 0u) |
                (response_pending ? 32u : 0u) |
                (data_ready() ? 64u : 0u) |
                (command_ack_pending || completing_command ? 128u : 0u);
        case 1: {
            if (!response_pending ||
                response_cursor >= response_count) {
                response_pending = false;
                response_count = response_cursor = 0;
                return response;
            }
            const unsigned value = response_fifo[response_cursor++];
            response_pending = response_cursor < response_count;
            return value;
        }
        case 2:
            return read_data();
        case 3:
            return 0xe0u | (index == 1u ? flags : enable);
        default:
            return 0u;
        }
    }

    void recompute_interrupt(unsigned& interrupt_status)
    {
        if (flags & enable) interrupt_status |= 4u;
    }

    void acknowledge(
        unsigned value,
        unsigned& interrupt_status)
    {
        flags &= ~(value & 0x1fu);
        if (flags == 0u) {
            response_pending = false;
            response_count = response_cursor = 0u;
        }
        if (value & 0x40u) {
            parameters = 0u;
        }
        recompute_interrupt(interrupt_status);
        promote_response(interrupt_status);
    }

    int write(unsigned port, unsigned value, unsigned& interrupt_status)
    {
        value &= 0xffu;
        if (port == 0) {
            index = value & 3u;
            return 0;
        }
        if (index == 0 && port == 2) {
            if (parameters < 16u) {
                parameter_fifo[parameters++] = value;
            } else {
                for (unsigned i = 1u; i < 16u; ++i) {
                    parameter_fifo[i - 1u] = parameter_fifo[i];
                }
                parameter_fifo[15u] = value;
            }
            return 0;
        }
        if (index == 1u && port == 2) {
            enable = value & 0x1fu;
            recompute_interrupt(interrupt_status);
            return 0;
        }
        if (index == 0u && port == 3) {
            data_requested = (value & 0x80u) != 0u;
            if (!data_requested) {
                sector_size = cursor = 0u;
            } else if (!sector_size && staged_size) {
                for (unsigned i = 0u; i < staged_size; ++i) {
                    fifo[i] = sector[i];
                }
                sector_size = staged_size;
                cursor = 0u;
            }
            return 0;
        }
        if (index == 1u && port == 3) {
            acknowledge(value, interrupt_status);
            return 0;
        }
        if (index == 2u && port == 2) {
            cd_volume_left_to_left = value;
            cd_volume_write_mask |= 1u;
            return 0;
        }
        if (index == 2u && port == 3) {
            cd_volume_right_to_left = value;
            cd_volume_write_mask |= 2u;
            return 0;
        }
        if (index == 3u && port == 1) {
            cd_volume_write_mask |= 0x10u;
            return 0;
        }
        if (index == 3u && port == 2) {
            cd_volume_right_to_right = value;
            cd_volume_write_mask |= 4u;
            return 0;
        }
        if (index == 3u && port == 3) {
            cd_volume_left_to_right = value;
            cd_volume_write_mask |= 8u;
            return 0;
        }
        if (index != 0u || port != 1) {
            return 17;
        }

        last_command = value;
        if (flags || command_ack_pending || completing_command) {
            error_response(0x80u, interrupt_status);
            return 0;
        }
        const unsigned command = value;
        unsigned error = 0u;
        unsigned expected = 0u;
        switch (command) {
        case 0x00u: expected = 0u; break;
        case 0x01u: expected = 0u; break;
        case 0x02u: expected = 3u; break;
        case 0x03u: expected = 0u; break;
        case 0x04u: expected = 0u; break;
        case 0x05u: expected = 0u; break;
        case 0x06u: expected = 0u; break;
        case 0x07u: expected = 0u; break;
        case 0x08u: expected = 0u; break;
        case 0x09u: expected = 0u; break;
        case 0x0au: expected = 0u; break;
        case 0x0bu: expected = 0u; break;
        case 0x0cu: expected = 0u; break;
        case 0x0du: expected = 2u; break;
        case 0x0eu: expected = 1u; break;
        case 0x0fu: expected = 0u; break;
        case 0x10u: expected = 0u; break;
        case 0x11u: expected = 0u; break;
        case 0x12u: expected = 1u; break;
        case 0x13u: expected = 0u; break;
        case 0x14u: expected = 1u; break;
        case 0x15u: expected = 0u; break;
        case 0x16u: expected = 0u; break;
        case 0x19u: expected = 1u; break;
        case 0x1au: expected = 0u; break;
        case 0x1bu: expected = 0u; break;
        case 0x1du: expected = 2u; break;
        case 0x1eu: expected = 1u; break;
        case 0x1fu: expected = 0u; break;
        default:
            error_response(0x40u, interrupt_status);
            return 0;
        }
        const bool parameter_count_valid =
            (command == 0x03u && parameters <= 1u) ||
            (command == 0x19u &&
             parameters >= 1u && parameters <= 16u) ||
            (command != 0x03u && command != 0x19u &&
             parameters == expected);
        if (!parameter_count_valid) {
            error_response(0x20u, interrupt_status);
            return 0;
        }
        if (shell_open || !media_present) {
            const bool command_without_media =
                command == 0u || command == 1u || command == 0x0au ||
                command == 0x0bu || command == 0x0cu ||
                command == 0x0eu || command == 0x0fu ||
                command == 0x19u;
            if (!command_without_media) {
                error_response(shell_open ? 0x08u : 0x80u, interrupt_status);
                return 0;
            }
        }

        bool second_response = false;
        if (command == 0x02u) {
            unsigned msf[3]{};
            for (unsigned i = 0u; i < 3u; ++i) {
                if (!from_bcd(parameter_fifo[i], msf[i])) {
                    error = 0x10u;
                    break;
                }
            }
            if (msf[1] >= 60u || msf[2] >= 75u) error = 0x10u;
            if (!error) {
                location_frames =
                    (msf[0] * 60u + msf[1]) * 75u + msf[2];
                next_lba =
                    location_frames >= 150u ? location_frames - 150u : 0u;
                setloc_pending = true;
            }
        } else if (command == 0x03u) {
            if (parameters == 1u) {
                unsigned track = 0u;
                if (!from_bcd(parameter_fifo[0], track) ||
                    track < first_track || track > last_track) {
                    error = 0x10u;
                } else {
                    next_lba = track_start_lba(track);
                    location_frames = next_lba + 150u;
                }
            }
            reading = false;
            playing = !error;
            if (!error) drive_status = 0x82u;
        } else if (command == 0x04u || command == 0x05u) {
            const unsigned step =
                (mode & 0x80u) != 0u ? 150u : 75u;
            next_lba = command == 0x04u
                ? disc_sector_count > step &&
                    next_lba < disc_sector_count - step
                    ? next_lba + step : disc_sector_count
                : next_lba >= step ? next_lba - step : 0u;
            location_frames = next_lba + 150u;
            playing = true;
            drive_status = 0x82u;
        } else if (command == 0x06u || command == 0x1bu) {
            read_stream = command == 0x1bu;
            if (location_frames >= 150u) {
                if (!reading || setloc_pending) {
                    next_lba = location_frames - 150u;
                    read_delay_cycles = 0u;
                    staged_size = sector_size = cursor = 0u;
                    data_requested = false;
                    audio_sector_pending = false;
                }
                reading = true;
                playing = false;
                drive_status = 0x22u;
                setloc_pending = false;
            } else {
                error = 0x10u;
            }
        } else if (command == 0x07u) {
            drive_status = 2u;
            second_response = true;
        } else if (command == 0x08u) {
            reading = playing = false;
            staged_size = sector_size = cursor = 0u;
            data_requested = audio_sector_pending = false;
            second_response = true;
        } else if (command == 0x09u) {
            reading = playing = false;
            second_response = true;
        } else if (command == 0x0au) {
            reading = playing = false;
            drive_status = 2u;
            second_response = true;
        } else if (command == 0x0bu || command == 0x0cu) {
            muted = command == 0x0bu;
        } else if (command == 0x0du) {
            xa_file_filter = parameter_fifo[0];
            xa_channel_filter = parameter_fifo[1];
            xa_filter_set = true;
        } else if (command == 0x0eu) {
            mode = parameter_fifo[0];
        } else if (command == 0x0fu) {
            const unsigned char values[] = {
                static_cast<unsigned char>(drive_status),
                static_cast<unsigned char>(mode),
                0u,
                static_cast<unsigned char>(xa_file_filter),
                static_cast<unsigned char>(xa_channel_filter),
            };
            parameters = 0u;
            command_response(
                values, sizeof(values), interrupt_status);
            return 0;
        } else if (command == 0x10u) {
            if (!cached_header_valid) {
                parameters = 0u;
                error_response(0x80u, interrupt_status);
                return 0;
            }
            unsigned char values[8]{};
            values[0] = static_cast<unsigned char>(drive_status);
            for (unsigned i = 0u; i < 7u; ++i) values[i + 1u] =
                cached_header[i];
            parameters = 0u;
            command_response(values, 8u, interrupt_status);
            return 0;
        } else if (command == 0x11u) {
            const unsigned absolute = current_location_frame();
            const unsigned track = track_for_lba(
                absolute >= 150u ? absolute - 150u : 0u);
            const unsigned track_start =
                track_start_lba(track) + 150u;
            const unsigned relative =
                absolute >= track_start ? absolute - track_start : 0u;
            const unsigned char values[] = {
                static_cast<unsigned char>(drive_status),
                static_cast<unsigned char>(to_bcd(track)),
                1u,
                static_cast<unsigned char>(to_bcd(
                    (relative / 75u) / 60u)),
                static_cast<unsigned char>(to_bcd(
                    (relative / 75u) % 60u)),
                static_cast<unsigned char>(to_bcd(relative % 75u)),
                static_cast<unsigned char>(to_bcd(
                    (absolute / 75u) / 60u)),
                static_cast<unsigned char>(to_bcd(
                    (absolute / 75u) % 60u)),
                static_cast<unsigned char>(to_bcd(absolute % 75u)),
            };
            parameters = 0u;
            command_response(values, 9u, interrupt_status);
            return 0;
        } else if (command == 0x12u) {
            reading = playing = false;
            drive_status = 2u;
            second_response = true;
        } else if (command == 0x13u) {
            unsigned char values[] = {
                static_cast<unsigned char>(drive_status),
                static_cast<unsigned char>(to_bcd(first_track)),
                static_cast<unsigned char>(to_bcd(last_track)),
            };
            parameters = 0u;
            command_response(values, 3u, interrupt_status);
            return 0;
        } else if (command == 0x14u) {
            unsigned track = 0u;
            if (!from_bcd(parameter_fifo[0], track)) {
                error = 0x10u;
            } else {
                unsigned lba = 0u;
                if (track == 0u || track == last_track + 1u) {
                    lba = disc_sector_count;
                } else if (track >= first_track && track <= last_track) {
                    lba = track_start_lba(track);
                } else {
                    error = 0x10u;
                }
                if (!error) {
                    const unsigned absolute = lba + 150u;
                    unsigned char values[] = {
                        static_cast<unsigned char>(drive_status),
                        static_cast<unsigned char>(
                            to_bcd((absolute / 75u) / 60u)),
                        static_cast<unsigned char>(
                            to_bcd((absolute / 75u) % 60u)),
                    };
                    parameters = 0u;
                    command_response(values, 3u, interrupt_status);
                    return 0;
                }
            }
        } else if (command == 0x15u || command == 0x16u) {
            reading = playing = false;
            drive_status = 0x42u;
            second_response = true;
        } else if (command == 0x19u) {
            if (parameter_fifo[0] == 0x20u) {
                const unsigned char values[] = {
                    static_cast<unsigned char>(drive_status),
                    0x95u, 0x05u, 0x16u, 0x00u, 0x00u, 0x00u, 0x00u,
                };
                parameters = 0u;
                command_response(values, 8u, interrupt_status);
                return 0;
            }
            error = 0x10u;
        } else if (command == 0x1au) {
            drive_status = 2u;
            second_response = true;
        } else if (command == 0x1du) {
            const unsigned char values[] = {
                static_cast<unsigned char>(drive_status),
                0u,
            };
            parameters = 0u;
            command_response(values, 2u, interrupt_status);
            return 0;
        } else if (command == 0x1eu) {
            reading = playing = false;
            drive_status = 2u;
            second_response = true;
        } else if (command == 0x1fu) {
            reading = playing = false;
            drive_status = 2u;
            second_response = true;
        }
        parameters = 0u;
        if (error) {
            error_response(error, interrupt_status);
            return 0;
        }
        if (command == 0x06u || command == 0x1bu) {
            command_ack_pending = true;
            command_ack_delay_cycles = 40000u;
        } else {
            status_response(3u, interrupt_status);
        }
        if (second_response) {
            completing_command = command;
            command_delay_cycles = 30000u;
        }
        return 0;
    }
};

}
#endif
