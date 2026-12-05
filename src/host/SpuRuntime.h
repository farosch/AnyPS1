#ifndef ANYPS1_SPU_RUNTIME_H
#define ANYPS1_SPU_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct SpuRuntime {
    static const uint32_t ram_size = 512u * 1024u;

    uint32_t write_count = 0u;
    uint64_t sample_clock = 0u;
    uint64_t dma_word_count = 0u;
    uint64_t xa_sample_frame_count = 0u;
    uint64_t cd_da_sample_frame_count = 0u;
    uint64_t audio_output_frame_count = 0u;
    uint64_t audio_output_checksum = 2166136261u;
    uint32_t audio_output_peak = 0u;
    uint32_t key_on_event_count = 0u;
    uint32_t key_off_event_count = 0u;
    uint32_t control = 0u;
    uint32_t status = 0u;
    uint32_t cd_volume_left = 0u;
    uint32_t cd_volume_right = 0u;
    int32_t cd_matrix_ll = 0;
    int32_t cd_matrix_lr = 0;
    int32_t cd_matrix_rr = 0;
    int32_t cd_matrix_rl = 0;
    bool cd_matrix_set = false;
    uint32_t main_volume_left = 0u;
    uint32_t main_volume_right = 0u;
    uint32_t voice_volume_left[24]{};
    uint32_t voice_volume_right[24]{};
    uint32_t voice_pitch[24]{};
    uint32_t voice_adsr_lo[24]{};
    uint32_t voice_adsr_hi[24]{};
    uint32_t voice_env[24]{};
    uint32_t voice_phase[24]{};
    uint32_t voice_start_address[24]{};
    uint32_t voice_repeat_address[24]{};
    uint32_t voice_block_address[24]{};
    int32_t voice_adpcm_old[24]{};
    int32_t voice_adpcm_older[24]{};
    int16_t voice_samples[24][28]{};
    uint8_t voice_envelope_stage[24]{};
    bool voice_block_loaded[24]{};
    bool voice_active[24]{};
    uint8_t spu_ram[ram_size]{};
    uint32_t transfer_address = 0u;
    uint64_t direct_word_count = 0u;
    int16_t cd_audio_left[735]{};
    int16_t cd_audio_right[735]{};
    int32_t reverb_buffer[256]{};
    size_t cd_audio_frames = 0u;
    uint64_t xa_sector_count = 0u;
    uint64_t cd_da_sector_count = 0u;
    size_t reverb_index = 0u;

    static int16_t clamp_audio(int32_t value)
    {
        return static_cast<int16_t>(
            value < -32768 ? -32768 :
            value > 32767 ? 32767 : value);
    }

    static uint32_t minimum_value(uint32_t left, uint32_t right)
    {
        return left < right ? left : right;
    }

    static uint32_t maximum_value(uint32_t left, uint32_t right)
    {
        return left > right ? left : right;
    }

    int write(uint32_t address, uint32_t value)
    {
        ++write_count;
        if (address >= 0x1F801C00u && address < 0x1F801D80u) {
            const uint32_t offset = address - 0x1F801C00u;
            const uint32_t voice = offset / 16u;
            const uint32_t register_offset = offset % 16u;
            if (voice < 24u) {
                if (register_offset == 0u)
                    voice_volume_left[voice] = value & 0xFFFFu;
                else if (register_offset == 2u)
                    voice_volume_right[voice] = value & 0xFFFFu;
                else if (register_offset == 4u)
                    voice_pitch[voice] = value & 0xFFFFu;
                else if (register_offset == 6u)
                    voice_start_address[voice] = (value & 0xFFFFu) * 8u;
                else if (register_offset == 8u)
                    voice_adsr_lo[voice] = value & 0xFFFFu;
                else if (register_offset == 10u)
                    voice_adsr_hi[voice] = value & 0xFFFFu;
                else if (register_offset == 12u)
                    voice_env[voice] = value & 0x7FFFu;
                else if (register_offset == 14u)
                    voice_repeat_address[voice] = (value & 0xFFFFu) * 8u;
            }
            return 0;
        }
        if (address == 0x1F801D80u) main_volume_left = value & 0xFFFFu;
        else if (address == 0x1F801D82u) main_volume_right = value & 0xFFFFu;
        else if (address == 0x1F801DAAu) control = value & 0xFFFFu;
        else if (address == 0x1F801DAEu) status = value & 0xFFFFu;
        else if (address == 0x1F801DB0u) cd_volume_left = value & 0xFFFFu;
        else if (address == 0x1F801DB2u) cd_volume_right = value & 0xFFFFu;
        else if (address == 0x1F801DA6u)
            transfer_address = (value & 0xFFFFu) * 8u;
        else if (address == 0x1F801DA8u) {
            if (transfer_address >= ram_size ||
                ram_size - transfer_address < 2u) {
                return 17;
            }
            spu_ram[transfer_address] = static_cast<uint8_t>(value);
            spu_ram[transfer_address + 1u] =
                static_cast<uint8_t>(value >> 8u);
            transfer_address = (transfer_address + 2u) & 0x7FFFFu;
            ++direct_word_count;
        } else if (address == 0x1F801D88u ||
                   address == 0x1F801D8Au ||
                   address == 0x1F801D8Cu ||
                   address == 0x1F801D8Eu) {
            const uint32_t first_voice =
                (address == 0x1F801D8Au || address == 0x1F801D8Eu)
                    ? 16u
                    : 0u;
            const bool key_on =
                address == 0x1F801D88u || address == 0x1F801D8Au;
            if (value != 0u) {
                if (key_on) ++key_on_event_count;
                else ++key_off_event_count;
            }
            for (uint32_t bit = 0u; bit < 16u; ++bit) {
                if ((value & (1u << bit)) == 0u) continue;
                const uint32_t voice = first_voice + bit;
                if (voice >= 24u) continue;
                if (key_on) {
                    voice_active[voice] = true;
                    voice_env[voice] = 0u;
                    voice_envelope_stage[voice] = 0u;
                    voice_phase[voice] = 0u;
                    voice_block_address[voice] =
                        voice_start_address[voice];
                    voice_adpcm_old[voice] =
                        voice_adpcm_older[voice] = 0;
                    for (uint32_t sample = 0u; sample < 28u; ++sample)
                        voice_samples[voice][sample] = 0;
                    voice_block_loaded[voice] = false;
                } else {
                    voice_envelope_stage[voice] = 3u;
                }
            }
        } else if (address < 0x1F801D80u ||
                   address >= 0x1F801E00u) {
            return 17;
        }
        return 0;
    }

    uint32_t read(uint32_t address) const
    {
        if (address >= 0x1F801C00u && address < 0x1F801D80u) {
            const uint32_t offset = address - 0x1F801C00u;
            const uint32_t voice = offset / 16u;
            const uint32_t register_offset = offset % 16u;
            if (voice >= 24u) return 0u;
            if (register_offset == 0u) return voice_volume_left[voice];
            if (register_offset == 2u) return voice_volume_right[voice];
            if (register_offset == 4u) return voice_pitch[voice];
            if (register_offset == 6u)
                return voice_start_address[voice] >> 3u;
            if (register_offset == 8u) return voice_adsr_lo[voice];
            if (register_offset == 10u) return voice_adsr_hi[voice];
            if (register_offset == 12u) return voice_env[voice];
            if (register_offset == 14u)
                return voice_repeat_address[voice] >> 3u;
            return 0u;
        }
        if (address == 0x1F801D80u) return main_volume_left;
        if (address == 0x1F801D82u) return main_volume_right;
        if (address == 0x1F801DAAu) return control;
        if (address == 0x1F801DAEu) return status;
        if (address == 0x1F801DB0u) return cd_volume_left;
        if (address == 0x1F801DB2u) return cd_volume_right;
        if (address == 0x1F801DA6u) return transfer_address >> 3u;
        if (address == 0x1F801DA8u) return 0u;
        return 0u;
    }

    void note_xa_sector()
    {
        ++xa_sector_count;
    }

    void note_cd_da_sector()
    {
        ++cd_da_sector_count;
    }

    void set_cd_matrix(
        uint8_t ll, uint8_t lr, uint8_t rr, uint8_t rl)
    {
        cd_matrix_ll = static_cast<int8_t>(ll);
        cd_matrix_lr = static_cast<int8_t>(lr);
        cd_matrix_rr = static_cast<int8_t>(rr);
        cd_matrix_rl = static_cast<int8_t>(rl);
        cd_matrix_set = true;
    }

    void submit_cd_audio(
        const int16_t* left,
        const int16_t* right,
        size_t frame_count)
    {
        cd_audio_frames = 0u;
        if (left == 0 || right == 0) return;
        const size_t count = frame_count < 735u ? frame_count : 735u;
        for (size_t index = 0u; index < count; ++index) {
            cd_audio_left[index] = left[index];
            cd_audio_right[index] = right[index];
        }
        cd_audio_frames = count;
        cd_da_sample_frame_count += count;
    }

    uint32_t mix(
        int16_t* left,
        int16_t* right,
        size_t frame_count,
        bool cd_muted)
    {
        if (left == 0 || right == 0) return 0u;
        for (size_t frame = 0u; frame < frame_count; ++frame)
            left[frame] = right[frame] = 0;
        if ((control & 0x8000u) == 0u) return 0u;

        uint32_t peak = 0u;
        for (size_t frame = 0u; frame < frame_count; ++frame) {
            int32_t left_mix = 0;
            int32_t right_mix = 0;
            for (uint32_t voice = 0u; voice < 24u; ++voice) {
                const uint32_t pitch = voice_pitch[voice];
                if (pitch == 0u || !voice_active[voice]) continue;
                if (!voice_block_loaded[voice]) {
                    const uint32_t block = voice_block_address[voice];
                    if (block > ram_size ||
                        ram_size - block < 16u) {
                        voice_active[voice] = false;
                        continue;
                    }
                    const uint8_t* data = spu_ram + block;
                    const uint32_t shift = data[0] & 0x0Fu;
                    const uint32_t filter = (data[0] >> 4u) & 3u;
                    static const int32_t f0[] = {0, 60, 115, 98};
                    static const int32_t f1[] = {0, 0, -52, -55};
                    for (size_t sample = 0u; sample < 28u; ++sample) {
                        const uint8_t packed =
                            data[2u + (sample >> 1u)];
                        const int32_t nibble =
                            static_cast<int8_t>(
                                ((sample & 1u) != 0u
                                    ? packed >> 4u
                                    : packed) << 4u) >> 4u;
                        const int64_t scaled =
                            (static_cast<int64_t>(nibble)
                                << (12u + shift)) +
                            static_cast<int64_t>(
                                voice_adpcm_old[voice]) * f0[filter] +
                            static_cast<int64_t>(
                                voice_adpcm_older[voice]) * f1[filter];
                        const int64_t value = scaled >> 6u;
                        voice_samples[voice][sample] =
                            clamp_audio(
                                static_cast<int32_t>(
                                    value < -32768
                                        ? -32768
                                        : value > 32767
                                            ? 32767
                                            : value));
                        voice_adpcm_older[voice] =
                            voice_adpcm_old[voice];
                        voice_adpcm_old[voice] =
                            voice_samples[voice][sample];
                    }
                    voice_block_loaded[voice] = true;
                }
                const uint32_t sample_index =
                    voice_phase[voice] >> 12u;
                voice_phase[voice] += pitch;
                if ((voice_phase[voice] >> 12u) >= 28u) {
                    const uint32_t block = voice_block_address[voice];
                    if (block > ram_size ||
                        ram_size - block < 16u) {
                        voice_active[voice] = false;
                        continue;
                    }
                    const uint8_t flags = spu_ram[block + 1u];
                    voice_phase[voice] %= 28u << 12u;
                    voice_block_loaded[voice] = false;
                    const bool loop_end = (flags & 1u) != 0u;
                    const bool loop_repeat = (flags & 2u) != 0u;
                    if (loop_end && !loop_repeat) {
                        voice_active[voice] = false;
                        continue;
                    }
                    voice_block_address[voice] =
                        loop_end
                            ? voice_repeat_address[voice]
                            : block + 16u;
                }
                uint32_t& envelope = voice_env[voice];
                const uint32_t sustain = minimum_value(
                    0x7FFFu,
                    ((voice_adsr_lo[voice] & 0x0Fu) + 1u) * 0x800u);
                if (voice_envelope_stage[voice] == 0u) {
                    const uint32_t attack_shift =
                        (voice_adsr_lo[voice] >> 10u) & 0x1Fu;
                    const uint32_t step = maximum_value(
                        1u,
                        0x2000u >>
                            minimum_value(14u, attack_shift));
                    envelope = minimum_value(
                        0x7FFFu, envelope + step);
                    if (envelope >= 0x7FFFu)
                        voice_envelope_stage[voice] = 1u;
                } else if (voice_envelope_stage[voice] == 1u) {
                    const uint32_t decay_shift =
                        (voice_adsr_lo[voice] >> 4u) & 0x0Fu;
                    const uint32_t step =
                        maximum_value(
                            1u, 0x400u >> decay_shift);
                    envelope = envelope > sustain
                        ? maximum_value(
                            sustain, envelope - step)
                        : envelope;
                    if (envelope <= sustain)
                        voice_envelope_stage[voice] = 2u;
                } else if (voice_envelope_stage[voice] == 2u) {
                    const uint32_t sustain_shift =
                        (voice_adsr_hi[voice] >> 8u) & 0x1Fu;
                    const bool decrease =
                        (voice_adsr_hi[voice] & 0x8000u) != 0u;
                    const uint32_t step = maximum_value(
                        1u,
                        0x20u >> minimum_value(
                            5u, sustain_shift));
                    envelope = decrease
                        ? (envelope > step
                            ? envelope - step
                            : 0u)
                        : minimum_value(
                            0x7FFFu, envelope + step);
                } else {
                    const uint32_t release_shift =
                        voice_adsr_hi[voice] & 0x1Fu;
                    const uint32_t step =
                        maximum_value(
                            1u, 0x400u >> release_shift);
                    envelope =
                        envelope > step ? envelope - step : 0u;
                    if (envelope == 0u)
                        voice_active[voice] = false;
                }
                const int32_t wave =
                    voice_samples[voice][
                        sample_index < 28u
                            ? sample_index
                            : 0u];
                const int32_t level =
                    static_cast<int32_t>(
                        (wave * envelope) >> 15u);
                left_mix +=
                    (level *
                     static_cast<int32_t>(
                         static_cast<int16_t>(
                             voice_volume_left[voice]))) >> 15u;
                right_mix +=
                    (level *
                     static_cast<int32_t>(
                         static_cast<int16_t>(
                             voice_volume_right[voice]))) >> 15u;
            }
            if (!cd_muted && frame < cd_audio_frames) {
                if (cd_matrix_set) {
                    left_mix +=
                        (cd_audio_left[frame] * cd_matrix_ll +
                         cd_audio_right[frame] * cd_matrix_rl) >> 7u;
                    right_mix +=
                        (cd_audio_right[frame] * cd_matrix_rr +
                         cd_audio_left[frame] * cd_matrix_lr) >> 7u;
                } else {
                    left_mix += cd_audio_left[frame] *
                        static_cast<int32_t>(
                            static_cast<int16_t>(
                                cd_volume_left)) >> 15u;
                    right_mix += cd_audio_right[frame] *
                        static_cast<int32_t>(
                            static_cast<int16_t>(
                                cd_volume_right)) >> 15u;
                }
            }
            const int32_t scaled_left =
                left_mix * static_cast<int32_t>(
                    static_cast<int16_t>(
                        main_volume_left)) >> 15u;
            const int32_t scaled_right =
                right_mix * static_cast<int32_t>(
                    static_cast<int16_t>(
                        main_volume_right)) >> 15u;
            const int32_t delayed_left =
                reverb_buffer[(reverb_index + 128u) & 255u];
            const int32_t delayed_right =
                reverb_buffer[(reverb_index + 192u) & 255u];
            reverb_buffer[reverb_index & 255u] = scaled_left;
            const int32_t reverbed_left =
                scaled_left + ((delayed_left * 3) >> 5u);
            const int32_t reverbed_right =
                scaled_right + ((delayed_right * 3) >> 5u);
            ++reverb_index;
            left[frame] = clamp_audio(reverbed_left);
            right[frame] = clamp_audio(reverbed_right);
            const int16_t output[] = {
                left[frame],
                right[frame]
            };
            for (size_t channel = 0u; channel < 2u; ++channel) {
                const uint16_t sample =
                    static_cast<uint16_t>(output[channel]);
                audio_output_checksum ^= sample & 0xFFu;
                audio_output_checksum *= 16777619u;
                audio_output_checksum ^= sample >> 8u;
                audio_output_checksum *= 16777619u;
            }
            ++audio_output_frame_count;
            const uint32_t left_peak =
                left[frame] < 0
                    ? static_cast<uint32_t>(-left[frame])
                    : static_cast<uint32_t>(left[frame]);
            const uint32_t right_peak =
                right[frame] < 0
                    ? static_cast<uint32_t>(-right[frame])
                    : static_cast<uint32_t>(right[frame]);
            peak = maximum_value(
                peak, maximum_value(left_peak, right_peak));
            audio_output_peak = maximum_value(
                audio_output_peak, peak);
        }
        sample_clock += frame_count;
        return peak;
    }

    uint32_t active_voice_count() const
    {
        uint32_t count = 0u;
        for (uint32_t voice = 0u; voice < 24u; ++voice) {
            if (voice_active[voice]) ++count;
        }
        return count;
    }
};

}
#endif
