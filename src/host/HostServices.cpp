#include "host/HostServices.h"
#include "gpu/Graphics.h"
#include "audio/XaAdpcm.h"
#include "format/PsExe.h"
#include "platform/Environment.h"
#include "host/NativeMediaRuntime.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>
#include <array>
#include <chrono>
#include <cctype>
#include <limits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(
    void*, char*, unsigned long);
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace anyps1 {

std::string host_exit_log(HostExitCode code)
{
    switch (code) {
    case HostExitCode::Success:
        return "host_exit=0";
    case HostExitCode::UnsupportedInstruction:
        return "host_exit=16 unsupported_native_instruction";
    case HostExitCode::UnsupportedHostService:
        return "host_exit=17 unsupported_host_service";
    case HostExitCode::HostRuntimeError:
        return "host_exit=18 host_runtime_error";
    }
    return "host_exit=18 host_runtime_error";
}

Ps1FileCallPlan map_ps1_file_call(std::uint32_t vector)
{
    switch (vector & 0x000000FFu) {
    case 0x32:
        return {Ps1FileCallKind::Open, vector, 2, "CreateFileA"};
    case 0x33:
        return {Ps1FileCallKind::Seek, vector, 8, "SetFilePointer"};
    case 0x34:
        return {Ps1FileCallKind::Read, vector, 0, "ReadFile"};
    case 0x35:
        return {Ps1FileCallKind::Write, vector, 1, "WriteFile"};
    case 0x36:
        return {Ps1FileCallKind::Close, vector, 3, "CloseHandle"};
    default:
        return {Ps1FileCallKind::Unsupported, vector, -1, nullptr};
    }
}

Ps1BiosExecutionPlan build_ps1_bios_execution_plan(
    std::uint32_t vector,
    std::uint32_t function)
{
    const Ps1BiosCallPlan plan = map_ps1_bios_call(vector, function);
    switch (plan.kind) {
    case Ps1BiosCallKind::A0Setjmp:
        return {plan.kind, Ps1BiosEffect::SaveContext, 0u};
    case Ps1BiosCallKind::A0CdRemove:
        return {plan.kind, Ps1BiosEffect::RemoveCd, 0u};
    case Ps1BiosCallKind::A0Printf:
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    case Ps1BiosCallKind::A0GpuCw:
        return {plan.kind, Ps1BiosEffect::WriteGpu, 0u};
    case Ps1BiosCallKind::A0Strcmp:
    case Ps1BiosCallKind::A0Strncmp:
        return {plan.kind, Ps1BiosEffect::CompareString, 0u};
    case Ps1BiosCallKind::A0Strcpy:
        return {plan.kind, Ps1BiosEffect::CopyString, 0u};
    case Ps1BiosCallKind::A0Strlen:
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    case Ps1BiosCallKind::A0Memcpy:
        return {plan.kind, Ps1BiosEffect::CopyMemory, 0u};
    case Ps1BiosCallKind::A0Memset:
    case Ps1BiosCallKind::A0Bzero:
        return {plan.kind, Ps1BiosEffect::ZeroMemory, 0u};
    case Ps1BiosCallKind::A0Rand:
    case Ps1BiosCallKind::A0Srand:
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    case Ps1BiosCallKind::A0Exec:
    case Ps1BiosCallKind::A0LoadExec:
        return {plan.kind, Ps1BiosEffect::LoadExecutable, 0u};
    case Ps1BiosCallKind::A0FlushCache:
        return {plan.kind, Ps1BiosEffect::FlushCache, 0u};
    case Ps1BiosCallKind::A0Init96:
        return {plan.kind, Ps1BiosEffect::InitializeDevice96, 0u};
    case Ps1BiosCallKind::A0InitBu:
        return {plan.kind, Ps1BiosEffect::InitializeBu, 0u};
    case Ps1BiosCallKind::A0SetMemSize:
    case Ps1BiosCallKind::InitHeap:
        return {plan.kind, Ps1BiosEffect::InitializeHeap, 0u};
    case Ps1BiosCallKind::B0Alloc:
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    case Ps1BiosCallKind::B0Free:
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    case Ps1BiosCallKind::B0DeliverEvent:
    case Ps1BiosCallKind::B0OpenEvent:
    case Ps1BiosCallKind::B0CloseEvent:
    case Ps1BiosCallKind::B0WaitEvent:
    case Ps1BiosCallKind::B0TestEvent:
    case Ps1BiosCallKind::B0EnableEvent:
    case Ps1BiosCallKind::B0DisableEvent:
        return {plan.kind, Ps1BiosEffect::SetV0, 1u};
    case Ps1BiosCallKind::B0InitPad:
    case Ps1BiosCallKind::B0StartPad:
    case Ps1BiosCallKind::B0StopPad:
    case Ps1BiosCallKind::B0PadInitDirect:
    case Ps1BiosCallKind::B0PadReceive:
        return {plan.kind, Ps1BiosEffect::InitializePad,
                0u};
    case Ps1BiosCallKind::B0InitCard:
    case Ps1BiosCallKind::B0WriteCardSector:
    case Ps1BiosCallKind::B0ReadCardSector:
    case Ps1BiosCallKind::B0StartCard:
    case Ps1BiosCallKind::B0StopCard:
    case Ps1BiosCallKind::B0EraseCard:
    case Ps1BiosCallKind::B0AllowNewCard:
        return {plan.kind, Ps1BiosEffect::InitializeCard,
                0u};
    case Ps1BiosCallKind::B0InitTimer:
        return {plan.kind, Ps1BiosEffect::InitializeTimer, 0u};
    case Ps1BiosCallKind::B0GetTimer:
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    case Ps1BiosCallKind::B0EnableTimer:
        return {plan.kind, Ps1BiosEffect::EnableTimer, 0u};
    case Ps1BiosCallKind::B0DisableTimer:
        return {plan.kind, Ps1BiosEffect::DisableTimer, 0u};
    case Ps1BiosCallKind::B0HookEntryInt:
        return {plan.kind, Ps1BiosEffect::HookInterrupt, 0u};
    case Ps1BiosCallKind::B0ResetEntryInt:
        return {plan.kind, Ps1BiosEffect::ResetInterrupt, 0u};
    case Ps1BiosCallKind::B0ReturnFromException:
        return {plan.kind, Ps1BiosEffect::RestoreException, 0u};
    default:
        if (!is_supported_ps1_bios_call(vector, function)) {
            return {Ps1BiosCallKind::Unsupported,
                    Ps1BiosEffect::None, 0u};
        }
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    }
}

Ps1BiosCallPlan map_ps1_bios_call(
    std::uint32_t vector,
    std::uint32_t function)
{
    std::uint32_t vector_id = vector;
    if ((vector & 0xFF000000u) == 0xA0000000u ||
        (vector & 0xFF000000u) == 0xB0000000u ||
        (vector & 0xFF000000u) == 0xC0000000u) {
        vector_id = vector >> 24;
    }
    if (vector_id == 0xA0u && function == 0x39u) {
        return {Ps1BiosCallKind::InitHeap, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x9Fu) {
        return {Ps1BiosCallKind::A0SetMemSize, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x44u) {
        return {Ps1BiosCallKind::A0FlushCache, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x71u) {
        return {Ps1BiosCallKind::A0Init96, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x70u) {
        return {Ps1BiosCallKind::A0InitBu, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x13u) {
        return {Ps1BiosCallKind::A0Setjmp, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x72u) {
        return {Ps1BiosCallKind::A0CdRemove, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x3Fu) {
        return {Ps1BiosCallKind::A0Printf, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x49u) {
        return {Ps1BiosCallKind::A0GpuCw, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x2Au) {
        return {Ps1BiosCallKind::A0Memcpy, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x28u) {
        return {Ps1BiosCallKind::A0Bzero, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x2Bu) {
        return {Ps1BiosCallKind::A0Memset, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x2Fu) {
        return {Ps1BiosCallKind::A0Rand, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x30u) {
        return {Ps1BiosCallKind::A0Srand, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x51u) {
        return {Ps1BiosCallKind::A0LoadExec, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x43u) {
        return {Ps1BiosCallKind::A0Exec, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x17u) {
        return {Ps1BiosCallKind::A0Strcmp, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x18u) {
        return {Ps1BiosCallKind::A0Strncmp, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x19u) {
        return {Ps1BiosCallKind::A0Strcpy, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x1Bu) {
        return {Ps1BiosCallKind::A0Strlen, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x00u) {
        return {Ps1BiosCallKind::A0FileOpen, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x01u) {
        return {Ps1BiosCallKind::A0FileSeek, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x02u) {
        return {Ps1BiosCallKind::A0FileRead, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x03u) {
        return {Ps1BiosCallKind::A0FileWrite, vector, function};
    }
    if (vector_id == 0xA0u && function == 0x04u) {
        return {Ps1BiosCallKind::A0FileClose, vector, function};
    }
    if (vector_id == 0xA0u) {
        return {Ps1BiosCallKind::A0Unknown, vector, function};
    }
    if (vector_id == 0xB0u) {
        switch (function) {
        case 0x00u: return {Ps1BiosCallKind::B0Alloc, vector, function};
        case 0x01u: return {Ps1BiosCallKind::B0Free, vector, function};
        case 0x02u: return {Ps1BiosCallKind::B0InitTimer, vector, function};
        case 0x03u: return {Ps1BiosCallKind::B0GetTimer, vector, function};
        case 0x04u: return {Ps1BiosCallKind::B0EnableTimer, vector, function};
        case 0x05u: return {Ps1BiosCallKind::B0DisableTimer, vector, function};
        case 0x06u: return {Ps1BiosCallKind::B0RestartTimer, vector, function};
        case 0x07u: return {Ps1BiosCallKind::B0DeliverEvent, vector, function};
        case 0x08u: return {Ps1BiosCallKind::B0OpenEvent, vector, function};
        case 0x09u: return {Ps1BiosCallKind::B0CloseEvent, vector, function};
        case 0x0Au: return {Ps1BiosCallKind::B0WaitEvent, vector, function};
        case 0x0Bu: return {Ps1BiosCallKind::B0TestEvent, vector, function};
        case 0x0Cu: return {Ps1BiosCallKind::B0EnableEvent, vector, function};
        case 0x0Du: return {Ps1BiosCallKind::B0DisableEvent, vector, function};
        case 0x12u: return {Ps1BiosCallKind::B0InitPad, vector, function};
        case 0x13u: return {Ps1BiosCallKind::B0StartPad, vector, function};
        case 0x14u: return {Ps1BiosCallKind::B0StopPad, vector, function};
        case 0x15u: return {Ps1BiosCallKind::B0PadInitDirect, vector, function};
        case 0x16u: return {Ps1BiosCallKind::B0PadReceive, vector, function};
        case 0x17u: return {Ps1BiosCallKind::B0ReturnFromException, vector, function};
        case 0x18u: return {Ps1BiosCallKind::B0ResetEntryInt, vector, function};
        case 0x19u: return {Ps1BiosCallKind::B0HookEntryInt, vector, function};
        case 0x32u: return {Ps1BiosCallKind::B0FileOpen, vector, function};
        case 0x33u: return {Ps1BiosCallKind::B0FileSeek, vector, function};
        case 0x34u: return {Ps1BiosCallKind::B0FileRead, vector, function};
        case 0x35u: return {Ps1BiosCallKind::B0FileWrite, vector, function};
        case 0x36u: return {Ps1BiosCallKind::B0FileClose, vector, function};
        case 0x37u: return {Ps1BiosCallKind::B0FileIoctl, vector, function};
        case 0x38u: return {Ps1BiosCallKind::B0Exit, vector, function};
        case 0x39u: return {Ps1BiosCallKind::B0Isatty, vector, function};
        case 0x3Au: return {Ps1BiosCallKind::B0Getc, vector, function};
        case 0x3Bu: return {Ps1BiosCallKind::B0Putc, vector, function};
        case 0x3Cu: return {Ps1BiosCallKind::B0Getchar, vector, function};
        case 0x3Du: return {Ps1BiosCallKind::B0Putchar, vector, function};
        case 0x3Eu: return {Ps1BiosCallKind::B0Gets, vector, function};
        case 0x3Fu: return {Ps1BiosCallKind::B0Puts, vector, function};
        case 0x40u: return {Ps1BiosCallKind::B0Chdir, vector, function};
        case 0x41u: return {Ps1BiosCallKind::B0Format, vector, function};
        case 0x42u: return {Ps1BiosCallKind::B0FirstFile, vector, function};
        case 0x43u: return {Ps1BiosCallKind::B0NextFile, vector, function};
        case 0x45u: return {Ps1BiosCallKind::B0EraseCard, vector, function};
        case 0x46u: return {Ps1BiosCallKind::B0Undelete, vector, function};
        case 0x47u: return {Ps1BiosCallKind::B0AddDevice, vector, function};
        case 0x48u: return {Ps1BiosCallKind::B0RemoveDevice, vector, function};
        case 0x49u: return {Ps1BiosCallKind::B0PrintInstalledDevices, vector, function};
        case 0x4Au: return {Ps1BiosCallKind::B0InitCard, vector, function};
        case 0x4Bu: return {Ps1BiosCallKind::B0StartCard, vector, function};
        case 0x4Cu: return {Ps1BiosCallKind::B0StopCard, vector, function};
        case 0x4Du: return {Ps1BiosCallKind::B0CardInfoSubfunc, vector, function};
        case 0x4Eu: return {Ps1BiosCallKind::B0WriteCardSector, vector, function};
        case 0x4Fu: return {Ps1BiosCallKind::B0ReadCardSector, vector, function};
        case 0x50u: return {Ps1BiosCallKind::B0AllowNewCard, vector, function};
        case 0x52u: return {Ps1BiosCallKind::B0SystemError52, vector, function};
        case 0x51u: return {Ps1BiosCallKind::B0Krom2RawAdd, vector, function};
        case 0x53u: return {Ps1BiosCallKind::B0Krom2Offset, vector, function};
        case 0x54u: return {Ps1BiosCallKind::B0GetLastError, vector, function};
        case 0x55u: return {Ps1BiosCallKind::B0GetLastFileError, vector, function};
        case 0x56u: return {Ps1BiosCallKind::B0GetC0Table, vector, function};
        case 0x57u: return {Ps1BiosCallKind::B0GetB0Table, vector, function};
        case 0x58u: return {Ps1BiosCallKind::B0CardChan, vector, function};
        case 0x59u: return {Ps1BiosCallKind::B0TestDevice, vector, function};
        case 0x5Au: return {Ps1BiosCallKind::B0SystemError5A, vector, function};
        case 0x5Cu: return {Ps1BiosCallKind::B0CardStatus, vector, function};
        case 0x5Du: return {Ps1BiosCallKind::B0CardWait, vector, function};
        case 0x70u: return {Ps1BiosCallKind::B0BuInit, vector, function};
        case 0x44u: return {Ps1BiosCallKind::B0Rename, vector, function};
        case 0x20u: return {Ps1BiosCallKind::B0UnDeliverEvent, vector, function};
        case 0x2Au: return {Ps1BiosCallKind::B0SystemError, vector, function};
        case 0x5Bu: return {Ps1BiosCallKind::B0ChangeClearPad, vector, function};
        case 0x72u: return {Ps1BiosCallKind::B0CdInit, vector, function};
        default: break;
        }
    }
    if (vector_id == 0xC0u) {
        switch (function) {
        case 0x00u: return {Ps1BiosCallKind::C0InitRCnt, vector, function};
        case 0x01u: return {Ps1BiosCallKind::C0InitException, vector, function};
        case 0x02u: return {Ps1BiosCallKind::C0SysEnqIntRP, vector, function};
        case 0x03u: return {Ps1BiosCallKind::C0SysDeqIntRP, vector, function};
        case 0x04u: return {Ps1BiosCallKind::C0GetFreeEvCbSlot, vector, function};
        case 0x05u: return {Ps1BiosCallKind::C0GetFreeTcbSlot, vector, function};
        case 0x06u: return {Ps1BiosCallKind::C0ExceptionHandler, vector, function};
        case 0x07u: return {Ps1BiosCallKind::C0InstallExceptionHandlers, vector, function};
        case 0x08u: return {Ps1BiosCallKind::C0SysInitMemory, vector, function};
        case 0x09u: return {Ps1BiosCallKind::C0SysInitKernelVariables, vector, function};
        case 0x0Au: return {Ps1BiosCallKind::C0ChangeClearRCnt, vector, function};
        case 0x0Bu: return {Ps1BiosCallKind::C0SystemError, vector, function};
        case 0x0Cu: return {Ps1BiosCallKind::C0InitDefInt, vector, function};
        case 0x0Du: return {Ps1BiosCallKind::C0SetIrqAutoAck, vector, function};
        case 0x12u: return {Ps1BiosCallKind::C0InstallDevices, vector, function};
        case 0x13u: return {Ps1BiosCallKind::C0FlushStdInOutPut, vector, function};
        case 0x19u: return {Ps1BiosCallKind::C0IoAbort, vector, function};
        case 0x1Au: return {Ps1BiosCallKind::C0SetCardFindMode, vector, function};
        case 0x1Bu: return {Ps1BiosCallKind::C0KernelRedirect, vector, function};
        case 0x1Cu: return {Ps1BiosCallKind::C0AdjustA0Table, vector, function};
        case 0x1Du: return {Ps1BiosCallKind::C0GetCardFindMode, vector, function};
        default: break;
        }
    }
    return {Ps1BiosCallKind::Unsupported, vector, function};
}

bool is_supported_ps1_bios_call(
    std::uint32_t vector,
    std::uint32_t function)
{
    std::uint32_t vector_id = vector;
    if ((vector & 0xFF000000u) == 0xA0000000u ||
        (vector & 0xFF000000u) == 0xB0000000u ||
        (vector & 0xFF000000u) == 0xC0000000u) {
        vector_id = vector >> 24;
    }
    if (vector_id == 0xA0u) {
        if (function == 0x13u || function == 0x39u ||
            function == 0x72u || function == 0x9Fu) {
            return true;
        }
        if (function <= 0x04u || function == 0x17u ||
            function == 0x18u ||
            function == 0x19u || function == 0x1Bu ||
            function == 0x28u || function == 0x2Au || function == 0x2Bu ||
            function == 0x2Fu || function == 0x30u || function == 0x3Fu ||
            function == 0x43u || function == 0x44u ||
            function == 0x49u || function == 0x70u ||
            function == 0x71u || function == 0x51u) {
            return true;
        }
        return false;
    }
    const Ps1BiosCallKind kind =
        map_ps1_bios_call(vector, function).kind;
    switch (kind) {
    case Ps1BiosCallKind::A0SetMemSize:
    case Ps1BiosCallKind::A0Setjmp:
    case Ps1BiosCallKind::InitHeap:
    case Ps1BiosCallKind::B0Alloc:
    case Ps1BiosCallKind::B0Free:
    case Ps1BiosCallKind::B0DeliverEvent:
    case Ps1BiosCallKind::B0OpenEvent:
    case Ps1BiosCallKind::B0CloseEvent:
    case Ps1BiosCallKind::B0WaitEvent:
    case Ps1BiosCallKind::B0TestEvent:
    case Ps1BiosCallKind::B0EnableEvent:
    case Ps1BiosCallKind::B0DisableEvent:
    case Ps1BiosCallKind::B0InitPad:
    case Ps1BiosCallKind::B0StartPad:
    case Ps1BiosCallKind::B0StopPad:
    case Ps1BiosCallKind::B0PadInitDirect:
    case Ps1BiosCallKind::B0PadReceive:
    case Ps1BiosCallKind::B0ReturnFromException:
    case Ps1BiosCallKind::B0ResetEntryInt:
    case Ps1BiosCallKind::B0HookEntryInt:
    case Ps1BiosCallKind::B0FileOpen:
    case Ps1BiosCallKind::B0FileSeek:
    case Ps1BiosCallKind::B0FileRead:
    case Ps1BiosCallKind::B0FileWrite:
    case Ps1BiosCallKind::B0FileClose:
    case Ps1BiosCallKind::B0InitCard:
    case Ps1BiosCallKind::B0WriteCardSector:
    case Ps1BiosCallKind::B0ReadCardSector:
    case Ps1BiosCallKind::B0StartCard:
    case Ps1BiosCallKind::B0StopCard:
    case Ps1BiosCallKind::B0InitTimer:
    case Ps1BiosCallKind::B0GetTimer:
    case Ps1BiosCallKind::B0EnableTimer:
    case Ps1BiosCallKind::B0DisableTimer:
    case Ps1BiosCallKind::B0EraseCard:
    case Ps1BiosCallKind::B0AllowNewCard:
    case Ps1BiosCallKind::B0Krom2RawAdd:
    case Ps1BiosCallKind::B0Krom2Offset:
    case Ps1BiosCallKind::B0GetLastError:
    case Ps1BiosCallKind::B0GetLastFileError:
    case Ps1BiosCallKind::B0GetC0Table:
    case Ps1BiosCallKind::B0GetB0Table:
    case Ps1BiosCallKind::B0BuInit:
    case Ps1BiosCallKind::B0Puts:
    case Ps1BiosCallKind::B0CdInit:
    case Ps1BiosCallKind::B0ChangeClearPad:
    case Ps1BiosCallKind::B0UnDeliverEvent:
    case Ps1BiosCallKind::B0Rename:
    case Ps1BiosCallKind::B0Exit:
    case Ps1BiosCallKind::C0SysEnqIntRP:
    case Ps1BiosCallKind::C0SysDeqIntRP:
    case Ps1BiosCallKind::C0ChangeClearRCnt:
        return true;
    default:
        return false;
    }
}

Ps1BiosSemanticPlan describe_ps1_bios_call(
    std::uint32_t vector,
    std::uint32_t function)
{
    const Ps1BiosCallPlan plan = map_ps1_bios_call(vector, function);
    if (!is_supported_ps1_bios_call(vector, function)) {
        return {plan.kind, Ps1BiosSemanticState::Unsupported,
                "unsupported"};
    }
    switch (plan.kind) {
    case Ps1BiosCallKind::A0Setjmp:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "save-register-context"};
    case Ps1BiosCallKind::A0CdRemove:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "remove-cdrom-driver-state"};
    case Ps1BiosCallKind::A0Printf:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "console-format-write"};
    case Ps1BiosCallKind::A0GpuCw:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "gpu-command-write"};
    case Ps1BiosCallKind::A0Strcmp:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "compare-guest-strings"};
    case Ps1BiosCallKind::A0Strncmp:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "compare-guest-strings-bounded"};
    case Ps1BiosCallKind::A0Strcpy:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "copy-guest-string"};
    case Ps1BiosCallKind::A0Strlen:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "measure-guest-string"};
    case Ps1BiosCallKind::A0Memcpy:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "copy-guest-memory"};
    case Ps1BiosCallKind::A0Bzero:
    case Ps1BiosCallKind::A0Memset:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                plan.kind == Ps1BiosCallKind::A0Memset
                    ? "fill-guest-memory"
                    : "zero-guest-memory"};
    case Ps1BiosCallKind::A0Rand:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "bios-linear-congruential-random"};
    case Ps1BiosCallKind::A0Srand:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "set-bios-random-seed"};
    case Ps1BiosCallKind::A0Exec:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "execute-loaded-guest-executable"};
    case Ps1BiosCallKind::A0LoadExec:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "load-native-lowered-executable"};
    case Ps1BiosCallKind::A0FlushCache:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "native-code-cache-noop"};
    case Ps1BiosCallKind::A0FileOpen:
    case Ps1BiosCallKind::A0FileSeek:
    case Ps1BiosCallKind::A0FileRead:
    case Ps1BiosCallKind::A0FileWrite:
    case Ps1BiosCallKind::A0FileClose:
    case Ps1BiosCallKind::B0FileOpen:
    case Ps1BiosCallKind::B0FileSeek:
    case Ps1BiosCallKind::B0FileRead:
    case Ps1BiosCallKind::B0FileWrite:
    case Ps1BiosCallKind::B0FileClose:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "native-guest-file-service"};
    case Ps1BiosCallKind::A0Init96:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "initialize-native-device-state"};
    case Ps1BiosCallKind::A0InitBu:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "initialize-bu-device-state"};
    case Ps1BiosCallKind::A0SetMemSize:
    case Ps1BiosCallKind::InitHeap:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "initialize-heap-state"};
    case Ps1BiosCallKind::B0InitTimer:
    case Ps1BiosCallKind::B0GetTimer:
    case Ps1BiosCallKind::B0EnableTimer:
    case Ps1BiosCallKind::B0DisableTimer:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "timer-register-state"};
    case Ps1BiosCallKind::B0InitCard:
    case Ps1BiosCallKind::B0StartCard:
    case Ps1BiosCallKind::B0StopCard:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "initialize-card-state"};
    case Ps1BiosCallKind::B0HookEntryInt:
    case Ps1BiosCallKind::B0ResetEntryInt:
    case Ps1BiosCallKind::B0ReturnFromException:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "interrupt-context-state"};
    case Ps1BiosCallKind::C0ChangeClearRCnt:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "host-counter-or-cache-state"};
    case Ps1BiosCallKind::B0Alloc:
    case Ps1BiosCallKind::B0Free:
        return {plan.kind, Ps1BiosSemanticState::Stubbed,
                "allocated-or-freed-without-verified-layout"};
    default:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "host-service-state"};
    }
}

