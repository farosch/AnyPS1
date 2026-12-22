# AnyPS1

## Overview

AnyPS1 converts extracted PlayStation 1 executables into native Linux or Windows
programs. It is a relinker and executable-conversion project, not a PS1 emulator.

GitHub Actions runs the Linux CTest suite and generated Windows PE checks in
the pinned Linux container on pushes and pull requests. It also runs selected
headless Windows PE smoke fixtures on a native Windows runner using the same
cross-generated artifacts.

## Reproducible toolchain and build matrix

The supported tool versions are recorded in
[`tools/toolchain.lock.json`](tools/toolchain.lock.json). Verify an existing
environment with:

```sh
tools/bootstrap.sh --verify-only
```

The same lock records the exact commit and release tag for every submodule.
The intentional Khronos compatibility set is Vulkan-Headers `v1.4.369`,
SPIR-V Headers at `vulkan-sdk-1.4.363.0`, SPIR-V Tools `v2026.4`, and
glslang `16.6.0`; SDL is pinned at `release-3.4.20`. Toolchain verification
rejects a submodule that is at a different commit, lacks its release tag, or
has local modifications.

For a normal first checkout, run only the build command for the target below.
It initializes every Git submodule recursively, builds the pinned container
when it is missing, verifies the exact toolchain, and then builds and tests
inside that container. Normal build commands use a fast bootstrap path that
checks whether submodules and the image are present without rerunning deep
toolchain verification. They also skip redundant CMake configuration when
the build directory is already configured. Pass
`--rebuild` to `tools/bootstrap.sh` or `-Rebuild` to `tools/bootstrap.ps1`
only when the image itself must be rebuilt. Pass `--reconfigure` or
`-Reconfigure` to a build script to force CMake configuration.
CTest uses eight workers by default. Set `ANYPS1_TEST_JOBS` for `build.sh` or
pass `-TestJobs` to `build.ps1` to tune it for the available machine.

Neither bootstrap nor build scripts install or invoke host compilers; both
require Git and Docker. Platform binaries are not committed to the source
tree; the lock file and bootstrap scripts make their acquisition reproducible.

There is one canonical container build:

```text
build/linux-x64/{debug,release,asan,strict}
```

The Linux container relinker emits both Linux ELF and Windows PE guest
artifacts. Do not run CMake, Clang, LLD, or CTest directly on the host.

| Host shell | Relink target | Command |
|---|---|---|
| Linux | Linux | `bash tools/build.sh linux` |
| Linux | Windows PE | `bash tools/build.sh windows` |
| Windows | Windows | `tools/build.ps1 -Target windows` |
| Windows | Linux ELF | `.\tools\build.ps1 -Target linux` |

Both targets are built and tested by the same Linux container toolchain.
Build and relink a prepared package in one cached workflow:

```powershell
.\tools\build.ps1 -Target windows `
    -RelinkPackage .\build\linux-x64\debug\spyro-locator-package
```

Add `-DisableRelinkCache` only when a completely uncached native-output rebuild
is required. `-RelinkJobs` controls PE compilation concurrency (default 8).

### Building the relinker

The build command initializes all dependencies recursively. For an explicit
setup-only pass, use:

```text
Windows: tools/bootstrap.ps1
Linux:   tools/bootstrap.sh
```

The setup-only commands always perform full submodule and toolchain
verification. Build commands intentionally skip that expensive deep
verification for repeat incremental builds.

The canonical preset runs through the container entrypoint:

```sh
tools/build.sh linux Release
```

The container provides the required cross-target Clang/LLD tools:

- Linux: Clang, `clang++`, `ld.lld`, `llvm-ar`, and `llvm-ranlib`.
- Windows: clang-cl with `lld-link`.

CMake builds the container relinker and tests below the canonical
`build/linux-x64/<configuration>` directory.

Prepare an extracted disc in this layout:

```text
extracted/
  disc1/
    SYSTEM.CNF
    <boot executable>
    ...other extracted files
  disc2/
    SYSTEM.CNF
    <boot executable>
    ...other extracted files
