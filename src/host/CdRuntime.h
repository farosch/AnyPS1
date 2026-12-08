#pragma once

#include "audio/XaAdpcm.h"
#include "host/BiosEventRuntime.h"
#include "host/CdStatusPort.h"
#include "host/SpuRuntime.h"

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

template<typename ReadSector>
inline int advance_cd_runtime(
    CdStatusPort& cd,
    BiosEventRuntime& events,
    uint32_t& interrupt_status,
    uint32_t cycles,
    bool next_sector_audio,
    bool advance_commands,
    ReadSector&& read_sector)
{
    const uint32_t previous_flags = cd.flags;
    if (advance_commands) {
        cd.advance(interrupt_status, cycles);
        if (cd.flags != previous_flags && cd.flags != 0u) {
            events.deliver_cd_interrupt(cd.flags);
        }
    }
    cd.next_sector_audio = next_sector_audio;
    const int status =
        cd.advance_read_timed(
            cycles, interrupt_status, read_sector);
    if (status != 0) return status;
    if (cd.flags != previous_flags && cd.flags != 0u) {
        events.deliver_cd_interrupt(cd.flags);
    }
    return 0;
}

inline size_t submit_cd_audio_sector(
    CdStatusPort& cd,
    SpuRuntime& spu,
    XaDecoderState& xa_decoder,
    XaResamplerState& xa_resampler,
    const uint8_t* raw_sector,
    size_t raw_size,
    int16_t* left,
    int16_t* right,
    size_t sample_capacity)
{
    size_t frame_count = 0u;
    if (cd.audio_sector_xa &&
        cd.accepts_audio_sector(cd.audio_file, cd.audio_channel)) {
        XaAudioFormat format{};
        const size_t decoded_frames =
            decode_xa_adpcm_sector_stateful(
                raw_sector,
                raw_size,
                left,
                right,
                sample_capacity,
                format,
                xa_decoder);
        frame_count = resample_audio_stereo_stateful(
            left,
            right,
            decoded_frames,
            format.sample_rate,
            44100u,
            sample_capacity,
            xa_resampler);
        if (!cd.adpcm_muted) {
            spu.submit_xa_audio(left, right, frame_count);
        }
        spu.note_xa_sector();
    } else if (cd.audio_sector_cdda && raw_size >= 2352u) {
        const size_t stride = (cd.mode & 0x80u) != 0u ? 2u : 1u;
        frame_count = raw_size / 4u / stride;
        if (frame_count > sample_capacity) frame_count = sample_capacity;
        for (size_t frame = 0u; frame < frame_count; ++frame) {
            const size_t offset = frame * 4u * stride;
            left[frame] = static_cast<int16_t>(
                raw_sector[offset] |
                (static_cast<uint16_t>(raw_sector[offset + 1u]) << 8u));
            right[frame] = static_cast<int16_t>(
                raw_sector[offset + 2u] |
                (static_cast<uint16_t>(raw_sector[offset + 3u]) << 8u));
        }
        spu.submit_cd_audio(left, right, frame_count);
        spu.note_cd_da_sector();
    }
    cd.release_audio_sector();
    return frame_count;
}

inline uint32_t mix_spu_runtime(
    SpuRuntime& spu,
    CdStatusPort& cd,
    uint32_t& interrupt_status,
    uint32_t frames,
    int16_t* left,
    int16_t* right,
    size_t output_capacity)
{
    uint32_t frame_count = frames;
    if (frame_count > output_capacity) {
        frame_count = static_cast<uint32_t>(output_capacity);
    }
    spu.mix(left, right, frame_count, cd.muted);
    if (spu.irq_asserted) interrupt_status |= 0x200u;
    return frame_count;
}

}