HostServiceMapping map_host_service(HostServiceKind kind)
{
    switch (kind) {
    case HostServiceKind::Console:
        return {kind, "PS1 BIOS console", "Linux write/exit", true};
    case HostServiceKind::File:
        return {kind, "PS1 file service", "POSIX open/read/write/close", true};
    case HostServiceKind::Input:
        return {kind, "PS1 controller ports", "SDL3 keyboard/mouse/gamepad", true};
    case HostServiceKind::Audio:
        return {kind, "PS1 SPU", "SDL3 audio stream", true};
    case HostServiceKind::Video:
        return {kind, "PS1 GPU/VRAM", "SDL3 framebuffer/Vulkan surface", true};
    case HostServiceKind::VulkanFramebuffer:
        return {kind, "PS1 framebuffer", "Vulkan instance/surface/swapchain/resources", true};
    case HostServiceKind::CdRom:
        return {kind, "PS1 CD-ROM registers", "native disc/image API", true};
    case HostServiceKind::Timers:
        return {kind, "PS1 timers", "native monotonic timer or explicit unsupported exit", false};
    case HostServiceKind::Controllers:
        return {kind, "PS1 controller ports", "SDL3 input or explicit unsupported exit", true};
    case HostServiceKind::MemoryCard:
        return {kind, "PS1 memory-card ports", "native title-independent block storage", true};
    case HostServiceKind::Spu:
        return {kind, "PS1 SPU", "SDL3 audio backend", true};
    case HostServiceKind::Dma:
        return {kind, "PS1 DMA channels", "native host memory copy or explicit unsupported exit", false};
    case HostServiceKind::Interrupt:
        return {kind, "PS1 interrupt controller", "native event mapping or explicit unsupported exit", false};
    case HostServiceKind::Cache:
        return {kind, "PS1 cache state", "native section mapping or explicit unsupported exit", false};
    case HostServiceKind::Peripheral:
        return {kind, "PS1 peripheral bus", "documented native device mapping or explicit unsupported exit", false};
    }
    return {kind, "unknown PS1 host service", "unsupported", false};
}

