#pragma once

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

inline constexpr size_t cue_max_files = 32u;
inline constexpr size_t cue_max_tracks = 99u;
inline constexpr size_t cue_max_path = 512u;

struct CueFile {
    char path[cue_max_path]{};
    uint32_t path_length = 0u;
};

struct CueTrack {
    uint32_t file_index = 0u;
    uint32_t number = 0u;
    uint32_t start_lba = 0u;
    uint32_t file_sector = 0u;
    uint32_t sector_count = 0u;
    uint32_t index00 = 0u;
    uint32_t index01 = 0u;
    uint32_t pregap = 0u;
    uint32_t postgap = 0u;
    size_t sector_size = 0u;
    bool has_index00 = false;
    bool has_index01 = false;
    bool audio = false;
};

struct CueDisc {
    CueFile files[cue_max_files]{};
    CueTrack tracks[cue_max_tracks]{};
    uint32_t file_count = 0u;
    uint32_t track_count = 0u;
    uint32_t sector_count = 0u;
};

namespace cue_detail {

inline char upper(char value)
{
    return value >= 'a' && value <= 'z'
        ? static_cast<char>(value - 'a' + 'A')
        : value;
}

inline bool space(char value)
{
    return value == ' ' || value == '\t' || value == '\r' ||
        value == '\n';
}

inline bool equal(const char* left, const char* right)
{
    while (*left && *right) {
        if (upper(*left) != upper(*right)) return false;
        ++left;
        ++right;
    }
    return *left == 0 && *right == 0;
}

inline bool token(const char*& cursor, char* output, size_t capacity)
{
    while (space(*cursor)) ++cursor;
    size_t length = 0u;
    if (*cursor == '"') {
        ++cursor;
        while (*cursor && *cursor != '"') {
            if (length + 1u >= capacity) return false;
            output[length++] = *cursor++;
        }
        if (*cursor != '"') return false;
        ++cursor;
    } else {
        while (*cursor && !space(*cursor)) {
            if (length + 1u >= capacity) return false;
            output[length++] = *cursor++;
        }
    }
    output[length] = 0;
    return length != 0u;
}

inline bool number(const char*& cursor, uint32_t& value)
{
    while (space(*cursor)) ++cursor;
    if (*cursor < '0' || *cursor > '9') return false;
    value = 0u;
    do {
        value = value * 10u + static_cast<uint32_t>(*cursor - '0');
        ++cursor;
    } while (*cursor >= '0' && *cursor <= '9');
    return true;
}

inline bool msf(const char* text, uint32_t& sectors)
{
    uint32_t minute = 0u;
    uint32_t second = 0u;
    uint32_t frame = 0u;
    const char* cursor = text;
    if (!number(cursor, minute) || *cursor++ != ':' ||
        !number(cursor, second) || *cursor++ != ':' ||
        !number(cursor, frame) || *cursor != 0 ||
        minute >= 100u || second >= 60u || frame >= 75u) {
        return false;
    }
    sectors = (minute * 60u + second) * 75u + frame;
    return true;
}

inline void copy_error(char* output, size_t capacity, const char* text)
{
    if (output == nullptr || capacity == 0u) return;
    size_t index = 0u;
    while (text[index] && index + 1u < capacity) {
        output[index] = text[index];
        ++index;
    }
    output[index] = 0;
}

}

