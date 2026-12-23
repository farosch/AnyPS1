#include "gpu/Graphics.h"
#include "host/HostServices.h"
#include "host/BiosTableRuntime.h"
#include "host/BiosEventRuntime.h"
#include "host/GuestFileRuntime.h"
#include "host/GuestMemoryRuntime.h"
#include "host/HostTiming.h"
#include "host/CdRuntime.h"
#include "host/NativeMediaRuntime.h"
#include "host/NativeHostAbi.h"
#include "host/NativeHostRuntime.h"
#include "input/ScriptedInput.h"
#include "host/InterruptRuntime.h"
#include "input/Input.h"
#include "audio/XaAdpcm.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <filesystem>
#include <vector>
#include <cstdlib>
#include <sstream>
#include <string>

int main()
{
    try {
        {
            anyps1::NativeMediaRuntime devices;
            if (devices.read(0x1F801074u) != 0x7ffu) {
                throw std::runtime_error(
                    "PS-X executable handoff did not enable the BIOS IRQ mask");
            }
            if (devices.write(0x1F801801u, 0x0eu) ||
                devices.cd_port.flags != 5u ||
            devices.read(0x1F801801u) != 1u ||
                devices.read(0x1F801801u) != 0x20u ||
                devices.write(0x1F801800u, 1u) ||
                devices.write(0x1F801803u, 0x1fu) ||
                devices.write(0x1F801800u, 0u) ||
                devices.write(0x1F801802u, 0x80u) ||
                devices.write(0x1F801801u, 0x0eu) ||
                devices.cd_port.mode != 0x80u || devices.cd_port.flags != 3u ||
                (devices.read(0x1F801800u) & 0x38u) != 0x38u) {
                throw std::runtime_error(
                    "CD Setmode did not consume exactly one parameter and acknowledge");
            }
            devices.read(0x1F801801u);
            devices.write(0x1F801800u, 1);
            devices.write(0x1F801803u, 7);
            devices.write(0x1F801800u, 0);
            for (const unsigned bcd : {0x01u, 0x23u, 0x45u}) devices.write(0x1F801802u, bcd);
            if (devices.write(0x1F801801u, 2u) || devices.cd_port.location_frames != 6270u ||
                devices.cd_port.flags != 3 || devices.cd_port.parameters != 0) {
                throw std::runtime_error("CD Setloc did not latch the BCD disc location");
            }
            devices.cd_port.read_stream = true;
            devices.cd_port.staged_size = 2340u;
            if ((devices.cd_port.read(0u) & 0x40u) != 0u) {
                throw std::runtime_error(
                    "staged CD stream sector asserted data ready before BFRD");
            }
            devices.cd_port.write(3u, 0x80u, devices.interrupt_status);
            if (devices.cd_port.sector_size != 2340u ||
                (devices.cd_port.read(0u) & 0x40u) == 0u) {
                throw std::runtime_error(
                    "filtered CD sector request did not stage payload");
            }
            for (unsigned byte = 0u; byte < 2340u; ++byte) {
                (void)devices.cd_port.read_data();
            }
            if (devices.cd_port.sector_size != 0u ||
                devices.cd_port.data_requested) {
                throw std::runtime_error(
                    "filtered CD sector did not complete after data payload");
            }
            devices.cd_port.read_stream = false;
            if (devices.write(0x1F801824u, 0x80000000u) ||
                devices.read(0x1F801824u) != 0x80040000u ||
                devices.write(0x1F801824u, 0x60000000u) ||
                devices.read(0x1F801824u) != 0x90040000u ||
                devices.write(0x1F801824u, 0x80000000u) ||
                devices.write(0x1F801820u, 0x20000001u) != 0 ||
                devices.write(0x1F801824u, 0xe0000000u)) {
                throw std::runtime_error("MDEC control was echoed as status or a command was dropped");
            }
            std::array<unsigned, 32> table{};
            for (unsigned i = 0; i < table.size(); ++i) table[i] = 0x60000000u + i;
            for (const unsigned command : {0x40000001u, 0x60000000u}) {
                if (devices.write(0x1F801820u, command) ||
                    devices.read(0x1F801824u) != 0xb004001fu ||
                    devices.write(0x1F801080u, 0) ||
                    devices.write(0x1F801084u, 0x00020010u) ||
                    devices.write(0x1F801088u, 0x01000201u, table.data()) ||
                    devices.read(0x1F801088u) != 0x201u ||
                    devices.read(0x1F801824u) != 0x9004ffffu ||
                    !std::equal(table.begin(), table.end(),
                        command == 0x40000001u ? devices.mdec.quantization : devices.mdec.scale)) {
                    throw std::runtime_error("MDEC DMA did not load the complete table");
                }
            }
            if (devices.write(0x1F801820u, 0x02000000u) ||
                !devices.mdec.decode_input) {
                throw std::runtime_error(
                    "MDEC decode stream did not start");
            }
            devices.write(0x1F801080u, 0x400u);
            devices.write(0x1F801084u, 0x00000020u);
            std::vector<unsigned> decode_ram(524288u);
            if (devices.write(
                    0x1F801088u, 0x01000201u,
                    decode_ram.data()) != 0) {
                throw std::runtime_error(
                    "MDEC decode-stream DMA was rejected");
            }
            devices.write(0x1F801090u, 0x4000u);
            devices.write(0x1F801094u, 0x00010020u);
            if (devices.write(
                    0x1F801098u, 0x01000200u,
                    decode_ram.data()) != 0) {
                throw std::runtime_error(
                    "MDEC zero-block output DMA was rejected");
            }
            for (unsigned index = 0u; index < 32u; ++index) {
                if (decode_ram[(0x4000u >> 2u) + index] != 0u) {
                    throw std::runtime_error(
                        "MDEC zero-block output was not zero");
                }
            }
            {
                const auto configure_mdec =
                    [](anyps1::MdecPort& decoder) {
                        decoder.write_control(0xe0000000u);
                        if (decoder.write_word(0x40000001u) != 0)
                            throw std::runtime_error(
                                "MDEC quantization command was rejected");
                        for (unsigned index = 0u; index < 32u; ++index) {
                            if (decoder.write_word(0x01010101u) != 0)
                                throw std::runtime_error(
                                    "MDEC quantization data was rejected");
                        }
                        if (decoder.write_word(0x60000000u) != 0)
                            throw std::runtime_error(
                                "MDEC scale command was rejected");
                        for (unsigned index = 0u; index < 32u; ++index) {
                            const unsigned low = static_cast<std::uint16_t>(
                                anyps1::MdecPort::default_scale[index * 2u]);
                            const unsigned high =
                                static_cast<std::uint16_t>(
                                    anyps1::MdecPort::default_scale[
                                        index * 2u + 1u]);
                            if (decoder.write_word(low | (high << 16u)) != 0)
                                throw std::runtime_error(
                                    "MDEC scale data was rejected");
                        }
                    };
                const auto decode_mono =
                    [&](anyps1::MdecPort& decoder,
                        unsigned command,
                        const std::vector<unsigned>& words,
                        unsigned output_words,
                        std::vector<unsigned>& output) {
                        configure_mdec(decoder);
                        if (decoder.write_word(command) != 0)
                            throw std::runtime_error(
                                "MDEC nonzero command was rejected");
                        for (const unsigned word : words) {
                            if (decoder.write_word(word) != 0)
                                throw std::runtime_error(
                                    "MDEC RLE stream was rejected");
                        }
                        if (!decoder.decode_ready ||
                            decoder.output_word_count != output_words)
                            throw std::runtime_error(
                                "MDEC did not finish the compressed block");
                        output.assign(output_words, 0u);
                        if (decoder.transfer_output(
                                0x01000200u, 0u,
                                output_words, output.data()) != 0)
                            throw std::runtime_error(
                                "MDEC decoded DMA output was rejected");
                    };

                anyps1::MdecPort mono4;
                std::vector<unsigned> mono_output;
                decode_mono(
                    mono4, 0x20000001u,
                    {0xfe000040u}, 8u, mono_output);
                if ((mono_output[0u] & 0xfu) != 9u ||
                    mono4.decode_output_block_count != 1u)
                    throw std::runtime_error(
                        "MDEC 4-bit mono packing or DMA counters failed");

                anyps1::MdecPort mono8;
                decode_mono(
                    mono8, 0x2c000002u,
                    {0x04010401u, 0xfe00fe00u},
                    16u, mono_output);
                if (((mono_output[0u] & 0xffu) & 0x80u) != 0u ||
                    mono8.status & 0x08000000u)
                    throw std::runtime_error(
                        "MDEC signed RLE 8-bit packing or status failed");

                anyps1::MdecPort color15;
                configure_mdec(color15);
                if (color15.write_word(0x3a000006u) != 0)
                    throw std::runtime_error(
                        "MDEC colored 15-bit command was rejected");
                for (unsigned index = 0u; index < 6u; ++index) {
                    const unsigned dc =
                        index >= 2u ? 100u : 0u;
                    if (color15.write_word(
                            0xfe000000u | dc) != 0)
                        throw std::runtime_error(
                            "MDEC colored RLE stream was rejected");
                }
                std::vector<unsigned> color_output(128u);
                if (color15.output_word_count != 128u ||
                    color15.transfer_output(
                        0x01000200u, 0u, 0x00040020u,
                        color_output.data()) != 0 ||
                    static_cast<std::uint16_t>(
                        color_output[0u]) != 0xce73u)
                    throw std::runtime_error(
                        "MDEC 15-bit color conversion or bit15 failed");

                anyps1::MdecPort color24;
                configure_mdec(color24);
                if (color24.write_word(0x30000006u) != 0)
                    throw std::runtime_error(
                        "MDEC colored 24-bit command was rejected");
                for (unsigned index = 0u; index < 6u; ++index) {
                    if (color24.write_word(
                            0xfe000000u |
                            (index >= 2u ? 100u : 0u)) != 0)
                        throw std::runtime_error(
                            "MDEC colored 24-bit RLE was rejected");
                }
                color_output.resize(192u);
                if (color24.output_word_count != 192u ||
                    color24.transfer_output(
                        0x01000200u, 0u, 0x00060020u,
                        color_output.data()) != 0 ||
                    (color_output[0u] & 0x00ffffffu) != 0x00999999u)
                    throw std::runtime_error(
                        "MDEC 24-bit RGB packing failed");

                anyps1::MdecPort truncated;
                configure_mdec(truncated);
                if (truncated.write_word(0x3a000001u) != 0 ||
                    truncated.write_word(0xfe000064u) == 0)
                    throw std::runtime_error(
                        "MDEC truncated colored stream was not rejected");
            }
            devices.set_controller_state(0x5F7Fu);
            std::array<std::uint8_t, 264u> pad_ram{};
            anyps1::PadRuntime pad_runtime;
            if (pad_runtime.initialize(
                    0x100u, 4u, 0x104u, 4u) != 0) {
                throw std::runtime_error(
                    "native BIOS pad runtime rejected valid buffers");
            }
            pad_runtime.start();
            if (pad_runtime.update(
                    pad_ram.data(), 0x5F7Fu) != 0 ||
                pad_ram[0x100u] != 0u ||
                pad_ram[0x101u] != 0x41u ||
                pad_ram[0x102u] != 0x7Fu ||
                pad_ram[0x103u] != 0x5Fu ||
                pad_ram[0x106u] != 0x7Fu ||
                pad_ram[0x107u] != 0x5Fu) {
                throw std::runtime_error(
                    "native BIOS pad buffers did not receive controller state");
            }
            if (devices.write(0x1F801048u, 0x000du) != 0 ||
                devices.write(0x1F80104au, 0x1403u) != 0 ||
                devices.write(0x1F801040u, 0x01u) != 0 ||
                devices.tick(450u) != 0 ||
                devices.read(0x1F801040u) != 0xffu ||
                devices.write(0x1F801040u, 0x42u) != 0 ||
                devices.tick(450u) != 0 ||
                devices.read(0x1F801040u) != 0x41u ||
                devices.write(0x1F801040u, 0x00u) != 0 ||
                devices.tick(450u) != 0 ||
                devices.read(0x1F801040u) != 0x5au ||
                devices.write(0x1F801040u, 0x00u) != 0 ||
                devices.tick(450u) != 0 ||
                devices.read(0x1F801040u) != 0x7fu ||
                devices.write(0x1F801040u, 0x00u) != 0 ||
                devices.tick(450u) != 0 ||
                devices.read(0x1F801040u) != 0x5fu ||
                (devices.read(0x1F801044u) & 0x285u) != 0x285u ||
                (devices.read(0x1F801070u) & 0x80u) == 0u) {
                throw std::runtime_error(
                    "native JOY digital controller transaction failed");
            }
            if (devices.write(0x1F80104au, 0x0040u) != 0 ||
                (devices.read(0x1F801044u) & 0x202u) != 0u ||
                devices.read(0x1F801048u) != 0u ||
                devices.read(0x1F80104eu) != 0u) {
                throw std::runtime_error(
                    "native JOY reset or register state failed");
            }
            if (devices.gpu_write(0x1F801810u, 0x20FFFFFFu) != 0 ||
                devices.spu_write(0x1F801C00u, 0x1234u) != 0 ||
                devices.gpu_command_count_value() != 1u ||
                devices.spu_write_count_value() != 1u) {
                throw std::runtime_error("native media counters failed");
            }
        }
        {
            anyps1::NativeMediaRuntime devices;
            devices.set_controller_state(0x1234u);
            if (devices.spu_write(0x1F801C00u, 0x4567u) != 0 ||
                devices.spu_write_count_value() != 1u) {
                throw std::runtime_error("native SPU write failed");
            }
            if (devices.write(0x1F801800u, 0x06u) != 0 ||
                devices.write(0x1F801800u, 0x00u) != 0 ||
                devices.cd_write_count_value() != 2u) {
                throw std::runtime_error("native CD register write failed");
            }
            devices.write(0x1F801800u, 0);
            devices.write(0x1F801801u, 1);
            const std::uint32_t masked_cd_irq =
                devices.read(0x1F801070u);
            const std::uint32_t response_status =
                devices.read(0x1F801800u);
            const std::uint32_t response_value =
                devices.read(0x1F801801u);
            const std::uint32_t drained_status =
                devices.read(0x1F801800u);
            if (masked_cd_irq != 0 ||
                !(response_status & 32u) ||
                response_value != 0u ||
                (drained_status & 32u)) {
                throw std::runtime_error(
                    "masked CD response or FIFO drain failed: irq=" +
                    std::to_string(masked_cd_irq) + " status=" +
                    std::to_string(response_status) + " response=" +
                    std::to_string(response_value) + " drained=" +
                    std::to_string(drained_status));
            }
            devices.write(0x1F801800u, 1);
            devices.write(0x1F801802u, 7);
            devices.write(0x1F801803u, 7);
            if ((devices.read(0x1F801803u) & 7u) ||
                devices.read(0x1F801070u) != 4u) {
                throw std::runtime_error("CD acknowledgement lost the latched CPU interrupt");
            }
            devices.write(0x1F801800u, 3u);
            devices.write(0x1F801802u, 0u);
            devices.write(0x1F801803u, 0x20u);
            if (devices.cd_port.enable != 7u || devices.cd_port.flags != 0u) {
                throw std::runtime_error(
                    "CD audio index 3 was routed as interrupt control");
            }
            devices.write(0x1F801800u, 2u);
            devices.write(0x1F801802u, 0x40u);
            devices.write(0x1F801803u, 0x20u);
            devices.write(0x1F801800u, 3u);
            devices.write(0x1F801801u, 0x10u);
            devices.write(0x1F801802u, 0x08u);
            if (devices.cd_port.cd_volume_write_mask != 0x0fu ||
                devices.cd_matrix_ll != 0x80 ||
                devices.cd_matrix_lr != 0 ||
                devices.cd_matrix_rr != 0x80 ||
                devices.cd_matrix_rl != 0) {
                throw std::runtime_error(
                    "CD indexed audio matrix applied before ADPCTL");
            }
            devices.write(0x1F801803u, 0x20u);
            if (devices.cd_port.cd_volume_write_mask != 0u ||
                !devices.cd_matrix_set ||
                devices.cd_matrix_ll != 0x40 ||
                devices.cd_matrix_lr != 0x20 ||
                devices.cd_matrix_rr != 0x10 ||
                devices.cd_matrix_rl != 0x08) {
                throw std::runtime_error(
                    "CD indexed audio matrix did not reach SPU routing");
            }
            devices.write(0x1F801803u, 0x01u);
            if (!devices.cd_port.adpcm_muted) {
                throw std::runtime_error(
                    "CD ADPCTL did not apply the XA mute bit");
            }
            devices.write(0x1F801803u, 0u);
            devices.write(0x1F801070u, ~4u);
            if (devices.read(0x1F801070u) != 0) {
                throw std::runtime_error("CD CPU interrupt remained pending after acknowledgement");
            }
            devices.spu_write(0x1F801DAAu, 0xC001u);
            if (devices.spu_write(0x1F801D80u, 0x3000u) != 0 ||
                devices.spu_write(0x1F801D82u, 0x3000u) != 0 ||
                devices.spu_read(0x1F801D80u) != 0x3000u ||
                devices.spu_read(0x1F801D82u) != 0x3000u) {
                throw std::runtime_error("native SPU main volume state failed");
            }
            anyps1::SpuRuntime cycle_audio;
            if (cycle_audio.sample_capacity_for_cycles(767u) != 0u ||
                cycle_audio.sample_capacity_for_cycles(1u) != 1u ||
                cycle_audio.sample_capacity_for_cycles(768u) != 1u) {
                throw std::runtime_error(
                    "SPU sample scheduler did not use 768 CPU cycles per frame");
            }
            if (cycle_audio.write(0x1F801D90u, 0x1234u) ||
                cycle_audio.read(0x1F801D90u) != 0x1234u ||
                cycle_audio.write(0x1F801D94u, 0x5678u) ||
                cycle_audio.read(0x1F801D94u) != 0x5678u ||
                cycle_audio.write(0x1F801D98u, 0x9ABCu) ||
                cycle_audio.read(0x1F801D98u) != 0x9ABCu ||
                cycle_audio.write(0x1F801DB4u, 0x1357u) ||
                cycle_audio.read(0x1F801DB4u) != 0x1357u ||
                cycle_audio.write(0x1F801DC0u, 0x2468u) ||
                cycle_audio.read(0x1F801DC0u) != 0x2468u) {
                throw std::runtime_error(
                    "SPU modulation/noise/reverb register state was not retained");
            }
            cycle_audio.write(0x1F801D80u, 0x4000u);
            cycle_audio.write(0x1F801D82u, 0x4000u);
            cycle_audio.write(0x1F801C00u, 0x4000u);
            cycle_audio.write(0x1F801C02u, 0x4000u);
            cycle_audio.write(0x1F801C04u, 0x1000u);
            cycle_audio.write(0x1F801C08u, 0u);
            cycle_audio.write(0x1F801C0Au, 0u);
            cycle_audio.write(0x1F801C06u, 0x20u);
            cycle_audio.write(0x1F801C0Eu, 0u);
            cycle_audio.write(0x1F801DAAu, 0xC000u);
            cycle_audio.spu_ram[0x100u] = 0u;
            cycle_audio.spu_ram[0x101u] = 3u;
            for (unsigned i = 2u; i < 16u; ++i)
                cycle_audio.spu_ram[0x100u + i] = 0x11u;
            cycle_audio.write(0x1F801D88u, 1u);
            std::int16_t end_left[36]{};
            std::int16_t end_right[36]{};
            (void)cycle_audio.mix(
                end_left, end_right, 36u, true);
            if ((cycle_audio.read(0x1F801D9Cu) & 1u) == 0u ||
                !cycle_audio.voice_active[0]) {
                throw std::runtime_error(
                    "SPU ENDX/repeat loop state did not latch");
            }
            cycle_audio.spu_ram[0x101u] = 1u;
            cycle_audio.voice_block_address[0] = 0x100u;
            cycle_audio.voice_block_loaded[0] = false;
            cycle_audio.voice_phase[0] = 0u;
            cycle_audio.voice_endx[0] = false;
            (void)cycle_audio.mix(
                end_left, end_right, 36u, true);
            if (cycle_audio.voice_active[0] ||
                (cycle_audio.read(0x1F801D9Cu) & 1u) == 0u) {
                throw std::runtime_error(
                    "one-shot SPU loop did not stop with ENDX set");
            }
            devices.spu_write(0x1F801DB0u, 0x4000u);
            devices.spu_write(0x1F801DB2u, 0x4000u);
            std::int16_t cd_left[735]{};
            std::int16_t cd_right[735]{};
            cd_left[0] = 12000;
            cd_right[0] = -12000;
            cd_left[1] = 6000;
            cd_right[1] = -6000;
            devices.submit_cd_audio(cd_left, cd_right, 735u);
            if (devices.cd_da_sample_frame_count_value() != 735u) {
                throw std::runtime_error(
                    "CD-DA frame count did not advance exactly");
            }
            devices.note_cd_da_sector();
            devices.note_xa_sector();
            if (devices.cd_da_sector_count_value() != 1u ||
                devices.xa_sector_count_value() != 1u) {
                throw std::runtime_error(
                    "CD-DA/XA sector accounting did not advance exactly");
            }
            devices.tick(1u);
            std::int16_t left[735]{};
            std::int16_t right[735]{};
            devices.write(0x1F801800u, 0);
            if (devices.write(0x1F801801u, 0x0bu) != 0 ||
                devices.mix_spu(left, right, 1u) != 0u) {
                throw std::runtime_error("CD mute did not suppress the CD input");
            }
            devices.read(0x1F801801u);
            devices.write(0x1F801800u, 1);
            devices.write(0x1F801803u, 7);
            devices.write(0x1F801800u, 0);
            if (devices.write(0x1F801801u, 0x0cu) != 0) {
                throw std::runtime_error("CD demute command failed");
            }
            if (devices.mix_spu(left, right, 735u) == 0u ||
                left[0] == 0 || right[0] == 0) {
                throw std::runtime_error("native CD/SPU audio did not mix");
            }
            if (devices.audio_output_frame_count_value() != 736u ||
                devices.audio_output_peak_value() == 0u ||
                devices.audio_output_checksum_value() == 2166136261u) {
                throw std::runtime_error(
                    "native audio peak/checksum accounting did not progress");
            }
            std::array<std::uint8_t, 2352u> xa_sector{};
            xa_sector[17] = 0u;
            xa_sector[19] = 0u;
            for (std::size_t group = 0u; group < 18u; ++group) {
                xa_sector[24u + group * 128u] = 0x01u;
                xa_sector[28u + group * 128u] = 0x01u;
                for (std::size_t byte = 0u; byte < 112u; ++byte) {
                    xa_sector[24u + group * 128u + 16u + byte] = 0x11u;
                }
            }
            std::int16_t xa_left[4704]{};
            std::int16_t xa_right[4704]{};
            anyps1::XaAudioFormat xa_format{};
            const std::size_t xa_frames =
                anyps1::decode_xa_adpcm_sector(
                    xa_sector.data(),
                    xa_sector.size(),
                    xa_left,
                    xa_right,
                    4032u,
                    xa_format);
            if (xa_frames != 4032u ||
                xa_format.channels != 1u ||
                xa_format.sample_rate != 37800u ||
                xa_left[0] == 0 ||
                xa_left[4031] == 0 ||
                xa_left[4031] != xa_right[4031]) {
                throw std::runtime_error(
                    "XA-ADPCM sector did not decode deterministically: "
                    "frames=" + std::to_string(xa_frames) +
                    " channels=" + std::to_string(xa_format.channels) +
                    " rate=" + std::to_string(xa_format.sample_rate) +
                    " first=" + std::to_string(xa_left[0]) +
                    " last=" + std::to_string(xa_left[4031]) +
                    " right=" + std::to_string(xa_right[4031]));
            }
            std::array<std::uint8_t, 2340u> xa_2340{};
            std::copy(
                xa_sector.begin() + 12u,
                xa_sector.end(),
                xa_2340.begin());
            anyps1::XaDecoderState xa_2340_state{};
            const std::size_t xa_2340_frames =
                anyps1::decode_xa_adpcm_sector_stateful(
                    xa_2340.data(),
                    xa_2340.size(),
                    xa_left,
                    xa_right,
                    4032u,
                    xa_format,
                    xa_2340_state);
            if (xa_2340_frames != xa_frames ||
                xa_format.channels != 1u ||
                xa_format.sample_rate != 37800u) {
                throw std::runtime_error(
                    "XA-ADPCM 924h view used 2352-byte offsets");
            }
            {
                anyps1::CdStatusPort audio_cd;
                anyps1::SpuRuntime audio_spu;
                anyps1::XaResamplerState xa_resampler{};
                audio_cd.audio_sector_pending = true;
                audio_cd.audio_sector_cdda = true;
                audio_cd.mode = 0x80u;
                std::array<std::uint8_t, 2352u> cdda_sector{};
                cdda_sector[0] = 0x34u;
                cdda_sector[1] = 0x12u;
                cdda_sector[2] = 0x78u;
                cdda_sector[3] = 0x56u;
                std::int16_t cdda_left[588]{};
                std::int16_t cdda_right[588]{};
                const std::size_t cdda_frames =
                    anyps1::submit_cd_audio_sector(
                        audio_cd,
                        audio_spu,
                        xa_2340_state,
                        xa_resampler,
                        cdda_sector.data(),
                        cdda_sector.size(),
                        cdda_left,
                        cdda_right,
                        588u);
                if (cdda_frames != 588u ||
                    audio_cd.audio_sector_pending ||
                    audio_spu.cd_audio_count != 588u ||
                    cdda_left[0] != 0x1234 ||
                    cdda_right[0] != 0x5678) {
                    throw std::runtime_error(
                        "CD-DA sector classification was lost before SPU submission");
                }
            }
            xa_sector[19] = 4u;
            const std::size_t xa_half_rate_frames =
                anyps1::decode_xa_adpcm_sector(
                    xa_sector.data(),
                    xa_sector.size(),
                    xa_left,
                    xa_right,
                    4032u,
                    xa_format);
            if (xa_half_rate_frames != 2016u ||
                xa_format.sample_rate != 18900u ||
                anyps1::resample_audio_stereo(
                    xa_left,
                    xa_right,
                    xa_half_rate_frames,
                    xa_format.sample_rate,
                    44100u,
                    4704u) != 4704u) {
                throw std::runtime_error(
                    "XA-ADPCM half-rate resampling was not 44.1 kHz");
            }
            xa_sector[19] = 0x10u;
            anyps1::XaDecoderState xa_state{};
            const std::size_t xa_eight_bit_frames =
                anyps1::decode_xa_adpcm_sector_stateful(
                    xa_sector.data(),
                    xa_sector.size(),
                    xa_left,
                    xa_right,
                    4032u,
                    xa_format,
                    xa_state);
            if (xa_eight_bit_frames != 2016u ||
                xa_format.channels != 1u ||
                xa_format.sample_rate != 37800u) {
                throw std::runtime_error(
                    "8-bit XA-ADPCM sound groups were not decoded");
            }
            xa_sector[19] = 1u;
            const std::size_t xa_stereo_frames =
                anyps1::decode_xa_adpcm_sector_stateful(
                    xa_sector.data(),
                    xa_sector.size(),
                    xa_left,
                    xa_right,
                    4032u,
                    xa_format,
                    xa_state);
            if (xa_stereo_frames != 2016u ||
                xa_format.channels != 2u) {
                throw std::runtime_error(
                    "stereo XA-ADPCM L/R units were not paired");
            }
            anyps1::XaDecoderState persistent{};
            xa_sector[19] = 0u;
            const std::size_t first_history_frames =
                anyps1::decode_xa_adpcm_sector_stateful(
                    xa_sector.data(), xa_sector.size(),
                    xa_left, xa_right, 4032u,
                    xa_format, persistent);
            const std::int16_t first_end = xa_left[
                first_history_frames - 1u];
            const std::size_t second_history_frames =
                anyps1::decode_xa_adpcm_sector_stateful(
                    xa_sector.data(), xa_sector.size(),
                    xa_left, xa_right, 4032u,
                    xa_format, persistent);
            if (first_history_frames != 4032u ||
                second_history_frames != 4032u ||
                first_end == 0 ||
                persistent.old[0] == 0) {
                throw std::runtime_error(
                    "XA predictor history did not persist across sectors");
            }
            if (devices.gpu_write(0x1F801810u, 0u) != 0 ||
                devices.gpu_command_count_value() != 1u) {
                throw std::runtime_error("native GPU work counter failed");
            }
            if (devices.gpu_write(
                    0x1F801810u, 0xffffffffu) != 0 ||
                devices.gpu_write(
                    0x1F801810u, 0x01000000u) != 0) {
                throw std::runtime_error(
                    "native GPU all-ones packet sentinel failed");
            }
            if (devices.gpu_write(0x1F801810u, 0xA0000000u) != 0 ||
                devices.gpu_write(0x1F801810u, 0x00000000u) != 0 ||
                devices.gpu_write(0x1F801810u, 0x00010002u) != 0 ||
                devices.gpu_write(0x1F801810u, 0xffffffffu) != 0 ||
                devices.gpu_vram_data()[0] != 0xffffu ||
                devices.gpu_vram_data()[1] != 0xffffu) {
                throw std::runtime_error(
                    "GP0 packet sentinel corrupted VRAM upload payload");
            }
            if (devices.write(0x1FFE0130u, 0x0804u) != 0 ||
                devices.read(0x1FFE0130u) != 0x0804u) {
                throw std::runtime_error(
                    "native cache-control register did not latch");
            }
            devices.tick(128u);
            if ((devices.read(0x1F801814u) & 0x1C000000u) !=
                0x14000000u) {
                throw std::runtime_error("native GPU ready status failed");
            }
            devices.gpu_write(0x1F801814u, 0x05010040u);
            if (devices.gpu_display_x != 64u ||
                devices.gpu_display_y != 64u) {
                throw std::runtime_error("native GP1 display area failed");
            }
            devices.gpu_write(0x1F801814u, 0x08000041u);
            if (devices.gpu_display_width != 368u ||
                devices.gpu_display_height != 240u) {
                throw std::runtime_error("native GP1 display mode failed");
            }
            devices.gpu_write(0x1F801814u, 0x06FF0C00u);
            if (devices.gpu_display_width != 368u) {
                throw std::runtime_error(
                    "GP1 horizontal display range changed pixel width");
            }
            devices.gpu_write(0x1F801814u, 0x07000A00u);
            if (devices.gpu_display_height != 240u) {
                throw std::runtime_error(
                    "GP1 vertical display range changed pixel height");
            }
            devices.gpu_write(0x1F801814u, 0x08000002u);
            if (devices.gpu_display_width != 512u ||
                devices.gpu_display_height != 240u) {
                throw std::runtime_error(
                    "native GP1 512-pixel display mode failed");
            }
            if (devices.gpu_write(0x1F801814u, 0x10000007u) != 0 ||
                devices.read(0x1F801810u) != 2u) {
                throw std::runtime_error("native GP1 GPU type query failed");
            }
            if (devices.gpu_write(0x1F801810u, 0xE1000005u) != 0 ||
                (devices.read(0x1F801814u) & 0x7FFu) != 5u) {
                throw std::runtime_error("native GPU draw-mode status failed");
            }
            if (devices.gpu_write(0x1F801814u, 0x04000002u) != 0 ||
                ((devices.read(0x1F801814u) >> 29u) & 3u) != 2u) {
                throw std::runtime_error("native GP1 DMA direction failed");
            }
            if (devices.gpu_write(0x1F801814u, 0x10000003u) != 0 ||
                devices.read(0x1F801810u) != 0u ||
                devices.gpu_write(0x1F801814u, 0x02000000u) != 0) {
                throw std::runtime_error("native GP1 query or IRQ ack failed");
            }
            if (devices.write(0x1F801020u, 0x1325u) != 0 ||
                devices.read(0x1F801020u) != 0x1325u ||
                devices.write(0x1F801060u, 0x00000B88u) != 0 ||
                devices.read(0x1F801060u) != 0x00000B88u) {
                throw std::runtime_error(
                    "native memory-control latch state failed");
            }
            const int dma_madr_status =
                devices.write(0x1F8010A0u, 0x00100000u);
            const int dma_bcr_status =
                devices.write(0x1F8010A4u, 0x00000401u);
            const int dma_chcr_status =
                devices.write(0x1F8010A8u, 0x00000401u);
            if (dma_madr_status || dma_bcr_status || dma_chcr_status) {
                throw std::runtime_error(
                    "native DMA2 register writes failed: status=" +
                    std::to_string(dma_madr_status) + "/" +
                    std::to_string(dma_bcr_status) + "/" +
                    std::to_string(dma_chcr_status));
            }
            if (devices.dma_channel_source[2u] != 0x100000u ||
                devices.dma_channel_bcr[2u] != 0x401u ||
                devices.dma_channel_chcr[2u] != 0x401u) {
                throw std::runtime_error(
                    "native DMA2 setup state failed: source=" +
                    std::to_string(devices.dma_channel_source[2u]) +
                    ", bcr=" + std::to_string(devices.dma_channel_bcr[2u]) +
                    ", chcr=" + std::to_string(devices.dma_channel_chcr[2u]));
            }
            if ((devices.dma_channel_chcr[2u] & (1u << 24u)) != 0u) {
                throw std::runtime_error(
                    "DMA2 setup CHCR unexpectedly has start bit set");
            }
            devices.write(0x1F8010F0u, 0u);
            devices.write(0x1F8010F4u, (1u << 23u) | (1u << 18u));
            devices.write(0x1F8010A0u, 0x00000100u);
            devices.write(0x1F8010A4u, 0x00010002u);
            devices.write(0x1F8010A8u, 0x01000401u);
            if (devices.dma_channel_source_value(2u) != 0x100u ||
                devices.dma_channel_block_value(2u) != 0x00010002u ||
                devices.dma_channel_control_value(2u) != 0x01000401u) {
                throw std::runtime_error("DMA channel audit register mismatch");
            }
            devices.write(0x1F801090u, 0x00000200u);
            devices.write(0x1F801094u, 0x00020001u);
            devices.write(0x1F801098u, 0x01000201u);
            devices.write(0x1F8010B0u, 0x00000300u);
            devices.write(0x1F8010B4u, 0x00010001u);
            devices.write(0x1F8010B8u, 0x01000401u);
            if (devices.dma_channel_source_value(1u) != 0x200u ||
                devices.dma_channel_source_value(3u) != 0x300u ||
                devices.dma_channel_completed_value(1u) ||
                devices.dma_channel_completed_value(3u)) {
                throw std::runtime_error("DMA1/DMA3 channel audit mismatch");
            }
            if (devices.dma_channel_block_value(1u) != 0x00020001u ||
                devices.dma_channel_control_value(1u) != 0x01000201u) {
                throw std::runtime_error("DMA1 setup registers mismatch");
            }
            {
                std::vector<std::uint32_t> waiting_ram(0x200u, 0u);
                waiting_ram[0] = 0x00800001u;
                waiting_ram[1] = 0xE3000000u;
                devices.write(0x1F801814u, 0x04000002u);
                devices.write(0x1F8010A0u, 0u);
                devices.write(0x1F8010A4u, 0u);
                if (devices.write(
                        0x1F8010A8u, 0x01000401u,
                        waiting_ram.data()) != 0 ||
                    !devices.dma_channel_waiting[2u] ||
                    devices.dma_channel_completed_value(2u)) {
                    throw std::runtime_error(
                        "DPCR-disabled DMA2 did not wait for enable");
                }
                if (devices.write(
                        0x1F8010F0u, 0x00000800u,
                        waiting_ram.data()) != 0 ||
                    devices.dma_channel_waiting[2u] ||
                    devices.gpu_dma_transfer.active ||
                    !devices.dma_channel_completed_value(2u)) {
                    throw std::runtime_error(
                        "DPCR enable did not resume waiting DMA2");
                }
                devices.dma_channel_source[2u] = 0x100u;
                devices.dma_channel_chcr[2u] = 0x01000401u;
                devices.dma_channel_completed[2u] = false;
            }
            devices.write(0x1F8010F0u, 0x88888888u);
            std::vector<std::uint32_t> voice_ram(524288u, 0u);
            voice_ram[0x100u >> 2u] = 0x11111200u;
            voice_ram[0x104u >> 2u] = 0x11111111u;
            voice_ram[0x108u >> 2u] = 0x11111111u;
            voice_ram[0x10Cu >> 2u] = 0x11111111u;
            devices.spu_write(0x1F801DA6u, 0u);
            devices.spu_write(0x1F801DAAu, 0xC010u);
            devices.spu_write(0x1F801DA8u, 0x1111u);
            if (devices.spu_direct_word_count_value() != 1u) {
                throw std::runtime_error(
                    "direct SPU RAM FIFO transfer was not counted");
            }
            devices.spu_write(0x1F801DAAu, 0xC410u);
            devices.spu_write(0x1F801DA4u, 0u);
            devices.spu_write(0x1F801DA6u, 0u);
            devices.spu_write(0x1F801DA8u, 0x2222u);
            if ((devices.read(0x1F801070u) & 0x200u) == 0u ||
                (devices.spu_read(0x1F801DAEu) & 0x40u) == 0u) {
                throw std::runtime_error(
                    "SPU IRQ address transfer did not assert IRQ9/status");
            }
            devices.spu_write(0x1F801DAEu, 0xffffu);
            if ((devices.spu_read(0x1F801DAEu) & 0x40u) == 0u) {
                throw std::runtime_error(
                    "SPUSTAT accepted a destructive write");
            }
            devices.spu_write(0x1F801DAAu, 0x8010u);
            if ((devices.spu_read(0x1F801DAEu) & 0x40u) != 0u) {
                throw std::runtime_error(
                    "clearing SPU IRQ9 enable did not acknowledge status");
            }
            devices.spu_write(0x1F801DA6u, 0u);
            devices.spu_write(0x1F801DAAu, 0xC020u);
            devices.write(0x1F8010C0u, 0x00000100u);
            devices.write(0x1F8010C4u, 0x00010004u);
            if (devices.write(0x1F8010C8u, 0x01000201u, voice_ram.data()) != 0) {
                throw std::runtime_error("SPU DMA voice upload failed");
            }
            if (devices.dma_channel_words_value(4u) != 4u) {
                throw std::runtime_error(
                    "SPU DMA4 word count did not match upload");
            }
            devices.spu_write(0x1F801C00u, 0x4000u);
            devices.spu_write(0x1F801C02u, 0x4000u);
            devices.spu_write(0x1F801C04u, 0x1000u);
            devices.spu_write(0x1F801C06u, 0u);
            devices.spu_write(0x1F801C08u, 0u);
            devices.spu_write(0x1F801C0Au, 0u);
            devices.spu_write(0x1F801C0Eu, 0u);
            devices.spu_write(0x1F801D80u, 0x4000u);
            devices.spu_write(0x1F801D82u, 0x4000u);
            devices.spu_write(0x1F801DAAu, 0xC000u);
            devices.spu_write(0x1F801D88u, 1u);
            std::array<std::int16_t, 28u> voice_left{};
            std::array<std::int16_t, 28u> voice_right{};
            if (devices.mix_spu(
                    voice_left.data(),
                    voice_right.data(),
                    voice_left.size()) == 0u ||
                !devices.voice_active_value(0u) ||
                devices.voice_envelope_value(0u) == 0u) {
                throw std::runtime_error(
                    "SPU DMA-backed voice ADSR output did not progress");
            }
            for (uint32_t index = 0u; index < 8u; ++index) {
                voice_ram[(0x300u >> 2u) + index] =
                    0x01010101u * (index + 1u);
            }
            devices.spu_write(0x1F801DA6u, 0xFFFEu);
            devices.spu_write(0x1F801DAAu, 0xC020u);
            devices.write(0x1F8010C0u, 0x00000300u);
            devices.write(0x1F8010C4u, 0x00010008u);
            if (devices.write(
                    0x1F8010C8u,
                    0x01000201u,
                    voice_ram.data()) != 0 ||
                devices.spu_ram[0x7FFF0u] != 0x01u ||
                devices.spu_ram[0x7FFF3u] != 0x01u ||
                devices.spu_ram[0] != 0x05u ||
                devices.spu_ram[15u] != 0x08u) {
                throw std::runtime_error(
                    "SPU DMA4 did not wrap the end of SPU RAM");
            }
            devices.spu_write(0x1F801D8Cu, 1u);
            std::vector<std::uint32_t> cd_dma_ram(524288u, 0u);
            devices.cd_port.data_requested = true;
            devices.cd_port.sector_size = 4u;
            devices.cd_port.cursor = 0u;
            devices.cd_port.fifo[0] = 0x78u;
            devices.cd_port.fifo[1] = 0x56u;
            devices.cd_port.fifo[2] = 0x34u;
            devices.cd_port.fifo[3] = 0x12u;
            std::array<std::uint32_t, 256u> cd_scratchpad{};
            devices.write(0x1F8010B0u, 0x00000400u);
            devices.write(0x1F8010B4u, 0x00000001u);
            if (devices.write(
                    0x1F8010B8u,
                    0x11000000u,
                    cd_dma_ram.data()) != 0 ||
                !devices.dma_channel_completed_value(3u) ||
                cd_dma_ram[0x400u >> 2u] != 0x12345678u ||
                devices.dma_channel_source_value(3u) != 0x404u ||
                devices.cd_port.data_requested ||
                (devices.dma_channel_control_value(3u) &
                    0x11000000u) != 0u) {
                throw std::runtime_error(
                    "started DMA3 did not complete CD-to-RAM delivery");
            }
            devices.cd_port.data_requested = true;
            devices.cd_port.sector_size = 4u;
            devices.cd_port.cursor = 0u;
            devices.cd_port.fifo[0] = 0x78u;
            devices.cd_port.fifo[1] = 0x56u;
            devices.cd_port.fifo[2] = 0x34u;
            devices.cd_port.fifo[3] = 0x12u;
            if (devices.write(
                    0x1F8010B0u,
                    0x1F8001E8u,
                    cd_dma_ram.data(),
                    cd_scratchpad.data()) != 0 ||
                devices.write(
                    0x1F8010B4u,
                    0x00000001u,
                    cd_dma_ram.data(),
                    cd_scratchpad.data()) != 0 ||
                devices.write(
                    0x1F8010B8u,
                    0x11000000u,
                    cd_dma_ram.data(),
                    cd_scratchpad.data()) != 0 ||
                cd_scratchpad[0x1E8u >> 2u] != 0x12345678u ||
                devices.dma_channel_source_value(3u) != 0x8001ECu) {
                throw std::runtime_error(
                    "DMA3 did not deliver CD data to scratchpad");
            }
            devices.cd_port.data_requested = true;
            devices.cd_port.sector_size = 8u;
            devices.cd_port.cursor = 0u;
            for (std::size_t byte = 0u; byte < 8u; ++byte) {
                devices.cd_port.fifo[byte] =
                    static_cast<unsigned char>(0x20u + byte);
            }
            devices.write(0x1F8010B0u, 0x00000420u);
            devices.write(0x1F8010B4u, 0x00020001u);
            if (devices.write(
                    0x1F8010B8u,
                    0x11000200u,
                    cd_dma_ram.data()) != 0 ||
                devices.dma_channel_words_value(3u) != 2u ||
                devices.dma_channel_source_value(3u) != 0x428u ||
                cd_dma_ram[0x420u >> 2u] != 0x23222120u ||
                cd_dma_ram[0x424u >> 2u] != 0x27262524u) {
                throw std::runtime_error(
                    "DMA3 block mode did not use the BCR block count");
            }
            {
                std::vector<std::uint32_t> cycle_ram(524288u, 0u);
                cycle_ram[0x100u >> 2u] = 0x01000000u | 0x100u;
                cycle_ram[0x104u >> 2u] = 0u;
                devices.write(0x1F801814u, 0x04000002u);
                if (devices.execute_dma_channel(
                        2u, cycle_ram.data()) != 17) {
                    throw std::runtime_error(
                        "linked-list DMA chain did not reject an out-of-bounds header");
                }
                if (devices.dma_channel_completed_value(2u)) {
                    throw std::runtime_error(
                        "failed DMA chain was marked completed");
                }
            }
            {
                std::vector<std::uint32_t> otc_ram(
                    524288u, 0xDEADBEEFu);
                devices.write(0x1F8010E0u, 0x00000100u);
                devices.write(0x1F8010E4u, 0x00000004u);
                if (devices.write(
                        0x1F8010E8u,
                        0x11000002u,
                        otc_ram.data()) != 0 ||
                    otc_ram[0x100u >> 2u] != 0x000000FCu ||
                    otc_ram[0x0FCu >> 2u] != 0x000000F8u ||
                    otc_ram[0x0F8u >> 2u] != 0x000000F4u ||
                    otc_ram[0x0F4u >> 2u] != 0x00FFFFFFu ||
                    otc_ram[0x104u >> 2u] != 0xDEADBEEFu ||
                    devices.dma_channel_words_value(6u) != 4u ||
                    devices.dma_channel_source_value(6u) != 0x00FFFFFFu ||
                    !devices.dma_channel_completed_value(6u) ||
                    (devices.dma_channel_control_value(6u) &
                        0x11000000u) != 0u) {
                    throw std::runtime_error(
                        "DMA6 OTC transfer did not build its ordering table");
                }

                devices.write(0x1F8010E0u, 0x00000004u);
                devices.write(0x1F8010E4u, 0x00000003u);
                if (devices.write(
                        0x1F8010E8u,
                        0x11000002u,
                        otc_ram.data()) != 17 ||
                    otc_ram[0x004u >> 2u] != 0xDEADBEEFu ||
                    otc_ram[0x000u >> 2u] != 0xDEADBEEFu ||
                    devices.dma_channel_completed_value(6u)) {
                    throw std::runtime_error(
                        "DMA6 OTC transfer did not reject an out-of-range table");
                }
            }
            devices.write(0x1F8010F4u, (1u << 23u) | (1u << 18u));
            {
                std::vector<std::uint32_t> dma_ram(524288u, 0u);
                dma_ram[0x100u >> 2u] = 0x01800001u;
                dma_ram[0x104u >> 2u] = 0x00200020u;
                dma_ram[0x108u >> 2u] = 0x00010001u;
                dma_ram[0x10Cu >> 2u] = 0x12340001u;
                devices.write(0x1F8010A0u, 0x00000100u);
                devices.write(0x1F8010A4u, 0x00010001u);
                devices.write(0x1F8010A8u, 0x01000401u);
                if (devices.execute_dma_channel(2u, dma_ram.data()) != 0 ||
                    devices.tick_gpu_dma() != 0 ||
                    !devices.dma_channel_completed_value(2u)) {
                    throw std::runtime_error(
                        "bounded DMA2 linked-list completion failed");
                }
            }
            devices.write(0x1F801814u, 0u);
            devices.write(0x1F801100u, 0u);
            devices.write(0x1F801104u, 0x00000023u);
            devices.write(0x1F801108u, 0x00000456u);
            devices.tick(16u);
            if (devices.timer_mode_value(0u) != 0x23u ||
                devices.timer_target_value(0u) != 0x456u ||
                devices.timer_current_value(0u) != 16u) {
                throw std::runtime_error(
                    "native timer audit snapshot failed: mode=" +
                    std::to_string(devices.timer_mode_value(0u)) +
                    ", target=" +
                    std::to_string(devices.timer_target_value(0u)) +
                    ", current=" +
                    std::to_string(devices.timer_current_value(0u)));
            }
            devices.write(0x1F801814u, 0u);
            devices.write(0x1F801100u, 0u);
            devices.write(0x1F801104u, 0x100u);
            devices.tick(9u);
            if (devices.timer_current_value(0u) != 0u) {
                throw std::runtime_error(
                    "timer dot clock advanced before divider completion");
            }
            devices.tick(1u);
            if (devices.timer_current_value(0u) != 1u) {
                throw std::runtime_error(
                    "timer dot clock source did not use GPU divider");
            }
            anyps1::TimerRuntime timer_irq;
            std::uint32_t timer_interrupts = 0u;
            timer_irq.write(0x1F801104u, 0x10u);
            timer_irq.write(0x1F801108u, 4u);
            timer_irq.tick(3u, timer_interrupts);
            if (timer_interrupts != 0u) {
                throw std::runtime_error(
                    "timer target IRQ asserted before the match");
            }
            timer_irq.tick(1u, timer_interrupts);
            if (timer_irq.timer_current[0] != 4u ||
                (timer_irq.timer_mode[0] & 0x800u) == 0u ||
                (timer_interrupts & 0x10u) == 0u) {
                throw std::runtime_error(
                    "timer target did not set its match flag and IRQ");
            }
            timer_irq.write(0x1F801100u, 0u);
            timer_irq.write(0x1F801104u, 0x58u);
            timer_irq.write(0x1F801108u, 1u);
            timer_interrupts = 0u;
            timer_irq.tick(1u, timer_interrupts);
            if (timer_irq.timer_current[0] != 1u ||
                (timer_interrupts & 0x10u) == 0u) {
                throw std::runtime_error(
                    "timer inclusive target reset period failed");
            }
            timer_interrupts = 0u;
            timer_irq.tick(1u, timer_interrupts);
            if (timer_irq.timer_current[0] != 0u ||
                (timer_interrupts & 0x10u) != 0u) {
                throw std::runtime_error(
                    "timer target wrap fired early");
            }
            timer_irq.tick(1u, timer_interrupts);
            if (timer_irq.timer_current[0] != 1u ||
                (timer_interrupts & 0x10u) == 0u) {
                throw std::runtime_error(
                    "timer target repeat cycle failed");
            }
            timer_irq.write(0x1F801114u, 0x20u);
            timer_irq.write(0x1F801110u, 0u);
            timer_interrupts = 0u;
            timer_irq.tick(0x10000u, timer_interrupts);
            if ((timer_irq.timer_mode[1] & 0x1000u) == 0u ||
                (timer_interrupts & 0x20u) == 0u) {
                throw std::runtime_error(
                    "timer overflow did not set its flag and IRQ");
            }
            devices.write(0x1F801110u, 0u);
            devices.write(0x1F801114u, 0x107u);
            devices.tick(3413u);
            if (devices.timer_current_value(1u) != 1u) {
                throw std::runtime_error(
                    "timer HBlank clock source did not advance");
            }
            devices.tick(anyps1::HostTiming::native_frame_cycles);
            if ((devices.read(0x1F801070u) & 1u) == 0u) {
                throw std::runtime_error(
                    "native VBlank interrupt assertion failed");
            }
            std::vector<std::uint32_t> dma_ram(524288u, 0u);
            dma_ram[0x100u >> 2u] =
                0x04000000u | 0x00FFFFFFu;
            dma_ram[(0x104u >> 2u)] = 0xA0000000u;
            dma_ram[(0x108u >> 2u)] = 0x00200020u;
            dma_ram[(0x10Cu >> 2u)] = 0x00010001u;
            dma_ram[(0x110u >> 2u)] = 0x1234ABCDu;
            devices.write(0x1F8010A0u, 0x00000100u);
            devices.write(0x1F8010A8u, 0x00000401u);
            const std::uint32_t vram_writes_before_rejected_dma =
                devices.gpu_vram_write_count_value();
            if (devices.execute_dma_channel(2u, dma_ram.data()) != 17 ||
                devices.gpu_vram_write_count_value() !=
                    vram_writes_before_rejected_dma) {
                throw std::runtime_error("DMA started with CHCR start bit clear");
            }
            devices.gpu_write(0x1F801814u, 0x04000002u);
            devices.write(0x1F8010A8u, 0x01000401u);
            if (devices.execute_dma_channel(2u, dma_ram.data()) != 0 ||
                devices.tick_gpu_dma() != 0 ||
                devices.gpu_vram_write_count_value() < 1u ||
                devices.gpu_vram_data()[32u * 1024u + 32u] != 0xABCDu) {
                throw std::runtime_error("native linked-list DMA did not write VRAM");
            }
            devices.write(0x1F8010F4u, 0x00840000u);
            if ((devices.read(0x1F8010F4u) & 0x84000000u) != 0x84000000u ||
                (devices.read(0x1F801070u) & 8u) == 0u) {
                throw std::runtime_error(
                    "native DMA completion did not raise DICR and IRQ");
            }
            devices.write(0x1F8010F4u, 0x04840000u);
            if ((devices.read(0x1F8010F4u) & 0x04000000u) != 0u ||
                (devices.read(0x1F8010F4u) & 0x80000000u) != 0u) {
                throw std::runtime_error(
                    "native DMA completion acknowledgement failed");
            }
            devices.gpu_vram_x = 64u;
            devices.gpu_vram_y = 64u;
            std::vector<std::uint32_t> block_ram(524288u, 0u);
            block_ram[0x200u >> 2u] = 0xA0000000u;
            block_ram[0x204u >> 2u] = 0x00400040u;
            block_ram[0x208u >> 2u] = 0x00010001u;
            block_ram[0x20Cu >> 2u] = 0x1234ABCDu;
            devices.write(0x1F8010A0u, 0x00000200u);
            devices.write(0x1F8010A4u, 0x00010004u);
            devices.write(0x1F8010A8u, 0x01000001u);
            if (devices.execute_dma_channel(2u, block_ram.data()) != 0 ||
                devices.tick_gpu_dma() != 0) {
                throw std::runtime_error("native block DMA execution failed");
            }
            if (devices.gpu_vram_data()[64u * 1024u + 64u] != 0xABCDu) {
                throw std::runtime_error(
                    "native block DMA GP0 payload did not write VRAM");
            }
            devices.gpu_vram[70u * 1024u + 70u] = 0x55AAu;
            devices.gpu_write(0x1F801810u, 0x80000000u);
            devices.gpu_write(0x1F801810u, 0x00460046u);
            devices.gpu_write(0x1F801810u, 0x00480048u);
            devices.gpu_write(0x1F801810u, 0x00010001u);
            if (devices.gpu_vram_data()[72u * 1024u + 72u] != 0x55AAu) {
                throw std::runtime_error(
                    "native VRAM-to-VRAM copy did not progress");
            }
            devices.gpu_write(0x1F801810u, 0xA0000000u);
            devices.gpu_write(0x1F801810u, 0x00000010u);
            devices.gpu_write(0x1F801810u, 0x00010001u);
            devices.gpu_write(0x1F801810u, 0x7FFF7FFFu);
            if (devices.gpu_vram_write_count_value() < 1u) {
                throw std::runtime_error("native GPU VRAM payload count did not progress");
            }
            if (devices.gpu_vram_data()[16] == 0u) {
                throw std::runtime_error("native GPU VRAM pixel was not written");
            }
            devices.gpu_vram[20u * 1024u + 20u] = 0x1234u;
            devices.gpu_vram[20u * 1024u + 21u] = 0xABCDu;
            devices.gpu_write(0x1F801810u, 0xC0000000u);
            devices.gpu_write(0x1F801810u, 0x00140014u);
            devices.gpu_write(0x1F801810u, 0x00020002u);
            if (devices.read(0x1F801810u) != 0xABCD1234u ||
                devices.read(0x1F801810u) != 0u) {
                throw std::runtime_error("native VRAM-to-host read did not return packed pixels");
            }
            devices.gpu_write(0x1F801810u, 0xA0000000u);
            devices.gpu_write(0x1F801810u, 0x00200020u);
            devices.gpu_write(0x1F801810u, 0x00010001u);
            devices.gpu_write(0x1F801810u, 0x1234ABCDu);
            if (devices.gpu_vram_data()[32 * 1024u + 32u] != 0xABCDu) {
                throw std::runtime_error("odd CPU-to-VRAM transfer wrote an invalid final texel");
            }
            devices.gpu_write(0x1F801810u, 0x20FFFF00u);
            devices.gpu_write(0x1F801810u, 0x000A000Au);
            devices.gpu_write(0x1F801810u, 0x0014000Au);
            devices.gpu_write(0x1F801810u, 0x000A0014u);
            if (devices.gpu_vram_data()[10u * 1024u + 10u] == 0u ||
                devices.gpu_vram_data()[10u * 1024u + 11u] == 0u ||
                devices.gpu_vram_data()[11u * 1024u + 10u] == 0u) {
                throw std::runtime_error("triangle rasterization omitted a vertex");
            }
            devices.gpu_write(0x1F801810u, 0x38FF0000u);
            devices.gpu_write(0x1F801810u, 0x00040004u);
            devices.gpu_write(0x1F801810u, 0x0000FF00u);
            devices.gpu_write(0x1F801810u, 0x0004000Cu);
            devices.gpu_write(0x1F801810u, 0x00FF0000u);
            devices.gpu_write(0x1F801810u, 0x000C000Cu);
            devices.gpu_write(0x1F801810u, 0x00FFFFFFu);
            devices.gpu_write(0x1F801810u, 0x000C0004u);
            if (devices.gpu_vram_data()[8u * 1024u + 8u] == 0u) {
                throw std::runtime_error(
                    "shared shaded quad did not rasterize");
            }
            devices.gpu_vram[40u * 1024u + 40u] = 0x1234u;
            devices.gpu_vram[40u * 1024u + 41u] = 0x4567u;
            devices.gpu_vram[41u * 1024u + 40u] = 0x2345u;
            devices.gpu_vram[41u * 1024u + 41u] = 0x6789u;
            devices.gpu_write(0x1F801810u, 0xE1000100u);
            devices.gpu_write(0x1F801810u, 0x2D808080u);
            devices.gpu_write(0x1F801810u, 0x00320032u);
            devices.gpu_write(0x1F801810u, 0x00002828u);
            devices.gpu_write(0x1F801810u, 0x00320034u);
            devices.gpu_write(0x1F801810u, 0x01002829u);
            devices.gpu_write(0x1F801810u, 0x00340034u);
            devices.gpu_write(0x1F801810u, 0x00002929u);
            devices.gpu_write(0x1F801810u, 0x00340032u);
            devices.gpu_write(0x1F801810u, 0x00002829u);
            if (devices.gpu_vram_data()[50u * 1024u + 50u] != 0x1234u ||
                devices.gpu_vram_data()[51u * 1024u + 51u] == 0u) {
                throw std::runtime_error(
                    "shared textured quad did not sample VRAM: " +
                    std::to_string(
                        devices.gpu_vram_data()[50u * 1024u + 50u]) +
                    "/" +
                    std::to_string(
                        devices.gpu_vram_data()[51u * 1024u + 51u]) +
                    " pending=" + std::to_string(
                        devices.gpu_renderer.packet_words));
            }
            devices.gpu_write(0x1F801810u, 0x70FF0000u);
            devices.gpu_write(0x1F801810u, 0x00640064u);
            if (devices.gpu_vram_data()[107u * 1024u + 107u] == 0u) {
                throw std::runtime_error(
                    "fixed-size GP0 sprite did not rasterize");
            }
            if (devices.gpu_polygon_count_value() < 3u ||
                devices.gpu_rectangle_count_value() < 1u ||
                devices.gpu_transfer_count_value() < 3u ||
                devices.gp1_command_count_value() < 6u) {
                throw std::runtime_error(
                    "native GPU command-family counters diverged");
            }
            std::vector<std::uint32_t> scanout(64u * 32u);
            devices.gpu_write(0x1F801814u, 0x03000000u);
            devices.render_framebuffer(
                scanout.data(),
                64u,
                32u);
            const bool has_visible_pixel =
                std::any_of(
                    scanout.begin(),
                    scanout.end(),
                    [](std::uint32_t pixel) {
                        return (pixel & 0x00FFFFFFu) != 0u;
                    });
            if (!has_visible_pixel ||
                devices.gpu_vram_nonzero_value() == 0u ||
                devices.gpu_vram_checksum_value() == 0u) {
                throw std::runtime_error(
                    "native guest VRAM scanout/checksum was empty");
            }
            devices.gpu_write(0x1F801814u, 0x03000001u);
            devices.render_framebuffer(
                scanout.data(),
                64u,
                32u);
            if (std::any_of(
                    scanout.begin(),
                    scanout.end(),
                    [](std::uint32_t pixel) {
                        return (pixel & 0x00FFFFFFu) != 0u;
                    })) {
                throw std::runtime_error(
                    "GP1 display-disable state did not blank scanout");
            }
            if (devices.gpu_vram_write_count_value() < 1u) {
                throw std::runtime_error("native GPU VRAM write count did not progress");
            }
            devices.tick(1024u);
        }
        const anyps1::HostServiceMapping audio =
            anyps1::map_host_service(anyps1::HostServiceKind::Audio);
        const anyps1::HostServiceMapping video =
            anyps1::map_host_service(anyps1::HostServiceKind::Video);
        const anyps1::HostServiceMapping vulkan =
            anyps1::map_host_service(anyps1::HostServiceKind::VulkanFramebuffer);
        if (!audio.implemented || !video.implemented || !vulkan.implemented) {
            throw std::runtime_error("required media host mappings are not implemented");
        }

        const std::vector<std::uint32_t> gp0{
            0x20FFFFFFu,
            0x00000010u,
            0x00100000u,
            0x00100010u
        };
        const std::vector<std::uint32_t> gp1{
            0x03000000u,
            0x07000000u
        };
        const anyps1::GraphicsIr graphics =
            anyps1::lower_gp0_gp1(gp0, gp1);
        const anyps1::VulkanResourcePlan plan =
            anyps1::lower_graphics_ir_to_vulkan(
                graphics, anyps1::VulkanBackendPlatform::Linux);
        if (plan.pipeline_primitives.empty()) {
            throw std::runtime_error("host graphics lowering produced no pipeline");
        }
        const anyps1::HostServiceMapping dma =
            anyps1::map_host_service(anyps1::HostServiceKind::Dma);
        const anyps1::HostServiceMapping cdrom =
            anyps1::map_host_service(anyps1::HostServiceKind::CdRom);
        const anyps1::HostServiceMapping spu =
            anyps1::map_host_service(anyps1::HostServiceKind::Spu);
        if (dma.kind != anyps1::HostServiceKind::Dma ||
            cdrom.kind != anyps1::HostServiceKind::CdRom ||
            spu.kind != anyps1::HostServiceKind::Spu) {
            throw std::runtime_error("peripheral host mappings are incomplete");
        }

        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Media integration test failed: " << error.what() << "\n";
        return 1;
    }
}