struct NativeFileRuntime::Impl {
    std::map<int, int> descriptors;
    int next_handle = 3;
};

NativeFileRuntime::NativeFileRuntime()
    : impl_(new Impl{})
{
}

NativeFileRuntime::~NativeFileRuntime()
{
    for (const auto& entry : impl_->descriptors) {
#ifdef _WIN32
        _close(entry.second);
#else
        ::close(entry.second);
#endif
    }
    delete impl_;
}

int NativeFileRuntime::open(const std::string& path, bool write, bool append,
                            std::string& error)
{
#ifdef _WIN32
    int flags = (_O_BINARY | (write ? (_O_WRONLY | _O_CREAT) : _O_RDONLY));
    if (append) flags |= _O_APPEND;
    int mode = _S_IREAD | _S_IWRITE;
    int descriptor = -1;
    const errno_t open_error =
        _sopen_s(&descriptor, path.c_str(), flags, _SH_DENYNO, mode);
    if (open_error != 0) {
        error = "native file open failed";
        return -1;
    }
#else
    int flags = write ? (O_WRONLY | O_CREAT) : O_RDONLY;
    if (append) flags |= O_APPEND;
    const int descriptor = ::open(path.c_str(), flags, 0666);
    if (descriptor < 0) {
        error = "native file open failed";
        return -1;
    }
#endif
    const int handle = impl_->next_handle++;
    impl_->descriptors.emplace(handle, descriptor);
    error.clear();
    return handle;
}

int NativeFileRuntime::read(int handle, void* data, std::size_t size,
                            std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file read used invalid handle";
        return -1;
    }
#ifdef _WIN32
    const int result = _read(entry->second, data, static_cast<unsigned int>(size));
#else
    const ssize_t result = ::read(entry->second, data, size);
#endif
    if (result < 0) {
        error = "native file read failed";
        return -1;
    }
    error.clear();
    return result;
}

int NativeFileRuntime::write(int handle, const void* data, std::size_t size,
                             std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file write used invalid handle";
        return -1;
    }
#ifdef _WIN32
    const int result = _write(entry->second, data, static_cast<unsigned int>(size));
#else
    const ssize_t result = ::write(entry->second, data, size);