```

Do not pass a raw CUE or BIN file directly to the relinker. The
[extraction helper](tools/extract_psx_game.py) prepares one or more CUE/BIN
discs as a self-contained package:

```sh
python3 tools/extract_psx_game.py \
    "/path/to/Game - Disc 1.cue" \
    "/path/to/Game - Disc 2.cue" \
    --output "/path/to/game-package"
```

The package contains a versioned aggregate manifest, extracted files, and a
per-disc locator manifest. The locator maps every disc LBA range to an
extracted file, compact sector-overhead data, a residual metadata/audio
payload, or generated zero data. No monolithic raw disc image is retained:

```text
game-package/
  manifest.json
  disc1/
    manifest.json
    SYSTEM.CNF
    media/
      sector-overhead.bin
      residual-sectors.bin
    ...
  disc2/
    manifest.json
    SYSTEM.CNF
    media/
      sector-overhead.bin
      residual-sectors.bin
    ...
```

Relink a Linux executable:

```sh
./build/linux-x64/release/anyps1 --target linux "/path/to/game-package"
```

The relinker reads the boot disc from the package, locates the PS-X executable,
and writes `game.elf` in the supplied directory. If output is written elsewhere,
the package is staged as `game.anyps1` beside the native executable.
Linux output is an ELF64, non-PIE x86-64 executable with native `_start` and
ELF program/section headers. Generated executables include the AnyPS1 runtime
and keep native runtime dependencies such as SDL3; SDL3 is staged beside the
output when required.

Windows conversion emits a PE32+ console artifact with native Windows host
diagnostics:

```sh
ANYPS1_SDL3_DLL="/path/to/SDL3.dll" \
    ./build/linux-x64/release/anyps1 --target windows "/path/to/game-package"
