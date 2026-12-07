#include "LinuxBiosEmitter.h"

#include "host/BiosTableRuntime.h"

#include <iomanip>
#include <ostream>
#include <stdexcept>

namespace anyps1 {

void emit_linux_guest_file_service(
    std::ostream& output,
    Ps1BiosDispatch dispatch,
    bool open_uses_a0_mode)
{
    switch (dispatch) {
    case Ps1BiosDispatch::FileOpen:
        output << "leaq ram(%rip), %rdi\n";
        output << "movl 16(%r12), %esi\n";
        if (open_uses_a0_mode) {
            output << "movl 20(%r12), %edx\n";
            output << "andl $1, %edx\n";
        } else {
            output << "xorl %edx, %edx\n";
        }
        output << "call anyps1_host_loop_guest_file_open\n";
        break;
    case Ps1BiosDispatch::FileSeek:
        output << "movl 16(%r12), %edi\n";
        output << "movslq 20(%r12), %rsi\n";
        output << "movl 24(%r12), %edx\n";
        output << "call anyps1_host_loop_guest_file_seek\n";
        break;
    case Ps1BiosDispatch::FileRead:
        output << "movl 16(%r12), %edi\n";
        output << "leaq ram(%rip), %rsi\n";
        output << "movl 20(%r12), %edx\n";
        output << "movl 24(%r12), %ecx\n";
        output << "call anyps1_host_loop_guest_file_read\n";
        break;
    case Ps1BiosDispatch::FileWrite:
        output << "movl 16(%r12), %edi\n";
        output << "leaq ram(%rip), %rsi\n";
        output << "movl 20(%r12), %edx\n";
        output << "movl 24(%r12), %ecx\n";
        output << "call anyps1_host_loop_guest_file_write\n";
        break;
    case Ps1BiosDispatch::FileClose:
        output << "movl 16(%r12), %edi\n";
        output << "call anyps1_host_loop_guest_file_close\n";
        break;
    default:
        throw std::logic_error(
            "BIOS file dispatch requested for non-file service");
    }
}

void emit_linux_bios_stub_dispatch(
    std::ostream& output,
    std::uint32_t vector,
    const std::string& not_stub_label,
    const std::string& destination)
{
    output << "cmpl $0x" << std::hex
           << ((vector << 24u) |
               BiosTableRuntime::bios_stub_vector_offset)
           << std::dec << ", %eax\n";
    output << "jb " << not_stub_label << "\n";
    output << "cmpl $0x" << std::hex
           << ((vector << 24u) |
               (BiosTableRuntime::bios_stub_vector_offset + 0x400u))
           << std::dec << ", %eax\n";
    output << "jae " << not_stub_label << "\n";
    output << "movl %eax, %edx\n";
    output << "andl $3, %edx\n";
    output << "jne " << not_stub_label << "\n";
    output << "subl $0x" << std::hex
           << ((vector << 24u) |
               BiosTableRuntime::bios_stub_vector_offset)
           << std::dec << ", %eax\n";
    output << "shrl $2, %eax\n";
    output << "movl %eax, bios_dispatch_function(%rip)\n";
    output << "movl $" << vector << ", %edi\n";
    output << "movl %eax, %esi\n";
    output << "call anyps1_host_loop_trace_bios_stub\n";
    output << "jmp " << destination << "\n";
    output << not_stub_label << ":\n";
}

void emit_linux_bios_call_trace(
    std::ostream& output,
    std::uint32_t vector)
{
    output << "movl $0x" << std::hex << vector
           << std::dec << ", bios_dispatch_vector(%rip)\n";
    output << "movl $0x" << std::hex << vector
           << std::dec << ", %edi\n";
    output << "movl bios_dispatch_function(%rip), %esi\n";
    output << "leaq regs(%rip), %rdx\n";
    output << "call anyps1_host_loop_trace_bios_call\n";
}

bool emit_linux_bios_file_service_case(
    std::ostream& output,
    std::uint32_t vector,
    std::uint32_t function,
    const std::array<const char*, 5>& mismatch_labels,
    const std::string& preserve_return_label)
{
    const Ps1BiosDispatch dispatch =
        build_ps1_bios_execution_plan(vector, function).dispatch;
    if (dispatch < Ps1BiosDispatch::FileOpen ||
        dispatch > Ps1BiosDispatch::FileClose) {
        return false;
    }

    const std::size_t dispatch_index =
        static_cast<std::size_t>(dispatch) -
        static_cast<std::size_t>(Ps1BiosDispatch::FileOpen);
    const char* mismatch_label = mismatch_labels[dispatch_index];
    output << "jne " << mismatch_label << "f\n";
    emit_linux_guest_file_service(
        output, dispatch, vector == 0xA0u);
    output << "movl %eax, 8(%r12)\n";
    output << "jmp " << preserve_return_label << "\n";
    output << mismatch_label << ":\n";
    return true;
}

}
