#ifndef ANYPS1_SPU_RUNTIME_H
#define ANYPS1_SPU_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

namespace anyps1 {

struct SpuRuntime {
    static const uint32_t ram_size = 512u * 1024u;
    static const uint32_t sample_period_cycles = 768u;
    static const size_t audio_fifo_frames = 65536u;

    uint32_t write_count = 0u;
    uint64_t sample_clock = 0u;
    uint64_t scheduler_carry = 0u;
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
    uint32_t external_volume_left = 0u;
    uint32_t external_volume_right = 0u;
    uint32_t reverb_volume_left = 0u;
    uint32_t reverb_volume_right = 0u;
    uint32_t main_volume_current_left = 0u;
    uint32_t main_volume_current_right = 0u;
    uint32_t reserved_volume_left = 0u;
    uint32_t reserved_volume_right = 0u;
    int32_t cd_matrix_ll = 0;
    int32_t cd_matrix_lr = 0;
    int32_t cd_matrix_rr = 0;
    int32_t cd_matrix_rl = 0;
    bool cd_matrix_set = false;
    uint32_t main_volume_left = 0u;
    uint32_t main_volume_right = 0u;
    uint32_t voice_volume_left[24]{};
    uint32_t voice_volume_right[24]{};
    uint32_t voice_volume_current_left[24]{};
    uint32_t voice_volume_current_right[24]{};
    uint32_t voice_pitch[24]{};
    uint32_t voice_adsr_lo[24]{};
    uint32_t voice_adsr_hi[24]{};
    uint32_t voice_env[24]{};
    uint32_t voice_phase[24]{};
    uint32_t voice_start_address[24]{};
    uint32_t voice_repeat_address[24]{};
    uint32_t voice_block_address[24]{};
    int16_t voice_history[24][4]{};
    int voice_interpolation_index[24]{};
    int16_t voice_predictor_old[24]{};
    int16_t voice_predictor_older[24]{};
    int16_t voice_samples[24][28]{};
    uint8_t voice_envelope_stage[24]{};
    uint32_t voice_envelope_counter[24]{};
    uint32_t voice_attack_initial[24]{};
    uint8_t voice_key_on_delay[24]{};
    bool voice_block_loaded[24]{};
    bool voice_active[24]{};
    bool voice_endx[24]{};
    uint32_t key_on_latch = 0u;
    uint32_t key_off_latch = 0u;
    uint32_t pitch_modulation = 0u;
    uint32_t noise_mode = 0u;
    uint32_t reverb_mode = 0u;
    uint32_t noise_shift = 0u;
    uint32_t noise_value = 0xaaaaau;
    uint32_t noise_counter = 0u;
    uint32_t irq_address = 0u;
    bool irq9_flag = false;
    uint32_t transfer_mode = 0u;
    uint32_t transfer_control = 0u;
    bool irq_asserted = false;
    uint8_t spu_ram[ram_size]{};
    uint32_t transfer_address = 0u;
    uint64_t direct_word_count = 0u;
    uint16_t reverb_registers[32]{};
    uint32_t capture_offset = 0u;
    int16_t cd_audio_fifo[audio_fifo_frames][2]{};
    size_t cd_audio_read = 0u;
    size_t cd_audio_write = 0u;
    size_t cd_audio_count = 0u;
    int32_t previous_voice_output[24]{};
    uint32_t reverb_current_address = 0u;
    uint32_t reverb_base_address = 0u;
    int32_t reverb_last_left = 0;
    int32_t reverb_last_right = 0;
    uint64_t xa_sector_count = 0u;
    uint64_t cd_da_sector_count = 0u;

    static int16_t clamp_audio(int32_t value)
    {
        return static_cast<int16_t>(
            value < -32768 ? -32768 :
            value > 32767 ? 32767 : value);
    }

    static int16_t multiply_volume(int16_t sample, uint16_t volume)
    {
        return static_cast<int16_t>(
            (static_cast<int32_t>(sample) *
             static_cast<int32_t>(
                 static_cast<int16_t>(volume))) >> 15u);
    }

    static uint32_t minimum_value(uint32_t left, uint32_t right)
    {
        return left < right ? left : right;
    }

    static uint32_t maximum_value(uint32_t left, uint32_t right)
    {
        return left > right ? left : right;
    }

    uint32_t voice_register_address(uint32_t offset) const
    {
        return 0x1F801C00u + offset;
    }

