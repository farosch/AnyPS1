#include "host/BiosServices.h"

namespace anyps1 {
namespace {

Ps1BiosDispatch classify_ps1_bios_dispatch(
    Ps1BiosCallKind kind)
{
    switch (kind) {
    case Ps1BiosCallKind::A0FileOpen:
    case Ps1BiosCallKind::B0FileOpen:
        return Ps1BiosDispatch::FileOpen;
    case Ps1BiosCallKind::A0FileSeek:
    case Ps1BiosCallKind::B0FileSeek:
        return Ps1BiosDispatch::FileSeek;
    case Ps1BiosCallKind::A0FileRead:
    case Ps1BiosCallKind::B0FileRead:
        return Ps1BiosDispatch::FileRead;
    case Ps1BiosCallKind::A0FileWrite:
    case Ps1BiosCallKind::B0FileWrite:
        return Ps1BiosDispatch::FileWrite;
    case Ps1BiosCallKind::A0FileClose:
    case Ps1BiosCallKind::B0FileClose:
        return Ps1BiosDispatch::FileClose;
    case Ps1BiosCallKind::A0FlushCache:
    case Ps1BiosCallKind::A0Printf:
    case Ps1BiosCallKind::B0Alloc:
    case Ps1BiosCallKind::B0Free:
    case Ps1BiosCallKind::B0InitTimer:
    case Ps1BiosCallKind::B0EnableTimer:
    case Ps1BiosCallKind::B0DisableTimer:
    case Ps1BiosCallKind::B0PadInitDirect:
    case Ps1BiosCallKind::B0PadReceive:
    case Ps1BiosCallKind::B0Exit:
    case Ps1BiosCallKind::B0Puts:
    case Ps1BiosCallKind::B0Rename:
    case Ps1BiosCallKind::B0EraseCard:
    case Ps1BiosCallKind::B0Krom2RawAdd:
    case Ps1BiosCallKind::B0Krom2Offset:
    case Ps1BiosCallKind::B0GetLastError:
    case Ps1BiosCallKind::B0GetLastFileError:
    case Ps1BiosCallKind::B0UnDeliverEvent:
    case Ps1BiosCallKind::B0ChangeClearPad:
    case Ps1BiosCallKind::B0CdInit:
    case Ps1BiosCallKind::B0BuInit:
    case Ps1BiosCallKind::C0SysEnqIntRP:
    case Ps1BiosCallKind::C0SysDeqIntRP:
    case Ps1BiosCallKind::C0ChangeClearRCnt:
        return Ps1BiosDispatch::Noop;
    case Ps1BiosCallKind::Unsupported:
        return Ps1BiosDispatch::Unsupported;
    default:
        return Ps1BiosDispatch::Custom;
    }
}

Ps1BiosExecutionPlan build_ps1_bios_execution_plan_core(
    uint32_t vector,
    uint32_t function)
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
    case Ps1BiosCallKind::A0CardInfo:
        return {plan.kind, Ps1BiosEffect::CardInfo, 0u};
    case Ps1BiosCallKind::A0CardLoad:
        return {plan.kind, Ps1BiosEffect::SetV0, 0u};
    case Ps1BiosCallKind::C0SysInitMemory:
        return {plan.kind, Ps1BiosEffect::InitializeMemory, 0u};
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
    case Ps1BiosCallKind::B0StartCard:
    case Ps1BiosCallKind::B0StopCard:
    case Ps1BiosCallKind::B0EraseCard:
        return {plan.kind, Ps1BiosEffect::InitializeCard,
                0u};
    case Ps1BiosCallKind::B0CardInfoSubfunc:
        return {plan.kind, Ps1BiosEffect::CardInfo, 0u};
    case Ps1BiosCallKind::B0WriteCardSector:
        return {plan.kind, Ps1BiosEffect::WriteCard, 0u};
    case Ps1BiosCallKind::B0ReadCardSector:
        return {plan.kind, Ps1BiosEffect::ReadCard, 0u};
    case Ps1BiosCallKind::B0AllowNewCard:
        return {plan.kind, Ps1BiosEffect::AllowNewCard, 0u};
    case Ps1BiosCallKind::B0CardStatus:
    case Ps1BiosCallKind::B0CardWait:
        return {plan.kind, Ps1BiosEffect::CardStatus, 0u};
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

}

Ps1BiosExecutionPlan build_ps1_bios_execution_plan(
    uint32_t vector,
    uint32_t function)
{
    Ps1BiosExecutionPlan plan =
        build_ps1_bios_execution_plan_core(vector, function);
    if (plan.kind != Ps1BiosCallKind::Unsupported) {
        plan.dispatch = classify_ps1_bios_dispatch(plan.kind);
    }
    return plan;
}

Ps1BiosCallPlan map_ps1_bios_call(
    uint32_t vector,
    uint32_t function)
{
    uint32_t vector_id = vector;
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
    if (vector_id == 0xA0u && function == 0xABu) {
        return {Ps1BiosCallKind::A0CardInfo, vector, function};
    }
    if (vector_id == 0xA0u && function == 0xACu) {
        return {Ps1BiosCallKind::A0CardLoad, vector, function};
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
    uint32_t vector,
    uint32_t function)
{
    uint32_t vector_id = vector;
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
            function == 0x71u || function == 0x51u ||
            function == 0xABu || function == 0xACu) {
            return true;
        }
        return false;
    }
    const Ps1BiosCallKind kind =
        map_ps1_bios_call(vector, function).kind;
    switch (kind) {
    case Ps1BiosCallKind::A0SetMemSize:
    case Ps1BiosCallKind::A0Setjmp:
    case Ps1BiosCallKind::A0CardInfo:
    case Ps1BiosCallKind::A0CardLoad:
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
    case Ps1BiosCallKind::B0CardInfoSubfunc:
    case Ps1BiosCallKind::B0WriteCardSector:
    case Ps1BiosCallKind::B0ReadCardSector:
    case Ps1BiosCallKind::B0StartCard:
    case Ps1BiosCallKind::B0StopCard:
    case Ps1BiosCallKind::B0CardStatus:
    case Ps1BiosCallKind::B0CardWait:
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
    case Ps1BiosCallKind::C0SysInitMemory:
    case Ps1BiosCallKind::C0ChangeClearRCnt:
        return true;
    default:
        return false;
    }
}