#endif
    if (result < 0) {
        error = "native file write failed";
        return -1;
    }
    error.clear();
    return result;
}

long NativeFileRuntime::seek(int handle, long offset, int origin,
                             std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file seek used invalid handle";
        return -1;
    }
#ifdef _WIN32
    const long result = _lseek(entry->second, offset, origin);
#else
    const off_t result = ::lseek(entry->second, offset, origin);
#endif
    if (result < 0) {
        error = "native file seek failed";
        return -1;
    }
    error.clear();
    return static_cast<long>(result);
}

bool NativeFileRuntime::close(int handle, std::string& error)
{
    const auto entry = impl_->descriptors.find(handle);
    if (entry == impl_->descriptors.end()) {
        error = "native file close used invalid handle";
        return false;
    }
#ifdef _WIN32
    const int result = _close(entry->second);
#else
    const int result = ::close(entry->second);
#endif
    impl_->descriptors.erase(entry);
    if (result != 0) {
        error = "native file close failed";
        return false;
    }
    error.clear();
    return true;
}

struct SdlHostRuntime::Impl {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* framebuffer = nullptr;
    std::uint32_t framebuffer_width = 0u;
    std::uint32_t framebuffer_height = 0u;
    SDL_AudioStream* audio = nullptr;
    bool initialized = false;
    bool closed = false;
};

SdlHostRuntime::SdlHostRuntime()
    : impl_(new Impl{})
{
}

SdlHostRuntime::~SdlHostRuntime()
{
    shutdown();
    delete impl_;
}

bool SdlHostRuntime::initialize(
    const std::string& title,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (impl_->initialized) {
        error.clear();
        return true;
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD |
                  SDL_INIT_EVENTS)) {
        error = "cannot initialize SDL host runtime: " +
            std::string(SDL_GetError());
        return false;
    }
    if (!SDL_SetHint(SDL_HINT_RENDER_DRIVER, "vulkan")) {
        error = "cannot require the Vulkan SDL renderer";
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer(
            title.c_str(),
            static_cast<int>(width),
            static_cast<int>(height),
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN,
            &window,
            &renderer)) {
        error = "cannot create SDL host window: " +
            std::string(SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }
    if (std::strcmp(SDL_GetRendererName(renderer), "vulkan") != 0) {
        error = "SDL selected a non-Vulkan renderer";
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }
    impl_->window = window;
    impl_->renderer = renderer;
    impl_->framebuffer = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_TEXTUREACCESS_STREAMING,
        1024,
        512);
    impl_->framebuffer_width = 1024u;
    impl_->framebuffer_height = 512u;
    if (impl_->framebuffer == nullptr) {
        error = "cannot create framebuffer texture: " +
            std::string(SDL_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        impl_->window = nullptr;
        impl_->renderer = nullptr;
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }

    SDL_AudioSpec spec{};
    spec.freq = 44100;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    impl_->audio = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
        &spec,
        nullptr,
        nullptr);
    if (impl_->audio == nullptr) {
        error = "cannot open SDL audio stream: " +
            std::string(SDL_GetError());
        SDL_DestroyTexture(impl_->framebuffer);
        SDL_DestroyRenderer(impl_->renderer);
        SDL_DestroyWindow(impl_->window);
        impl_->framebuffer = nullptr;
        impl_->renderer = nullptr;
        impl_->window = nullptr;
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
        return false;
    }

    impl_->initialized = true;
    impl_->closed = false;
    error.clear();
    return true;
}

bool SdlHostRuntime::poll_events(std::string& error)
{
    if (!impl_->initialized) {
        error = "SDL host runtime is not initialized";
        return false;
    }
    SDL_PumpEvents();
    std::array<SDL_Event, 128u> events{};
    const int count = SDL_PeepEvents(
        events.data(),
        static_cast<int>(events.size()),
        SDL_PEEKEVENT,
        SDL_EVENT_FIRST,
        SDL_EVENT_LAST);
    for (int index = 0; index < count; ++index) {
        if (events[index].type == SDL_EVENT_QUIT) {
            impl_->closed = true;
        }
    }
    error.clear();
    return true;
}

bool SdlHostRuntime::should_close() const
{
    return impl_->closed;
}

bool SdlHostRuntime::present_framebuffer(
    const std::uint32_t* pixels,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (!impl_->initialized || impl_->renderer == nullptr ||
        impl_->framebuffer == nullptr) {
        error = "SDL framebuffer runtime is not initialized";
        return false;
    }
    if (pixels == nullptr) {
        error = "SDL framebuffer pixels are null";
        return false;
    }
    if (width != impl_->framebuffer_width ||
        height != impl_->framebuffer_height) {
        SDL_Texture* replacement = SDL_CreateTexture(
            impl_->renderer,
            SDL_PIXELFORMAT_ABGR8888,
            SDL_TEXTUREACCESS_STREAMING,
            static_cast<int>(width),
            static_cast<int>(height));
        if (replacement == nullptr) {
            error = "cannot resize framebuffer texture: " +
                std::string(SDL_GetError());
            return false;
        }
        SDL_DestroyTexture(impl_->framebuffer);
        impl_->framebuffer = replacement;
        impl_->framebuffer_width = width;
        impl_->framebuffer_height = height;
    }
    if (!SDL_UpdateTexture(
            impl_->framebuffer,
            nullptr,
            pixels,
            static_cast<int>(width * sizeof(std::uint32_t)))) {
        error = "cannot update framebuffer texture: " +
            std::string(SDL_GetError());
        return false;
    }
    if (!SDL_RenderClear(impl_->renderer)) {
        error = "cannot clear SDL framebuffer: " +
            std::string(SDL_GetError());
        return false;
    }
    if (!SDL_RenderTexture(
            impl_->renderer,
            impl_->framebuffer,
            nullptr,
            nullptr)) {
        error = "cannot render SDL framebuffer: " +
            std::string(SDL_GetError());
        return false;
    }
    if (!SDL_RenderPresent(impl_->renderer)) {
        error = "cannot present SDL framebuffer: " +
            std::string(SDL_GetError());
        return false;
    }
    (void)height;
    error.clear();
    return true;
}

bool SdlHostRuntime::set_window_title(
    const std::string& title,
    std::string& error)
{
    if (!impl_->initialized || impl_->window == nullptr) {
        error = "SDL window is not initialized";
        return false;
    }
    if (!SDL_SetWindowTitle(impl_->window, title.c_str())) {
        error = "cannot set SDL window title: " +
            std::string(SDL_GetError());
        return false;
    }
    error.clear();
    return true;
}

bool SdlHostRuntime::queue_audio(
    const std::int16_t* samples,
    std::size_t sample_count,
    std::string& error)
{
    if (!impl_->initialized || impl_->audio == nullptr) {
        error = "SDL audio runtime is not initialized";
        return false;
    }
    if (samples == nullptr && sample_count != 0) {
        error = "SDL audio samples are null";
        return false;
    }
    if (sample_count == 0) {
        error.clear();
        return true;
    }
    if (!SDL_PutAudioStreamData(
            impl_->audio,
            samples,
            static_cast<int>(sample_count * sizeof(std::int16_t)))) {
        error = "cannot queue SDL audio samples: " +
            std::string(SDL_GetError());
        return false;
    }
    SDL_ResumeAudioStreamDevice(impl_->audio);
    error.clear();
    return true;
}

void SdlHostRuntime::shutdown()
{
    if (impl_ == nullptr) return;
    if (impl_->audio != nullptr) {
        SDL_DestroyAudioStream(impl_->audio);
        impl_->audio = nullptr;
    }
    if (impl_->framebuffer != nullptr) {
        SDL_DestroyTexture(impl_->framebuffer);
        impl_->framebuffer = nullptr;
    }
    if (impl_->renderer != nullptr) {
        SDL_DestroyRenderer(impl_->renderer);
        impl_->renderer = nullptr;
    }
    if (impl_->window != nullptr) {
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
    }
    if (impl_->initialized) {
        SDL_Quit();
        impl_->initialized = false;
    }
}

struct NativeHostLoopRuntime::Impl {
    SdlHostRuntime host;
    SdlInputRuntime input;
    NativeFileRuntime files;
    MemoryCardRuntime memory_card;
    DiscImageRuntime disc;
    VulkanSwapchainRuntime vulkan;
    std::array<std::uint32_t, 0x200u> spu_registers{};
    std::vector<std::int16_t> spu_output;
    std::vector<std::uint32_t> gpu_vram;
    NativeMediaRuntime devices;
    Ps1InputState input_state;
    std::vector<std::uint8_t> controller_rx;
    std::size_t controller_rx_read = 0;
    std::uint32_t joy_mode = 0;
    std::set<int> guest_file_handles;
    std::uint16_t joy_control = 0;
    std::uint16_t joy_baud = 0;
    std::uint8_t cd_status_index = 0;
    std::uint8_t cd_irq = 0;
    std::uint8_t cd_mode = 0;
    std::uint32_t cd_lba = 0;
    std::uint8_t cd_parameter_fifo[16]{};
    std::size_t cd_parameter_count = 0;
    std::vector<std::uint8_t> cd_response;
    std::size_t cd_response_read = 0;
    bool cd_read_active = false;
    bool initialized = false;
    bool headless = false;
    bool external_framebuffer = false;
    bool trace_viewport = false;
    bool headless_closed = false;
    std::uint32_t headless_frames = 0;
    std::uint32_t frame_count = 0;
    std::uint32_t presented_frames = 0;
    std::uint32_t changed_frames = 0;
    std::uint64_t presented_frame_checksum = 2166136261u;
    std::uint32_t vblank_count = 0;
    std::uint64_t queued_audio_samples = 0;
    std::chrono::steady_clock::time_point last_frame_time{};
    std::string window_title;
    std::chrono::steady_clock::time_point fps_window_start{};
    std::uint32_t fps_window_frames = 0;