    int write(uint32_t address, uint32_t value)
    {
        ++write_count;
        if (address >= 0x1F801C00u && address < 0x1F801D80u) {
            const uint32_t offset = address - 0x1F801C00u;
            const uint32_t voice = offset / 16u;
            const uint32_t reg = offset % 16u;
            if (voice >= 24u) return 17;
            if (reg == 0u) {
                voice_volume_left[voice] = value & 0xFFFFu;
                voice_volume_current_left[voice] =
                    (value & 0x8000u) ? 0x4000u : value & 0xFFFFu;
            }
            else if (reg == 2u) {
                voice_volume_right[voice] = value & 0xFFFFu;
                voice_volume_current_right[voice] =
                    (value & 0x8000u) ? 0x4000u : value & 0xFFFFu;
            }
            else if (reg == 4u) voice_pitch[voice] = value & 0xFFFFu;
            else if (reg == 6u)
                voice_start_address[voice] = (value & 0xFFFFu) * 8u;
            else if (reg == 8u) voice_adsr_lo[voice] = value & 0xFFFFu;
            else if (reg == 10u) voice_adsr_hi[voice] = value & 0xFFFFu;
            else if (reg == 12u)
                voice_env[voice] = value & 0x7FFFu;
            else if (reg == 14u)
                voice_repeat_address[voice] = (value & 0xFFFFu) * 8u;
            else return 17;
            return 0;
        }
        if (address == 0x1F801D80u) {
            main_volume_left = value & 0xFFFFu;
            main_volume_current_left =
                (value & 0x8000u) ? 0x4000u : value & 0xFFFFu;
        }
        else if (address == 0x1F801D82u) {
            main_volume_right = value & 0xFFFFu;
            main_volume_current_right =
                (value & 0x8000u) ? 0x4000u : value & 0xFFFFu;
        }
        else if (address == 0x1F801D84u)
            reverb_volume_left = value & 0xFFFFu;
        else if (address == 0x1F801D86u)
            reverb_volume_right = value & 0xFFFFu;
        else if (address == 0x1F801D88u) {
            if (value) ++key_on_event_count;
            key_on_latch |= value & 0xFFFFu;
        } else if (address == 0x1F801D8Au) {
            if (value) ++key_on_event_count;
            key_on_latch |= (value & 0x00FFu) << 16u;
        } else if (address == 0x1F801D8Cu) {
            if (value) ++key_off_event_count;
            key_off_latch |= value & 0xFFFFu;
        } else if (address == 0x1F801D8Eu) {
            if (value) ++key_off_event_count;
            key_off_latch |= (value & 0x00FFu) << 16u;
        }
        else if (address == 0x1F801D90u)
            pitch_modulation =
                (pitch_modulation & 0xFF0000u) | (value & 0xFFFFu);
        else if (address == 0x1F801D92u)
            pitch_modulation =
                (pitch_modulation & 0xFFFFu) | ((value & 0xFFu) << 16u);
        else if (address == 0x1F801D94u)
            noise_mode =
                (noise_mode & 0xFF0000u) | (value & 0xFFFFu);
        else if (address == 0x1F801D96u)
            noise_mode =
                (noise_mode & 0xFFFFu) | ((value & 0xFFu) << 16u);
        else if (address == 0x1F801D98u)
            reverb_mode =
                (reverb_mode & 0xFF0000u) | (value & 0xFFFFu);
        else if (address == 0x1F801D9Au)
            reverb_mode =
                (reverb_mode & 0xFFFFu) | ((value & 0xFFu) << 16u);
        else if (address == 0x1F801DA2u) {
            reverb_base_address = ((value & 0xFFFFu) << 3u) & 0x7FFFFu;
            reverb_current_address = reverb_base_address;
        } else if (address == 0x1F801DA4u)
            irq_address = (value & 0xFFFFu) * 8u;
        else if (address == 0x1F801DA6u)
            transfer_address = (value & 0xFFFFu) * 8u;
        else if (address == 0x1F801DA8u) {
            const uint32_t mode =
                (control >> 4u) & 3u;
            if (mode != 1u) return 17;
            if (transfer_address >= ram_size ||
                ram_size - transfer_address < 2u) {
                return 17;
            }
            check_irq(transfer_address);
            spu_ram[transfer_address] = static_cast<uint8_t>(value);
            spu_ram[transfer_address + 1u] =
                static_cast<uint8_t>(value >> 8u);
            transfer_address = (transfer_address + 2u) & 0x7FFFFu;
            ++direct_word_count;
        } else if (address == 0x1F801DAAu) {
            control = value & 0xFFFFu;
            status = (status & 0x7000u) |
                (control & 0x7FFu);
            if ((control & 0x4000u) == 0u) {
                irq9_flag = false;
                irq_asserted = false;
            }
            if ((control & 0x8000u) == 0u) {
                for (uint32_t voice = 0u; voice < 24u; ++voice) {
                    voice_active[voice] = false;
                    voice_env[voice] = 0u;
                }
            }
            check_late_irq();
        } else if (address == 0x1F801DACu)
            transfer_control = value & 0xFFFFu;
        else if (address == 0x1F801DB0u)
            cd_volume_left = value & 0xFFFFu;
        else if (address == 0x1F801DB2u)
            cd_volume_right = value & 0xFFFFu;
        else if (address == 0x1F801DB4u)
            external_volume_left = value & 0xFFFFu;
        else if (address == 0x1F801DB6u)
            external_volume_right = value & 0xFFFFu;
        else if (address == 0x1F801DB8u)
            main_volume_current_left = value & 0x7FFFu;
        else if (address == 0x1F801DBAu)
            main_volume_current_right = value & 0x7FFFu;
        else if (address == 0x1F801DBCu)
            reserved_volume_left = value & 0xFFFFu;
        else if (address == 0x1F801DBEu)
            reserved_volume_right = value & 0xFFFFu;
        else if (address >= 0x1F801DC0u &&
                 address < 0x1F801E00u &&
                 (address & 1u) == 0u) {
            reverb_registers[(address - 0x1F801DC0u) >> 1u] =
                static_cast<uint16_t>(value);
            return 0;
        } else if (address == 0x1F801DAEu ||
                   address == 0x1F801D9Cu ||
                   address == 0x1F801D9Eu) {
            return 0;
        } else {
            return 17;
        }
        return 0;
    }

