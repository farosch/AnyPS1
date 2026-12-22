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
        anyps1::BiosEventRuntime event_runtime;
        const std::uint32_t controller_event =
            event_runtime.open_event(
                0xF0000009u, 0x20u, 0x2000u, 0u);
        if (controller_event == 0u ||
            event_runtime.test_event(controller_event) != 0u ||
            event_runtime.enable_event(controller_event) != 1u ||
            event_runtime.deliver_event(0xF0000009u, 0x20u) != 1u ||
            event_runtime.test_event(controller_event) != 1u ||
            event_runtime.test_event(controller_event) != 0u ||
            event_runtime.disable_event(controller_event) != 1u ||
            event_runtime.close_event(controller_event) != 1u) {
            throw std::runtime_error(
                "BIOS event lifecycle did not match handle semantics");
        }
        const std::uint32_t callback_event =
            event_runtime.open_event(
                0xF4000001u, 0x0004u, 0x1000u, 0x80012340u);
        if (callback_event == 0u ||
            event_runtime.enable_event(callback_event) != 1u ||
            event_runtime.take_event_callback(
                0xF4000001u, 0x0004u) != 0u ||
            event_runtime.deliver_event(
                0xF4000001u, 0x0004u) != 1u ||
            event_runtime.test_event(callback_event) != 1u ||
            event_runtime.take_event_callback(
                0xF4000001u, 0x0004u) != 0x80012340u ||
            event_runtime.take_pending_event_callback(
                ) != 0u) {
            throw std::runtime_error(
                "BIOS callback event was not delivered exactly once");
        }
        const std::uint32_t vblank_callback =
            event_runtime.open_event(
                0xF2000003u, 0x0002u, 0x1000u, 0x80047718u);
        if (vblank_callback == 0u ||
            event_runtime.enable_event(vblank_callback) != 1u ||
            event_runtime.deliver_event(
                0xF2000003u, 0x0002u) != 1u ||
            event_runtime.take_pending_event_callback() !=
                0x80047718u) {
            throw std::runtime_error(
                "VBlank callback event encoding was not dispatched");
        }
        const std::uint32_t cd_complete_event =
            event_runtime.open_event(
                0xF0000011u, 0x8000u, 0x2000u, 0u);
        if (cd_complete_event == 0u ||
            event_runtime.enable_event(cd_complete_event) != 1u ||
            event_runtime.deliver_cd_interrupt(2u) != 1u ||
            event_runtime.test_event(cd_complete_event) != 1u ||
            event_runtime.deliver_cd_interrupt(3u) != 0u ||
            event_runtime.test_event(cd_complete_event) != 0u) {
            throw std::runtime_error(
                "CD interrupt was not delivered through its event spec");
        }
        {
            constexpr std::uint32_t enabled_status = 0x40000401u;
            constexpr std::uint32_t exception_status =
                0x40000404u;
            if (anyps1::enter_ps1_exception_status(enabled_status) !=
                    exception_status ||
                anyps1::restore_ps1_exception_status(exception_status) !=
                    enabled_status) {
                throw std::runtime_error(
                    "PS1 exception status stack was not preserved by RFE");
            }
            std::uint32_t cop0[32]{};
            std::uint32_t ram[524288]{};
            cop0[12] = enabled_status;
            ram[0x80u >> 2u] =
                0x08004000u; // J 0x80010000
            if (anyps1::enter_ps1_cpu_exception(
                    cop0, ram, 0x80012004u, 12u, true) !=
                    0x80010000u ||
                cop0[14] != 0x80012000u ||
                cop0[13] != (0x80000000u | (12u << 2u)) ||
                cop0[12] != exception_status) {
                throw std::runtime_error(
                    "PS1 arithmetic exception did not preserve "
                    "EPC/Cause/Status and dispatch its vector");
            }
            ram[0x80u >> 2u] = 0u;
            cop0[14] = 0u;
            cop0[13] = 0u;
            if (anyps1::enter_ps1_cpu_exception(
                    cop0, ram, 0x80012004u, 12u, false) !=
                    anyps1::ps1_exception_resume_after_instruction ||
                cop0[14] != 0x80012004u) {
                throw std::runtime_error(
                    "PS1 arithmetic exception did not provide "
                    "a resume-after-instruction fallback");
            }
            anyps1::CdStatusPort cd;
            cd.reading = true;
            cd.mode = 0xA0u;
            constexpr unsigned timing_track_start = 0u;
            cd.configure_tracks(
                1u, 1u, &timing_track_start, 1u, 4u);
            unsigned irq = 0u;
            unsigned reads = 0u;
            const auto read_sector =
                [&](unsigned, unsigned char*, unsigned) {
                    ++reads;
                    return true;
                };
            if (cd.advance_read_timed(1024u, irq, read_sector) != 0 ||
                reads != 1u ||
                cd.read_delay_cycles !=
                    anyps1::CdStatusPort::double_speed_sector_tick_cycles ||
                cd.staged_size != 2340u) {
                throw std::runtime_error(
                    "first double-speed CD sector was not scheduled");
            }
            cd.staged_size = 0u;
            cd.flags = 0u;
            cd.response_pending = false;
            cd.sector_size = 1u;
            cd.cursor = 0u;
            cd.data_requested = true;
            (void)cd.read_data();
            if (cd.read_delay_cycles !=
                anyps1::CdStatusPort::double_speed_sector_tick_cycles) {
                throw std::runtime_error(
                    "drained CD FIFO did not schedule the sector interval");
            }
            if (cd.advance_read_timed(
                    anyps1::CdStatusPort::double_speed_sector_tick_cycles - 1u,
                    irq,
                    read_sector) != 0 ||
                reads != 1u ||
                cd.advance_read_timed(1u, irq, read_sector) != 0 ||
                reads != 2u) {
                throw std::runtime_error(
                    "CD sector delivery ignored the media-rate interval");
            }
            cd.mode = 0xA0u;
            cd.sector_size = 2340u;
            cd.cursor = 0u;
            cd.data_requested = true;
            cd.read_delay_cycles = 0u;
            for (unsigned byte = 0u; byte < 2339u; ++byte) {
                (void)cd.read_data();
            }
            if (cd.sector_size != 2340u || !cd.data_requested) {
                throw std::runtime_error(
                    "raw CD payload completed before the full 2340-byte boundary");
            }
            (void)cd.read_data();
            if (cd.sector_size != 0u || cd.cursor != 0u ||
                cd.data_requested ||
                cd.read_delay_cycles !=
                    anyps1::CdStatusPort::double_speed_sector_tick_cycles) {
                throw std::runtime_error(
                    "raw CD payload did not complete at the 2340-byte boundary");
            }
        }
        std::uint32_t normalized_guest_buffer = 0u;
        if (!anyps1::GuestFileRuntime::is_standard_output(1u) ||
            !anyps1::GuestFileRuntime::is_standard_output(2u) ||
            anyps1::GuestFileRuntime::is_standard_output(3u) ||
            !anyps1::GuestFileRuntime::normalize_buffer(
                0x80000004u,
                8u,
                0x00200000u,
                normalized_guest_buffer) ||
            normalized_guest_buffer != 4u ||
            !anyps1::GuestMemoryRuntime::normalize_span(
                0x807FFFF0u,
                8u,
                0x00200000u,
                normalized_guest_buffer) ||
            normalized_guest_buffer != 0x001FFFF0u ||
            anyps1::GuestFileRuntime::normalize_buffer(
                0x801FFFFCu,
                8u,
                0x00200000u,
                normalized_guest_buffer)) {
            throw std::runtime_error(
                "guest standard file handle semantics failed");
        }
        {
            anyps1::NativeHostLoopRuntime file_runtime;
            std::array<std::uint32_t, 1> file_buffer = {0x0076756Fu};
            if (file_runtime.write_guest_file(
                    1, file_buffer.data(), 0x80000000u, 4u) != 4 ||
                file_runtime.write_guest_file(
                    2, file_buffer.data(), 0x80000000u, 4u) != 4 ||
                file_runtime.write_guest_file(
                    3, file_buffer.data(), 0x80000000u, 4u) != -2 ||
                file_runtime.write_guest_file(
                    1, file_buffer.data(), 0x801FFFFFu, 2u) != -1) {
                throw std::runtime_error(
                    "host guest file writes did not follow handle semantics");
            }
        }
        {
            std::ofstream marker("host-stage.txt", std::ios::trunc);
            marker << "main-entered\n";
        }
        const std::uint32_t open_vector = 0xA0000032u;
        const anyps1::Ps1FileCallPlan open_call =
            anyps1::map_ps1_file_call(open_vector);
        if (open_call.kind != anyps1::Ps1FileCallKind::Open ||
            open_call.linux_syscall != 2 ||
            open_call.windows_function == nullptr ||
            std::string(open_call.windows_function) != "CreateFileA") {
            throw std::runtime_error("A0 open file call mapping failed");
        }
        const anyps1::Ps1FileCallPlan close_call =
            anyps1::map_ps1_file_call(0xA0000036u);
        if (close_call.kind != anyps1::Ps1FileCallKind::Close ||
            close_call.linux_syscall != 3 ||
            std::string(close_call.windows_function) != "CloseHandle") {
            throw std::runtime_error("A0 close file call mapping failed");
        }
        if (anyps1::map_ps1_file_call(0x800A5834u).kind !=
            anyps1::Ps1FileCallKind::Unsupported) {
            throw std::runtime_error(
                "ordinary guest targets were misclassified as A0 file calls");
        }
        if (anyps1::map_ps1_file_call(0x80000034u).kind !=
            anyps1::Ps1FileCallKind::Read) {
            throw std::runtime_error(
                "KSEG0 A0 file target mapping failed");
        }
        const anyps1::Ps1BiosCallPlan init_heap_call =
            anyps1::map_ps1_bios_call(0xA0u, 0x39u);
        if (init_heap_call.kind != anyps1::Ps1BiosCallKind::InitHeap) {
            throw std::runtime_error("A0 InitHeap BIOS call mapping failed");
        }
        std::array<std::uint32_t, 8u> heap_ram{};
        if (!anyps1::initialize_ps1_bios_heap(
                heap_ram.data(),
                static_cast<std::uint32_t>(heap_ram.size()),
                0x80000004u,
                16u) ||
            heap_ram[1] != 0u || heap_ram[2] != 16u ||
            heap_ram[3] != 0u || heap_ram[4] != 0u) {
            throw std::runtime_error("A0 InitHeap RAM state failed");
        }
        const anyps1::Ps1BiosCallPlan set_mem_size =
            anyps1::map_ps1_bios_call(0xA0u, 0x9Fu);
        if (set_mem_size.kind != anyps1::Ps1BiosCallKind::A0SetMemSize) {
            throw std::runtime_error("A0 SetMemSize BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan stop_card_call =
            anyps1::map_ps1_bios_call(0xB0u, 0x4Cu);
        if (stop_card_call.kind != anyps1::Ps1BiosCallKind::B0StopCard) {
            throw std::runtime_error("B0 StopCARD BIOS call mapping failed");
        }
        for (const std::uint32_t card_call : {0x4Au, 0x4Bu, 0x4Cu}) {
            const anyps1::Ps1BiosCallPlan call =
                anyps1::map_ps1_bios_call(0xB0u, card_call);
            if (call.kind == anyps1::Ps1BiosCallKind::Unsupported) {
                throw std::runtime_error("B0 card BIOS call mapping failed");
            }
        }
        const anyps1::Ps1BiosCallPlan b0_event =
            anyps1::map_ps1_bios_call(0xB0u, 0x07u);
        if (b0_event.kind != anyps1::Ps1BiosCallKind::B0DeliverEvent) {
            throw std::runtime_error("B0 event BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_c0_table =
            anyps1::map_ps1_bios_call(0xB0u, 0x56u);
        if (b0_c0_table.kind != anyps1::Ps1BiosCallKind::B0GetC0Table) {
            throw std::runtime_error("B0 GetC0Table BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_b0_table =
            anyps1::map_ps1_bios_call(0xB0u, 0x57u);
        if (b0_b0_table.kind != anyps1::Ps1BiosCallKind::B0GetB0Table) {
            throw std::runtime_error("B0 GetB0Table BIOS call mapping failed");
        }
        std::vector<std::uint32_t> bios_table_ram(0x200000u / 4u);
        anyps1::BiosTableRuntime bios_tables;
        const std::uint32_t c0_table =
            bios_tables.initialize(0xC0u, bios_table_ram.data(),
                                    bios_table_ram.size());
        const std::uint32_t b0_table =
            bios_tables.initialize(0xB0u, bios_table_ram.data(),
                                    bios_table_ram.size());
        if (c0_table != anyps1::BiosTableRuntime::c0_table_address ||
            b0_table != anyps1::BiosTableRuntime::b0_table_address ||
            bios_table_ram[
                (c0_table & 0x1FFFFFFFu) >> 2u] != 0xC0001000u ||
            bios_table_ram[
                ((c0_table & 0x1FFFFFFFu) >> 2u) + 6u] !=
                0xC0001018u ||
            bios_table_ram[
                (b0_table & 0x1FFFFFFFu) >> 2u] != 0xB0001000u) {
            throw std::runtime_error("BIOS vector tables were not materialized");
        }
        std::uint32_t bios_stub_offset = 0u;
        if (!anyps1::BiosTableRuntime::stub_offset(
                0xB0001B34u,
                4u,
                bios_stub_offset) ||
            bios_stub_offset != 0x1B34u) {
            throw std::runtime_error(
                "B0 synthetic function storage was not addressable");
        }
        const anyps1::Ps1BiosCallPlan b0_bu_init =
            anyps1::map_ps1_bios_call(0xB0u, 0x70u);
        if (b0_bu_init.kind != anyps1::Ps1BiosCallKind::B0BuInit) {
            throw std::runtime_error("B0 _bu_init BIOS call mapping failed");
        }
        if (anyps1::map_ps1_bios_call(0xA0u, 0x2Bu).kind !=
            anyps1::Ps1BiosCallKind::A0Memset ||
        anyps1::map_ps1_bios_call(0xA0u, 0x2Fu).kind !=
            anyps1::Ps1BiosCallKind::A0Rand ||
        anyps1::map_ps1_bios_call(0xA0u, 0x30u).kind !=
            anyps1::Ps1BiosCallKind::A0Srand ||
        anyps1::map_ps1_bios_call(0xA0u, 0x1Bu).kind !=
            anyps1::Ps1BiosCallKind::A0Strlen ||
        anyps1::map_ps1_bios_call(0xA0u, 0x43u).kind !=
            anyps1::Ps1BiosCallKind::A0Exec) {
        throw std::runtime_error("A0 runtime service mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_write_card =
            anyps1::map_ps1_bios_call(0xB0u, 0x36u);
        if (b0_write_card.kind != anyps1::Ps1BiosCallKind::B0FileClose) {
            throw std::runtime_error("B0 close BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_read_card =
            anyps1::map_ps1_bios_call(0xB0u, 0x37u);
        if (b0_read_card.kind != anyps1::Ps1BiosCallKind::B0FileIoctl) {
            throw std::runtime_error("B0 ioctl BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_card_info =
            anyps1::map_ps1_bios_call(0xB0u, 0x38u);
        if (b0_card_info.kind != anyps1::Ps1BiosCallKind::B0Exit) {
            throw std::runtime_error("B0 exit BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_start_card2 =
            anyps1::map_ps1_bios_call(0xB0u, 0x4Bu);
        if (b0_start_card2.kind != anyps1::Ps1BiosCallKind::B0StartCard) {
            throw std::runtime_error("B0 StartCARD BIOS call mapping failed");
        }
        if (anyps1::map_ps1_bios_call(0xA0u, 0xABu).kind !=
            anyps1::Ps1BiosCallKind::A0CardInfo ||
        anyps1::map_ps1_bios_call(0xA0u, 0xACu).kind !=
            anyps1::Ps1BiosCallKind::A0CardLoad ||
        !anyps1::is_supported_ps1_bios_call(0xA0u, 0xABu) ||
        !anyps1::is_supported_ps1_bios_call(0xA0u, 0xACu)) {
        throw std::runtime_error(
            "A0 memory-card info/load BIOS calls were unsupported");
        }
        const anyps1::Ps1BiosCallPlan b0_get_timer =
            anyps1::map_ps1_bios_call(0xB0u, 0x03u);
        if (b0_get_timer.kind != anyps1::Ps1BiosCallKind::B0GetTimer) {
            throw std::runtime_error("B0 GetTimer BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_erase =
            anyps1::map_ps1_bios_call(0xB0u, 0x45u);
        if (b0_erase.kind != anyps1::Ps1BiosCallKind::B0EraseCard) {
            throw std::runtime_error("B0 erase-card BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_puts =
            anyps1::map_ps1_bios_call(0xB0u, 0x3Fu);
        if (b0_puts.kind != anyps1::Ps1BiosCallKind::B0Puts) {
            throw std::runtime_error("B0 puts BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_rename =
            anyps1::map_ps1_bios_call(0xB0u, 0x44u);
        if (b0_rename.kind != anyps1::Ps1BiosCallKind::B0Rename) {
            throw std::runtime_error("B0 rename BIOS call mapping failed");
        }
        const std::pair<std::uint32_t, anyps1::Ps1BiosCallKind>
            additional_b0_calls[] = {
                {0x46u, anyps1::Ps1BiosCallKind::B0Undelete},
                {0x47u, anyps1::Ps1BiosCallKind::B0AddDevice},
                {0x48u, anyps1::Ps1BiosCallKind::B0RemoveDevice},
                {0x49u, anyps1::Ps1BiosCallKind::B0PrintInstalledDevices},
                {0x4Du, anyps1::Ps1BiosCallKind::B0CardInfoSubfunc},
                {0x4Eu, anyps1::Ps1BiosCallKind::B0WriteCardSector},
                {0x4Fu, anyps1::Ps1BiosCallKind::B0ReadCardSector},
                {0x52u, anyps1::Ps1BiosCallKind::B0SystemError52},
                {0x58u, anyps1::Ps1BiosCallKind::B0CardChan},
                {0x59u, anyps1::Ps1BiosCallKind::B0TestDevice},
                {0x5Au, anyps1::Ps1BiosCallKind::B0SystemError5A},
                {0x5Cu, anyps1::Ps1BiosCallKind::B0CardStatus},
                {0x5Du, anyps1::Ps1BiosCallKind::B0CardWait},
            };
        for (const auto& expected : additional_b0_calls) {
            const anyps1::Ps1BiosCallPlan call =
                anyps1::map_ps1_bios_call(0xB0u, expected.first);
            if (call.kind != expected.second) {
                throw std::runtime_error(
                    "additional B0 BIOS call mapping failed");
            }
        }
        const anyps1::Ps1BiosCallPlan b0_unknown_9f =
            anyps1::map_ps1_bios_call(0xB0u, 0x9Fu);
        if (b0_unknown_9f.kind != anyps1::Ps1BiosCallKind::Unsupported) {
            throw std::runtime_error("B0 0x9F must remain unsupported");
        }
        const anyps1::Ps1BiosCallPlan b0_unknown_a1 =
            anyps1::map_ps1_bios_call(0xB0u, 0xA1u);
        if (b0_unknown_a1.kind != anyps1::Ps1BiosCallKind::Unsupported) {
            throw std::runtime_error("B0 0xA1 must remain unsupported");
        }
        const anyps1::Ps1BiosCallPlan b0_unknown_2a =
            anyps1::map_ps1_bios_call(0xB0u, 0x2Au);
        if (b0_unknown_2a.kind != anyps1::Ps1BiosCallKind::B0SystemError) {
            throw std::runtime_error("B0 0x2A BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_unknown_20 =
            anyps1::map_ps1_bios_call(0xB0u, 0x20u);
        if (b0_unknown_20.kind !=
            anyps1::Ps1BiosCallKind::B0UnDeliverEvent) {
            throw std::runtime_error("B0 0x20 BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_init_card2 =
            anyps1::map_ps1_bios_call(0xB0u, 0x4Au);
        if (b0_init_card2.kind !=
                anyps1::Ps1BiosCallKind::B0InitCard ||
            anyps1::build_ps1_bios_execution_plan(
                0xB0u, 0x4Au).effect !=
                anyps1::Ps1BiosEffect::InitializeCard) {
            throw std::runtime_error("B0 InitCARD2 BIOS call mapping failed");
        }
        if (anyps1::map_ps1_bios_call(0xB0u, 0x4Bu).kind !=
                anyps1::Ps1BiosCallKind::B0StartCard ||
            anyps1::map_ps1_bios_call(0xB0u, 0x4Cu).kind !=
                anyps1::Ps1BiosCallKind::B0StopCard ||
            anyps1::build_ps1_bios_execution_plan(
                0xB0u, 0x4Du).effect !=
                anyps1::Ps1BiosEffect::CardInfo ||
            anyps1::build_ps1_bios_execution_plan(
                0xB0u, 0x4Eu).effect !=
                anyps1::Ps1BiosEffect::WriteCard ||
            anyps1::build_ps1_bios_execution_plan(
                0xB0u, 0x4Fu).effect !=
                anyps1::Ps1BiosEffect::ReadCard ||
            anyps1::build_ps1_bios_execution_plan(
                0xB0u, 0x50u).effect !=
                anyps1::Ps1BiosEffect::AllowNewCard ||
            anyps1::build_ps1_bios_execution_plan(
                0xB0u, 0x5Cu).effect !=
                anyps1::Ps1BiosEffect::CardStatus) {
            throw std::runtime_error("B0 CARD start/stop mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_init_96 =
            anyps1::map_ps1_bios_call(0xA0u, 0x71u);
        if (a0_init_96.kind != anyps1::Ps1BiosCallKind::A0Init96 ||
            anyps1::build_ps1_bios_execution_plan(
                0xA0u, 0x71u).effect !=
                anyps1::Ps1BiosEffect::InitializeDevice96) {
            throw std::runtime_error("A0 _96_init BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_bzero =
            anyps1::map_ps1_bios_call(0xA0u, 0x28u);
        if (a0_bzero.kind != anyps1::Ps1BiosCallKind::A0Bzero ||
            anyps1::build_ps1_bios_execution_plan(
                0xA0u, 0x28u).effect !=
                anyps1::Ps1BiosEffect::ZeroMemory) {
            throw std::runtime_error("A0 bzero BIOS call mapping failed");
        }
        if (anyps1::map_ps1_bios_call(0xA0u, 0x70u).kind !=
                anyps1::Ps1BiosCallKind::A0InitBu ||
            anyps1::build_ps1_bios_execution_plan(
                0xA0u, 0x70u).effect !=
                anyps1::Ps1BiosEffect::InitializeBu) {
            throw std::runtime_error("A0 _bu_init BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_setjmp =
            anyps1::map_ps1_bios_call(0xA0u, 0x13u);
        if (a0_setjmp.kind !=
            anyps1::Ps1BiosCallKind::A0Setjmp) {
            throw std::runtime_error("A0 0x13 BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_cd_remove =
            anyps1::map_ps1_bios_call(0xA0u, 0x72u);
        if (a0_cd_remove.kind != anyps1::Ps1BiosCallKind::A0CdRemove ||
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x72u).effect !=
                anyps1::Ps1BiosEffect::RemoveCd) {
            throw std::runtime_error("A0 CdRemove BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_flush_cache =
            anyps1::map_ps1_bios_call(0xA0u, 0x44u);
        if (a0_flush_cache.kind !=
                anyps1::Ps1BiosCallKind::A0FlushCache ||
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x44u).effect !=
                anyps1::Ps1BiosEffect::FlushCache) {
            throw std::runtime_error("A0 FlushCache BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_gpu_cw =
            anyps1::map_ps1_bios_call(0xA0u, 0x49u);
        if (a0_gpu_cw.kind != anyps1::Ps1BiosCallKind::A0GpuCw ||
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x49u).effect !=
                anyps1::Ps1BiosEffect::WriteGpu) {
            throw std::runtime_error("A0 GPU_cw BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_memcpy =
            anyps1::map_ps1_bios_call(0xA0u, 0x2Au);
        if (a0_memcpy.kind != anyps1::Ps1BiosCallKind::A0Memcpy ||
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x2Au).effect !=
                anyps1::Ps1BiosEffect::CopyMemory ||
            std::string(anyps1::describe_ps1_bios_call(
                            0xA0u, 0x2Au).semantics) !=
                "copy-guest-memory") {
            throw std::runtime_error("A0 memcpy BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_strcpy =
            anyps1::map_ps1_bios_call(0xA0u, 0x19u);
        if (a0_strcpy.kind != anyps1::Ps1BiosCallKind::A0Strcpy ||
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x19u).effect !=
                anyps1::Ps1BiosEffect::CopyString ||
            std::string(anyps1::describe_ps1_bios_call(
                            0xA0u, 0x19u).semantics) !=
                "copy-guest-string") {
            throw std::runtime_error("A0 strcpy BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_strncmp =
            anyps1::map_ps1_bios_call(0xA0u, 0x18u);
        if (a0_strncmp.kind != anyps1::Ps1BiosCallKind::A0Strncmp ||
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x18u).effect !=
                anyps1::Ps1BiosEffect::CompareString ||
            std::string(anyps1::describe_ps1_bios_call(
                            0xA0u, 0x18u).semantics) !=
                "compare-guest-strings-bounded" ||
            !anyps1::is_supported_ps1_bios_call(0xA0u, 0x18u)) {
            throw std::runtime_error("A0 strncmp BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_strcmp =
            anyps1::map_ps1_bios_call(0xA0u, 0x17u);
        if (a0_strcmp.kind != anyps1::Ps1BiosCallKind::A0Strcmp ||
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x17u).effect !=
                anyps1::Ps1BiosEffect::CompareString ||
            std::string(anyps1::describe_ps1_bios_call(
                            0xA0u, 0x17u).semantics) !=
                "compare-guest-strings" ||
            !anyps1::is_supported_ps1_bios_call(0xA0u, 0x17u)) {
            throw std::runtime_error("A0 strcmp BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_unknown_3f =
            anyps1::map_ps1_bios_call(0xA0u, 0x3Fu);
        if (a0_unknown_3f.kind !=
            anyps1::Ps1BiosCallKind::A0Printf) {
            throw std::runtime_error("A0 printf BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan a0_unknown_generic =
            anyps1::map_ps1_bios_call(0xA0u, 0x4Fu);
        if (a0_unknown_generic.kind !=
            anyps1::Ps1BiosCallKind::A0Unknown) {
            throw std::runtime_error("generic A0 unknown call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_unknown_5b =
            anyps1::map_ps1_bios_call(0xB0u, 0x5Bu);
        if (b0_unknown_5b.kind != anyps1::Ps1BiosCallKind::B0ChangeClearPad) {
            throw std::runtime_error("B0 0x5B BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_hook =
            anyps1::map_ps1_bios_call(0xB0u, 0x19u);
        if (b0_hook.kind != anyps1::Ps1BiosCallKind::B0HookEntryInt) {
            throw std::runtime_error("B0 HookEntryInt BIOS call mapping failed");
        }
        for (const std::uint32_t function : {0x13u, 0x15u}) {
            const anyps1::Ps1BiosCallPlan call =
                anyps1::map_ps1_bios_call(0xB0u, function);
            if (call.kind == anyps1::Ps1BiosCallKind::Unsupported) {
                throw std::runtime_error(
                    "B0 pad BIOS call mapping failed");
            }
        }
        for (const std::uint32_t function : {0x17u, 0x18u}) {
            const anyps1::Ps1BiosCallPlan exception_call =
                anyps1::map_ps1_bios_call(0xB0u, function);
            if (exception_call.kind == anyps1::Ps1BiosCallKind::Unsupported) {
                throw std::runtime_error("B0 exception BIOS call mapping failed");
            }
        }
        const anyps1::Ps1BiosCallPlan c0_timer =
            anyps1::map_ps1_bios_call(0xC0u, 0x00u);
        if (c0_timer.kind != anyps1::Ps1BiosCallKind::C0InitRCnt) {
            throw std::runtime_error("C0 InitRCnt BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan c0_init_memory =
            anyps1::map_ps1_bios_call(0xC0u, 0x08u);
        const anyps1::Ps1BiosExecutionPlan c0_init_memory_plan =
            anyps1::build_ps1_bios_execution_plan(0xC0u, 0x08u);
        const anyps1::Ps1BiosSemanticPlan c0_init_memory_semantics =
            anyps1::describe_ps1_bios_call(0xC0u, 0x08u);
        if (c0_init_memory.kind !=
                anyps1::Ps1BiosCallKind::C0SysInitMemory ||
            c0_init_memory_plan.effect !=
                anyps1::Ps1BiosEffect::InitializeMemory ||
            c0_init_memory_semantics.state !=
                anyps1::Ps1BiosSemanticState::Implemented) {
            throw std::runtime_error(
                "C0 SysInitMemory BIOS plan was not implemented");
        }
        bios_table_ram.assign(bios_table_ram.size(), 0xFFFFFFFFu);
        if (!bios_tables.initialize_system(
                bios_table_ram.data(), bios_table_ram.size()) ||
            bios_table_ram[
                (anyps1::BiosTableRuntime::a0_table_address &
                 0x1FFFFFFFu) >> 2u] != 0xA0001000u ||
            bios_table_ram[
                ((anyps1::BiosTableRuntime::b0_table_address &
                  0x1FFFFFFFu) >> 2u)] != 0xB0001000u ||
            bios_table_ram[
                ((anyps1::BiosTableRuntime::c0_table_address &
                  0x1FFFFFFFu) >> 2u)] != 0xC0001000u) {
            throw std::runtime_error(
                "C0 SysInitMemory did not initialize all BIOS tables");
        }
        const anyps1::Ps1BiosCallPlan c0_change_clear =
            anyps1::map_ps1_bios_call(0xC0u, 0x0Au);
        if (c0_change_clear.kind != anyps1::Ps1BiosCallKind::C0ChangeClearRCnt) {
            throw std::runtime_error("C0 ChangeClearRCnt BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan c0_card_auto =
            anyps1::map_ps1_bios_call(0xC0u, 0x13u);
        if (c0_card_auto.kind !=
            anyps1::Ps1BiosCallKind::C0FlushStdInOutPut) {
            throw std::runtime_error(
                "C0 FlushStdInOutPut BIOS call mapping failed");
        }
        const anyps1::Ps1BiosCallPlan b0_unknown5b =
            anyps1::map_ps1_bios_call(0xB0u, 0x5Bu);
        if (b0_unknown5b.kind != anyps1::Ps1BiosCallKind::B0ChangeClearPad ||
            !anyps1::is_supported_ps1_bios_call(0xB0u, 0x5Bu)) {
            throw std::runtime_error("B0 0x5B live BIOS call mapping failed");
        }
        for (const auto& supported_call : {
            std::pair<std::uint32_t, std::uint32_t>{0xA0u, 0x13u},
            std::pair<std::uint32_t, std::uint32_t>{0xA0u, 0x00u},
            std::pair<std::uint32_t, std::uint32_t>{0xB0u, 0x19u},
            std::pair<std::uint32_t, std::uint32_t>{0xB0u, 0x4Bu},
            std::pair<std::uint32_t, std::uint32_t>{0xC0u, 0x0Au},
        }) {
            if (!anyps1::is_supported_ps1_bios_call(
                    supported_call.first, supported_call.second)) {
                throw std::runtime_error("supported BIOS call parity mapping failed");
            }
        }
        if (anyps1::is_supported_ps1_bios_call(0xA0u, 0x4Fu) ||
            anyps1::is_supported_ps1_bios_call(0xB0u, 0xFEu) ||
            anyps1::is_supported_ps1_bios_call(0xC0u, 0xFEu)) {
            throw std::runtime_error("unsupported BIOS call was accepted");
        }
        const anyps1::Ps1BiosSemanticPlan setjmp =
            anyps1::describe_ps1_bios_call(0xA0u, 0x13u);
        if (setjmp.state != anyps1::Ps1BiosSemanticState::Implemented ||
            std::string(setjmp.semantics) != "save-register-context") {
            throw std::runtime_error("A0 setjmp semantic description failed");
        }
        const anyps1::Ps1BiosSemanticPlan timer =
            anyps1::describe_ps1_bios_call(0xB0u, 0x03u);
        if (timer.state != anyps1::Ps1BiosSemanticState::Implemented ||
            std::string(timer.semantics) != "timer-register-state") {
            throw std::runtime_error("B0 timer semantic description failed");
        }
        const anyps1::Ps1BiosExecutionPlan heap =
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x39u);
        const anyps1::Ps1BiosExecutionPlan event =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0x07u);
        const anyps1::Ps1BiosExecutionPlan pad =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0x12u);
        const anyps1::Ps1BiosExecutionPlan pad_direct =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0x15u);
        const anyps1::Ps1BiosExecutionPlan card_plan =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0x4Au);
        const anyps1::Ps1BiosExecutionPlan timer_enable =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0x04u);
        const anyps1::Ps1BiosExecutionPlan cache =
            anyps1::build_ps1_bios_execution_plan(0xA0u, 0x44u);
        const anyps1::Ps1BiosExecutionPlan exception =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0x17u);
        if (heap.effect != anyps1::Ps1BiosEffect::InitializeHeap ||
            event.effect != anyps1::Ps1BiosEffect::SetV0 ||
            event.result_value != 1u ||
            pad.effect != anyps1::Ps1BiosEffect::InitializePad ||
            pad_direct.effect != anyps1::Ps1BiosEffect::InitializePad ||
            card_plan.effect != anyps1::Ps1BiosEffect::InitializeCard ||
            timer_enable.effect != anyps1::Ps1BiosEffect::EnableTimer ||
            cache.effect != anyps1::Ps1BiosEffect::FlushCache ||
            exception.effect != anyps1::Ps1BiosEffect::RestoreException) {
            throw std::runtime_error(
                "cross-platform BIOS execution-plan parity failed");
        }
        const std::pair<
            anyps1::Ps1BiosDispatch,
            anyps1::Ps1BiosDispatch> file_dispatches[] = {
            {anyps1::build_ps1_bios_execution_plan(0xA0u, 0x00u).dispatch,
             anyps1::build_ps1_bios_execution_plan(0xB0u, 0x32u).dispatch},
            {anyps1::build_ps1_bios_execution_plan(0xA0u, 0x01u).dispatch,
             anyps1::build_ps1_bios_execution_plan(0xB0u, 0x33u).dispatch},
            {anyps1::build_ps1_bios_execution_plan(0xA0u, 0x02u).dispatch,
             anyps1::build_ps1_bios_execution_plan(0xB0u, 0x34u).dispatch},
            {anyps1::build_ps1_bios_execution_plan(0xA0u, 0x03u).dispatch,
             anyps1::build_ps1_bios_execution_plan(0xB0u, 0x35u).dispatch},
            {anyps1::build_ps1_bios_execution_plan(0xA0u, 0x04u).dispatch,
             anyps1::build_ps1_bios_execution_plan(0xB0u, 0x36u).dispatch},
        };
        for (const auto& dispatches : file_dispatches) {
            if (dispatches.first != dispatches.second ||
                dispatches.first == anyps1::Ps1BiosDispatch::Custom) {
                throw std::runtime_error(
                    "A0/B0 file BIOS service plans differ");
            }
        }
        const anyps1::Ps1BiosTargetPlan b0_stub =
            anyps1::identify_ps1_bios_target(0xB00010C8u);
        const anyps1::Ps1BiosTargetPlan a0_dynamic =
            anyps1::identify_ps1_bios_target(0xA0u, 0x02u);
        if (!b0_stub.recognized || b0_stub.vector != 0xB0u ||
            b0_stub.function != 0x32u ||
            !a0_dynamic.recognized || a0_dynamic.vector != 0xA0u ||
            a0_dynamic.function != 0x02u) {
            throw std::runtime_error(
                "BIOS target identification did not share vector plans");
        }
        if (anyps1::build_ps1_bios_execution_plan(
                0xB0u, 0x15u).dispatch !=
                anyps1::Ps1BiosDispatch::Noop ||
            anyps1::build_ps1_bios_execution_plan(
                0xC0u, 0x0Au).dispatch !=
                anyps1::Ps1BiosDispatch::Noop) {
            throw std::runtime_error(
                "supported BIOS stub/no-op dispatch plan failed");
        }
        const anyps1::Ps1BiosExecutionPlan unsupported =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0xFEu);
        const anyps1::Ps1BiosExecutionPlan alloc =
            anyps1::build_ps1_bios_execution_plan(0xB0u, 0x00u);
        if (unsupported.effect != anyps1::Ps1BiosEffect::None ||
            alloc.kind != anyps1::Ps1BiosCallKind::B0Alloc ||
            alloc.effect != anyps1::Ps1BiosEffect::SetV0 ||
            alloc.result_value != 0u) {
            throw std::runtime_error(
                "unsupported or allocation BIOS execution-plan failed");
        }
        anyps1::CdStatusPort cd_remove_port;
        cd_remove_port.reading = true;
        cd_remove_port.data_requested = true;
        cd_remove_port.staged_size = 4u;
        cd_remove_port.flags = 3u;
        cd_remove_port.remove();
        if (cd_remove_port.reading || cd_remove_port.data_requested ||
            cd_remove_port.staged_size || cd_remove_port.flags) {
            throw std::runtime_error("A0 CdRemove did not clear CD state");
        }
        if (anyps1::plan_ps1_interrupt_dispatch(
                0u, 5u, 4u, 0x401u, 0x80010000u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::Dispatch ||
            anyps1::plan_ps1_interrupt_dispatch(
                1u, 5u, 4u, 0x400u, 0x80010000u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::None ||
            anyps1::plan_ps1_interrupt_dispatch(
                1u, 5u, 4u, 0x401u, 0x80010000u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::Dispatch ||
            anyps1::plan_ps1_interrupt_dispatch(
                0u, 5u, 0u, 0x401u, 0x80010000u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::None ||
            anyps1::plan_ps1_interrupt_dispatch(
                0u, 5u, 4u, 0x401u, 0u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::None ||
            anyps1::plan_ps1_interrupt_dispatch(
                0u, 5u, 4u, 0x400u, 0x80010000u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::None ||
            anyps1::plan_ps1_interrupt_dispatch(
                8u, 5u, 4u, 0x401u, 0x80010000u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::InvalidDepth ||
            anyps1::plan_ps1_interrupt_dispatch(
                0u, 5u, 4u, 0x401u, 0x80010002u, 0u) !=
                anyps1::Ps1InterruptDispatchAction::InvalidBuffer ||
            anyps1::plan_ps1_interrupt_dispatch(
                0u, 5u, 4u, 0x401u, 0x80010000u, 1u) !=
                anyps1::Ps1InterruptDispatchAction::None) {
            throw std::runtime_error(
                "shared interrupt dispatch plan diverged");
        }
        if (anyps1::select_ps1_interrupt_stack(
                0x8007AE24u, 0x1F800010u) != 0x8007AE24u ||
            anyps1::select_ps1_interrupt_stack(
                0x801FFFD0u, 0x801FFFF8u) != 0x801FFFD0u ||
            anyps1::select_ps1_interrupt_stack(
                0x801FFFF8u, 0x801FFFD0u) != 0x801FFFF8u) {
            throw std::runtime_error(
                "interrupt dispatch did not restore the BIOS hook stack");
        }
        if (anyps1::is_supported_bios_vector(0xE0000040u)) {
            throw std::runtime_error("unsupported BIOS vector was accepted");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "BIOS integration test failed: " << error.what() << "\n";
        return 1;
    }
}