    bool record_presented_frame(std::string& error)
    {
        std::uint64_t checksum = 1469598103934665603u;
        for (std::uint32_t pixel : gpu_vram) {
            checksum ^= pixel;
            checksum *= 1099511628211u;
        }
        if (presented_frames > 1u && checksum != presented_frame_checksum) ++changed_frames;
        presented_frame_checksum = checksum;
        if (trace_viewport) {
            std::fprintf(stderr, "runtime_viewport_checksum=0x%08x\n",
                         static_cast<unsigned>(checksum));
        }
        if (headless) {
            error.clear();
            return true;
        }
        ++fps_window_frames;
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - fps_window_start).count();
        if (elapsed_ms < 1000) {
            error.clear();
            return true;
        }
        const std::uint64_t fps =
            static_cast<std::uint64_t>(fps_window_frames) * 1000u /
            static_cast<std::uint64_t>(elapsed_ms);
        fps_window_start = now;
        fps_window_frames = 0;
        return host.set_window_title(
            window_title + " (" + std::to_string(fps) + " FPS)",
            error);
    }
};

static bool open_configured_disc(
    DiscImageRuntime& disc,
    std::string& error)
{
    const std::string raw_track =
        environment_value("ANYPS1_CD_RAW_TRACK");
    if (!raw_track.empty()) {
        return disc.open_disc(raw_track, true, error);
    }
    const std::string disc_image =
        environment_value("ANYPS1_DISC_IMAGE");
    if (!disc_image.empty()) {
        return disc.open_disc(disc_image, false, error);
    }
    unsigned disc_number = 1u;
    const std::string selected =
        environment_value("ANYPS1_DISC_NUMBER");
    if (!selected.empty()) {
        try {
            disc_number = std::stoul(selected);
        } catch (const std::exception&) {
            error = "invalid ANYPS1_DISC_NUMBER";
            return false;
        }
    }
    const std::string directory = "disc" + std::to_string(disc_number);
    std::vector<std::filesystem::path> roots{
        std::filesystem::current_path(),
    };
#if defined(_WIN32)
    std::array<char, 4096u> executable_path{};
    const unsigned long executable_length = ::GetModuleFileNameA(
        nullptr,
        executable_path.data(),
        static_cast<unsigned long>(executable_path.size()));
    if (executable_length > 0u &&
        executable_length < executable_path.size()) {
        roots.push_back(
            std::filesystem::path(
                std::string(
                    executable_path.data(),
                    static_cast<std::size_t>(executable_length)))
                .parent_path());
    }
#else
    std::array<char, 4096u> executable_path{};
    const ssize_t executable_length =
        ::readlink(
            "/proc/self/exe",
            executable_path.data(),
            executable_path.size() - 1u);
    if (executable_length > 0) {
        roots.push_back(
            std::filesystem::path(
                std::string(
                    executable_path.data(),
                    static_cast<std::size_t>(executable_length)))
                .parent_path());
    }
#endif
    std::vector<std::pair<std::filesystem::path, bool>> candidates;
    for (const auto& root : roots) {
        candidates.emplace_back(
            root / "game.anyps1" / directory / "disc.bin", true);
        candidates.emplace_back(root / directory / "disc.bin", true);
        candidates.emplace_back(root / "disc.bin", false);
    }
    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate.first)) {
            return disc.open_disc(candidate.first.string(), candidate.second, error);
        }
    }
    error.clear();
    return true;
}

NativeHostLoopRuntime::NativeHostLoopRuntime()
    : impl_(new Impl{})
{
}

NativeHostLoopRuntime::~NativeHostLoopRuntime()
{
    shutdown();
    delete impl_;
}

bool NativeHostLoopRuntime::initialize(
    const std::string& title,
    std::uint32_t width,
    std::uint32_t height,
    const std::string& input_config_path,
    std::string& error)
{
    if (impl_->initialized) {
        error.clear();
        return true;
    }
    impl_->trace_viewport = !environment_value("ANYPS1_TRACE_VIEWPORT").empty();
    impl_->devices.cd_port.enable = CdStatusPort::executable_entry_enable;
    if (!environment_value("ANYPS1_TEST_HEADLESS").empty()) {
        impl_->headless = true;
        impl_->gpu_vram.assign(1024u * 512u, 0u);
        impl_->last_frame_time = std::chrono::steady_clock::now();
        std::string storage_error;
        if (!open_configured_disc(impl_->disc, storage_error)) {
            error = storage_error;
            return false;
        }
        impl_->initialized = true;
        error.clear();
        return true;
    }
#if !defined(_WIN32)
    if (environment_value("DISPLAY").empty() &&
        environment_value("WAYLAND_DISPLAY").empty()) {
        impl_->headless = true;
        impl_->gpu_vram.assign(1024u * 512u, 0u);
        impl_->last_frame_time = std::chrono::steady_clock::now();
        std::string storage_error;
        if (!open_configured_disc(impl_->disc, storage_error)) {
            error = storage_error;
            return false;
        }
        impl_->initialized = true;
        error.clear();
        return true;
    }
#endif
    if (!impl_->host.initialize(title, width, height, error)) {
        return false;
    }
    const InputConfig input_config =
        load_input_config_or_default(input_config_path, error);
    if (!impl_->input.initialize(input_config, error)) {
        impl_->host.shutdown();
        return false;
    }
    std::string card1_path =
        environment_value("ANYPS1_MEMORY_CARD_1");
    std::string card2_path =
        environment_value("ANYPS1_MEMORY_CARD_2");
    if (card1_path.empty()) card1_path = "anyps1-card1.mcd";
    if (card2_path.empty()) card2_path = "anyps1-card2.mcd";
    std::string storage_error;
    impl_->memory_card.open_slot(0, card1_path, storage_error);
    impl_->memory_card.open_slot(1, card2_path, storage_error);
    if (!open_configured_disc(impl_->disc, storage_error)) {
        impl_->host.shutdown();
        impl_->input.shutdown();
        error = storage_error;
        return false;
    }
    impl_->gpu_vram.assign(1024u * 512u, 0u);
    impl_->initialized = true;
    impl_->last_frame_time = std::chrono::steady_clock::now();
    impl_->fps_window_start = impl_->last_frame_time;
    impl_->window_title = title;
    if (!impl_->headless) {
        std::string presentation_error;
        (void)impl_->host.present_framebuffer(
            impl_->gpu_vram.data(),
            1024u,
            512u,
            presentation_error);
    }
    error.clear();
    return true;
}

bool NativeHostLoopRuntime::poll(Ps1InputState& input, std::string& error)
{
    if (!impl_->initialized) {
        error = "native host loop runtime is not initialized";
        return false;
    }
    if (impl_->headless) {
        impl_->input_state = input;
        ++impl_->headless_frames;
        ++impl_->frame_count;
        ++impl_->presented_frames;
        const bool press_cross =
            impl_->headless &&
            environment_value("ANYPS1_TEST_PRESS_CROSS").empty() == false;
        if (press_cross && impl_->headless_frames < 300u) {
            impl_->input_state.buttons &= ~(1u << 14u);
        } else {
            impl_->input_state.buttons |= (1u << 14u);
        }
        if (impl_->headless_frames >=
            (press_cross ? 600u : 1u)) {
            impl_->headless_closed = true;
        }
        error.clear();
        return true;
    }
    if (!impl_->host.poll_events(error)) return false;
    if (impl_->host.should_close()) {
        error.clear();
        return true;
    }
    if (!impl_->input.poll(input, error)) return false;
    impl_->input_state = input;
    if (impl_->external_framebuffer) {
        error.clear();
        return true;
    }
    impl_->gpu_vram.assign(1024u * 512u, 0u);
    impl_->devices.render_framebuffer(
        impl_->gpu_vram.data(), 1024u, 512u);
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now - impl_->last_frame_time);
    if (elapsed.count() >= 16) {
        std::string presentation_error;
        if (!impl_->host.present_framebuffer(
                impl_->gpu_vram.data(),
                1024u,
                512u,
                presentation_error)) {
            error = presentation_error;
            return false;
        }
        ++impl_->frame_count;
        ++impl_->presented_frames;
        impl_->last_frame_time = now;
        if (!impl_->record_presented_frame(presentation_error)) {
            error = presentation_error;
            return false;
        }
    }
    return true;
}

bool NativeHostLoopRuntime::present_framebuffer(
    const std::uint32_t* pixels,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    if (!impl_->initialized) {
        error = "native host loop runtime is not initialized";
        return false;
    }
    if (impl_->headless) {
        if (pixels == nullptr) {
            error = "SDL framebuffer pixels are null";
            return false;
        }
        const std::size_t pixel_count =
            std::min<std::size_t>(
                impl_->gpu_vram.size(),
                static_cast<std::size_t>(width) *
                    static_cast<std::size_t>(height));
        std::copy(
            pixels,
            pixels + pixel_count,
            impl_->gpu_vram.data());
        ++impl_->presented_frames;
        ++impl_->frame_count;
        return impl_->record_presented_frame(error);
    }
    if (!impl_->host.present_framebuffer(
            pixels, width, height, error)) {
        return false;
    }
    ++impl_->presented_frames;
    ++impl_->frame_count;
    return impl_->record_presented_frame(error);
}

void NativeHostLoopRuntime::set_external_framebuffer(bool enabled)
{
    impl_->external_framebuffer = enabled;
}

bool NativeHostLoopRuntime::queue_audio(
    const std::int16_t* samples,
    std::size_t sample_count,
    std::string& error)
{
    if (!impl_->initialized) {
        error = "native host loop runtime is not initialized";
        return false;
    }
    if (impl_->headless) {
        if (samples == nullptr && sample_count != 0) {
            error = "SDL audio samples are null";
            return false;
        }
        impl_->queued_audio_samples += sample_count;
        error.clear();
        return true;
    }
    if (!impl_->host.queue_audio(samples, sample_count, error)) {
        return false;
    }
    impl_->queued_audio_samples += sample_count;
    return true;
}

bool NativeHostLoopRuntime::should_close() const
{
    if (impl_->headless_closed) return true;
    return impl_->initialized && impl_->host.should_close();
}