    uint32_t read(uint32_t address) const
    {
        if (address >= 0x1F801C00u && address < 0x1F801D80u) {
            const uint32_t offset = address - 0x1F801C00u;
            const uint32_t voice = offset / 16u;
            const uint32_t reg = offset % 16u;
            if (voice >= 24u) return 0u;
            if (reg == 0u) return voice_volume_left[voice];
            if (reg == 2u) return voice_volume_right[voice];
            if (reg == 4u) return voice_pitch[voice];
            if (reg == 6u)
                return voice_start_address[voice] >> 3u;
            if (reg == 8u) return voice_adsr_lo[voice];
            if (reg == 10u) return voice_adsr_hi[voice];
            if (reg == 12u) return voice_env[voice];
            if (reg == 14u)
                return voice_repeat_address[voice] >> 3u;
            return 0u;
        }
        if (address == 0x1F801D80u) return main_volume_left;
        if (address == 0x1F801D82u) return main_volume_right;
        if (address == 0x1F801D84u) return reverb_volume_left;
        if (address == 0x1F801D86u) return reverb_volume_right;
        if (address == 0x1F801D88u) return key_on_latch & 0xFFFFu;
        if (address == 0x1F801D8Au) return key_on_latch >> 16u;
        if (address == 0x1F801D8Cu) return key_off_latch & 0xFFFFu;
        if (address == 0x1F801D8Eu) return key_off_latch >> 16u;
        if (address == 0x1F801D90u) return pitch_modulation & 0xFFFFu;
        if (address == 0x1F801D92u) return pitch_modulation >> 16u;
        if (address == 0x1F801D94u) return noise_mode & 0xFFFFu;
        if (address == 0x1F801D96u) return noise_mode >> 16u;
        if (address == 0x1F801D98u) return reverb_mode & 0xFFFFu;
        if (address == 0x1F801D9Au) return reverb_mode >> 16u;
        if (address == 0x1F801D9Cu) return endx_low();
        if (address == 0x1F801D9Eu) return endx_high();
        if (address == 0x1F801DA2u)
            return reverb_base_address >> 3u;
        if (address == 0x1F801DA4u) return irq_address >> 3u;
        if (address == 0x1F801DA6u) return transfer_address >> 3u;
        if (address == 0x1F801DA8u) return 0xffffu;
        if (address == 0x1F801DAAu) return control;
        if (address == 0x1F801DACu) return transfer_control;
        if (address == 0x1F801DAEu) {
            uint32_t result = control & 0x7FFu;
            if (irq9_flag) result |= 0x0040u;
            if ((capture_offset & 0x200u) != 0u)
                result |= 0x0800u;
            return result;
        }
        if (address == 0x1F801DB0u) return cd_volume_left;
        if (address == 0x1F801DB2u) return cd_volume_right;
        if (address == 0x1F801DB4u) return external_volume_left;
        if (address == 0x1F801DB6u) return external_volume_right;
        if (address == 0x1F801DB8u) return main_volume_current_left;
        if (address == 0x1F801DBAu) return main_volume_current_right;
        if (address == 0x1F801DBCu) return reserved_volume_left;
        if (address == 0x1F801DBEu) return reserved_volume_right;
        if (address >= 0x1F801DC0u &&
            address < 0x1F801E00u &&
            (address & 1u) == 0u) {
            return reverb_registers[(address - 0x1F801DC0u) >> 1u];
        }
        return 0u;
    }

    uint32_t endx_low() const
    {
        uint32_t value = 0u;
        for (uint32_t voice = 0u; voice < 16u; ++voice)
            if (voice_endx[voice]) value |= 1u << voice;
        return value;
    }

    uint32_t endx_high() const
    {
        uint32_t value = 0u;
        for (uint32_t voice = 16u; voice < 24u; ++voice)
            if (voice_endx[voice]) value |= 1u << (voice - 16u);
        return value;
    }

    void check_irq(uint32_t address)
    {
        if ((control & 0x4000u) != 0u &&
            !irq9_flag &&
            (address & ~7u) == (irq_address & ~7u)) {
            irq9_flag = true;
            irq_asserted = true;
        }
    }

