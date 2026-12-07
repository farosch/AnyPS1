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

namespace {

void write_locator_package(
    const std::filesystem::path& root,
    const std::filesystem::path& raw_source)
{
    std::filesystem::create_directories(root / "media");
    std::filesystem::copy_file(
        raw_source,
        root / "media" / "residual-sectors.bin",
        std::filesystem::copy_options::overwrite_existing);
    const std::size_t sectors =
        std::filesystem::file_size(raw_source) / 2352u;
    std::ofstream manifest(root / "manifest.json");
    manifest
        << "{\"format\":\"AnyPS1 extracted disc\",\"version\":2,"
        << "\"sectorCount\":" << sectors << ",\"tracks\":["
        << "{\"number\":1,\"mode\":\"MODE2/2352\","
        << "\"start_lba\":0}],\"extents\":["
        << "{\"startLba\":0,\"sectorCount\":" << sectors
        << ",\"kind\":\"raw\","
        << "\"source\":\"media/residual-sectors.bin\","
        << "\"sourceOffset\":0,\"payloadOffset\":0,"
        << "\"payloadSize\":2352,\"overheadStride\":0}]}";
}

}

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
                cd.read_delay_cycles != 0u ||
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
                0x801FFFD0u, 0x801FFFF8u) != 0x801FFFD0u) {
            throw std::runtime_error(
                "interrupt stack selection did not compare physical ranges");
        }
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

        if (anyps1::host_exit_log(anyps1::HostExitCode::UnsupportedHostService)
                != "host_exit=17 unsupported_host_service") {
            throw std::runtime_error("structured host exit diagnostics are invalid");
        }

        anyps1::SdlHostRuntime sdl;
        if (sdl.should_close()) {
            throw std::runtime_error("uninitialized SDL host runtime reported closed");
        }
        if (sdl.poll_events(host_error)) {
            throw std::runtime_error("uninitialized SDL host runtime unexpectedly polled");
        }

        anyps1::Ps1InputState input;
        anyps1::apply_input_binding(input, anyps1::Ps1Button::Cross, true);
        if (!input.is_pressed(anyps1::Ps1Button::Cross)) {
            throw std::runtime_error("host input mapping did not lower PS1 input");
        }
        anyps1::NativeHostLoopRuntime loop;
        if (loop.should_close()) {
            throw std::runtime_error("uninitialized native host loop reported closed");
        }
        if (loop.poll(input, host_error)) {
            throw std::runtime_error("uninitialized native host loop unexpectedly polled");
        }
        const anyps1::HostLoopPlan host_loop =
            anyps1::plan_native_host_loop();
        if (!host_loop.input_polling ||
            !host_loop.window_events ||
            !host_loop.audio ||
            !host_loop.framebuffer ||
            !host_loop.vulkan ||
            !host_loop.memory_card ||
            !host_loop.disc ||
            !host_loop.vblank_scheduling) {
            throw std::runtime_error("native host loop plan is incomplete");
        }

        const anyps1::HostServiceMapping console =
            anyps1::map_host_service(anyps1::HostServiceKind::Console);
        const anyps1::HostServiceMapping file =
            anyps1::map_host_service(anyps1::HostServiceKind::File);
        const anyps1::HostServiceMapping host_input =
            anyps1::map_host_service(anyps1::HostServiceKind::Input);
        if (!console.implemented || !file.implemented || !host_input.implemented) {
            throw std::runtime_error("required host mapping is not implemented");
        }
        if (anyps1::anyps1_host_loop_controller_state() != 0xFFFFu) {
            throw std::runtime_error("uninitialized controller state is invalid");
        }
        {
            anyps1::NativeMediaRuntime devices;
            if (devices.read(0x1F801074u) != 0x7ffu) {
                throw std::runtime_error(
                    "PS-X executable handoff did not enable the BIOS IRQ mask");
            }
            if (devices.write(0x1F801801u, 0x0eu) ||
                devices.cd_port.flags != 5u ||
                devices.read(0x1F801801u) != 0u ||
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
            anyps1::MemoryCardRuntime cards;
            const std::filesystem::path card_path =
                std::filesystem::temp_directory_path() /
                "anyps1-memory-card-protocol.mcd";
            std::filesystem::remove(card_path);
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
            cards.close_slot(0);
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
        if (anyps1::anyps1_host_loop_spu_read(0x1F801C00u) != 0u) {
            throw std::runtime_error("uninitialized SPU state is invalid");
        }
        if (anyps1::anyps1_host_loop_spu_write(0x1F801C00u, 0x1234u) != 18) {
            throw std::runtime_error("uninitialized SPU write did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_gpu_write(0x1F801810u, 0u) != 18) {
            throw std::runtime_error("uninitialized GPU write did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_memory_card_open(
                0,
                "card-test.mcd") != 18) {
            throw std::runtime_error("uninitialized memory-card open did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_disc_open(
                "disc-test.bin",
                0) != 18) {
            throw std::runtime_error("uninitialized disc open did not report host runtime error");
        }
        if (anyps1::anyps1_host_loop_tick(1024) != 18) {
            throw std::runtime_error("uninitialized host tick did not report runtime error");
        }
        {
            std::filesystem::remove_all(
                std::filesystem::current_path() / "game.anyps1");
            anyps1::NativeHostLoopRuntime missing_package_runtime;
            if (missing_package_runtime.initialize(
                    "AnyPS1 missing package", 320, 240, "", host_error) ||
                host_error.find("embedded disc locator is missing") ==
                    std::string::npos) {
                throw std::runtime_error(
                    "missing extracted disc package did not fail explicitly");
            }
            const std::filesystem::path package_disc =
                std::filesystem::current_path() /
                "game.anyps1" / "disc1";
            write_locator_package(
                package_disc,
                std::filesystem::path(__FILE__).parent_path() /
                    "fixtures" / "cue" / "discs" / "Disc1.bin");
            anyps1::NativeHostLoopRuntime runtime;
            std::ifstream embedded_manifest_stream(
                package_disc / "manifest.json");
            std::ostringstream embedded_manifest;
            embedded_manifest << embedded_manifest_stream.rdbuf();
            runtime.install_disc_manifest(
                1u, embedded_manifest.str());
            if (!runtime.initialize(
                    "AnyPS1 headless",
                    320,
                    240,
                    "",
                    host_error)) {
                throw std::runtime_error(
                    host_error.empty()
                        ? "native host loop initialization failed"
                        : host_error);
            }
#ifdef _WIN32
            _putenv_s("ANYPS1_TEST_PRESS_CROSS", "1");
#else
            setenv("ANYPS1_TEST_PRESS_CROSS", "1", 1);
#endif
            for (std::uint32_t tick = 0u; tick < 299u; ++tick) {
                if (runtime.tick(0u) != 0) {
                    throw std::runtime_error(
                        "scripted Cross pre-press tick failed");
                }
            }
            if ((runtime.controller_state() & (1u << 14u)) == 0u ||
                runtime.tick(0u) != 0 ||
                (runtime.controller_state() & (1u << 14u)) != 0u) {
                throw std::runtime_error(
                    "scripted Cross did not enter its active-low window");
            }
            for (std::uint32_t tick = 0u; tick < 29u; ++tick) {
                if (runtime.tick(0u) != 0) {
                    throw std::runtime_error(
                        "scripted Cross press-window tick failed");
                }
            }
            if (runtime.tick(0u) != 0 ||
                (runtime.controller_state() & (1u << 14u)) == 0u) {
                throw std::runtime_error(
                    "scripted Cross did not release after its pulse");
            }
#ifdef _WIN32
            _putenv_s("ANYPS1_TEST_PRESS_CROSS", "");
#else
            unsetenv("ANYPS1_TEST_PRESS_CROSS");
#endif
            if (runtime.tick(anyps1::HostTiming::native_frame_cycles) != 0 ||
                runtime.vblank_count() == 0u) {
                throw std::runtime_error("native host tick did not progress VBlank");
            }
            if (runtime.spu_write(0x1F801C00u, 0x4567u) != 0) {
                throw std::runtime_error("native SPU write failed");
            }
            if (anyps1::update_scripted_cross(
                    0xFFFFFFFFu, 299u, true) != 0xFFFFFFFFu ||
                anyps1::update_scripted_cross(
                    0xFFFFFFFFu, 300u, true) != 0xFFFFBFFFu ||
                anyps1::update_scripted_cross(
                    0xFFFFBFFFu, 330u, true) != 0xFFFFFFFFu) {
                throw std::runtime_error(
                    "scripted Cross boundaries diverged");
            }
            if (runtime.gpu_write(0x1F801810u, 0x20FFFFFFu) != 0) {
                throw std::runtime_error("native GPU write failed");
            }
            if (runtime.gpu_command_count() != 1u ||
                runtime.spu_write_count() != 1u) {
                throw std::runtime_error(
                    "native GPU/SPU activity counters did not progress");
            }
            if (runtime.frame_count() == 0u ||
                runtime.vblank_count() == 0u) {
                throw std::runtime_error(
                    "native frame/DMA/VBlank live-loop state did not progress");
            }
            runtime.set_external_framebuffer(true);
            const std::uint32_t frames_before_external_tick =
                runtime.frame_count();
            if (runtime.tick(0u) != 0 ||
                runtime.frame_count() != frames_before_external_tick) {
                throw std::runtime_error(
                    "external-framebuffer host tick presented its internal GPU state");
            }
            runtime.set_external_framebuffer(false);
            std::vector<std::uint32_t> first_frame(1024u * 512u, 0u);
            first_frame[0] = 0xFF0000FFu;
            if (!runtime.present_framebuffer(
                    first_frame.data(),
                    1024u,
                    512u,
                    host_error)) {
                throw std::runtime_error(
                    "native first frame presentation failed: " + host_error);
            }
            const std::uint64_t first_checksum =
                runtime.presented_frame_checksum();
            first_frame[0] = 0xFF00FF00u;
            if (!runtime.present_framebuffer(
                    first_frame.data(),
                    1024u,
                    512u,
                    host_error) ||
                runtime.changed_frame_count() == 0u ||
                runtime.presented_frame_checksum() == first_checksum) {
                throw std::runtime_error(
                    "native changed-frame checksum did not progress");
            }
            const std::filesystem::path package_track =
                std::filesystem::current_path() /
                "game.anyps1" / "disc1" / "manifest.json";
            if (!runtime.open_disc(
                    package_track.string(), true, host_error)) {
                throw std::runtime_error(
                    "native host package reopen failed");
            }
            write_locator_package(
                package_track.parent_path(),
                std::filesystem::path(__FILE__).parent_path() /
                    "fixtures" / "cue" / "discs" / "Disc1.bin");
            runtime.close_disc();
            const std::filesystem::path raw_track =
                std::filesystem::current_path() /
                "game.anyps1" / "disc1" / "manifest.json";
            if (!runtime.open_disc(raw_track.string(), true, host_error)) {
                throw std::runtime_error(
                    "native host raw disc open failed: " + host_error);
            }
            std::array<std::uint8_t, 2048u> host_raw_payload{};
            if (!runtime.read_disc(
                    0u,
                    host_raw_payload.data(),
                    host_raw_payload.size(),
                    host_error)) {
                throw std::runtime_error(
                    "native host raw payload preflight failed: " +
                    host_error);
            }
            if (runtime.mmio_write(0x1F801801u, 0x06u) != 0)
                throw std::runtime_error("native host ReadN command failed");
            if (runtime.mmio_read(0x1F801801u) != 0x22u)
                throw std::runtime_error("native host ReadN acknowledgement failed");
            if (runtime.mmio_write(0x1F801800u, 1u) != 0 ||
                runtime.mmio_write(0x1F801803u, 7u) != 0 ||
                runtime.mmio_write(0x1F801800u, 0u) != 0) {
                throw std::runtime_error(
                    "native host ReadN interrupt acknowledgement failed");
            }
            const int read_tick_status =
                runtime.tick(anyps1::HostTiming::native_frame_cycles);
            if (read_tick_status != 0) {
                throw std::runtime_error(
                    "native host ReadN staging failed: status=" +
                    std::to_string(read_tick_status));
            }
            if (runtime.mmio_read(0x1F801801u) != 0x22u)
                throw std::runtime_error(
                    "native host ReadN data-ready response failed");
            if (runtime.mmio_write(0x1F801800u, 1u) != 0 ||
                runtime.mmio_write(0x1F801803u, 1u) != 0 ||
                runtime.mmio_write(0x1F801800u, 0u) != 0 ||
                runtime.mmio_write(0x1F801803u, 0x80u) != 0 ||
                (runtime.mmio_read(0x1F801800u) & 0x40u) == 0u) {
                throw std::runtime_error(
                    "native host ReadN request did not expose CD data");
            }
            std::vector<std::uint32_t> host_cd_ram(524288u, 0u);
            if (runtime.mmio_write(
                    0x1F8010B0u, 0x400u, host_cd_ram.data()) != 0 ||
                runtime.mmio_write(
                    0x1F8010B4u, 1u, host_cd_ram.data()) != 0 ||
                runtime.mmio_write(
                    0x1F8010B8u,
                    0x11000000u,
                    host_cd_ram.data()) != 0) {
                throw std::runtime_error(
                    "native host CD sector did not complete DMA3");
            }
            runtime.close_disc();
            anyps1::Ps1InputState polled_input;
            if (!runtime.poll(polled_input, host_error) ||
                runtime.frame_count() == 0 ||
                runtime.presented_frame_count() == 0 ||
                runtime.vblank_count() != 2) {
                throw std::runtime_error(
                    "host frame polling, presentation, or VBlank progression failed");
            }
            std::vector<std::uint32_t> framebuffer(
                1024u * 512u, 0u);
            if (!runtime.present_framebuffer(
                    framebuffer.data(), 1024u, 512u, host_error) ||
                runtime.presented_frame_count() < 2) {
                throw std::runtime_error(
                    host_error.empty()
                        ? "native framebuffer presentation failed"
                        : host_error);
            }
            const std::int16_t audio[32]{};
            if (!runtime.queue_audio(audio, 32u, host_error) ||
                runtime.queued_audio_samples() < 32u) {
                throw std::runtime_error(
                    host_error.empty()
                        ? "native audio queue failed"
                        : host_error);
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
            devices.write(0x1F801803u, 0u);
            devices.write(0x1F801800u, 3u);
            devices.write(0x1F801802u, 0x40u);
            devices.write(0x1F801803u, 0u);
            if (devices.cd_port.cd_volume_write_mask != 0x0fu ||
                !devices.cd_matrix_set) {
                throw std::runtime_error(
                    "CD indexed audio matrix did not reach SPU routing");
            }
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
            std::int16_t xa_left[4032]{};
            std::int16_t xa_right[4032]{};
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
        memory_card.close_slot(0);
        if (!memory_card.open_slot(0, card_path.string(), host_error) ||
            !memory_card.read_block(
                0, 0, block, 128, host_error) ||
            block[0] != 'm') {
            throw std::runtime_error(
                "memory card persistence did not survive reopen");
        }
        memory_card.close_slot(0);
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
            std::filesystem::path(__FILE__).parent_path() /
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
            std::filesystem::path(__FILE__).parent_path() /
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
                port.write(1, 0, irq) ||
                port.flags != 3u ||
                !port.response_pending ||
                port.last_command != 0u) {
                throw std::runtime_error(
                    "CD Sync command did not acknowledge");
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
                port.read(1) != 0u ||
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
                port.read(1) != 0u ||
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
                port.read(1) != 0u ||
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
                port.read(1) != 0u ||
                port.read(1) != 0x10u ||
                port.read(1) != 0x02u) {
                throw std::runtime_error(
                    "CD GetTD did not accept leadout track zero");
            }
            const char manifest[] =
                "{\"sectorCount\":60000,"
                "\"tracks\":[{\"number\":1,\"start_lba\":0},"
                "{\"number\":2,\"start_lba\":30000}]}";
            port.configure_tracks_from_manifest(
                manifest, static_cast<unsigned>(sizeof(manifest) - 1u));
            port.write(0, 1, irq);
            port.write(3, 7, irq);
            port.write(0, 0, irq);
            port.write(2, 0x02, irq);
            if (port.write(1, 0x14u, irq) ||
                port.read(1) != 0u ||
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
                port.read(1) != 0u ||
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
            const auto track = std::filesystem::path(__FILE__).parent_path() /
                "fixtures" / "cue" / "discs" / "Disc1.bin";
            std::ifstream input(track, std::ios::binary);
            const auto read_sector = [&](unsigned lba, unsigned char* dest, unsigned size) {
                input.seekg(lba * 2352u + 12u);
                return size == 2340u && bool(input.read(reinterpret_cast<char*>(dest), size));
            };
            port.mode = 0x20u;
            if (port.write(1, 6, irq)) throw std::runtime_error("ReadN failed");
            acknowledge();
            if (port.advance_read(irq, read_sector) || port.flags != 1u)
                throw std::runtime_error("first sector was not staged");
            port.write(3, 128, irq);
            (void)port.read(2);
            acknowledge();
            if (port.advance_read(irq, read_sector) || port.next_lba != 1u ||
                port.flags != 0u || port.cursor != 1u ||
                !(port.read(0) & 64u))
                throw std::runtime_error(
                    "unread FIFO bytes did not block the next sector");
            port.write(3, 0, irq);
            port.write(3, 128, irq);
            if (port.advance_read(irq, read_sector) ||
                port.next_lba != 1u || port.flags != 0u ||
                port.cursor != 0u || port.sector_size != 2340u ||
                port.staged_size != 2340u)
                throw std::runtime_error(
                    "BFRD reset did not restart the pending sector");
            for (unsigned byte = 0u; byte < 2340u; ++byte) {
                (void)port.read_data();
            }
            if (port.sector_size || port.staged_size ||
                port.data_requested ||
                port.advance_read(irq, read_sector) ||
                port.next_lba != 2u || port.flags != 1u) {
                throw std::runtime_error(
                    "drained FIFO did not allow the next sector");
            }
            acknowledge();
            if (port.write(1, 9, irq) || port.read(1) != 0x22u || port.flags != 3u)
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
                port.read(1) != 0u ||
                port.read(1) != 0x40u ||
                !(irq & 4u)) {
                throw std::runtime_error(
                    "invalid CD opcode did not raise a two-byte INT5");
            }
            acknowledge(5u);
            if (port.write(1, 0x0eu, irq) ||
                port.flags != 5u ||
                port.read(1) != 0u ||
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
                        destination[byte] =
                            static_cast<unsigned char>(sequence + byte);
                    }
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
            xa.mode = 0x60u;
            xa.configure_tracks(1u, 1u, &track_start, 1u, 1u);
            xa.reading = true;
            const auto xa_reader = [&](
                unsigned,
                unsigned char* destination,
                unsigned size) {
                    for (unsigned byte = 0u; byte < size; ++byte) {
                        destination[byte] = 0u;
                    }
                    destination[3] = 2u;
                    destination[4] = 3u;
                    destination[5] = 5u;
                    destination[6] = 0x44u;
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
                xa.read(1) != 0u ||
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
                init.flags != 3u ||
                !init.reading) {
                throw std::runtime_error(
                    "CD Remove unexpectedly ejected the inserted disc");
            }
        }

        if (anyps1::is_supported_bios_vector(0xE0000040u)) {
            throw std::runtime_error("unsupported BIOS vector was accepted");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Host integration test failed: " << error.what() << "\n";
        return 1;
    }
}