bool NativeHostLoopRuntime::open_memory_card(
    int slot,
    const std::string& file_path,
    std::string& error)
{
    return impl_->memory_card.open_slot(slot, file_path, error);
}

bool NativeHostLoopRuntime::read_memory_card(
    int slot,
    std::uint32_t block,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    return impl_->memory_card.read_block(slot, block, data, size, error);
}

bool NativeHostLoopRuntime::write_memory_card(
    int slot,
    std::uint32_t block,
    const std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    return impl_->memory_card.write_block(slot, block, data, size, error);
}

void NativeHostLoopRuntime::close_memory_card(int slot)
{
    impl_->memory_card.close_slot(slot);
}

static bool resolve_guest_file_path(
    const std::uint32_t* ram,
    std::uint32_t address,
    std::string& path)
{
    address &= 0x1FFFFFFFu;
    if (ram == nullptr || address >= 0x00200000u) return false;
    const auto* bytes =
        reinterpret_cast<const std::uint8_t*>(ram);
    std::string raw;
    for (std::uint32_t index = 0u;
         address + index < 0x00200000u && index < 4096u;
         ++index) {
        const char character =
            static_cast<char>(bytes[address + index]);
        if (character == '\0') break;
        raw.push_back(character);
    }
    if (raw.empty() || raw.size() == 4096u) return false;
    const auto starts_with = [](const std::string& text,
                                const char* prefix) {
        std::size_t index = 0u;
        for (; prefix[index] != '\0'; ++index) {
            if (index >= text.size() ||
                std::tolower(static_cast<unsigned char>(text[index])) !=
                    static_cast<unsigned char>(prefix[index])) {
                return false;
            }
        }
        return true;
    };
    if (starts_with(raw, "sim:")) {
        raw.erase(0u, 4u);
    } else if (starts_with(raw, "cdrom:")) {
        raw.erase(0u, 6u);
    } else {
        return false;
    }
    for (char& character : raw) {
        if (character == '\\') character = '/';
    }
    while (!raw.empty() && raw.front() == '/') raw.erase(raw.begin());
    if (raw.size() >= 2u && raw[1] == ':') raw.erase(0u, 2u);
    while (!raw.empty() && raw.front() == '/') raw.erase(raw.begin());
    const std::size_t version = raw.find(';');
    if (version != std::string::npos) raw.resize(version);
    std::replace(raw.begin(), raw.end(), ':', '/');
    path = raw;
    return !path.empty();
}

static std::string resolve_case_insensitive_file(const std::string& path)
{
    std::filesystem::path candidate(path);
    if (std::filesystem::is_regular_file(candidate)) {
        return candidate.string();
    }
    const std::string filename = candidate.filename().string();
    unsigned disc_number = 1u;
    const std::string selected =
        environment_value("ANYPS1_DISC_NUMBER");
    try {
        if (!selected.empty()) disc_number = std::stoul(selected);
    } catch (const std::exception&) {
        disc_number = 1u;
    }
    const std::string disc_directory =
        "disc" + std::to_string(disc_number);
    std::vector<std::filesystem::path> roots = {
        std::filesystem::current_path(),
        std::filesystem::current_path() / "game.anyps1" /
            disc_directory,
        std::filesystem::current_path() / "game.anyps1" /
            disc_directory / candidate.parent_path(),
        std::filesystem::current_path() / disc_directory,
        std::filesystem::current_path() / disc_directory /
            candidate.parent_path(),
        std::filesystem::current_path() / candidate.parent_path(),
        std::filesystem::current_path() / "bin",
    };
#if defined(_WIN32)
    std::array<char, 4096u> executable_path{};
    const unsigned long executable_length = ::GetModuleFileNameA(
        nullptr,
        executable_path.data(),
        static_cast<unsigned long>(executable_path.size()));
    if (executable_length > 0u &&
        executable_length < executable_path.size()) {
        const std::filesystem::path executable_directory =
            std::filesystem::path(
                std::string(
                    executable_path.data(),
                    static_cast<std::size_t>(executable_length)))
                .parent_path();
        roots.push_back(
            executable_directory / "game.anyps1" / disc_directory);
        roots.push_back(
            executable_directory / "game.anyps1" / disc_directory /
            candidate.parent_path());
        roots.push_back(executable_directory / disc_directory);
        roots.push_back(
            executable_directory / disc_directory /
            candidate.parent_path());
        roots.push_back(executable_directory);
    }
#else
    std::array<char, 4096u> executable_path{};
    const ssize_t executable_length =
        ::readlink(
            "/proc/self/exe",
            executable_path.data(),
            executable_path.size() - 1u);
    if (executable_length > 0) {
        const std::filesystem::path executable_directory =
            std::filesystem::path(
                std::string(
                    executable_path.data(),
                    static_cast<std::size_t>(executable_length)))
                .parent_path();
        roots.push_back(
            executable_directory / "game.anyps1" / disc_directory);
        roots.push_back(
            executable_directory / "game.anyps1" / disc_directory /
            candidate.parent_path());
        roots.push_back(executable_directory / disc_directory);
        roots.push_back(
            executable_directory / disc_directory /
            candidate.parent_path());
        roots.push_back(executable_directory);
    }
#endif
    for (const std::filesystem::path& root : roots) {
        std::error_code filesystem_error;
        std::filesystem::directory_iterator iterator(
            root, filesystem_error);
        const std::filesystem::directory_iterator end;
        if (filesystem_error) continue;
        for (; iterator != end; iterator.increment(filesystem_error)) {
            if (filesystem_error) break;
            const auto& entry = *iterator;
            if (!entry.is_regular_file(filesystem_error)) {
                if (filesystem_error) break;
                continue;
            }
            const std::string entry_name = entry.path().filename().string();
            if (std::equal(
                    entry_name.begin(),
                    entry_name.end(),
                    filename.begin(),
                    filename.end(),
                    [](char left, char right) {
                        return std::tolower(
                                   static_cast<unsigned char>(left)) ==
                               std::tolower(
                                   static_cast<unsigned char>(right));
                    })) {
                return entry.path().string();
            }
        }
    }
    return path;
}

int NativeHostLoopRuntime::open_guest_file(
    const std::uint32_t* ram,
    std::uint32_t address,
    bool write)
{
    std::string path;
    if (!resolve_guest_file_path(ram, address, path)) return -2;
    path = resolve_case_insensitive_file(path);
    std::string error;
    const int handle =
        impl_->files.open(path, write, false, error);
    if (handle >= 0) impl_->guest_file_handles.insert(handle);
    return handle;
}

int NativeHostLoopRuntime::load_guest_executable(
    std::uint32_t* ram,
    std::uint32_t address,
    std::uint32_t stack_base,
    std::uint32_t stack_offset,
    std::uint32_t* entry,
    std::uint32_t* gp,
    std::uint32_t* sp)
{
    std::string path;
    if (ram == nullptr || entry == nullptr || gp == nullptr || sp == nullptr ||
        !resolve_guest_file_path(ram, address, path)) {
        return -2;
    }
    path = resolve_case_insensitive_file(path);
    std::ifstream executable(path, std::ios::binary);
    if (!executable) return -1;
    std::array<std::uint8_t, PSX_HEADER_SIZE> header{};
    executable.read(
        reinterpret_cast<char*>(header.data()),
        static_cast<std::streamsize>(header.size()));
    if (executable.gcount() !=
            static_cast<std::streamsize>(header.size()) ||
        std::memcmp(header.data(), "PS-X EXE", 8u) != 0) {
        return -1;
    }
    const auto read_header_u32 = [&](std::size_t offset) {
        return static_cast<std::uint32_t>(header[offset]) |
               (static_cast<std::uint32_t>(header[offset + 1u]) << 8) |
               (static_cast<std::uint32_t>(header[offset + 2u]) << 16) |
               (static_cast<std::uint32_t>(header[offset + 3u]) << 24);
    };
    *entry = read_header_u32(0x10u);
    *gp = read_header_u32(0x14u);
    const std::uint32_t load =
        read_header_u32(0x18u) & 0x1FFFFFFFu;
    const std::uint32_t size = read_header_u32(0x1Cu);
    const std::uint32_t header_sp =
        read_header_u32(0x30u) + read_header_u32(0x34u);
    *sp = stack_base != 0u ? stack_base + stack_offset : header_sp;
    if (size == 0u || size % 4u != 0u ||
        load >= 0x00200000u || size > 0x00200000u - load ||
        *entry < (load | 0x80000000u) ||
        *entry >= (load | 0x80000000u) + size ||
        (*entry & 3u) != 0u) {
        return -1;
    }
    executable.read(
        reinterpret_cast<char*>(
            reinterpret_cast<std::uint8_t*>(ram) + load),
        static_cast<std::streamsize>(size));
    return executable.gcount() ==
            static_cast<std::streamsize>(size)
        ? 0
        : -1;
}

int NativeHostLoopRuntime::read_guest_file(
    int handle,
    std::uint32_t* ram,
    std::uint32_t address,
    std::size_t size)
{
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    address &= 0x1FFFFFFFu;
    if (ram == nullptr || address >= 0x00200000u ||
        size > 0x00200000u - address) {
        return -1;
    }
    std::string error;
    return impl_->files.read(
        handle,
        reinterpret_cast<std::uint8_t*>(ram) + address,
        size,
        error);
}

int NativeHostLoopRuntime::write_guest_file(
    int handle,
    const std::uint32_t* ram,
    std::uint32_t address,
    std::size_t size)
{
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    address &= 0x1FFFFFFFu;
    if (ram == nullptr || address >= 0x00200000u ||
        size > 0x00200000u - address) {
        return -1;
    }
    std::string error;
    return impl_->files.write(
        handle,
        reinterpret_cast<const std::uint8_t*>(ram) + address,
        size,
        error);
}

long NativeHostLoopRuntime::seek_guest_file(
    int handle,
    long offset,
    int origin)
{
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    std::string error;
    return impl_->files.seek(handle, offset, origin, error);
}

