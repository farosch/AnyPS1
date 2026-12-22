#include "gpu/Graphics.h"
#include "host/HostServices.h"
#include "host/BiosTableRuntime.h"
#include "host/BiosEventRuntime.h"
#include "host/GuestFileRuntime.h"
#include "host/GuestMemoryRuntime.h"
#include "host/HostTiming.h"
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
        anyps1::NativeFileRuntime files;
        std::string host_error;
        const std::filesystem::path temp =
            std::filesystem::temp_directory_path() / "anyps1-host-runtime.txt";
        const int handle =
            files.open(temp.string(), true, false, host_error);
        if (handle < 0) throw std::runtime_error(host_error);
        const char payload[] = "AnyPS1 host file";
        if (files.write(handle, payload, sizeof(payload) - 1, host_error) !=
            static_cast<int>(sizeof(payload) - 1)) {
            throw std::runtime_error(host_error);
        }
        if (!files.close(handle, host_error)) throw std::runtime_error(host_error);
        const int read_handle =
            files.open(temp.string(), false, false, host_error);
        if (read_handle < 0) throw std::runtime_error(host_error);
        char read_back[64]{};
        if (files.read(read_handle, read_back, sizeof(read_back) - 1, host_error) <= 0) {
            throw std::runtime_error(host_error);
        }
        if (!files.close(read_handle, host_error)) throw std::runtime_error(host_error);
        std::filesystem::remove(temp);

        {
            anyps1::MemoryCardRuntime cards;
            const std::filesystem::path card_path =
                std::filesystem::temp_directory_path() /
                "anyps1-memory-card-protocol.mcd";
            std::filesystem::remove(card_path);
            anyps1::MemoryCardRuntime failed_close;
            if (!failed_close.open_slot(
                    0, card_path.string(), host_error)) {
                throw std::runtime_error(host_error);
            }
            std::array<std::uint8_t, 128u> dirty_block{};
            dirty_block[0] = 0x5au;
            if (!failed_close.write_block(
                    0, 2u, dirty_block.data(), dirty_block.size(),
                    host_error)) {
                throw std::runtime_error(host_error);
            }
            std::filesystem::remove(card_path);
            std::filesystem::create_directory(card_path);
            if (failed_close.close_slot(0, host_error) ||
                !failed_close.dirty(0) ||
                failed_close.data(0) == nullptr ||
                host_error.find("atomic save") == std::string::npos) {
                throw std::runtime_error(
                    "failed memory-card close discarded dirty state");
            }
            std::filesystem::remove_all(card_path);
            std::string card_error;
            if (!cards.open_slot(0, card_path.string(), card_error) ||
                cards.data(0) == nullptr ||
                cards.data(0)[0] != 'M' ||
                cards.data(0)[1] != 'C') {
                throw std::runtime_error(
                    "formatted memory card creation failed: " + card_error);
            }
            anyps1::JoyPort joy;
            joy.attach_card(0, cards.data(0), true);
            joy.write(0x1F80104Au, 0x1403u);
            unsigned irq = 0u;
            unsigned transfer_step = 0u;
            const auto transmit = [&](
                unsigned byte,
                unsigned expected,
                bool expect_ack) {
                const int write_status =
                    joy.write(0x1F801040u, byte);
                const unsigned actual =
                    joy.read(0x1F801040u);
                if (write_status || actual != expected) {
                    throw std::runtime_error(
                        "memory card response byte mismatch at step " +
                        std::to_string(transfer_step) + ": expected " +
                        std::to_string(expected) + ", got " +
                        std::to_string(actual));
                }
                ++transfer_step;
                if (expect_ack) {
                    if (joy.tick(170u, irq) != 1u ||
                        !(joy.read(0x1F801044u) & 0x280u)) {
                        throw std::runtime_error(
                            "memory card ACK/IRQ was not delayed");
                    }
                    joy.write(0x1F80104Au, 0x1413u);
                } else if (joy.ack_delay_cycles != 0u ||
                           (joy.read(0x1F801044u) & 0x80u) != 0u) {
                    throw std::runtime_error(
                        "memory card final byte asserted ACK");
                }
            };
            transmit(0x81u, 0xffu, true);
            transmit(0x52u, 0x08u, true);
            transmit(0x00u, 0x5au, true);
            transmit(0x00u, 0x5du, true);
            transmit(0x00u, 0x00u, true);
            transmit(0x00u, 0x00u, true);
            transmit(0x00u, 0x5cu, true);
            transmit(0x00u, 0x5du, true);
            transmit(0x00u, 0x00u, true);
            transmit(0x00u, 0x00u, true);
            unsigned checksum = 0u;
            for (unsigned index = 0u; index < 128u; ++index) {
                checksum ^= cards.data(0)[index];
                transmit(0u, cards.data(0)[index], true);
            }
            transmit(0u, checksum, true);
            transmit(0u, 0x47u, false);
            joy.write(0x1F80104Au, 0x1403u);
            transmit(0x81u, 0xffu, true);
            transmit(0x57u, 0x08u, true);
            transmit(0u, 0x5au, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0u, true);
            transmit(2u, 0u, true);
            transmit(0u, 0x5cu, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0u, true);
            transmit(2u, 2u, true);
            unsigned write_checksum = 0u ^ 2u;
            std::array<unsigned char, 128u> write_sector{};
            for (unsigned index = 0u; index < write_sector.size(); ++index) {
                write_sector[index] =
                    static_cast<unsigned char>(index ^ 0x5au);
                write_checksum ^= write_sector[index];
                transmit(write_sector[index], write_sector[index], true);
            }
            transmit(write_checksum ^ 1u, write_checksum ^ 1u, true);
            transmit(0u, 0x5cu, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0x4eu, false);
            if (std::equal(
                    cards.data(0) + 256u,
                    write_sector.data(),
                    write_sector.data() + write_sector.size())) {
                throw std::runtime_error(
                    "bad memory card checksum committed sector data");
            }
            transmit(0x81u, 0xffu, true);
            transmit(0x53u, 0x08u, true);
            const unsigned char id_bytes[] = {
                0x5au, 0x5du, 0x5cu, 0x5du,
                0x04u, 0x00u, 0x00u, 0x80u,
            };
            for (unsigned index = 0u;
                 index < sizeof(id_bytes);
                 ++index) {
                transmit(
                    0u,
                    id_bytes[index],
                    index + 1u < sizeof(id_bytes));
            }
            joy.card_writable[0] = false;
            transmit(0x81u, 0xffu, true);
            transmit(0x57u, 0x08u, true);
            transmit(0u, 0x5au, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0u, true);
            transmit(2u, 0u, true);
            transmit(0u, 0x5cu, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0u, true);
            transmit(2u, 2u, true);
            for (unsigned char value : write_sector) {
                transmit(value, value, true);
            }
            transmit(write_checksum, write_checksum, true);
            transmit(0u, 0x5cu, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0x4eu, false);
            joy.card_writable[0] = true;
            transmit(0x81u, 0xffu, true);
            transmit(0x57u, 0x0cu, true);
            transmit(0u, 0x5au, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0u, true);
            transmit(2u, 0u, true);
            transmit(0u, 0x5cu, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0u, true);
            transmit(2u, 2u, true);
            for (unsigned char value : write_sector) {
                transmit(value, value, true);
            }
            transmit(write_checksum, write_checksum, true);
            transmit(0u, 0x5cu, true);
            transmit(0u, 0x5du, true);
            transmit(0u, 0x47u, false);
            if (!std::equal(
                    cards.data(0) + 256u,
                    cards.data(0) + 384u,
                    write_sector.data()) ||
                !joy.take_card_dirty(0u)) {
                throw std::runtime_error(
                    "valid memory card checksum did not commit sector");
            }
            cards.mark_dirty(0);
            if (!cards.close_slot(0, host_error)) {
                throw std::runtime_error(host_error);
            }
            std::ifstream persisted(
                card_path, std::ios::binary | std::ios::ate);
            if (!persisted ||
                persisted.tellg() != 128 * 1024) {
                throw std::runtime_error(
                    "memory card was not persisted at exact PS1 size");
            }
            persisted.close();
            std::filesystem::remove(card_path);
        }
        {
            anyps1::JoyPort joy;
            joy.write(0x1F80104Au, 0x1003u);
            joy.configure_pad(0u, anyps1::JoyPort::PadDevice::Analog);
            joy.set_controller_state(
                0u, 0u, 0x5a5au, 0x10u, 0x20u, 0x70u, 0x90u);
            const auto transfer = [&](
                unsigned byte, unsigned expected, bool ack) {
                if (joy.write(0x1F801040u, byte) != 0 ||
                    joy.read(0x1F801040u) != expected) {
                    throw std::runtime_error(
                        "analog PAD response byte mismatch");
                }
                if (ack) {
                    unsigned irq = 0u;
                    joy.tick(450u, irq);
                    joy.write(0x1F80104Au, 0x1013u);
                }
            };
            transfer(0x01u, 0xffu, true);
            transfer(0x42u, 0x73u, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0x10u, true);
            transfer(0x00u, 0x20u, true);
            transfer(0x00u, 0x70u, true);
            transfer(0x00u, 0x90u, false);
            if (joy.controller_motor_small[0][0] != 0u) {
                throw std::runtime_error(
                    "analog PAD unexpectedly changed rumble state");
            }
            joy.write(0x1F80104Au, 0x1003u);
            transfer(0x01u, 0xffu, true);
            transfer(0x43u, 0x73u, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x01u, 0x00u, true);
            transfer(0x00u, 0x00u, false);
            joy.write(0x1F80104Au, 0x1003u);
            transfer(0x01u, 0xffu, true);
            transfer(0x44u, 0x73u, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x01u, 0x00u, true);
            transfer(0x80u, 0x00u, false);
            if (joy.controller_motor_small[0][0] != 1u ||
                joy.controller_motor_large[0][0] != 0x80u) {
                throw std::runtime_error(
                    "analog PAD rumble commands were not captured");
            }

            joy.configure_pad(0u, anyps1::JoyPort::PadDevice::Mouse);
            joy.set_mouse_state(
                0u, 0u, 0xfcu, static_cast<signed char>(-3),
                static_cast<signed char>(5));
            joy.write(0x1F80104Au, 0x1003u);
            transfer(0x01u, 0xffu, true);
            transfer(0x42u, 0x12u, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0xffu, true);
            transfer(0x00u, 0xfcu, true);
            transfer(0x00u, 0xfdu, true);
            transfer(0x00u, 0x05u, false);

            joy.configure_pad(0u, anyps1::JoyPort::PadDevice::Multitap);
            joy.configure_pad(
                0u, anyps1::JoyPort::PadDevice::Analog, 1u);
            joy.write(0x1F80104Au, 0x1003u);
            transfer(0x01u, 0xffu, true);
            transfer(0x42u, 0x80u, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0x41u, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0x5au, true);
            transfer(0x00u, 0xffu, true);
            transfer(0x00u, 0xffu, true);
            transfer(0x00u, 0xffu, true);
            transfer(0x00u, 0xffu, true);
            transfer(0x00u, 0x73u, true);
            anyps1::PadRuntime analog_pad;
            std::array<std::uint8_t, 32u> pad_memory{};
            anyps1::Ps1InputState pad_input;
            pad_input.buttons = 0x5a5au;
            pad_input.left_x = -32768;
            pad_input.left_y = 32767;
            if (analog_pad.initialize(
                    4u, 8u, 12u, 8u) != 0 ||
                analog_pad.update(
                    pad_memory.data(), pad_input.buttons,
                    pad_input.right_x, pad_input.right_y,
                    pad_input.left_x, pad_input.left_y, true) != 0 ||
                pad_memory[0] != 0u) {
                throw std::runtime_error(
                    "inactive analog PAD buffer changed guest memory");
            }
            analog_pad.start();
            if (analog_pad.update(
                    pad_memory.data(), pad_input.buttons,
                    pad_input.right_x, pad_input.right_y,
                    pad_input.left_x, pad_input.left_y, true) != 0 ||
                pad_memory[5] != 0x73u ||
                pad_memory[6] != 0x5au ||
                pad_memory[10] != 0u ||
                pad_memory[11] != 0xffu) {
                throw std::runtime_error(
                    "analog PAD buffer update failed");
            }
        }
        {
            anyps1::NativeMediaRuntime media;
            std::array<std::uint8_t, anyps1::JoyPort::card_bytes>
                card_buffer{};
            card_buffer[128u] = 0xa5u;
            media.joy_port.attach_card(
                0, card_buffer.data(), true);
            if (media.joy_port.bios_init(1u) != 0u ||
                media.joy_port.bios_init(1u) != 1u ||
                media.joy_port.bios_start() != 1u) {
                throw std::runtime_error(
                    "memory-card BIOS initialization/start state failed");
            }
            const std::uint32_t card_event =
                media.bios_events.open_event(
                    0xF0000011u, 0x2000u, 0x2000u, 0u);
            media.bios_events.enable_event(card_event);
            unsigned char output[128]{};
            if (media.joy_port.bios_read(
                    0u, 1u, output, sizeof(output)) != 1 ||
                media.joy_port.bios_status(0u) != 2u ||
                output[0] != 0xa5u) {
                throw std::runtime_error(
                    "memory-card BIOS read did not queue sector data");
            }
            media.tick(450u);
            if (media.joy_port.bios_status(0u) != 1u ||
                !media.bios_events.test_event(card_event)) {
                throw std::runtime_error(
                    "memory-card BIOS operation or event did not complete");
            }
            unsigned char replacement[128]{};
            replacement[7] = 0x55u;
            if (media.joy_port.bios_write(
                    0u, 2u, replacement, sizeof(replacement)) != 1 ||
                media.joy_port.bios_status(0u) != 4u ||
                card_buffer[256u + 7u] != 0x55u ||
                !media.joy_port.take_card_dirty(0u)) {
                throw std::runtime_error(
                    "memory-card BIOS write did not update the attached card");
            }
            media.tick(450u);
            media.joy_port.bios_stop();
            if (media.joy_port.card_bios_started ||
                media.joy_port.bios_read(
                    0u, 1u, output, sizeof(output)) != 0) {
                throw std::runtime_error(
                    "stopped memory-card BIOS accepted a sector operation");
            }
        }
        const std::filesystem::path card_path =
            std::filesystem::temp_directory_path() /
            "anyps1-memory-card-test.bin";
        std::filesystem::remove(card_path);
        anyps1::MemoryCardRuntime memory_card;
        std::uint8_t write_block[128]{};
        const char text[] = "memory-card";
        for (std::size_t index = 0;
             index < sizeof(text) - 1;
             ++index) {
            write_block[index] =
                static_cast<std::uint8_t>(text[index]);
        }
        if (!memory_card.open_slot(0, card_path.string(), host_error) ||
            !memory_card.write_block(
                0,
                0,
                write_block,
                128,
                host_error)) {
            throw std::runtime_error(host_error);
        }
        std::uint8_t block[128]{};
        if (!memory_card.read_block(0, 0, block, 128, host_error) ||
            block[0] != 'm') {
            throw std::runtime_error("memory card runtime read/write failed");
        }
        if (!memory_card.close_slot(0, host_error)) {
            throw std::runtime_error(host_error);
        }
        if (!memory_card.open_slot(0, card_path.string(), host_error) ||
            !memory_card.read_block(
                0, 0, block, 128, host_error) ||
            block[0] != 'm') {
            throw std::runtime_error(
                "memory card persistence did not survive reopen");
        }
        if (!memory_card.close_slot(0, host_error)) {
            throw std::runtime_error(host_error);
        }
        std::filesystem::remove(card_path);
        std::ofstream malformed_card(
            card_path, std::ios::binary | std::ios::trunc);
        malformed_card.put(0);
        malformed_card.close();
        anyps1::MemoryCardRuntime invalid_card;
        if (invalid_card.open_slot(
                0, card_path.string(), host_error) ||
            host_error.find("exactly 131072") == std::string::npos ||
            std::filesystem::file_size(card_path) != 1u) {
            throw std::runtime_error(
                "invalid memory card image was not rejected without overwrite");
        }
        std::filesystem::remove(card_path);

        const std::filesystem::path raw_track =
            std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
            "fixtures" / "cue" / "discs" / "Disc1.bin";
        const std::filesystem::path package_root =
            std::filesystem::current_path() / "locator-package";
        std::error_code host_error_code;
        std::filesystem::remove_all(package_root, host_error_code);
        std::filesystem::create_directories(
            package_root / "media", host_error_code);
        std::filesystem::copy_file(
            raw_track,
            package_root / "media" / "residual-sectors.bin",
            std::filesystem::copy_options::overwrite_existing);
        const std::filesystem::path package_manifest =
            package_root / "manifest.json";
        {
            std::ofstream manifest(package_manifest);
            manifest
                << "{\"format\":\"AnyPS1 extracted disc\",\"version\":2,"
                << "\"sectorCount\":2,\"tracks\":["
                << "{\"number\":1,\"mode\":\"MODE2/2352\","
                << "\"start_lba\":0}],\"extents\":["
                << "{\"startLba\":0,\"sectorCount\":2,\"kind\":\"raw\","
                << "\"source\":\"media/residual-sectors.bin\","
                << "\"sourceOffset\":0,\"payloadOffset\":0,"
                << "\"payloadSize\":2352,\"overheadStride\":0}]}";
        }
        anyps1::DiscPackageRuntime package_disc_runtime;
        if (!package_disc_runtime.open_disc(
                package_manifest.string(), true, host_error)) {
            throw std::runtime_error(
                host_error.empty()
                    ? "raw disc auto-detection open failed"
                    : host_error);
        }
        std::array<std::uint8_t, 2352u> complete_raw_sector{};
        if (!package_disc_runtime.read_sector(
                0,
                complete_raw_sector.data(),
                complete_raw_sector.size(),
                host_error)) {
            throw std::runtime_error(
                "packaged raw disc did not allow a full sector: " +
                host_error);
        }
        std::array<std::uint8_t, 2048u> raw_payload{};
        if (!package_disc_runtime.read_sector(
                0,
                raw_payload.data(),
                raw_payload.size(),
                host_error)) {
            throw std::runtime_error(
                "raw disc payload extraction failed: " + host_error);
        }
        const std::filesystem::path file_package =
            std::filesystem::current_path() / "file-locator-package";
        std::filesystem::remove_all(file_package, host_error_code);
        std::filesystem::create_directories(
            file_package / "media", host_error_code);
        std::array<std::uint8_t, 2352u> reconstructed_expected{};
        reconstructed_expected[0] = 0u;
        for (std::size_t index = 1u; index < 11u; ++index) {
            reconstructed_expected[index] = 0xFFu;
        }
        reconstructed_expected[11] = 0u;
        reconstructed_expected[15] = 2u;
        for (std::size_t index = 24u; index < 2072u; ++index) {
            reconstructed_expected[index] =
                static_cast<std::uint8_t>(index);
        }
        for (std::size_t index = 2072u; index < 2352u; ++index) {
            reconstructed_expected[index] = 0xA5u;
        }
        {
            std::ofstream payload(
                file_package / "STREAM.STR", std::ios::binary);
            payload.write(
                reinterpret_cast<const char*>(
                    reconstructed_expected.data() + 24u),
                2048);
            std::ofstream overhead(
                file_package / "media" / "sector-overhead.bin",
                std::ios::binary);
            overhead.write(
                reinterpret_cast<const char*>(
                    reconstructed_expected.data()),
                24);
            overhead.write(
                reinterpret_cast<const char*>(
                    reconstructed_expected.data() + 2072u),
                280);
            std::ofstream manifest(file_package / "manifest.json");
            manifest
                << "{\"format\":\"AnyPS1 extracted disc\",\"version\":2,"
                << "\"sectorCount\":1,\"tracks\":[{\"number\":1,"
                << "\"mode\":\"MODE2/2352\",\"start_lba\":0}],"
                << "\"extents\":[{\"startLba\":0,\"sectorCount\":1,"
                << "\"kind\":\"file\",\"source\":\"STREAM.STR\","
                << "\"sourceOffset\":0,\"payloadOffset\":24,"
                << "\"payloadSize\":2048,"
                << "\"overheadSource\":\"media/sector-overhead.bin\","
                << "\"overheadOffset\":0,\"overheadStride\":304}]}";
        }
        anyps1::DiscPackageRuntime file_disc_runtime;
        if (!file_disc_runtime.open_disc(
                (file_package / "manifest.json").string(),
                true,
                host_error)) {
            throw std::runtime_error(
                "file-backed package did not open: " + host_error);
        }
        std::array<std::uint8_t, 2352u> reconstructed{};
        if (!file_disc_runtime.read_sector(
                0u, reconstructed.data(), reconstructed.size(), host_error) ||
            reconstructed != reconstructed_expected) {
            throw std::runtime_error(
                "file-backed package did not reconstruct the raw sector");
        }
        std::ifstream file_manifest(
            file_package / "manifest.json");
        std::ostringstream file_manifest_text;
        file_manifest_text << file_manifest.rdbuf();
        anyps1::DiscPackageRuntime whitespace_runtime;
        if (!whitespace_runtime.open_embedded_disc(
                file_package,
                " \n\t" + file_manifest_text.str(),
                true,
                host_error)) {
            throw std::runtime_error(
                "disc locator rejected legal leading JSON whitespace: " +
                host_error);
        }
        whitespace_runtime.close_disc();
        const std::string invalid_stride_manifest =
            "{\"format\":\"AnyPS1 extracted disc\",\"version\":2,"
            "\"sectorCount\":1,\"tracks\":[],\"extents\":[{"
            "\"startLba\":0,\"sectorCount\":1,\"kind\":\"file\","
            "\"source\":\"STREAM.STR\",\"sourceOffset\":0,"
            "\"payloadOffset\":24,\"payloadSize\":2048,"
            "\"overheadSource\":\"media/sector-overhead.bin\","
            "\"overheadOffset\":0,\"overheadStride\":1}]}";
        anyps1::DiscPackageRuntime invalid_stride_runtime;
        if (invalid_stride_runtime.open_embedded_disc(
                file_package,
                invalid_stride_manifest,
                true,
                host_error)) {
            throw std::runtime_error(
                "file-backed package accepted invalid overhead stride");
        }
        const std::string overflow_manifest =
            "{\"format\":\"AnyPS1 extracted disc\",\"version\":2,"
            "\"sectorCount\":1,\"tracks\":[],\"extents\":[{"
            "\"startLba\":0,\"sectorCount\":"
            "18446744073709551616,\"kind\":\"raw\","
            "\"source\":\"STREAM.STR\",\"sourceOffset\":"
            "18446744073709551615,\"payloadOffset\":0,"
            "\"payloadSize\":2352,\"overheadStride\":0}]}";
        anyps1::DiscPackageRuntime overflow_runtime;
        if (overflow_runtime.open_embedded_disc(
                file_package,
                overflow_manifest,
                true,
                host_error)) {
            throw std::runtime_error(
                "disc locator accepted overflowing numeric input");
        }
        file_disc_runtime.close_disc();