    void check_late_irq()
    {
        if ((control & 0x4000u) != 0u &&
            (capture_offset & ~7u) == (irq_address & ~7u)) {
            check_irq(capture_offset);
        }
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
        if (left == 0 || right == 0) return;
        const size_t count =
            frame_count < audio_fifo_frames
                ? frame_count : audio_fifo_frames;
        for (size_t i = 0u; i < count; ++i) {
            if (cd_audio_count == audio_fifo_frames) {
                cd_audio_read =
                    (cd_audio_read + 1u) % audio_fifo_frames;
                --cd_audio_count;
            }
            cd_audio_fifo[cd_audio_write][0] = left[i];
            cd_audio_fifo[cd_audio_write][1] = right[i];
            cd_audio_write =
                (cd_audio_write + 1u) % audio_fifo_frames;
            ++cd_audio_count;
        }
        cd_da_sample_frame_count += count;
    }

    void submit_xa_audio(
        const int16_t* left,
        const int16_t* right,
        size_t frame_count)
    {
        const uint64_t before = cd_da_sample_frame_count;
        submit_cd_audio(left, right, frame_count);
        const uint64_t submitted =
            cd_da_sample_frame_count - before;
        cd_da_sample_frame_count = before;
        xa_sample_frame_count += submitted;
    }

    static int32_t gaussian_interpolate(
        const int16_t (&history)[4],
        uint16_t position)
    {
        static const int16_t gaussian[512] = {
#include "host/SpuGaussian.inc"
        };
        const uint32_t phase = position >> 4u;
        const uint32_t coefficients[] = {
            static_cast<uint16_t>(gaussian[0x0FFu - phase]),
            static_cast<uint16_t>(gaussian[0x1FFu - phase]),
            static_cast<uint16_t>(gaussian[0x100u + phase]),
            static_cast<uint16_t>(gaussian[phase]),
        };
        int64_t value = 0;
        for (uint32_t i = 0u; i < 4u; ++i) {
            value +=
                static_cast<int64_t>(history[i]) *
                static_cast<int64_t>(coefficients[i]);
        }
        return static_cast<int32_t>(value >> 15u);
    }

    int16_t decode_adpcm_voice(uint32_t voice)
    {
        if (!voice_block_loaded[voice]) {
            const uint32_t block = voice_block_address[voice] & 0x7FFFFu;
            if (block > ram_size || ram_size - block < 16u) {
                voice_active[voice] = false;
                return 0;
            }
            check_irq(block);
            uint8_t data[16]{};
            for (uint32_t i = 0u; i < 16u; ++i)
                data[i] = spu_ram[(block + i) & 0x7FFFFu];
            const uint32_t raw_shift = data[0] & 0x0Fu;
            const uint32_t shift =
                minimum_value(12u, raw_shift);
            const uint32_t filter = (data[0] >> 4u) & 0x0Fu;
            static const int32_t f0[] =
                {0, 60, 115, 98, 122};
            static const int32_t f1[] =
                {0, 0, -52, -55, -60};
            int32_t old = voice_predictor_old[voice];
            int32_t older = voice_predictor_older[voice];
            for (uint32_t sample = 0u; sample < 28u; ++sample) {
                const uint8_t packed = data[2u + (sample >> 1u)];
                const int32_t nibble =
                    static_cast<int8_t>(
                        ((sample & 1u) ? packed >> 4u : packed)
                        << 4u) >> 4u;
                const int64_t scaled =
                    (static_cast<int64_t>(
                        static_cast<int16_t>(
                            static_cast<uint16_t>(
                                nibble) << 12u)) >> shift) +
                    (filter < 5u
                        ? static_cast<int64_t>(old) * f0[filter] +
                          static_cast<int64_t>(older) * f1[filter]
                        : 0);
                const int16_t decoded =
                    clamp_audio(static_cast<int32_t>(scaled >> 6u));
                voice_samples[voice][sample] = decoded;
                older = old;
                old = decoded;
            }
            voice_predictor_old[voice] = static_cast<int16_t>(old);
            voice_predictor_older[voice] = static_cast<int16_t>(older);
            voice_block_loaded[voice] = true;
            if ((data[1] & 4u) != 0u) {
                voice_repeat_address[voice] =
                    voice_block_address[voice] & ~1u;
            }
        }
        const uint32_t sample =
            (voice_phase[voice] >> 12u) & 31u;
        const uint16_t fraction =
            static_cast<uint16_t>(
                voice_phase[voice] & 0x0fffu);
        if (sample >= 28u) return 0;
        const int previous = voice_interpolation_index[voice];
        if (previous != static_cast<int>(sample)) {
            const int steps =
                previous < 0
                    ? 1
                    : sample >= static_cast<uint32_t>(previous)
                        ? static_cast<int>(
                            sample -
                            static_cast<uint32_t>(previous))
                        : static_cast<int>(
                            28u - static_cast<uint32_t>(previous) +
                            sample);
            for (uint32_t step = 0; step < maximum_value(
                     1u, static_cast<uint32_t>(steps));
                 ++step) {
                const int index =
                    previous < 0
                        ? static_cast<int>(sample)
                        : (previous + step + 1) % 28;
                for (int i = 1; i < 4; ++i)
                    voice_history[voice][i - 1u] =
                        voice_history[voice][i];
                voice_history[voice][3] =
                    voice_samples[voice][index];
            }
            voice_interpolation_index[voice] =
                static_cast<int>(sample);
        }
        return static_cast<int16_t>(
            gaussian_interpolate(
                voice_history[voice], fraction));
    }