int NativeHostLoopRuntime::close_guest_file(int handle)
{
    if (impl_->guest_file_handles.find(handle) ==
        impl_->guest_file_handles.end()) {
        return -2;
    }
    std::string error;
    const bool result = impl_->files.close(handle, error);
    impl_->guest_file_handles.erase(handle);
    return result ? 0 : -1;
}

bool NativeHostLoopRuntime::open_disc(
    const std::string& bin_path,
    bool mode2,
    std::string& error)
{
    return impl_->disc.open_disc(bin_path, mode2, error);
}

bool NativeHostLoopRuntime::read_disc(
    std::uint32_t lba,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    return impl_->disc.read_sector(lba, data, size, error);
}

void NativeHostLoopRuntime::close_disc()
{
    impl_->disc.close_disc();
}

std::string NativeHostLoopRuntime::structured_exit_log(
    HostExitCode code) const
{
    return host_exit_log(code);
}

std::uint32_t NativeHostLoopRuntime::controller_state() const
{
    return impl_->initialized
        ? static_cast<std::uint32_t>(impl_->input_state.buttons)
        : 0xFFFFu;
}


void NativeHostLoopRuntime::set_controller_state(std::uint32_t buttons)
{
    impl_->devices.set_controller_state(buttons);
    impl_->input_state.buttons =
        static_cast<std::uint16_t>(buttons);
}

std::uint32_t NativeHostLoopRuntime::read(std::uint32_t address)
{
    return address >= 0x1F801C00u && address < 0x1F801E00u
        ? spu_read(address)
        : mmio_read(address);
}

int NativeHostLoopRuntime::write(std::uint32_t address, std::uint32_t value)
{
    if (address >= 0x1F801C00u && address < 0x1F801E00u) {
        return spu_write(address, value);
    }
    return mmio_write(address, value, nullptr);
}

int NativeHostLoopRuntime::spu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    impl_->spu_registers[(address & 0x1FFFu) & 0x1FFu] = value;
    return impl_->devices.spu_write(address, value);
}

std::uint32_t NativeHostLoopRuntime::spu_read(std::uint32_t address)
{
    impl_->spu_registers[(address & 0x1FFFu) & 0x1FFu] =
        impl_->devices.spu_read(address);
    return impl_->spu_registers[(address & 0x1FFFu) & 0x1FFu];
}

int NativeHostLoopRuntime::gpu_write(
    std::uint32_t address,
    std::uint32_t value)
{
    return impl_->devices.gpu_write(address, value);
}

std::uint32_t NativeHostLoopRuntime::mmio_read(std::uint32_t address)
{
    return address >= 0x1F801C00u && address < 0x1F801E00u
        ? spu_read(address)
        : impl_->devices.read(address);
}

int NativeHostLoopRuntime::mmio_write(
    std::uint32_t address,
    std::uint32_t value,
    const std::uint32_t* ram)
{
    if (address >= 0x1F801C00u && address < 0x1F801E00u) {
        return spu_write(address, value);
    }
    if (address == 0x1F801801u && impl_->devices.cd_port.index == 0u) {
        const std::uint32_t command = value & 0xFFu;
        const int status = impl_->devices.write(address, value);
        if (!status) {
            if (command == 0x06u || command == 0x15u) {
                impl_->cd_read_active = true;
                impl_->cd_lba = impl_->devices.cd_port.next_lba;
            } else if (command == 0x08u || command == 0x09u) {
                impl_->cd_read_active = false;
            }
        }
        return status;
    }
    return impl_->devices.write(address, value, ram);
}

int NativeHostLoopRuntime::tick(std::uint32_t cycles)
{
    if (!impl_->initialized) return 18;
    impl_->devices.set_controller_state(
        static_cast<std::uint32_t>(impl_->input_state.buttons));
    impl_->devices.tick(cycles);
    if (impl_->devices.cd_port.reading) {
        const std::uint32_t staged_lba =
            impl_->devices.cd_port.next_lba;
        std::string disc_error;
        const int cd_status =
            impl_->devices.cd_port.advance_read(
                impl_->devices.interrupt_status,
                [&](std::uint32_t lba,
                    std::uint8_t* data,
                    unsigned size) {
                    return impl_->disc.read_sector(
                        lba, data, size, disc_error);
                });
        if (cd_status != 0) {
            std::fprintf(
                stderr,
                "runtime_cd_read_error=%s\n",
                disc_error.empty() ? "CD state rejected read" :
                                     disc_error.c_str());
            impl_->disc.close_disc();
            return cd_status;
        }
        if (impl_->devices.cd_port.next_lba != staged_lba &&
            impl_->disc.is_open() &&
            impl_->disc.is_mode2()) {
            impl_->cd_lba = staged_lba;
            std::array<std::uint8_t, 2352u> sector{};
            const std::size_t disc_sector_size =
                impl_->disc.sector_size();
            if (impl_->disc.read_sector(
                    impl_->cd_lba,
                    sector.data(),
                    disc_sector_size,
                    disc_error)) {
                std::int16_t left[735]{};
                std::int16_t right[735]{};
                const bool xa_sector =
                    sector[15] == 2u &&
                    (sector[18] & 4u) != 0u &&
                    sector[12] >= 1u &&
                    sector[12] <= 2u;
                const bool raw_sync =
                    disc_sector_size == 2352u &&
                    sector[0] == 0u &&
                    std::all_of(
                        sector.begin() + 1u,
                        sector.begin() + 11u,
                        [](std::uint8_t byte) {
                            return byte == 0xffu;
                        }) &&
                    sector[11] == 0u;
                std::size_t frame_count = 0u;
                if (xa_sector) {
                    impl_->devices.note_xa_sector();
                    XaAudioFormat format{};
                    const std::size_t decoded_frames =
                        decode_xa_adpcm_sector(
                            sector.data(),
                            sector.size(),
                            left,
                            right,
                            735u,
                            format);
                    frame_count = resample_audio_stereo(
                        left,
                        right,
                        decoded_frames,
                        format.sample_rate,
                        44100u,
                        735u);
                } else if (disc_sector_size == 2352u &&
                           !raw_sync) {
                    impl_->devices.note_cd_da_sector();
                    frame_count = disc_sector_size / 4u;
                    if (frame_count > 735u) frame_count = 735u;
                    for (std::size_t frame = 0u;
                         frame < frame_count;
                         ++frame) {
                        const std::size_t offset = frame * 4u;
                        left[frame] = static_cast<std::int16_t>(
                            sector[offset] |
                            (sector[offset + 1u] << 8));
                        right[frame] = static_cast<std::int16_t>(
                            sector[offset + 2u] |
                            (sector[offset + 3u] << 8));
                    }
                }
                impl_->devices.submit_cd_audio(
                    left, right, frame_count);
                ++impl_->cd_lba;
            }
        }
    }
    constexpr std::size_t audio_frames = 735u;
    std::array<std::int16_t, audio_frames> left_samples{};
    std::array<std::int16_t, audio_frames> right_samples{};
    const std::uint32_t audio_peak =
        impl_->devices.mix_spu(
            left_samples.data(),
            right_samples.data(),
            audio_frames);
    if (audio_peak != 0u) {
        impl_->spu_output.assign(audio_frames * 2u, 0);
        for (std::size_t frame = 0; frame < audio_frames; ++frame) {
            impl_->spu_output[frame * 2u] = left_samples[frame];
            impl_->spu_output[frame * 2u + 1u] = right_samples[frame];
        }
        std::string audio_error;
        if (!queue_audio(
                impl_->spu_output.data(),
                impl_->spu_output.size(),
                audio_error)) {
            return 18;
        }
    }
    if (impl_->external_framebuffer) {
        if (!impl_->headless) {
            std::string host_error;
            if (!impl_->host.poll_events(host_error)) return 18;
            Ps1InputState input;
            if (!impl_->input.poll(input, host_error)) return 18;
            impl_->input_state = input;
            impl_->devices.set_controller_state(
                static_cast<std::uint32_t>(impl_->input_state.buttons));
        }
        impl_->vblank_count += cycles / 1024u;
        return should_close() ? 1 : 0;
    }
    impl_->gpu_vram.assign(1024u * 512u, 0u);
    impl_->devices.render_framebuffer(
        impl_->gpu_vram.data(), 1024u, 512u);
    if (impl_->headless) {
        ++impl_->frame_count;
        ++impl_->presented_frames;
        std::string presentation_error;
        if (!impl_->record_presented_frame(presentation_error)) return 18;
    } else {
        std::string host_error;
        if (!impl_->host.poll_events(host_error)) return 18;
        Ps1InputState input;
        if (!impl_->input.poll(input, host_error)) return 18;
        impl_->input_state = input;
        impl_->devices.set_controller_state(
            static_cast<std::uint32_t>(impl_->input_state.buttons));
        std::string presentation_error;
        if (!impl_->host.present_framebuffer(
                impl_->gpu_vram.data(),
                1024u,
                512u,
                presentation_error)) {
            return 18;
        }
        ++impl_->frame_count;
        ++impl_->presented_frames;
        if (!impl_->record_presented_frame(presentation_error)) return 18;
    }
    impl_->vblank_count += cycles / 1024u;
    return should_close() ? 1 : 0;
}

std::uint32_t NativeHostLoopRuntime::frame_count() const
{
    return impl_->frame_count;
}

std::uint32_t NativeHostLoopRuntime::presented_frame_count() const
{
    return impl_->presented_frames;
}

std::uint32_t NativeHostLoopRuntime::changed_frame_count() const
{
    return impl_->changed_frames;
}

std::uint64_t NativeHostLoopRuntime::presented_frame_checksum() const
{
    return impl_->presented_frame_checksum;
}

std::uint32_t NativeHostLoopRuntime::vblank_count() const
{
    return impl_->vblank_count;
}

std::uint64_t NativeHostLoopRuntime::queued_audio_samples() const
{
    return impl_->queued_audio_samples;
}