Ps1BiosSemanticPlan describe_ps1_bios_call(
    uint32_t vector,
    uint32_t function)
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
    case Ps1BiosCallKind::A0CardInfo:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "queue-card-info-event"};
    case Ps1BiosCallKind::A0CardLoad:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "queue-card-load-event"};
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
    case Ps1BiosCallKind::B0CardInfoSubfunc:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "queue-card-info-transfer"};
    case Ps1BiosCallKind::B0WriteCardSector:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "write-memory-card-sector"};
    case Ps1BiosCallKind::B0ReadCardSector:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "read-memory-card-sector"};
    case Ps1BiosCallKind::B0AllowNewCard:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "allow-new-card-event-suppression"};
    case Ps1BiosCallKind::B0CardStatus:
    case Ps1BiosCallKind::B0CardWait:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "memory-card-operation-status"};
    case Ps1BiosCallKind::B0HookEntryInt:
    case Ps1BiosCallKind::B0ResetEntryInt:
    case Ps1BiosCallKind::B0ReturnFromException:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "interrupt-context-state"};
    case Ps1BiosCallKind::C0ChangeClearRCnt:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "host-counter-or-cache-state"};
    case Ps1BiosCallKind::C0SysInitMemory:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "initialize-bios-vector-tables-and-kernel-state"};
    case Ps1BiosCallKind::B0Alloc:
    case Ps1BiosCallKind::B0Free:
        return {plan.kind, Ps1BiosSemanticState::Stubbed,
                "allocated-or-freed-without-verified-layout"};
    default:
        return {plan.kind, Ps1BiosSemanticState::Implemented,
                "host-service-state"};
    }
}

Ps1BiosTargetPlan identify_ps1_bios_target(
    uint32_t target,
    uint32_t register_function)
{
    Ps1BiosTargetPlan plan;
    plan.target = target;
    if (target == 0xA0u || target == 0xB0u || target == 0xC0u) {
        plan.recognized = true;
        plan.vector = target;
        plan.function = register_function;
        return plan;
    }

    const uint32_t vector = (target >> 24u) & 0xFFu;
    if (vector != 0xA0u && vector != 0xB0u && vector != 0xC0u) {
        return plan;
    }
    const uint32_t low = target & 0x00FFFFFFu;
    if (low <= 0xFFu) {
        plan.recognized = true;
        plan.function = low;
    } else if (low >= 0x1000u &&
               low < 0x1400u &&
               (low & 3u) == 0u) {
        plan.recognized = true;
        plan.function = (low - 0x1000u) >> 2u;
    }
    if (plan.recognized) plan.vector = vector;
    return plan;
}

bool is_supported_bios_vector(uint32_t vector)
{
    const Ps1BiosTargetPlan target =
        identify_ps1_bios_target(vector);
    return target.recognized &&
        is_supported_ps1_bios_call(target.vector, target.function);
}
}