inline bool parse_cue(
    const char* text,
    size_t size,
    CueDisc& disc,
    char* error,
    size_t error_capacity)
{
    for (size_t index = 0u; index < cue_max_files; ++index) {
        disc.files[index].path[0] = 0;
        disc.files[index].path_length = 0u;
    }
    for (size_t index = 0u; index < cue_max_tracks; ++index) {
        CueTrack& track = disc.tracks[index];
        track.file_index = 0u;
        track.number = 0u;
        track.start_lba = 0u;
        track.file_sector = 0u;
        track.sector_count = 0u;
        track.index00 = 0u;
        track.index01 = 0u;
        track.pregap = 0u;
        track.postgap = 0u;
        track.sector_size = 0u;
        track.has_index00 = false;
        track.has_index01 = false;
        track.audio = false;
    }
    disc.file_count = 0u;
    disc.track_count = 0u;
    disc.sector_count = 0u;
    const char* cursor = text;
    const char* end = text + size;
    bool saw_file = false;
    while (cursor < end) {
        char line[cue_max_path + 128u];
        size_t line_length = 0u;
        while (cursor < end && *cursor != '\n') {
            if (line_length + 1u >= sizeof(line)) {
                cue_detail::copy_error(
                    error, error_capacity, "CUE line is too long");
                return false;
            }
            line[line_length++] = *cursor++;
        }
        if (cursor < end) ++cursor;
        while (line_length && cue_detail::space(line[line_length - 1u])) {
            --line_length;
        }
        line[line_length] = 0;
        const char* line_cursor = line;
        while (cue_detail::space(*line_cursor)) ++line_cursor;
        if (*line_cursor == 0 || *line_cursor == '#' ) continue;

        char keyword[32];
        if (!cue_detail::token(
                line_cursor, keyword, sizeof(keyword))) {
            cue_detail::copy_error(
                error, error_capacity, "CUE directive is invalid");
            return false;
        }
        if (cue_detail::equal(keyword, "REM") ||
            cue_detail::equal(keyword, "TITLE") ||
            cue_detail::equal(keyword, "PERFORMER") ||
            cue_detail::equal(keyword, "CATALOG") ||
            cue_detail::equal(keyword, "SONGWRITER") ||
            cue_detail::equal(keyword, "ISRC")) {
            continue;
        }
        if (cue_detail::equal(keyword, "FILE")) {
            char path[cue_max_path];
            char type[32];
            if (!cue_detail::token(
                    line_cursor, path, sizeof(path)) ||
                !cue_detail::token(
                    line_cursor, type, sizeof(type)) ||
                !cue_detail::equal(type, "BINARY") ||
                disc.file_count >= cue_max_files) {
                cue_detail::copy_error(
                    error, error_capacity,
                    "CUE supports binary FILE entries only");
                return false;
            }
            CueFile& file = disc.files[disc.file_count++];
            size_t index = 0u;
            for (; path[index]; ++index) file.path[index] = path[index];
            file.path[index] = 0;
            file.path_length = static_cast<uint32_t>(index);
            saw_file = true;
            continue;
        }
        if (cue_detail::equal(keyword, "TRACK")) {
            uint32_t track_number = 0u;
            char type[32];
            if (!saw_file || !cue_detail::number(
                    line_cursor, track_number) ||
                !cue_detail::token(
                    line_cursor, type, sizeof(type)) ||
                track_number == 0u ||
                disc.track_count >= cue_max_tracks) {
                cue_detail::copy_error(
                    error, error_capacity,
                    "CUE TRACK appears before FILE or is invalid");
                return false;
            }
            for (uint32_t index = 0u;
                 index < disc.track_count;
                 ++index) {
                if (disc.tracks[index].number == track_number) {
                    cue_detail::copy_error(
                        error, error_capacity,
                        "CUE track number is invalid or duplicated");
                    return false;
                }
            }
            CueTrack& track = disc.tracks[disc.track_count++];
            track.file_index = disc.file_count - 1u;
            track.number = track_number;
            if (cue_detail::equal(type, "AUDIO") ||
                cue_detail::equal(type, "MODE1/2352") ||
                cue_detail::equal(type, "MODE2/2352")) {
                track.sector_size = 2352u;
            } else if (cue_detail::equal(type, "MODE1/2048")) {
                track.sector_size = 2048u;
            } else {
                cue_detail::copy_error(
                    error, error_capacity, "unsupported CUE track type");
                return false;
            }
            track.audio = cue_detail::equal(type, "AUDIO");
            continue;
        }
        if (cue_detail::equal(keyword, "INDEX")) {
            uint32_t index = 0u;
            char timestamp[32];
            if (disc.track_count == 0u ||
                !cue_detail::number(line_cursor, index) ||
                !cue_detail::token(
                    line_cursor, timestamp, sizeof(timestamp))) {
                cue_detail::copy_error(
                    error, error_capacity,
                    "CUE INDEX appears before TRACK or is invalid");
                return false;
            }
            uint32_t frame = 0u;
            if (!cue_detail::msf(timestamp, frame) ||
                (index != 0u && index != 1u)) {
                cue_detail::copy_error(
                    error, error_capacity,
                    "CUE INDEX timestamp is invalid");
                return false;
            }
            CueTrack& track = disc.tracks[disc.track_count - 1u];
            if (index == 0u) {
                track.index00 = frame;
                track.has_index00 = true;
            } else {
                track.index01 = frame;
                track.file_sector = frame;
                track.has_index01 = true;
            }
            continue;
        }
        if (cue_detail::equal(keyword, "PREGAP") ||
            cue_detail::equal(keyword, "POSTGAP")) {
            char timestamp[32];
            uint32_t frame = 0u;
            if (disc.track_count == 0u ||
                !cue_detail::token(
                    line_cursor, timestamp, sizeof(timestamp)) ||
                !cue_detail::msf(timestamp, frame)) {
                cue_detail::copy_error(
                    error, error_capacity,
                    "CUE pregap or postgap timestamp is invalid");
                return false;
            }
            CueTrack& track = disc.tracks[disc.track_count - 1u];
            if (cue_detail::equal(keyword, "PREGAP")) {
                track.pregap += frame;
            } else {
                track.postgap += frame;
            }
            continue;
        }
        if (cue_detail::equal(keyword, "FLAGS")) {
            continue;
        }
        cue_detail::copy_error(
            error, error_capacity, "unsupported CUE directive");
        return false;
    }
    if (disc.track_count == 0u) {
        cue_detail::copy_error(
            error, error_capacity, "CUE sheet has no tracks");
        return false;
    }
    cue_detail::copy_error(error, error_capacity, "");
    return true;
}

