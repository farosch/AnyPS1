#ifndef ANYPS1_XA_ADPCM_H
#define ANYPS1_XA_ADPCM_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct XaAudioFormat {
    uint32_t channels = 1;
    uint32_t sample_rate = 37800;
};

inline int16_t xa_adpcm_clamp(int32_t value)
{
    return static_cast<int16_t>(
        value < -32768 ? -32768 : value > 32767 ? 32767 : value);
}

inline XaAudioFormat decode_xa_format(uint8_t coding)
{
    const uint32_t channels = (coding & 1u) != 0u ? 2u : 1u;
    const uint32_t sample_rate =
        (coding & 4u) != 0u ? 18900u : 37800u;
    return {channels, sample_rate};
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

inline size_t resample_audio_stereo(
    int16_t* left,
    int16_t* right,
    size_t source_frames,
    uint32_t source_rate,
    uint32_t target_rate,
    size_t capacity)
{
    if (source_frames == 0u || source_rate == 0u || target_rate == 0u) return 0u;
    const size_t target_frames =
        static_cast<size_t>(
            (static_cast<uint64_t>(source_frames) * target_rate +
             source_rate / 2u) / source_rate);
    const size_t output =
        target_frames < capacity ? target_frames : capacity;
    for (size_t index = output; index > 0u; --index) {
        const size_t target = index - 1u;
        const uint64_t position =
            static_cast<uint64_t>(target) * source_rate;
        const size_t base =
            static_cast<size_t>(position / target_rate);
        const size_t next =
            base + 1u < source_frames ? base + 1u : source_frames - 1u;
        const uint32_t fraction =
            static_cast<uint32_t>(position % target_rate);
        left[target] =
            xa_adpcm_interpolate(
                left[base], left[next], fraction, target_rate);
        right[target] =
            xa_adpcm_interpolate(
                right[base], right[next], fraction, target_rate);
    }
    return output;
}

inline size_t decode_xa_adpcm_sector(
    const uint8_t* sector,
    size_t sector_size,
    int16_t* left,
    int16_t* right,
    size_t capacity,
    XaAudioFormat& format)
{
    if (sector == 0 || sector_size < 24u ||
        left == 0 || right == 0 ||
        capacity == 0u) {
        return 0u;
    }
    const bool stereo = (sector[19] & 1u) != 0u;
    format = decode_xa_format(sector[19]);
    const size_t xa_channel = sector[17] & 3u;
    const size_t channel_count = stereo ? 2u : 1u;
    size_t output = 0u;
    int32_t old[4]{};
    int32_t older[4]{};
    for (size_t offset = 24u;
         offset + 128u <= sector_size && output < capacity;
         offset += 128u) {
        const uint8_t* block = sector + offset;
        for (size_t sample = 0u;
             sample < 28u && output < capacity;
             ++sample) {
            for (size_t channel = 0u;
                 channel < channel_count;
                 ++channel) {
                const uint8_t* unit =
                    block + (xa_channel * 2u + channel) * 16u;
                const uint8_t header = unit[0];
                const uint32_t filter = (header >> 4) & 3u;
                const uint32_t shift = header & 15u;
                const uint8_t packed =
                    unit[2u + (sample >> 1u)];
                const int32_t nibble =
                    static_cast<int8_t>(
                        ((sample & 1u) != 0u
                            ? packed >> 4u
                            : packed) << 4u) >> 4;
                static const int32_t f0[] = {
                    0, 60, 115, 98
                };
                static const int32_t f1[] = {
                    0, 0, -52, -55
                };
                const int64_t sample_value =
                    (static_cast<int64_t>(nibble)
                     << (12u + shift)) +
                    static_cast<int64_t>(old[channel]) *
                        f0[filter] +
                    static_cast<int64_t>(older[channel]) *
                        f1[filter];
                const int32_t decoded =
                    xa_adpcm_clamp(static_cast<int32_t>(
                        sample_value >> 6));
                older[channel] = old[channel];
                old[channel] = decoded;
                if (channel == 0u) left[output] =
                    xa_adpcm_clamp(decoded);
                if (stereo && channel == 1u) right[output] =
                    xa_adpcm_clamp(decoded);
            }
            if (!stereo) right[output] = left[output];
            ++output;
            if (format.sample_rate == 18900u) ++sample;
        }
    }
    return output;
}

}
#endif
