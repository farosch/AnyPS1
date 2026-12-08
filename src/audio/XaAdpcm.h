#ifndef ANYPS1_XA_ADPCM_H
#define ANYPS1_XA_ADPCM_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct XaAudioFormat {
    uint32_t channels = 1;
    uint32_t sample_rate = 37800;
};

struct XaDecoderState {
    int32_t old[2]{};
    int32_t older[2]{};
};

struct XaResamplerState {
    int16_t previous_left[6]{};
    int16_t previous_right[6]{};
    uint64_t position_numerator = 0u;
};

inline int16_t xa_adpcm_clamp(int32_t value)
{
    return static_cast<int16_t>(
        value < -32768 ? -32768 :
        value > 32767 ? 32767 : value);
}

inline XaAudioFormat decode_xa_format(uint8_t coding)
{
    return {
        (coding & 1u) != 0u ? 2u : 1u,
        (coding & 4u) != 0u ? 18900u : 37800u,
    };
}

inline int32_t xa_adpcm_decode_sample(
    uint32_t nibble,
    uint32_t shift,
    uint32_t filter,
    int32_t& old,
    int32_t& older)
{
    static const int32_t positive[] = {0, 60, 115, 98};
    static const int32_t negative[] = {0, 0, -52, -55};
    shift = shift > 12u ? 9u : shift;
    filter &= 3u;
    const int32_t signed_nibble =
        static_cast<int8_t>((nibble << 4u) & 0xFFu) >> 4u;
    const int64_t value =
        (static_cast<int64_t>(
            static_cast<int16_t>(
                static_cast<uint16_t>(signed_nibble) << 12u)) >>
         shift) +
        static_cast<int64_t>(old) * positive[filter] +
        static_cast<int64_t>(older) * negative[filter];
    const int32_t decoded =
        xa_adpcm_clamp(static_cast<int32_t>(value >> 6u));
    older = old;
    old = decoded;
    return decoded;
}

inline int32_t xa_adpcm_decode_sample_8(
    uint8_t encoded,
    uint32_t shift,
    uint32_t filter,
    int32_t& old,
    int32_t& older)
{
    static const int32_t positive[] = {0, 60, 115, 98};
    static const int32_t negative[] = {0, 0, -52, -55};
    shift = shift > 12u ? 9u : shift;
    filter &= 3u;
    const int64_t value =
        (static_cast<int64_t>(
            static_cast<int16_t>(
                static_cast<uint16_t>(
                    static_cast<int8_t>(encoded)) << 8u)) >>
         shift) +
        static_cast<int64_t>(old) * positive[filter] +
        static_cast<int64_t>(older) * negative[filter];
    const int32_t decoded =
        xa_adpcm_clamp(static_cast<int32_t>(value >> 6u));
    older = old;
    old = decoded;
    return decoded;
}

inline size_t decode_xa_adpcm_sector_stateful(
    const uint8_t* sector,
    size_t sector_size,
    int16_t* left,
    int16_t* right,
    size_t capacity,
    XaAudioFormat& format,
    XaDecoderState& state)
{
    if (!sector || sector_size < 24u || !left || !right ||
        capacity == 0u) {
        return 0u;
    }
    const size_t header_offset =
        sector_size == 2340u ? 0u : 12u;
    const size_t sound_offset =
        sector_size == 2340u ? 12u : 24u;
    format = decode_xa_format(sector[header_offset + 7u]);
    const bool stereo = format.channels == 2u;
    const bool eight_bit =
        (sector[header_offset + 7u] & 0x10u) != 0u;
    const uint32_t units =
        eight_bit ? 4u : 8u;
    const uint32_t sample_count = 28u;
    const uint32_t sample_stride =
        format.sample_rate == 18900u ? 2u : 1u;
    size_t output = 0u;
    for (size_t group = 0u;
         group < 18u &&
         sound_offset + group * 128u + 128u <= sector_size;
         ++group) {
        const uint8_t* sound =
            sector + sound_offset + group * 128u;
        for (uint32_t pair = 0u;
             pair < (stereo ? units / 2u : units);
             ++pair) {
            for (uint32_t sample = 0u;
                 sample < sample_count && output < capacity;
                 sample += sample_stride) {
                const uint32_t channels = stereo ? 2u : 1u;
                for (uint32_t channel = 0u;
                     channel < channels;
                     ++channel) {
                    const uint32_t unit =
                        stereo ? pair * 2u + channel : pair;
                    const uint8_t header =
                        sound[4u + unit];
                    const uint8_t packed =
                        sound[
                            16u + sample * 4u +
                            (eight_bit ? unit : unit >> 1u)];
                    const uint32_t encoded =
                        eight_bit ? packed :
                        ((unit & 1u)
                            ? packed >> 4u
                            : packed & 0x0Fu);
                    const int32_t decoded =
                        eight_bit
                            ? xa_adpcm_decode_sample_8(
                                static_cast<uint8_t>(encoded),
                                header & 0x0Fu,
                                (header >> 4u) & 3u,
                                state.old[channel],
                                state.older[channel])
                            : xa_adpcm_decode_sample(
                                encoded,
                                header & 0x0Fu,
                                (header >> 4u) & 3u,
                                state.old[channel],
                                state.older[channel]);
                    (channel ? right : left)[output] =
                        xa_adpcm_clamp(decoded);
                    if (!stereo)
                        right[output] = left[output];
                }
                ++output;
            }
        }
    }
    return output;
}