template <typename FileSize>
inline bool finalize_cue(
    CueDisc& disc,
    FileSize file_size,
    char* error,
    size_t error_capacity)
{
    uint32_t file_position = 0u;
    uint32_t track_index = 0u;
    uint32_t disc_lba = 0u;
    while (file_position < disc.file_count) {
        uint64_t size = 0u;
        if (!file_size(file_position, size)) {
            cue_detail::copy_error(
                error, error_capacity, "cannot determine CUE file size");
            return false;
        }
        const uint32_t first_track = track_index;
        while (track_index < disc.track_count &&
               disc.tracks[track_index].file_index == file_position) {
            ++track_index;
        }
        if (first_track == track_index) {
            ++file_position;
            continue;
        }
        uint32_t explicit_gap = 0u;
        uint32_t file_sectors = 0u;
        for (uint32_t index = first_track;
             index < track_index;
             ++index) {
            CueTrack& track = disc.tracks[index];
            explicit_gap += track.pregap;
            track.start_lba = disc_lba + explicit_gap + track.file_sector;
            uint32_t end_sector = 0u;
            if (index + 1u < track_index) {
                const CueTrack& next = disc.tracks[index + 1u];
                end_sector = next.has_index00
                    ? next.index00
                    : next.file_sector;
                if (end_sector < track.file_sector) {
                    cue_detail::copy_error(
                        error, error_capacity,
                        "CUE track indexes are out of order");
                    return false;
                }
            } else {
                const uint64_t offset =
                    static_cast<uint64_t>(track.file_sector) *
                    track.sector_size;
                if (track.sector_size == 0u ||
                    offset > size ||
                    (size - offset) % track.sector_size != 0u) {
                    cue_detail::copy_error(
                        error, error_capacity,
                        "CUE track length is not sector-aligned");
                    return false;
                }
                track.sector_count = static_cast<uint32_t>(
                    (size - offset) / track.sector_size);
                end_sector =
                    track.file_sector + track.sector_count;
            }
            if (index + 1u < track_index) {
                track.sector_count =
                    end_sector - track.file_sector;
            }
            if (track.sector_count == 0u) {
                cue_detail::copy_error(
                    error, error_capacity,
                    "CUE track has no readable sectors");
                return false;
            }
            explicit_gap += track.postgap;
            file_sectors = end_sector;
        }
        disc_lba += explicit_gap + file_sectors;
        ++file_position;
    }
    disc.sector_count = disc_lba;
    cue_detail::copy_error(error, error_capacity, "");
    return true;
}

}
