#pragma once

#include "host/BiosServices.h"

#include <array>
#include <cstdint>
#include <cstdint>
#include <iosfwd>
#include <string>

namespace anyps1 {

void emit_linux_guest_file_service(
    std::ostream& output,
    Ps1BiosDispatch dispatch,
    bool open_uses_a0_mode);

void emit_linux_bios_stub_dispatch(
    std::ostream& output,
    std::uint32_t vector,
    const std::string& not_stub_label,
    const std::string& destination);

void emit_linux_bios_call_trace(
    std::ostream& output,
    std::uint32_t vector);

bool emit_linux_bios_file_service_case(
    std::ostream& output,
    std::uint32_t vector,
    std::uint32_t function,
    const std::array<const char*, 5>& mismatch_labels,
    const std::string& preserve_return_label);

}
