#include "host/NativeMediaRuntime.h"

#include <algorithm>
#include <cstring>

namespace anyps1 {

void NativeMediaRuntime::set_controller_state(std::uint32_t buttons)
{
    controller_buttons = buttons;
}

std::uint32_t NativeMediaRuntime::read(std::uint32_t address) const
{
    (void)address;
    return 0u;
}

int NativeMediaRuntime::write(std::uint32_t address, std::uint32_t value)
{
    (void)value;
    if (address == 0x1F801810u || address == 0x1F801814u) {
        ++gpu_command_count;
        return 0;
    }
    return 17;
}

int NativeMediaRuntime::spu_write(std::uint32_t address, std::uint32_t value)
{
    ++spu_write_count;
    if (address >= 0x1F801C00u && address < 0x1F801D80u) {
        const std::uint32_t offset = address - 0x1F801C00u;
        const std::uint32_t voice = offset / 16u;
        const std::uint32_t register_offset = offset % 16u;
        if (voice < 24u) {
            if (register_offset == 0u) voice_volume_left[voice] = value & 0xFFFFu;
            else if (register_offset == 2u) voice_volume_right[voice] = value & 0xFFFFu;
            else if (register_offset == 4u) voice_pitch[voice] = value & 0xFFFFu;
            else if (register_offset == 6u) voice_adsr_lo[voice] = value & 0xFFFFu;
            else if (register_offset == 8u) voice_adsr_hi[voice] = value & 0xFFFFu;
            else if (register_offset == 10u) voice_env[voice] = value & 0xFFFFu;
        }
        return 0;
    }
    switch (address) {
    case 0x1F801DAAu:
        spu_control = value & 0xFFFFu;
        break;
    case 0x1F801DAEu:
        spu_status = value & 0xFFFFu;
        break;
    case 0x1F801DB0u:
        spu_main_volume_left = value & 0xFFFFu;
        break;
    case 0x1F801DB2u:
        spu_main_volume_right = value & 0xFFFFu;
        break;
    case 0x1F801DB4u:
        spu_cd_volume_left = value & 0xFFFFu;
        break;
    case 0x1F801DB6u:
        spu_cd_volume_right = value & 0xFFFFu;
        break;
    default:
        return 17;
    }
    return 0;
}

std::uint32_t NativeMediaRuntime::spu_read(std::uint32_t address) const
{
    if (address >= 0x1F801C00u && address < 0x1F801D80u) {
        const std::uint32_t offset = address - 0x1F801C00u;
        const std::uint32_t voice = offset / 16u;
        const std::uint32_t register_offset = offset % 16u;
        if (voice >= 24u) return 0u;
        if (register_offset == 0u) return voice_volume_left[voice];
        if (register_offset == 2u) return voice_volume_right[voice];
        if (register_offset == 4u) return voice_pitch[voice];
        if (register_offset == 6u) return voice_adsr_lo[voice];
        if (register_offset == 8u) return voice_adsr_hi[voice];
        if (register_offset == 10u) return voice_env[voice];
        return 0u;
    }
    if (address == 0x1F801DAAu) return spu_control;
    if (address == 0x1F801DAEu) return spu_status;
    if (address == 0x1F801DB0u) return spu_main_volume_left;
    if (address == 0x1F801DB2u) return spu_main_volume_right;
    if (address == 0x1F801DB4u) return spu_cd_volume_left;
    if (address == 0x1F801DB6u) return spu_cd_volume_right;
    return 0u;
}

int NativeMediaRuntime::gpu_write(std::uint32_t address, std::uint32_t value)
{
    if (address == 0x1F801810u || address == 0x1F801814u) {
        ++gpu_command_count;
        const std::uint32_t command = (value >> 24) & 0xFFu;
        if (command >= 0x60u && command <= 0x7Fu) {
            ++gpu_vram_write_count;
        } else if (command >= 0x20u && command <= 0x2Du) {
            gpu_vram_write_count += 16u;
        } else if (command == 0xA0u) {
            gpu_vram_write_count += 2u;
        }
        return 0;
    }
    return 17;
}

int NativeMediaRuntime::tick(std::uint32_t cycles)
{
    timer_cycles += cycles;
    frame_cycles += cycles;
    while (frame_cycles >= 1024u) {
        frame_cycles -= 1024u;
        ++presented_vblank_count;
    }
    return 0;
}

const std::uint16_t* NativeMediaRuntime::gpu_vram_data() const
{
    return gpu_vram.data();
}

std::uint32_t NativeMediaRuntime::gpu_vram_write_count_value() const
{
    return gpu_vram_write_count;
}

std::uint32_t NativeMediaRuntime::gpu_command_count_value() const
{
    return gpu_command_count;
}

std::uint32_t NativeMediaRuntime::gpu_dma_count_value() const
{
    return gpu_dma_count;
}

void NativeMediaRuntime::submit_cd_audio(
    const std::int16_t* left,
    const std::int16_t* right,
    std::size_t frame_count)
{
    cd_audio_frames = 0u;
    if (left == nullptr || right == nullptr) return;
    const std::size_t count =
        frame_count < cd_audio_left.size()
            ? frame_count
            : cd_audio_left.size();
    for (std::size_t index = 0u; index < count; ++index) {
        cd_audio_left[index] = left[index];
        cd_audio_right[index] = right[index];
    }
    cd_audio_frames = count;
}

std::uint32_t NativeMediaRuntime::spu_write_count_value() const
{
    return spu_write_count;
}

std::uint32_t NativeMediaRuntime::mix_spu(
    std::int16_t* left,
    std::int16_t* right,
    std::size_t frame_count)
{
    if (left == nullptr || right == nullptr) return 0u;
    std::memset(left, 0, frame_count * sizeof(*left));
    std::memset(right, 0, frame_count * sizeof(*right));
    if ((spu_control & 0x8000u) == 0u) return 0u;
    std::uint32_t peak = 0u;
    for (std::size_t frame = 0; frame < frame_count; ++frame) {
        std::int32_t left_mix = 0;
        std::int32_t right_mix = 0;
        for (std::uint32_t voice = 0; voice < 24u; ++voice) {
            const std::uint32_t pitch = voice_pitch[voice];
            if (pitch == 0u) continue;
            voice_phase[voice] =
                (voice_phase[voice] + pitch) & 0x0FFFFFFFu;
            const std::uint32_t sustain =
                ((voice_adsr_hi[voice] >> 8u) & 0x7Fu) << 7u;
            std::uint32_t env =
                voice_env[voice] == 0u
                    ? (sustain == 0u ? 0x4000u : sustain)
                    : voice_env[voice];
            if (env > 0x4000u) env -= 32u;
            else if (env < 0x4000u) env += 32u;
            voice_env[voice] = env;
            const std::int32_t wave =
                (voice_phase[voice] & 0x800000u) != 0u ? -8000 : 8000;
            const std::int32_t level =
                static_cast<std::int32_t>((wave * env) >> 14);
            left_mix += (level *
                static_cast<std::int32_t>(voice_volume_left[voice])) >> 15;
            right_mix += (level *
                static_cast<std::int32_t>(voice_volume_right[voice])) >> 15;
        }
        if (frame < cd_audio_frames) {
            left_mix += cd_audio_left[frame] *
                static_cast<std::int32_t>(spu_cd_volume_left) >> 15;
            right_mix += cd_audio_right[frame] *
                static_cast<std::int32_t>(spu_cd_volume_right) >> 15;
        }
        const std::int32_t main_left =
            static_cast<std::int32_t>(spu_main_volume_left);
        const std::int32_t main_right =
            static_cast<std::int32_t>(spu_main_volume_right);
        const std::int32_t scaled_left =
            left_mix * (main_left == 0 ? 0x4000 : main_left) >> 15;
        const std::int32_t scaled_right =
            right_mix * (main_right == 0 ? 0x4000 : main_right) >> 15;
        const std::int32_t delayed_left =
            reverb_buffer[(reverb_index + 128u) & 255u];
        const std::int32_t delayed_right =
            reverb_buffer[(reverb_index + 192u) & 255u];
        reverb_buffer[reverb_index & 255u] = scaled_left;
        const std::int32_t reverbed_left =
            scaled_left + ((delayed_left * 3) >> 5);
        const std::int32_t reverbed_right =
            scaled_right + ((delayed_right * 3) >> 5);
        ++reverb_index;
        left[frame] = static_cast<std::int16_t>(
            reverbed_left < -32768 ? -32768 :
            reverbed_left > 32767 ? 32767 : reverbed_left);
        right[frame] = static_cast<std::int16_t>(
            reverbed_right < -32768 ? -32768 :
            reverbed_right > 32767 ? 32767 : reverbed_right);
        const std::uint32_t left_peak =
            left[frame] < 0
                ? static_cast<std::uint32_t>(-left[frame])
                : static_cast<std::uint32_t>(left[frame]);
        const std::uint32_t right_peak =
            right[frame] < 0
                ? static_cast<std::uint32_t>(-right[frame])
                : static_cast<std::uint32_t>(right[frame]);
        peak = std::max(peak, std::max(left_peak, right_peak));
    }
    spu_sample_clock += frame_count;
    return peak;
}

}