    uint32_t advance_adsr_rate(
        uint32_t voice,
        uint32_t level,
        uint32_t rate,
        bool exponential,
        bool decrease,
        bool coarse_frozen = false)
    {
        rate &= 0x7Fu;
        const bool frozen =
            rate == 0x7Fu ||
            (coarse_frozen && rate == 0x7Cu);
        const uint32_t shift = rate >> 2u;
        const uint32_t step =
            shift < 11u ? (11u - shift) > 0u
                ? 1u << (11u - shift) : 1u : 1u;
        const uint32_t counter =
            shift > 11u ? 1u << minimum_value(7u, shift - 11u)
                : 1u;
        const uint32_t effective =
            exponential && !decrease &&
            level >= 0x6000u
                ? step >> 2u : step;
        if (frozen) return level;
        if (++voice_envelope_counter[voice] < counter) return level;
        voice_envelope_counter[voice] = 0u;
        if (!decrease) {
            return minimum_value(
                0x7FFEu, level + maximum_value(1u, effective));
        }
        const uint32_t drop =
            exponential
                ? maximum_value(
                    1u,
                    static_cast<uint32_t>(
                        (static_cast<uint64_t>(effective) *
                         level) >> 15u))
                : effective;
        return level > drop ? level - drop : 0u;
    }

    static uint32_t sweep_volume(
        uint16_t raw,
        uint32_t& current)
    {
        if ((raw & 0x8000u) == 0u) return raw;
        const uint32_t rate = (raw >> 2u) & 0x7Fu;
        const bool decrease = (raw & 0x2000u) != 0u;
        const bool exponential = (raw & 0x4000u) != 0u;
        const uint32_t step =
            maximum_value(
                1u, 0x800u >> minimum_value(11u, rate >> 2u));
        uint32_t effective = step;
        if (exponential && decrease)
            effective =
                maximum_value(
                    1u, (step * current) >> 15u);
        current = decrease
            ? current > effective ? current - effective : 0u
            : minimum_value(0x7FFFu, current + effective);
        return current;
    }

    void tick_envelope(uint32_t voice)
    {
        uint32_t level = voice_env[voice];
        const uint32_t lo = voice_adsr_lo[voice];
        const uint32_t hi = voice_adsr_hi[voice];
        if (voice_envelope_stage[voice] == 0u) {
            level = advance_adsr_rate(
                voice, level,
                ((lo >> 10u) & 0x1Fu) << 2u,
                (lo & 0x8000u) != 0u, false, false);
            if (level >= 0x7FFFu) {
                level = 0x7FFFu;
                voice_envelope_stage[voice] = 1u;
            }
        } else if (voice_envelope_stage[voice] == 1u) {
            const uint32_t sustain =
                minimum_value(
                    0x7FFFu, ((lo & 0x0Fu) + 1u) * 0x800u);
            level = advance_adsr_rate(
                voice, level,
                ((lo >> 4u) & 0x0Fu) << 2u,
                true, true, true);
            if (level <= sustain) {
                level = sustain;
                voice_envelope_stage[voice] = 2u;
            }
        } else if (voice_envelope_stage[voice] == 2u) {
            level = advance_adsr_rate(
                voice, level,
                ((hi >> 8u) & 0x1Fu) << 2u,
                (hi & 0x4000u) != 0u,
                (hi & 0x8000u) != 0u,
                false);
        } else {
            level = advance_adsr_rate(
                voice, level,
                ((hi & 0x1Fu) << 2u),
                true, true, true);
            if (level == 0u) voice_active[voice] = false;
        }
        voice_env[voice] = level;
    }

    void service_keys()
    {
        const uint32_t key_on = key_on_latch & 0xFFFFFFu;
        const uint32_t key_off = key_off_latch & 0xFFFFFFu;
        key_on_latch = key_off_latch = 0u;
        for (uint32_t voice = 0u; voice < 24u; ++voice) {
            if ((key_on & (1u << voice)) != 0u) {
                voice_endx[voice] = false;
                voice_active[voice] = true;
                voice_env[voice] = 0u;
                voice_envelope_stage[voice] = 0u;
                voice_envelope_counter[voice] = 0u;
                voice_phase[voice] = 0u;
                voice_block_address[voice] =
                    voice_start_address[voice] & ~1u;
                voice_block_loaded[voice] = false;
                voice_key_on_delay[voice] = 4u;
                for (uint32_t i = 0u; i < 4u; ++i)
                    voice_history[voice][i] = 0;
                voice_interpolation_index[voice] = -1;
                voice_predictor_old[voice] =
                    voice_predictor_older[voice] = 0;
            }
            if ((key_off & (1u << voice)) != 0u &&
                voice_active[voice] &&
                voice_envelope_stage[voice] != 3u) {
                voice_envelope_stage[voice] = 3u;
            }
        }
    }