#ifndef _WIN32
        const std::filesystem::path outside_payload =
            file_package.parent_path() / "outside-package-stream.str";
        std::filesystem::copy_file(
            file_package / "STREAM.STR",
            outside_payload,
            std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(file_package / "STREAM.STR");
        std::filesystem::create_symlink(
            outside_payload, file_package / "STREAM.STR");
        anyps1::DiscPackageRuntime symlink_disc_runtime;
        if (symlink_disc_runtime.open_disc(
                (file_package / "manifest.json").string(),
                true,
                host_error) ||
            host_error.find("outside the package") ==
                std::string::npos) {
            throw std::runtime_error(
                "package source symlink escape was not rejected");
        }
        std::filesystem::remove(outside_payload);
#endif
        std::filesystem::remove_all(file_package, host_error_code);
        const std::filesystem::path cue_sheet =
            std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
            "fixtures" / "cue" / "separate" / "Game.cue";
        anyps1::DiscPackageRuntime cue_disc_runtime;
        if (cue_disc_runtime.open_disc(
                cue_sheet.string(), false, host_error)) {
            throw std::runtime_error(
                "native runtime accepted a CUE sheet");
        }
        const std::filesystem::path user_track =
            std::filesystem::current_path() /
            "fixtures" / "disc" / "user-data-sector.bin";
        anyps1::DiscPackageRuntime user_data_disc_runtime;
        if (user_data_disc_runtime.open_disc(
                user_track.string(), false, host_error)) {
            throw std::runtime_error(
                "2048-byte user-data whole-sector expansion was accepted");
        }
        package_disc_runtime.close_disc();
        const std::filesystem::path legacy_manifest =
            package_root / "legacy-manifest.json";
        {
            std::ofstream manifest(legacy_manifest);
            manifest
                << "{\"format\":\"AnyPS1 extracted disc\","
                << "\"version\":1,\"raw_disc\":{}}";
        }
        anyps1::DiscPackageRuntime legacy_disc_runtime;
        if (legacy_disc_runtime.open_disc(
                legacy_manifest.string(), true, host_error) ||
            host_error.find("version") == std::string::npos) {
            throw std::runtime_error(
                "legacy raw-disc package was not rejected explicitly");
        }
        cue_disc_runtime.close_disc();
        user_data_disc_runtime.close_disc();
        std::filesystem::remove_all(package_root, host_error_code);
        {
            anyps1::CdStatusPort port;
            unsigned irq = 0;
            port.enable = anyps1::CdStatusPort::executable_entry_enable;
            if (port.write(0, 0, irq) ||
                port.write(1, 1u, irq) ||
                port.flags != 3u ||
                !port.response_pending ||
                port.last_command != 1u) {
                throw std::runtime_error(
                    "CD Getstat command did not acknowledge");
            }
            (void)port.read(1);
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            if (port.write(0, 0, irq) ||
                port.write(1, 0x13u, irq) ||
                port.flags != 3u ||
                !port.response_pending ||
                (irq & 4u) == 0u ||
                port.last_command != 0x13u) {
                throw std::runtime_error(
                    "CD 0x13 acknowledged command failed");
            }
            if (port.read(1) != 0u ||
                port.read(1) != 1u ||
                port.read(1) != 1u ||
                port.response_pending) {
                throw std::runtime_error(
                    "CD GetTN did not return drive/track range");
            }
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 1, irq);
            constexpr std::uint32_t track_starts[] = {0u, 22500u};
            port.configure_tracks(
                1u, 2u, track_starts, 2u, 45000u);
            if (port.write(1, 0x14u, irq) ||
                port.read(1) != 2u ||
                port.read(1) != 0x00u ||
                port.read(1) != 0x02u ||
                port.response_pending) {
                throw std::runtime_error(
                    "CD GetTD did not return the track start in BCD");
            }
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 2, irq);
            if (port.write(1, 0x14u, irq) ||
                port.read(1) != 2u ||
                port.read(1) != 0x05u ||
                port.read(1) != 0x02u) {
                throw std::runtime_error(
                    "CD GetTD did not use the requested track");
            }
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 3, irq);
            if (port.write(1, 0x14u, irq) ||
                port.read(1) != 2u ||
                port.read(1) != 0x10u ||
                port.read(1) != 0x02u) {
                throw std::runtime_error(
                    "CD GetTD leadout timing was invalid");
            }
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 0, irq);
            if (port.write(1, 0x14u, irq) ||
                port.read(1) != 2u ||
                port.read(1) != 0x10u ||
                port.read(1) != 0x02u) {
                throw std::runtime_error(
                    "CD GetTD did not accept leadout track zero");
            }
            const char manifest[] =
                "{\"boot_entry\":\"SLES_013.24\","
                "\"files\":[{\"sectorCount\":24},{\"sectorCount\":217}],"
                "\"sectorCount\":60000,"
                "\"tracks\":[{\"number\":1,\"start_lba\":0},"
                "{\"number\":2,\"start_lba\":30000}]}";
            port.configure_tracks_from_manifest(
                manifest, static_cast<unsigned>(sizeof(manifest) - 1u));
            if (port.disc_sector_count != 60000u ||
                port.disc_region[3] != 'E') {
                throw std::runtime_error(
                    "CD manifest did not configure geometry and disc region");
            }
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 0x02, irq);
            if (port.write(1, 0x14u, irq) ||
                port.read(1) != 2u ||
                port.read(1) != 0x06u ||
                port.read(1) != 0x42u) {
                throw std::runtime_error(
                    "CD manifest TOC did not configure GetTD");
            }
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 0x20u, irq);
            if (port.write(1, 0x0eu, irq) ||
                port.flags != 3u ||
                !port.response_pending) {
                throw std::runtime_error(
                    "first CD Setmode did not complete with response data");
            }
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 0x20u, irq);
            if (port.write(1, 0x0eu, irq) ||
                port.mode != 0x20u ||
                !port.response_pending) {
                throw std::runtime_error(
                    "CD command retry while response FIFO was occupied failed");
            }
            (void)port.read(1);
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.mode |= 0x08u;
            port.write(2, 3u, irq);
            port.write(2, 5u, irq);
            if (port.write(1, 0x0Du, irq) ||
                !port.xa_filter_set ||
                port.xa_file_filter != 3u ||
                port.xa_channel_filter != 5u ||
                !port.accepts_audio_sector(3u, 5u) ||
                port.accepts_audio_sector(3u, 6u)) {
                throw std::runtime_error(
                    "CD XA SetFilter command failed");
            }
            (void)port.read(1);
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            if (port.write(1, 0x0Fu, irq) ||
                port.read(1) != 2u ||
                port.read(1) != port.mode ||
                port.read(1) != 0u ||
                port.read(1) != 3u ||
                port.read(1) != 5u ||
                port.response_pending) {
                throw std::runtime_error(
                    "CD Getmode response layout was invalid");
            }
            (void)port.read(1);
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            if (port.write(1, 0x1Bu, irq) ||
                !port.reading ||
                port.drive_status != 0x22u) {
                throw std::runtime_error(
                    "CD XA ReadS command did not start streaming");
            }
            port.advance(irq, 40000u);
            (void)port.read(1);
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            if (port.write(1, 0x11u, irq) ||
                port.response_count != 9u ||
                port.read(1) != 0x22u ||
                port.read(1) != 1u) {
                throw std::runtime_error(
                    "CD GetlocP command did not return position data");
            }
            while (port.response_pending) (void)port.read(1);
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            const auto acknowledge = [&] {
                (void)port.read(1);
                port.write(0, 1, irq);
                port.write(3, 7, irq);
                port.write(0, 0, irq);
            };
            const auto track = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                "fixtures" / "cue" / "discs" / "Disc1.bin";
            std::ifstream input(track, std::ios::binary);
            const auto read_sector = [&](unsigned lba, unsigned char* dest, unsigned size) {
                input.seekg(lba * 2352u);
                return size == 2352u &&
                    bool(input.read(reinterpret_cast<char*>(dest), size));
            };
            port.mode = 0x20u;
            if (port.write(1, 6, irq)) throw std::runtime_error("ReadN failed");
            port.advance(irq, 40000u);
            acknowledge();
            if (port.advance_read(irq, read_sector) || port.flags != 1u)
                throw std::runtime_error("first sector was not staged");
            port.write(3, 128, irq);
            (void)port.read(2);
            acknowledge();
            if (port.write(1, 6, irq) ||
                port.sector_size != 2340u ||
                port.cursor != 1u ||
                port.staged_size != 2340u) {
                throw std::runtime_error(
                    "repeated ReadN discarded an in-flight sector");
            }
            port.advance(irq, 40000u);
            acknowledge();
            if (port.advance_read_timed(
                    port.sector_interval_cycles() - 1u,
                    irq, read_sector) ||
                port.next_lba != 1u) {
                throw std::runtime_error(
                    "CD sector cadence advanced before its interval");
            }
            if (port.advance_read_timed(1u, irq, read_sector) ||
                port.next_lba != 2u || port.flags != 1u ||
                port.cursor != 0u ||
                !(port.read(0) & 64u)) {
                throw std::runtime_error(
                    "undrained CD FIFO did not receive the next sector");
            }
            acknowledge();
            port.write(3, 0, irq);
            port.write(3, 128, irq);
            if (port.next_lba != 2u || port.flags != 0u ||
                port.cursor != 0u || port.sector_size != 2340u ||
                port.staged_size != 2340u)
                throw std::runtime_error(
                    "BFRD reset did not restart the pending sector");
            for (unsigned byte = 0u; byte < 2340u; ++byte) {
                (void)port.read_data();
            }
            if (port.sector_size || port.staged_size ||
                port.data_requested) {
                throw std::runtime_error(
                    "drained FIFO retained completed sector state");
            }
            acknowledge();
            if (port.write(1, 9, irq) || port.read(1) != 2u || port.flags != 3u)
                throw std::runtime_error("Pause did not acknowledge the active read");
            port.advance(irq);
            if (port.flags != 3u) throw std::runtime_error("Pause completed before acknowledgement");
            acknowledge();
            port.advance(irq);
            if (port.flags != 2u || port.read(1) != 2u || port.mode != 0x20u)
                throw std::runtime_error("Pause did not complete with motor on and mode preserved");
            acknowledge();
            if (port.advance_read(irq, read_sector) || port.next_lba != 2u)
                throw std::runtime_error("sector stream continued after Pause");
        }
        {
            anyps1::CdStatusPort port;
            unsigned irq = 0u;
            port.enable = anyps1::CdStatusPort::executable_entry_enable;
            const auto acknowledge = [&](unsigned interrupt) {
                while (port.response_pending) (void)port.read(1);
                port.write(0, 1, irq);
                port.write(3, interrupt, irq);
                port.write(0, 0, irq);
            };
            if (port.write(1, 0x7fu, irq) ||
                port.flags != 5u ||
                port.read(1) != 1u ||
                port.read(1) != 0x40u ||
                !(irq & 4u)) {
                throw std::runtime_error(
                    "invalid CD opcode did not raise a two-byte INT5");
            }
            acknowledge(5u);
            if (port.write(1, 0x0eu, irq) ||
                port.flags != 5u ||
                port.read(1) != 1u ||
                port.read(1) != 0x20u) {
                throw std::runtime_error(
                    "wrong CD parameter count did not raise INT5");
            }
            acknowledge(5u);
            port.write(2, 0x20u, irq);
            if (port.write(1, 0x0eu, irq) ||
                port.flags != 3u ||
                port.mode != 0x20u) {
                throw std::runtime_error(
                    "valid CD command did not recover after INT5");
            }
            acknowledge(3u);
            unsigned track_start = 0u;
            port.configure_tracks(1u, 1u, &track_start, 1u, 2u);
            port.reading = true;
            port.mode = 0x20u;
            unsigned sequence = 0u;
            const auto sector_reader = [&](
                unsigned,
                unsigned char* destination,
                unsigned size) {
                    for (unsigned byte = 0u; byte < size; ++byte) {
                        destination[byte] = 0u;
                    }
                    destination[12] =
                        static_cast<unsigned char>(sequence);
                    destination[15] = 2u;
                    ++sequence;
                    return true;
                };
            if (port.advance_read(irq, sector_reader) ||
                port.flags != 1u ||
                (port.read(0) & 64u) != 0u) {
                throw std::runtime_error(
                    "CD data was ready before BFRD request");
            }
            acknowledge(1u);
            port.write(3, 0x80u, irq);
            if (port.read_data() != 0u ||
                (port.read(0) & 64u) == 0u) {
                throw std::runtime_error(
                    "BFRD did not expose the staged CD sector");
            }
            port.write(3, 0u, irq);
            port.write(3, 0x80u, irq);
            if (port.read_data() != 0u) {
                throw std::runtime_error(
                    "clearing BFRD did not reset the CD FIFO position");
            }
            port.write(3, 0u, irq);
            for (unsigned byte = 0u; byte < 2340u; ++byte) {
                (void)port.read_data();
            }
            port.write(3, 0u, irq);
            port.write(3, 0x80u, irq);
            unsigned remaining = 2340u;
            while (remaining--) (void)port.read_data();
            if (port.staged_size != 0u ||
                port.data_requested ||
                port.sector_size != 0u) {
                throw std::runtime_error(
                    "full raw CD FIFO did not drain at 2340 bytes");
            }
            anyps1::DmaRuntime dma;
            anyps1::CdStatusPort dma_cd;
            dma_cd.fifo[0] = 0xaau;
            dma_cd.sector_size = 1u;
            dma_cd.cursor = 0u;
            dma_cd.data_requested = true;
            dma.dma_channel_bcr[3] = 1u;
            dma.dma_channel_chcr[3] = 0x11000000u;
            std::array<std::uint32_t, 8u> dma_ram{};
            unsigned dma_irq = 0u;
            if (dma.transfer_cd(
                    3u, dma_ram.data(), nullptr, dma_cd, dma_irq) ||
                dma_ram[0] != 0x000000aau ||
                    dma_cd.sector_size != 0u) {
                throw std::runtime_error(
                    "CD DMA overread did not zero-fill its short sector");
            }

            anyps1::CdStatusPort xa;
            xa.mode = 0x40u;
            xa.configure_tracks(1u, 1u, &track_start, 1u, 1u);
            xa.reading = true;
            const auto xa_reader = [&](
                unsigned,
                unsigned char* destination,
                unsigned size) {
                    for (unsigned byte = 0u; byte < size; ++byte) {
                        destination[byte] = 0u;
                    }
                    destination[15] = 2u;
                    destination[16] = 3u;
                    destination[17] = 5u;
                    destination[18] = 0x44u;
                    return true;
                };
            unsigned xa_irq = 0u;
            xa.write(2, 3u, xa_irq);
            xa.write(2, 5u, xa_irq);
            xa.write(1, 0x0du, xa_irq);
            while (xa.response_pending) (void)xa.read(1);
            xa.write(0, 1, xa_irq);
            xa.write(3, 3u, xa_irq);
            xa.write(0, 0, xa_irq);
            xa.reading = true;
            if (xa.advance_read(xa_irq, xa_reader) ||
                !xa.audio_sector_pending ||
                xa.flags != 0u ||
                xa.sector_size != 0u ||
                (xa.read(0) & 64u) != 0u) {
                throw std::runtime_error(
                    "realtime XA audio was delivered as CPU data");
            }
            xa.release_audio_sector();
            if (xa.write(1, 0x10u, xa_irq) ||
                xa.flags != 3u ||
                xa.read(1) != 2u ||
                xa.read(1) != 0u ||
                xa.read(1) != 0u ||
                xa.read(1) != 0u ||
                xa.read(1) != 2u) {
                throw std::runtime_error(
                    "GetlocL did not use the cached raw sector header");
            }

            anyps1::CdStatusPort seek;
            seek.configure_tracks(1u, 1u, &track_start, 1u, 1u);
            unsigned seek_irq = 0u;
            if (seek.write(1, 0x15u, seek_irq) ||
                seek.reading ||
                seek.flags != 3u ||
                !seek.completing_command) {
                throw std::runtime_error(
                    "SeekL incorrectly started continuous reading");
            }
            while (seek.response_pending) (void)seek.read(1);
            seek.write(0, 1, seek_irq);
            seek.write(3, 3u, seek_irq);
            seek.write(0, 0, seek_irq);
            seek.advance(seek_irq);
            if (seek.flags != 2u ||
                seek.completing_command != 0u) {
                throw std::runtime_error(
                    "SeekL did not deliver its second completion response");
            }

            anyps1::CdStatusPort init;
            unsigned init_irq = 0u;
            if (init.write(1, 0x0au, init_irq) ||
                init.flags != 3u ||
                init.completing_command != 0x0au) {
                throw std::runtime_error(
                    "CD Init did not produce its first response");
            }
            while (init.response_pending) (void)init.read(1);
            init.write(0, 1, init_irq);
            init.write(3, 3, init_irq);
            init.write(0, 0, init_irq);
            init.advance(init_irq, 65536u);
            if (init.flags != 2u || init.completing_command != 0u) {
                throw std::runtime_error(
                    "CD Init second response exceeded one host timing slice");
            }

            init.media_present = true;
            init.remove();
            init.enable = anyps1::CdStatusPort::executable_entry_enable;
            init.location_frames = 150u;
            if (!init.media_present ||
                init.write(1, 0x06u, init_irq) ||
                !init.reading) {
                throw std::runtime_error(
                    "CD Remove unexpectedly ejected the inserted disc");
            }
            init.advance(init_irq, 40000u);
            if (init.flags != 3u) {
                throw std::runtime_error(
                    "CD ReadN acknowledgement was not delayed");
            }
        }
        {
            anyps1::CdStatusPort identity;
            unsigned irq = 0u;
            identity.enable = anyps1::CdStatusPort::executable_entry_enable;
            const char manifest[] =
                "{\"boot_entry\":\"SLUS_005.00\","
                "\"sectorCount\":150,\"tracks\":"
                "[{\"number\":1,\"start_lba\":0}]}";
            identity.configure_tracks_from_manifest(
                manifest, static_cast<unsigned>(sizeof(manifest) - 1u));
            identity.write(2, 0x22u, irq);
            if (identity.write(1, 0x19u, irq) ||
                identity.response_count != 8u ||
                identity.read(1) != 0x02u ||
                identity.disc_region[3] != 'A') {
                throw std::runtime_error(
                    "CD Test region response was not configured from the package");
            }
            while (identity.response_pending) (void)identity.read(1);
            identity.write(0, 1, irq);
            identity.write(3, 3, irq);
            identity.write(0, 0, irq);
            if (identity.write(1, 0x1au, irq) ||
                identity.flags != 3u) {
                throw std::runtime_error(
                    "CD GetID did not produce an acknowledgement");
            }
            (void)identity.read(1);
            identity.write(0, 1, irq);
            identity.write(3, 3, irq);
            identity.write(0, 0, irq);
            identity.advance(irq);
            if (identity.flags != 2u ||
                identity.response_count != 8u ||
                identity.read(1) != 0x02u ||
                identity.read(1) != 0u ||
                identity.read(1) != 0x20u ||
                identity.read(1) != 0u ||
                identity.read(1) != 'S' ||
                identity.read(1) != 'C' ||
                identity.read(1) != 'E' ||
                identity.read(1) != 'A') {
                throw std::runtime_error(
                    "CD GetID response did not contain the disc identity");
            }
        }
        {
            anyps1::CdStatusPort fifo;
            fifo.queue_response(0x55u);
            if (fifo.read(1) != 0x55u) {
                throw std::runtime_error(
                    "CD response FIFO did not expose its first byte");
            }
            for (unsigned padding = 0u;
                 padding < 15u;
                 ++padding) {
                if (fifo.read(1) != 0u) {
                    throw std::runtime_error(
                        "CD response FIFO was not zero-padded to 16 bytes");
                }
            }
            if (fifo.read(1) != 0x55u) {
                throw std::runtime_error(
                    "CD response FIFO did not wrap after 16 reads");
            }
            fifo.enable = 5u;
            fifo.flags = 5u;
            fifo.index = 3u;
            if (fifo.read(3) != 0xe5u) {
                throw std::runtime_error(
                    "CD interrupt flag was routed as bank-3 enable");
            }
            anyps1::CdStatusPort queued;
            unsigned queued_irq = 0u;
            queued.write(1, 1u, queued_irq);
            queued.write(2, 0x80u, queued_irq);
            if (queued.write(1, 0x0eu, queued_irq) ||
                queued.deferred_command != 0x0eu ||
                queued.deferred_parameters != 1u ||
                queued.mode != 0u) {
                throw std::runtime_error(
                    "CD command was not held behind the active interrupt");
            }
            queued.write(0, 1u, queued_irq);
            queued.write(3, 7u, queued_irq);
            if (queued.deferred_command_pending ||
                queued.mode != 0x80u ||
                queued.flags != 3u) {
                throw std::runtime_error(
                    "deferred CD command did not start after acknowledgement");
            }
            anyps1::CdStatusPort cdda;
            const unsigned cdda_tracks[] = {0u, 75u};
            cdda.configure_tracks(
                1u, 2u, cdda_tracks, 2u, 150u);
            cdda.mode = 0x04u;
            cdda.playing = true;
            cdda.play_track = 1u;
            cdda.next_sector_audio = true;
            const auto cdda_sector = [&](
                unsigned,
                unsigned char* destination,
                unsigned size) {
                for (unsigned byte = 0u; byte < size; ++byte) {
                    destination[byte] = 0u;
                }
                destination[0] = 0x9Cu;
                destination[1] = 0xFFu;
                return size == 2352u;
            };
            unsigned cdda_irq = 0u;
            if (cdda.advance_read(cdda_irq, cdda_sector) ||
                !cdda.audio_sector_pending ||
                cdda.flags != 1u ||
                cdda.response_count != 8u ||
                cdda.response_fifo[1] != 0x01u ||
                cdda.response_fifo[6] != 100u ||
                cdda.response_fifo[7] != 0u) {
                throw std::runtime_error(
                    "CD-DA Play report did not synthesize SubQ and peak");
            }
            cdda.release_audio_sector();
            cdda.write(0, 1u, cdda_irq);
            cdda.write(3, 7u, cdda_irq);
            cdda.write(0, 0u, cdda_irq);
            cdda.next_lba = 75u;
            cdda.mode = 0x02u;
            if (cdda.advance_read(cdda_irq, cdda_sector) ||
                cdda.playing ||
                cdda.flags != 4u ||
                cdda.next_lba != 74u) {
                throw std::runtime_error(
                    "CD-DA autopause did not stop at the prior track boundary");
            }
        }
        {
            std::array<std::uint8_t, 2352u> mode1{};
            mode1[12] = 0x11u;
            mode1[13] = 0x22u;
            mode1[14] = 0x33u;
            mode1[15] = 1u;
            mode1[16] = 0x44u;
            mode1[2347] = 0x55u;
            std::array<std::uint8_t, 2340u> raw_view{};
            anyps1::copy_disc_sector_view(
                mode1.data(), raw_view.data(), raw_view.size());
            if (raw_view[0] != 0x11u ||
                raw_view[3] != 1u ||
                raw_view[4] != 0u ||
                raw_view[7] != 0u ||
                raw_view[8] != 0x44u ||
                raw_view[2339] != 0x55u) {
                throw std::runtime_error(
                    "Mode 1 924h view did not synthesize a zeroed XA subheader");
            }
        }

        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Storage integration test failed: " << error.what() << "\n";
        return 1;
    }
}