```

Windows output is PE32+ and uses the same native lowering IR, host-device
catalog, and explicit unsupported-state reporting as Linux. It has fixture
coverage for native instructions, BIOS dispatch, GPU/VRAM, CD-ROM, DMA/MMIO,
and interrupt hooks. Set `ANYPS1_SDL3_DLL` to the SDL3 Windows runtime, or set
`ANYPS1_SDL3_DIRECTORY` to a directory containing `SDL3.dll`, to stage the
runtime beside `game.exe`.

Debug-generated native executables automatically emit an embedded
`ANYPS1_DEBUG_REPORT=<json>` document containing static lowering, CFG,
overlay, blocker, and runtime-state fields. Release executables retain the
compact human-readable summary. The report travels with the generated
executable instead of being produced by a separate relinker analysis command.

The relinker caches successfully generated native artifacts by target,
relinker binary, primary executable, and discovered overlays.
`ANYPS1_CACHE_DIR` selects the cache directory; set `ANYPS1_DISABLE_CACHE=1`
for an uncached build.

Native outputs select disc 1 from the neighboring package by default. Set
`ANYPS1_DISC_NUMBER` to select another packaged disc. Package v2 is the only
supported disc representation. Native runtimes reject external CUE/BIN inputs
and legacy `disc.bin` packages. At execution, each guest LBA is resolved
through the embedded locator and lowered to a native file read from
the referenced extracted payload plus compact sector metadata.
The disc locator is embedded into native outputs at relink time; runtime
manifest files are not consulted.
Guest `sim:` and `cdrom:` file paths are resolved case-insensitively in the
selected package disc, the executable's working directory, and neighboring
directories, including common `c:\bin\...` prefixes. Referenced payloads whose
entry word matches an indirect RAM call slot are lowered as additional native
code regions. Each overlay retains its own CFG and coverage statistics while
its leaders are merged into the native output.

Memory cards are lowered through the shared JOY/SIO0 protocol used by Linux and
generated Windows programs. Exact 128 KiB raw `.mcd` images are created with
the standard PS1 directory/header layout, loaded without conversion, and saved
atomically after valid sector writes. `ANYPS1_MEMORY_CARD_1` and
`ANYPS1_MEMORY_CARD_2` select persistent card images; the defaults are
`anyps1-card1.mcd` and `anyps1-card2.mcd`. Malformed image sizes are rejected
without overwriting the original file. Set `ANYPS1_MEMORY_CARD_1_READONLY=1`
or `ANYPS1_MEMORY_CARD_2_READONLY=1` to expose a card as write-protected.

Audio lowering uses a shared 44.1 kHz, 768-CPU-cycle SPU sample scheduler for
Linux and generated Windows outputs. Voice ADPCM, ADSR, KON/KOFF, ENDX,
modulation/noise/reverb enables, SPU IRQ9, capture RAM, and DMA transfer
readiness are represented in the generated runtime. CD-XA decoding preserves
predictor history across sectors, decodes all 4-bit/8-bit sound groups, and
feeds a bounded CD FIFO into the SPU. SDL output queues bounded audio including
silence, so host slowdown does not alter emulated sample generation.

CD-ROM lowering shares one register state between Linux and generated Windows
outputs. It models queued CD interrupts, BFRD-gated positional sector DMA,
cooked and raw Mode 1/2 payloads, XA filtering, CD-DA/XA audio separation,
TOC and position commands, and the indexed CD audio mixing registers. Invalid
commands and parameter counts are reported to the guest as CD error
interrupts rather than terminating the native process. Generated Windows and Linux outputs use the same manifest-backed locator
geometry. File-backed sectors are read directly from extracted files; audio
and non-file sectors come from compact package payloads. Raw 2048-, 2340-, and
2352-byte guest views are reconstructed from the locator extent metadata.

## Current status

- Native Linux ELF and Windows PE lowering are implemented for a tested MIPS subset.
- Partial lowerings produce a valid native ELF and report the unsupported
  instruction/address in terminal diagnostics. Execution exits explicitly
  when it reaches an unsupported operation instead of silently substituting
  emulator behavior.
- Malformed and unsupported executable layouts fail explicitly at relink time.
- PS1 BIOS and emulator fallback behavior are not part of relinking.
- Windows PE lowering is implemented for the tested native subset; unsupported
  instructions and host-device states fail explicitly.
- Generic GP0/GP1 graphics IR and SPIR-V conversion structures are implemented;
  live framebuffer presentation uses SDL's Vulkan renderer on Linux and Windows.
- A shared, target-neutral instruction/block IR feeds both native backends, and
  reusable host-device behavior is linked through the native host ABI.
- The `native_playable_milestone` CTest verifies a synthetic relinked graphics
  frame and a synthetic SPU DMA4 audio frame with measurable checksums/counters.
- The `relinked_real_guest_gpu_frame` CTest executes GP0/GP1 commands and GPU
  DMA from relinked guest code, then verifies VRAM, viewport, DMA, primitive,
  and changed-frame evidence.

## Testing

```sh
tools/build.sh linux Release
```

Tests use generated executables materialized from JSON fixtures under
`tests/fixtures/json/`. Generated binaries remain build artifacts. Small
external-format samples under `tests/fixtures/cue/` are checked-in,
non-copyrighted test data used by extraction and format tests.

The `native_playable_milestone` test is the minimum end-to-end acceptance
milestone: relink, execute guest GPU writes, present a nonempty deterministic
frame, and execute SPU DMA4 output with nonzero frames, voices, and peak audio.

## Unified logging

The relinker and generated Linux/Windows executables use one structured logger.
There are no separate trace-file or legacy diagnostic output paths. Every
record is tagged with timestamp, subsystem, severity, sequence, and event:

```text
[2026-12-06T00:30:09.740+01:00][vulkan][warning][sequence=4][event=validation_message] ...
```

Logging is controlled identically at either command line:

```sh
anyps1 --log-level debug --log-subsystems runtime,gpu,vulkan \
  --log-format jsonl --log-file anyps1-relink.jsonl \
  --target linux extracted-game

./game.elf --log-level trace --log-subsystems input,gpu,vulkan,runtime \
  --log-format text --log-file anyps1-runtime.log