    int16_t sample_noise()
    {
        const uint32_t clock =
            (control >> 8u) & 0x3Fu;
        const uint32_t shift = clock >> 2u;
        const uint32_t position = noise_counter++;
        static const uint8_t eighth_masks[] = {
            0x55u, 0x57u, 0x77u, 0x7Fu,
        };
        if (shift < 15u) {
            const uint32_t eighth_shift = 14u - shift;
            const bool eighth_ready =
                (position & ((1u << eighth_shift) - 1u)) == 0u;
            const bool mask_ready =
                (eighth_masks[clock & 3u] &
                 (1u << ((position >> eighth_shift) & 7u))) != 0u;
            if (!eighth_ready || !mask_ready)
                return static_cast<int16_t>(
                    noise_value & 0xFFFFu);
        }
        const uint32_t feedback =
            ((noise_value >> 15u) ^
             (noise_value >> 12u) ^
             (noise_value >> 11u) ^
             (noise_value >> 10u) ^ 1u) & 1u;
        noise_value =
            ((noise_value << 1u) & 0xFFFFu) | feedback;
        return static_cast<int16_t>(noise_value & 0xFFFFu);
    }

    int16_t next_cd_sample(bool cd_muted, bool right)
    {
        if (cd_muted || cd_audio_count == 0u) return 0;
        int32_t sample =
            cd_audio_fifo[cd_audio_read][right ? 1u : 0u];
        if (cd_matrix_set) {
            const int32_t left =
                cd_audio_fifo[cd_audio_read][0];
            const int32_t other =
                cd_audio_fifo[cd_audio_read][1];
            sample = right
                ? ((left * cd_matrix_lr +
                    other * cd_matrix_rr) >> 7u)
                : ((left * cd_matrix_ll +
                    other * cd_matrix_rl) >> 7u);
        }
        sample = multiply_volume(
            clamp_audio(sample),
            static_cast<uint16_t>(
                right ? cd_volume_right : cd_volume_left));
        return clamp_audio(sample);
    }

    void process_reverb(int32_t input_left, int32_t input_right,
                        int32_t& output_left, int32_t& output_right)
    {
        if ((control & 0x0080u) == 0u) {
            output_left = output_right = 0;
            return;
        }
        if ((sample_clock & 1u) != 0u) {
            output_left = reverb_last_left;
            output_right = reverb_last_right;
            return;
        }
        const uint32_t base =
            reverb_base_address & 0x7FFFFu;
        const uint32_t cursor =
            reverb_current_address & 0x7FFFFu;
        const auto read_delay = [this, base, cursor](
            uint16_t offset,
            bool right) {
            const uint32_t distance =
                static_cast<uint32_t>(
                    static_cast<int16_t>(offset) < 0
                        ? -static_cast<int16_t>(offset)
                        : static_cast<int16_t>(offset)) * 4u;
            const uint32_t range = ram_size - base;
            const uint32_t wrapped =
                cursor >= distance
                    ? cursor - distance
                    : base + (range -
                        ((distance - cursor) % range));
            uint32_t address = wrapped & 0x7FFFFEu;
            if (right) address = (address + 2u) & 0x7FFFFEu;
            check_irq(address);
            return static_cast<int32_t>(
                static_cast<int16_t>(
                    spu_ram[address] |
                    (spu_ram[(address + 1u) & 0x7FFFFEu] << 8)));
        };
        int32_t mixed_left = input_left;
        int32_t mixed_right = input_right;
        static const uint8_t delay_indices[] =
            {10u, 12u, 14u, 16u};
        static const uint8_t coefficient_indices[] =
            {3u, 4u, 5u, 6u};
        for (uint32_t comb = 0u; comb < 4u; ++comb) {
            mixed_left +=
                (read_delay(
                    reverb_registers[delay_indices[comb]], false) *
                 static_cast<int16_t>(
                     reverb_registers[
                         coefficient_indices[comb]])) >> 15u;
            mixed_right +=
                (read_delay(
                    reverb_registers[
                        delay_indices[comb] + 1u], true) *
                 static_cast<int16_t>(
                     reverb_registers[
                         coefficient_indices[comb]])) >> 15u;
        }
        const int32_t apf_left =
            read_delay(reverb_registers[0], false);
        const int32_t apf_right =
            read_delay(reverb_registers[1], true);
        output_left = clamp_audio(
            mixed_left +
            ((apf_left *
              static_cast<int16_t>(
                  reverb_registers[8])) >> 15u));
        output_right = clamp_audio(
            mixed_right +
            ((apf_right *
              static_cast<int16_t>(
                  reverb_registers[9])) >> 15u));
        check_irq(cursor);
        const int16_t stored_left =
            clamp_audio(output_left);
        const int16_t stored_right =
            clamp_audio(output_right);
        spu_ram[cursor] = static_cast<uint8_t>(stored_left);
        spu_ram[(cursor + 1u) & 0x7FFFFu] =
            static_cast<uint8_t>(
                static_cast<uint16_t>(stored_left) >> 8u);
        spu_ram[(cursor + 2u) & 0x7FFFFu] =
            static_cast<uint8_t>(stored_right);
        spu_ram[(cursor + 3u) & 0x7FFFFu] =
            static_cast<uint8_t>(
                static_cast<uint16_t>(stored_right) >> 8u);
        reverb_current_address = cursor + 4u;
        if (reverb_current_address >= ram_size)
            reverb_current_address = base;
        reverb_last_left = output_left;
        reverb_last_right = output_right;
    }