inline int16_t xa_adpcm_interpolate(
    int16_t first,
    int16_t second,
    uint32_t fraction,
    uint32_t target_rate)
{
    return xa_adpcm_clamp(static_cast<int32_t>(
        (static_cast<int64_t>(first) *
             static_cast<int64_t>(target_rate - fraction) +
         static_cast<int64_t>(second) *
             static_cast<int64_t>(fraction)) /
        target_rate));
}

inline size_t resample_audio_stereo_stateful(
    int16_t* left,
    int16_t* right,
    size_t source_frames,
    uint32_t source_rate,
    uint32_t target_rate,
    size_t capacity,
    XaResamplerState& state)
{
    if (source_frames == 0u ||
        source_rate == 0u ||
        target_rate == 0u) return 0u;
    static const int16_t coefficients[7][6] = {
        {0, 0, 32767, 0, 0, 0},
        {1481, -3537, 30945, 4909, -1863, 833},
        {2344, -5437, 27310, 10606, -3716, 1661},
        {2585, -5883, 22348, 16597, -5185, 2306},
        {2306, -5185, 16597, 22348, -5883, 2585},
        {1661, -3716, 10606, 27310, -5437, 2344},
        {833, -1863, 4909, 30945, -3537, 1481},
    };
    static int16_t output_left[4704]{};
    static int16_t output_right[4704]{};
    size_t output = 0u;
    uint64_t position = state.position_numerator;
    const uint64_t source_duration =
        static_cast<uint64_t>(source_frames) * target_rate;
    while (output < capacity &&
           output < 4704u &&
           position < source_duration) {
        const size_t base =
            static_cast<size_t>(position / target_rate);
        const uint32_t remainder =
            static_cast<uint32_t>(position % target_rate);
        const uint32_t phase =
            source_rate == 18900u || source_rate == 37800u
                ? (remainder / 6300u) % 7u
                : ((remainder * 7u) / target_rate) % 7u;
        int64_t left_value = 0;
        int64_t right_value = 0;
        for (int tap = -2; tap <= 3; ++tap) {
            const int64_t source =
                static_cast<int64_t>(base) + tap;
            int16_t left_sample = 0;
            int16_t right_sample = 0;
            if (source < 0) {
                const size_t previous_index =
                    6u -
                    static_cast<size_t>(-source);
                left_sample =
                    state.previous_left[
                        previous_index < 6u
                            ? previous_index : 0u];
                right_sample =
                    state.previous_right[
                        previous_index < 6u
                            ? previous_index : 0u];
            } else if (source <
                       static_cast<int64_t>(source_frames)) {
                left_sample = left[static_cast<size_t>(source)];
                right_sample = right[static_cast<size_t>(source)];
            }
            const int32_t coefficient =
                coefficients[phase][tap + 2];
            left_value += left_sample * coefficient;
            right_value += right_sample * coefficient;
        }
        output_left[output] =
            xa_adpcm_clamp(
                static_cast<int32_t>(left_value >> 15u));
        output_right[output] =
            xa_adpcm_clamp(
                static_cast<int32_t>(right_value >> 15u));
        ++output;
        position += source_rate;
    }
    state.position_numerator =
        position >= source_duration
            ? position - source_duration
            : position;
    const size_t preserved =
        source_frames < 6u ? source_frames : 6u;
    for (size_t i = preserved; i < 6u; ++i) {
        state.previous_left[i] =
            state.previous_right[i] = 0;
    }
    for (size_t i = 0u; i < preserved; ++i) {
        state.previous_left[i] =
            left[source_frames - preserved + i];
        state.previous_right[i] =
            right[source_frames - preserved + i];
    }
    for (size_t i = 0u; i < output; ++i) {
        left[i] = output_left[i];
        right[i] = output_right[i];
    }
    return output;
}

inline size_t resample_audio_stereo(
    int16_t* left,
    int16_t* right,
    size_t source_frames,
    uint32_t source_rate,
    uint32_t target_rate,
    size_t capacity)
{
    XaResamplerState state{};
    return resample_audio_stereo_stateful(
        left, right, source_frames,
        source_rate, target_rate, capacity, state);
}

inline size_t decode_xa_adpcm_sector(
    const uint8_t* sector,
    size_t sector_size,
    int16_t* left,
    int16_t* right,
    size_t capacity,
    XaAudioFormat& format)
{
    XaDecoderState state{};
    return decode_xa_adpcm_sector_stateful(
        sector, sector_size, left, right,
        capacity, format, state);
}

}
#endif