```

- `--log-file <path>` writes the merged structured log and is the only file
  output path for diagnostics.
- `--log-level error|warning|info|debug|trace` selects the minimum severity.
  The default is `warning`.
- `--log-subsystems all|<comma-separated list>` selects subsystems. Primary
  names are `relinker`, `linker`, `assembler`, `runtime`, `native`, `guest`,
  `irq`, `timer`, `dma`, `cd`, `bios`, `gpu`, `vulkan`, `sdl`, `spu`, `pad`,
  `file`, `cfg`, `ram`, `state`, and `error`.
- `--log-format text|jsonl` selects bracketed human output or one JSON object
  per line.
- `--log-stdout`, `--log-stderr`, and `--log-no-terminal` select terminal
  mirroring. Stderr is the default.
- `--log-max-size <bytes>` and `--log-rotate-count <count>` bound file size.
- `--log-flush` requests immediate terminal flushing; file records are already
  flushed so generated executables that terminate with a native syscall cannot
  lose them.


SDL messages are received through SDL's log callback. Vulkan validation
messages are bridged through a debug-utils messenger when trace/debug logging
is selected and validation support is installed. Compiler, assembler, and
linker stdout/stderr is attached to its subprocess as structured output rather
than printed independently.

Runtime records cover guest PC and register context, short-loop detection,
control flow, BIOS calls, IRQs, MMIO transitions, DMA, CD, GPU, SPU, PAD/input,
guest files, faults, and unsupported states. Blocker summaries include the
full register snapshot, recent calls, a verified guest call stack, MMIO
history, milestones, and truncation/mismatch metadata. A frame remains in the
verified stack until a return targets its exact recorded RA; mismatched and
unmatched returns are counted instead of silently altering the stack.

Relinker failures have a stable `code`, pipeline `stage`, message, optional
context, nested exception causes, tool version, and configuration. They are
ordinary `relinker/error/relink_failed` log records; JSONL consumers read their
failure object from `fields`.

`ANYPS1_TRACE_RAM_ADDRESS=<address[,address|address..address]>` remains a
compile-time instrumentation request while relinking. It changes emitted code,
so it is not a logging-output fallback.

Blocker codes are: `1` explicit runtime error, `2` repeated-PC stall,
`3` CD progress without GPU progress, `4` GPU progress without SPU key-on,
and `5` progress with no classified blocker.

## Reference conversion validation

The optional `tools/report_relink_gaps.py` helper scans locally extracted
executables found through `SYSTEM.CNF` and reports their first native conversion
gap. Its JSON output contains rows and an aggregation by relink status, stage,
and stable error code. It consumes the structured relink failure report when
available through the unified logger. It is format-generic and contains no
title-specific relinker behavior.

To inventory unsupported instruction families in a boot executable:

```sh
python tools/inventory_unsupported_instructions.py \
  "/path/to/executable.ps-exe" \
  --output build/linux-x64/release/unsupported-instruction-inventory.json
```

## Input mapping

Native Linux and Windows builds can use SDL3 for PS1-style controller input,
including analog sticks and triggers, plus keyboard and mouse mappings.
Create `anyps1-input.ini` beside the relinked executable to override bindings:

```ini
[keyboard]
up=w
down=s
left=a
right=d
cross=j

[controller]
cross=controller:south
left_x=controller_axis:leftx
left_y=controller_axis:lefty

[mouse]
circle=mouse:left
```

## Disclaimer
This project is intended for interoperability, research, preservation, and compatibility purposes. It does not include, distribute, or require copyrighted software, firmware, cryptographic keys, or proprietary libraries. Users are responsible for ensuring that any binaries used with this project are obtained and used in accordance with applicable laws and their respective license terms.

AnyPS1 is an independent project and is not affiliated with, authorized or endorsed by Sony Interactive Entertainment. "PlayStation" and "PS1" are trademarks of Sony Interactive Entertainment Inc.

## License
This project is licensed under the GNU General Public License version 2 only.