    void mix_one_sample(bool cd_muted,
                        int16_t& left_output,
                        int16_t& right_output)
    {
        if ((sample_clock & 1u) == 0u) service_keys();
        int32_t dry_left = 0;
        int32_t dry_right = 0;
        int32_t reverb_left = 0;
        int32_t reverb_right = 0;
        const int16_t noise_sample = sample_noise();
        for (uint32_t voice = 0u; voice < 24u; ++voice) {
            if (!voice_active[voice] ||
                voice_key_on_delay[voice]) {
                if (voice_key_on_delay[voice])
                    --voice_key_on_delay[voice];
                continue;
            }
            const int16_t sample =
                (noise_mode & (1u << voice)) != 0u
                    ? noise_sample
                    : decode_adpcm_voice(voice);
            int32_t pitch = voice_pitch[voice];
            if (voice > 0u &&
                (pitch_modulation & (1u << voice)) != 0u) {
                pitch +=
                    (pitch *
                     (previous_voice_output[voice - 1u] +
                      0x8000)) >> 15u;
                if (pitch > 0x3FFF) pitch = 0x3FFF;
                if (pitch < 0) pitch = 0;
            }
            voice_phase[voice] +=
                static_cast<uint32_t>(pitch);
            if ((voice_phase[voice] >> 12u) >= 28u) {
                const uint32_t block =
                    voice_block_address[voice] & 0x7FFFFu;
                const uint8_t flags = spu_ram[block + 1u];
                voice_phase[voice] %= 28u << 12u;
                voice_block_loaded[voice] = false;
                if ((flags & 1u) != 0u) {
                    voice_endx[voice] = true;
                    voice_block_address[voice] =
                        voice_repeat_address[voice] & ~1u;
                    if ((flags & 2u) == 0u) {
                        voice_active[voice] = false;
                        voice_env[voice] = 0u;
                    }
                } else {
                    voice_block_address[voice] =
                        (block + 16u) & 0x7FFFFu;
                }
            }
            tick_envelope(voice);
            const int32_t level =
                (sample * static_cast<int32_t>(
                    voice_env[voice])) >> 15u;
            previous_voice_output[voice] = level;
            const int32_t left_level =
                (level *
                 static_cast<int32_t>(
                     static_cast<int16_t>(
                         sweep_volume(
                             static_cast<uint16_t>(
                                 voice_volume_left[voice]),
                             voice_volume_current_left[voice])))) >> 15u;
            const int32_t right_level =
                (level *
                 static_cast<int32_t>(
                     static_cast<int16_t>(
                         sweep_volume(
                             static_cast<uint16_t>(
                                 voice_volume_right[voice]),
                             voice_volume_current_right[voice])))) >> 15u;
            dry_left += left_level;
            dry_right += right_level;
            if ((reverb_mode & (1u << voice)) != 0u) {
                reverb_left += left_level;
                reverb_right += right_level;
            }
        }
        const int16_t cd_left =
            (control & 0x0001u) != 0u
                ? next_cd_sample(cd_muted, false) : 0;
        const int16_t cd_right =
            (control & 0x0001u) != 0u
                ? next_cd_sample(cd_muted, true) : 0;
        if (cd_audio_count) {
            cd_audio_read =
                (cd_audio_read + 1u) % audio_fifo_frames;
            --cd_audio_count;
        }
        if ((control & 0x0004u) != 0u) {
            reverb_left += cd_left;
            reverb_right += cd_right;
        }
        if ((control & 0x4000u) == 0u) {
            dry_left = dry_right = 0;
            reverb_left =
                (control & 0x0004u) != 0u ? cd_left : 0;
            reverb_right =
                (control & 0x0004u) != 0u ? cd_right : 0;
        }
        dry_left += cd_left;
        dry_right += cd_right;
        int32_t reverbed_left = 0;
        int32_t reverbed_right = 0;
        process_reverb(
            reverb_left, reverb_right,
            reverbed_left, reverbed_right);
        const bool cd_reverb_enabled =
            (control & 0x0004u) != 0u;
        (void)cd_reverb_enabled;
        dry_left = clamp_audio(
            dry_left +
            process_reverb_volume(
                reverbed_left, reverbed_right, false));
        dry_right = clamp_audio(
            dry_right +
            process_reverb_volume(
                reverbed_left, reverbed_right, true));
        main_volume_current_left =
            sweep_volume(
                static_cast<uint16_t>(main_volume_left),
                main_volume_current_left);
        main_volume_current_right =
            sweep_volume(
                static_cast<uint16_t>(main_volume_right),
                main_volume_current_right);
        const int32_t scaled_left =
            (dry_left *
             static_cast<int32_t>(
                 static_cast<int16_t>(
                     static_cast<uint16_t>(
                         main_volume_current_left)))) >> 15u;
        const int32_t scaled_right =
            (dry_right *
             static_cast<int32_t>(
                 static_cast<int16_t>(
                     static_cast<uint16_t>(
                         main_volume_current_right)))) >> 15u;
        const uint32_t capture =
            capture_offset & 0x3FFu;
        check_irq(capture);
        check_irq((0x200u + capture) & 0x7FFFFu);
        spu_ram[(0x000u + capture) & 0x7FFFFu] =
            static_cast<uint8_t>(cd_left);
        spu_ram[(0x001u + capture) & 0x7FFFFu] =
            static_cast<uint8_t>(
                static_cast<uint16_t>(cd_left) >> 8u);
        spu_ram[(0x200u + capture) & 0x7FFFFu] =
            static_cast<uint8_t>(cd_right);
        spu_ram[(0x201u + capture) & 0x7FFFFu] =
            static_cast<uint8_t>(
                static_cast<uint16_t>(cd_right) >> 8u);
        const int16_t captured_voices[] = {
            static_cast<int16_t>(previous_voice_output[1]),
            static_cast<int16_t>(previous_voice_output[3]),
        };
        for (uint32_t voice = 0u; voice < 2u; ++voice) {
            const uint32_t base =
                voice == 0u ? 0x400u : 0x600u;
            check_irq((base + capture) & 0x7FFFFu);
            spu_ram[
                (base + capture) & 0x7FFFFu] =
                static_cast<uint8_t>(
                    captured_voices[voice]);
            spu_ram[
                (base + capture + 1u) & 0x7FFFFu] =
                static_cast<uint8_t>(
                    static_cast<uint16_t>(
                        captured_voices[voice]) >> 8u);
        }
        capture_offset =
            (capture_offset + 2u) & 0x3FFu;
        ++sample_clock;
        left_output = clamp_audio(scaled_left);
        right_output = clamp_audio(scaled_right);
    }

