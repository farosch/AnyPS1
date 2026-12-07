#pragma once

#include <stdint.h>

namespace anyps1 {

enum class Ps1BiosCallKind {
    Unsupported,
    InitHeap,
    A0SetMemSize,
    A0Setjmp,
    A0CdRemove,
    A0Printf,
    A0GpuCw,
    A0Strcmp,
    A0Strncmp,
    A0Strcpy,
    A0Strlen,
    A0FileOpen,
    A0FileSeek,
    A0FileRead,
    A0FileWrite,
    A0FileClose,
    A0Memcpy,
    A0Memset,
    A0Bzero,
    A0Rand,
    A0Srand,
    A0Exec,
    A0LoadExec,
    A0FlushCache,
    A0Init96,
    A0InitBu,
    A0CardInfo,
    A0CardLoad,
    A0Unknown,
    B0Alloc,
    B0Free,
    B0InitTimer,
    B0GetTimer,
    B0EnableTimer,
    B0DisableTimer,
    B0RestartTimer,
    B0DeliverEvent,
    B0OpenEvent,
    B0CloseEvent,
    B0WaitEvent,
    B0TestEvent,
    B0EnableEvent,
    B0DisableEvent,
    B0InitPad,
    B0StartPad,
    B0StopPad,
    B0PadInitDirect,
    B0PadReceive,
    B0ReturnFromException,
    B0ResetEntryInt,
    B0FileOpen,
    B0FileSeek,
    B0FileRead,
    B0FileWrite,
    B0FileClose,
    B0FileIoctl,
    B0Exit,
    B0Isatty,
    B0Getc,
    B0Putc,
    B0Getchar,
    B0Putchar,
    B0Gets,
    B0Puts,
    B0Chdir,
    B0Format,
    B0FirstFile,
    B0NextFile,
    B0Rename,
    B0EraseCard,
    B0AllowNewCard,
    B0Undelete,
    B0AddDevice,
    B0RemoveDevice,
    B0PrintInstalledDevices,
    B0CardInfoSubfunc,
    B0WriteCardSector,
    B0ReadCardSector,
    B0Krom2RawAdd,
    B0Krom2Offset,
    B0GetLastError,
    B0GetLastFileError,
    B0GetC0Table,
    B0GetB0Table,
    B0UnDeliverEvent,
    B0SystemError,
    B0ChangeClearPad,
    B0CardChan,
    B0TestDevice,
    B0CardStatus,
    B0CardWait,
    B0SystemError52,
    B0SystemError5A,
    B0InitCard,
    B0StartCard,
    B0StopCard,
    B0BuInit,
    B0HookEntryInt,
    B0CdInit,
    C0InitRCnt,
    C0InitException,
    C0SysEnqIntRP,
    C0SysDeqIntRP,
    C0GetFreeEvCbSlot,
    C0GetFreeTcbSlot,
    C0ExceptionHandler,
    C0InstallExceptionHandlers,
    C0SysInitMemory,
    C0SysInitKernelVariables,
    C0ChangeClearRCnt,
    C0SystemError,
    C0InitDefInt,
    C0SetIrqAutoAck,
    C0InstallDevices,
    C0FlushStdInOutPut,
    C0IoAbort,
    C0SetCardFindMode,
    C0KernelRedirect,
    C0AdjustA0Table,
    C0GetCardFindMode
};

struct Ps1BiosCallPlan {
    Ps1BiosCallKind kind = Ps1BiosCallKind::Unsupported;
    uint32_t vector = 0;
    uint32_t function = 0;
};

enum class Ps1BiosSemanticState {
    Unsupported,
    Stubbed,
    Implemented
};

struct Ps1BiosSemanticPlan {
    Ps1BiosCallKind kind = Ps1BiosCallKind::Unsupported;
    Ps1BiosSemanticState state = Ps1BiosSemanticState::Unsupported;
    const char* semantics = "unsupported";
};

enum class Ps1BiosEffect {
    None,
    SetV0,
    SaveContext,
    RestoreException,
    HookInterrupt,
    ResetInterrupt,
    InitializeHeap,
    InitializeCard,
    CardInfo,
    ReadCard,
    WriteCard,
    AllowNewCard,
    CardStatus,
    InitializeDevice96,
    InitializeBu,
    InitializeMemory,
    InitializePad,
    InitializeTimer,
    EnableTimer,
    DisableTimer,
    CompareString,
    CopyString,
    CopyMemory,
    ZeroMemory,
    LoadExecutable,
    FlushCache,
    RemoveCd,
    WriteGpu
};

enum class Ps1BiosDispatch {
    Unsupported,
    Custom,
    FileOpen,
    FileSeek,
    FileRead,
    FileWrite,
    FileClose,
    Noop
};

struct Ps1BiosExecutionPlan {
    Ps1BiosCallKind kind = Ps1BiosCallKind::Unsupported;
    Ps1BiosEffect effect = Ps1BiosEffect::None;
    uint32_t result_value = 0;
    Ps1BiosDispatch dispatch = Ps1BiosDispatch::Unsupported;
};

struct Ps1BiosTargetPlan {
    bool recognized = false;
    uint32_t target = 0;
    uint32_t vector = 0;
    uint32_t function = 0;
};

inline bool initialize_ps1_bios_heap(
    uint32_t* ram,
    uint32_t ram_words,
    uint32_t address,
    uint32_t requested_size)
{
    if (ram == nullptr) return false;
    const uint32_t physical = address & 0x1fffffffu;
    if ((physical & 3u) != 0u ||
        physical >= ram_words * 4u ||
        ram_words - physical / 4u < 4u) {
        return false;
    }
    const uint32_t available = ram_words * 4u - physical;
    uint32_t* chunk = ram + physical / 4u;
    chunk[0] = 0u;
    chunk[1] = requested_size < available
        ? requested_size
        : available - 4u;
    chunk[2] = 0u;
    chunk[3] = 0u;
    return true;
}

Ps1BiosCallPlan map_ps1_bios_call(
    uint32_t vector,
    uint32_t function);

bool is_supported_ps1_bios_call(
    uint32_t vector,
    uint32_t function);

Ps1BiosSemanticPlan describe_ps1_bios_call(
    uint32_t vector,
    uint32_t function);

Ps1BiosExecutionPlan build_ps1_bios_execution_plan(
    uint32_t vector,
    uint32_t function);

Ps1BiosTargetPlan identify_ps1_bios_target(
    uint32_t target,
    uint32_t register_function = 0);

template<class Output,
         class EmitStart,
         class EmitFunction,
         class EmitFallback>
void emit_ps1_bios_dispatch(
    Output& output,
    uint32_t vector,
    EmitStart&& emit_start,
    EmitFunction&& emit_function,
    EmitFallback&& emit_fallback)
{
    emit_start(output, vector);
    for (uint32_t function = 0u; function <= 0xFFu; ++function) {
        if (!is_supported_ps1_bios_call(vector, function)) continue;
        emit_function(output, vector, function);
    }
    emit_fallback(output, vector);
}
bool is_supported_bios_vector(uint32_t vector);

}
