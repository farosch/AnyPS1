#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace anyps1 {

struct XaAudioFormat {
    std::uint32_t channels = 1;
    std::uint32_t sample_rate = 37800;
};

inline std::int16_t xa_adpcm_clamp(std::int32_t value)
{
    return static_cast<std::int16_t>(
        std::max(-32768, std::min(32767, value)));
}

inline XaAudioFormat decode_xa_format(std::uint8_t coding)
{
    const std::uint32_t channels = (coding & 1u) != 0u ? 2u : 1u;
    const std::uint32_t sample_rate =
        (coding & 4u) != 0u ? 18900u : 37800u;
    return {channels, sample_rate};
}

inline std::size_t resample_audio_stereo(
    std::int16_t* left,
    std::int16_t* right,
    std::size_t source_frames,
    std::uint32_t source_rate,
    std::uint32_t target_rate,
    std::size_t capacity)
{
    if (source_frames == 0u || source_rate == 0u || target_rate == 0u) return 0u;
    const std::size_t target_frames =
        static_cast<std::size_t>(
            (static_cast<std::uint64_t>(source_frames) * target_rate +
             source_rate / 2u) / source_rate);
    const std::size_t output =
        std::min(target_frames, capacity);
    for (std::size_t index = output; index > 0u; --index) {
        const std::size_t target = index - 1u;
        const std::uint64_t position =
            static_cast<std::uint64_t>(target) * source_rate;
        const std::size_t base =
            static_cast<std::size_t>(position / target_rate);
        const std::size_t next =
            std::min(base + 1u, source_frames - 1u);
        const std::uint32_t fraction =
            static_cast<std::uint32_t>(
                position % target_rate);
        const auto interpolate = [=](std::int16_t first, std::int16_t second) {
            return xa_adpcm_clamp(static_cast<std::int32_t>(
                (first * static_cast<std::int64_t>(target_rate - fraction) +
                 second * static_cast<std::int64_t>(fraction)) /
                target_rate));
        };
        left[target] = interpolate(left[base], left[next]);
        right[target] = interpolate(right[base], right[next]);
    }
    return output;
}

inline std::size_t decode_xa_adpcm_sector(
    const std::uint8_t* sector,
    std::size_t sector_size,
    std::int16_t* left,
    std::int16_t* right,
    std::size_t capacity,
    XaAudioFormat& format)
{
    if (sector == nullptr || sector_size < 24u ||
        left == nullptr || right == nullptr ||
        capacity == 0u) {
        return 0u;
    }
    const bool stereo = (sector[19] & 1u) != 0u;
    format = decode_xa_format(sector[19]);
    const std::size_t xa_channel = sector[17] & 3u;
    const std::size_t channel_count = stereo ? 2u : 1u;
    std::size_t output = 0u;
    std::array<std::int32_t, 4u> old{};
    std::array<std::int32_t, 4u> older{};
    for (std::size_t offset = 24u;
         offset + 128u <= sector_size && output < capacity;
         offset += 128u) {
        const std::uint8_t* block = sector + offset;
        for (std::size_t sample = 0u;
             sample < 28u && output < capacity;
             ++sample) {
            for (std::size_t channel = 0u;
                 channel < channel_count;
                 ++channel) {
                const std::uint8_t* unit =
                    block + (xa_channel * 2u + channel) * 16u;
                const std::uint8_t header = unit[0];
                const std::uint32_t filter = (header >> 4) & 3u;
                const std::uint32_t shift = header & 15u;
                const std::uint8_t packed =
                    unit[2u + (sample >> 1u)];
                const std::int32_t nibble =
                    static_cast<std::int8_t>(
                        ((sample & 1u) != 0u
                            ? packed >> 4u
                            : packed) << 4u) >> 4;
                static constexpr std::int32_t f0[] = {
                    0, 60, 115, 98
                };
                static constexpr std::int32_t f1[] = {
                    0, 0, -52, -55
                };
                const std::int64_t sample_value =
                    (static_cast<std::int64_t>(nibble)
                     << (12u + shift)) +
                    static_cast<std::int64_t>(old[channel]) *
                        f0[filter] +
                    static_cast<std::int64_t>(older[channel]) *
                        f1[filter];
                const std::int32_t decoded =
                    xa_adpcm_clamp(static_cast<std::int32_t>(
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