    int32_t process_reverb_volume(
        int32_t left, int32_t right, bool output_right) const
    {
        const uint32_t volume = output_right
            ? reverb_volume_right : reverb_volume_left;
        return (output_right ? right : left) *
            static_cast<int32_t>(
                static_cast<int16_t>(volume)) >> 15u;
    }

    uint32_t mix(
        int16_t* left,
        int16_t* right,
        size_t frame_count,
        bool cd_muted)
    {
        if (!left || !right || frame_count == 0u) return 0u;
        if ((control & 0x8000u) == 0u) {
            for (size_t frame = 0u; frame < frame_count; ++frame) {
                left[frame] = right[frame] = 0;
                for (size_t channel = 0u; channel < 2u; ++channel) {
                    audio_output_checksum ^= 0u;
                    audio_output_checksum *= 16777619u;
                    audio_output_checksum ^= 0u;
                    audio_output_checksum *= 16777619u;
                }
            }
            audio_output_frame_count += frame_count;
            return 0u;
        }
        uint32_t peak = 0u;
        for (size_t frame = 0u; frame < frame_count; ++frame) {
            mix_one_sample(cd_muted, left[frame], right[frame]);
            const int16_t output[] = {
                left[frame], right[frame]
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
            const uint32_t frame_peak =
                maximum_value(left_peak, right_peak);
            peak = maximum_value(peak, frame_peak);
            audio_output_peak =
                maximum_value(audio_output_peak, frame_peak);
        }
        return peak;
    }

    uint32_t sample_capacity_for_cycles(uint32_t cycles)
    {
        scheduler_carry += cycles;
        const uint32_t samples =
            static_cast<uint32_t>(
                scheduler_carry / sample_period_cycles);
        scheduler_carry %= sample_period_cycles;
        return samples;
    }

    uint32_t active_voice_count() const
    {
        uint32_t count = 0u;
        for (uint32_t voice = 0u; voice < 24u; ++voice)
            if (voice_active[voice]) ++count;
        return count;
    }
};

}
#endif