std::uint32_t NativeHostLoopRuntime::gpu_command_count() const
{
    return impl_->devices.gpu_command_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_polygon_count() const
{
    return impl_->devices.gpu_polygon_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_rectangle_count() const
{
    return impl_->devices.gpu_rectangle_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_transfer_count() const
{
    return impl_->devices.gpu_transfer_count_value();
}

std::uint32_t NativeHostLoopRuntime::gp1_command_count() const
{
    return impl_->devices.gp1_command_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_dma_block_words() const
{
    return impl_->devices.gpu_dma_block_words_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_dma_linked_nodes() const
{
    return impl_->devices.gpu_dma_linked_nodes_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_vram_nonzero() const
{
    return impl_->devices.gpu_vram_nonzero_value();
}

std::uint64_t NativeHostLoopRuntime::gpu_vram_checksum() const
{
    return impl_->devices.gpu_vram_checksum_value();
}

std::uint32_t NativeHostLoopRuntime::dma_write_count() const
{
    return impl_->devices.dma_write_count_value();
}

std::uint32_t NativeHostLoopRuntime::gpu_vram_write_count() const
{
    return impl_->devices.gpu_vram_write_count_value();
}

std::uint32_t NativeHostLoopRuntime::spu_write_count() const
{
    return impl_->devices.spu_write_count_value();
}

std::uint32_t NativeHostLoopRuntime::cd_write_count() const
{
    return impl_->devices.cd_write_count_value();
}

std::uint64_t NativeHostLoopRuntime::audio_output_frame_count() const
{
    return impl_->devices.audio_output_frame_count_value();
}

std::uint64_t NativeHostLoopRuntime::audio_output_checksum() const
{
    return impl_->devices.audio_output_checksum_value();
}

std::uint32_t NativeHostLoopRuntime::audio_output_peak() const
{
    return impl_->devices.audio_output_peak_value();
}

void NativeHostLoopRuntime::remove_cd()
{
    impl_->cd_read_active = false;
    impl_->devices.cd_port.remove();
}

int NativeHostLoopRuntime::vulkan_init(
    const std::string& title,
    std::uint32_t width,
    std::uint32_t height,
    std::string& error)
{
    return impl_->vulkan.initialize(title, width, height, error) ? 0 : 18;
}

int NativeHostLoopRuntime::vulkan_present(std::string& error)
{
    return impl_->vulkan.present(error) ? 0 : 18;
}

void NativeHostLoopRuntime::shutdown()
{
    if (impl_ == nullptr) return;
    impl_->vulkan.shutdown();
    impl_->input.shutdown();
    impl_->host.shutdown();
    impl_->initialized = false;
}

bool MemoryCardRuntime::open_slot(
    int slot,
    const std::string& file_path,
    std::string& error)
{
    if (slot < 0 || slot >= 2) {
        error = "memory card slot is out of range";
        return false;
    }
    slot_paths_[slot] = file_path;
    std::fstream card(file_path,
                      std::ios::in | std::ios::out | std::ios::binary);
    if (!card) {
        std::ofstream create(file_path,
                             std::ios::binary | std::ios::trunc);
        if (!create) {
            error = "cannot create memory card file";
            return false;
        }
        create.write(std::string(128 * 1024, '\0').c_str(), 128 * 1024);
        if (!create) {
            error = "cannot initialize memory card file";
            return false;
        }
    }
    error.clear();
    return true;
}

bool MemoryCardRuntime::read_block(
    int slot,
    std::uint32_t block,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    if (slot < 0 || slot >= 2 ||
        slot_paths_[slot].empty() ||
        block >= 1024u ||
        size != 128u ||
        data == nullptr) {
        error = "memory card read parameters are invalid";
        return false;
    }
    std::fstream card(slot_paths_[slot],
                      std::ios::in | std::ios::binary);
    if (!card) {
        error = "cannot open memory card file";
        return false;
    }
    card.seekg(static_cast<std::streamoff>(block) * 128u);
    card.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size));
    if (!card) {
        error = "memory card read failed";
        return false;
    }
    error.clear();
    return true;
}

bool MemoryCardRuntime::write_block(
    int slot,
    std::uint32_t block,
    const std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    if (slot < 0 || slot >= 2 ||
        slot_paths_[slot].empty() ||
        block >= 1024u ||
        size != 128u ||
        data == nullptr) {
        error = "memory card write parameters are invalid";
        return false;
    }
    std::fstream card(slot_paths_[slot],
                      std::ios::in | std::ios::out | std::ios::binary);
    if (!card) {
        error = "cannot open memory card file";
        return false;
    }
    card.seekp(static_cast<std::streamoff>(block) * 128u);
    card.write(reinterpret_cast<const char*>(data),
               static_cast<std::streamsize>(size));
    if (!card) {
        error = "memory card write failed";
        return false;
    }
    error.clear();
    return true;
}

void MemoryCardRuntime::close_slot(int slot)
{
    if (slot >= 0 && slot < 2) {
        slot_paths_[slot].clear();
    }
}

bool DiscImageRuntime::open_disc(
    const std::string& bin_path,
    bool mode2,
    std::string& error)
{
    std::ifstream disc(bin_path, std::ios::binary | std::ios::ate);
    if (!disc) {
        error = "cannot open disc image";
        return false;
    }
    const std::streamoff image_size = disc.tellg();
    if (image_size <= 0) {
        error = "disc image is empty";
        return false;
    }
    disc.seekg(0);
    if (!mode2) {
        std::array<std::uint8_t, 12u> sync{};
        disc.read(reinterpret_cast<char*>(sync.data()),
                  static_cast<std::streamsize>(sync.size()));
        if (disc.gcount() == static_cast<std::streamsize>(sync.size()) &&
            sync[0] == 0u &&
            std::all_of(
                sync.begin() + 1,
                sync.end() - 1,
                [](std::uint8_t byte) { return byte == 0xffu; }) &&
            sync.back() == 0u) {
            mode2 = true;
        } else {
            mode2 = image_size % 2352u == 0u &&
                image_size % 2048u != 0u;
        }
    }
    const std::streamoff sector_size = mode2 ? 2352 : 2048;
    if (image_size % sector_size != 0) {
        error = mode2
            ? "raw disc track length is not a multiple of 2352 bytes"
            : "disc track length is not a multiple of 2048 or 2352 bytes";
        return false;
    }
    bin_path_ = bin_path;
    mode2_ = mode2;
    image_size_ = static_cast<std::uint64_t>(image_size);
    error.clear();
    return true;
}

bool DiscImageRuntime::read_sector(
    std::uint32_t lba,
    std::uint8_t* data,
    std::size_t size,
    std::string& error)
{
    if (bin_path_.empty() || data == nullptr || size == 0) {
        error = "disc image read parameters are invalid";
        return false;
    }
    const std::size_t sector_size =
        mode2_ ? 2352u : 2048u;
    const bool expand_user_sector =
        !mode2_ && size == 2340u;
    const std::size_t read_size =
        expand_user_sector ? 2048u : size;
    const std::streamoff payload_offset =
        mode2_
            ? (size == sector_size ? 0u :
               size == 2340u ? 12u : 24u)
            : 0u;
    if ((!mode2_ && size > 2048u && !expand_user_sector) ||
        (mode2_ && payload_offset + read_size > sector_size)) {
        error = "disc sector buffer is too large";
        return false;
    }
    const std::uint64_t absolute_sector =
        static_cast<std::uint64_t>(lba);
    if (absolute_sector > (std::numeric_limits<std::uint64_t>::max() /
                           sector_size)) {
        error = "disc sector LBA overflow";
        return false;
    }
    const std::streamoff sector_offset =
        static_cast<std::streamoff>(absolute_sector) * sector_size +
        payload_offset;
    const std::size_t destination_offset =
        expand_user_sector ? 12u : 0u;
    if (sector_offset < 0 ||
        static_cast<std::uint64_t>(
            sector_offset + static_cast<std::streamoff>(read_size)) >
        image_size_) {
        error = "disc sector read is outside disc image";
        return false;
    }
    std::ifstream disc(bin_path_, std::ios::binary);
    if (!disc) {
        error = "cannot reopen disc image";
        return false;
    }
    disc.seekg(sector_offset);
    if (expand_user_sector) {
        std::fill_n(data, size, static_cast<std::uint8_t>(0));
        const std::uint32_t absolute_frame = lba + 150u;
        const auto bcd = [](std::uint32_t value) {
            return static_cast<std::uint8_t>(
                (value / 10u) * 16u + value % 10u);
        };
        data[0] = bcd((absolute_frame / 75u) / 60u);
        data[1] = bcd((absolute_frame / 75u) % 60u);
        data[2] = bcd(absolute_frame % 75u);
        data[3] = 2u;
    }
    disc.read(
        reinterpret_cast<char*>(data + destination_offset),
        static_cast<std::streamsize>(read_size));
    if (disc.gcount() != static_cast<std::streamsize>(read_size)) {
        error = "disc sector read failed";
        return false;
    }
    error.clear();
    return true;
}

void DiscImageRuntime::close_disc()
{
    bin_path_.clear();
    image_size_ = 0;
}

bool DiscImageRuntime::is_open() const
{
    return !bin_path_.empty();
}

bool DiscImageRuntime::is_mode2() const
{
    return mode2_;
}

std::size_t DiscImageRuntime::sector_size() const
{
    return mode2_ ? 2352u : 2048u;
}

HostLoopPlan plan_native_host_loop()
{
    return {
        true,
        true,
        true,
        true,
        true,
        true,
        true,
        true
    };
}

bool is_supported_bios_vector(std::uint32_t vector)
{
    const std::uint32_t function =
        (vector & 0xFF000000u) == 0xA0000000u ||
        (vector & 0xFF000000u) == 0xB0000000u ||
        (vector & 0xFF000000u) == 0xC0000000u
            ? vector & 0xFFu
            : 0u;
    const std::uint32_t vector_id =
        (vector >> 24) & 0xFFu;
    return map_ps1_bios_call(vector_id, function).kind !=
        Ps1BiosCallKind::Unsupported;
}
}
