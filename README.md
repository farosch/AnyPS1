# AnyPS1

## Overview

AnyPS1 converts extracted PlayStation 1 executables into native Linux or Windows
programs. It is a relinker and executable-conversion project, not a PS1 emulator.

GitHub Actions runs the Linux and Windows CTest suites on pushes and pull requests.

## Reproducible toolchain and build matrix

The supported tool versions are recorded in
[`tools/toolchain.lock.json`](tools/toolchain.lock.json). Verify an existing
environment with:

```sh
python tools/verify_toolchain.py
```

Bootstrap the native toolchain with `tools/bootstrap.ps1` on Windows or
`tools/bootstrap.sh` on Linux. The Linux container in `.devcontainer/` is the
reproducible Linux build environment and is also the supported way to build the
Linux relinker from Windows. Platform binaries are not committed to the source
tree; the lock file and bootstrap scripts make their acquisition reproducible.

There are exactly two host builds:

```text
build/linux-x64/{debug,release,asan,strict}
build/windows-x64/{debug,release}
```

Each directory is owned by one CMake host/toolchain configuration. Do not
reuse a CMake cache between Windows, WSL, Linux, or different targets.

| Build host | Relink target | Command |
|---|---|---|
| Linux | Linux | `bash tools/build.sh linux` |
| Linux | Windows PE | `bash tools/build.sh windows` |
| Windows | Windows | `tools/build.ps1 -Target windows` |
| Windows | Linux ELF | `.\tools\build.ps1 -Target linux` |

The Windows-target build from Linux builds the native Linux relinker, then runs
the PE relinking tests. The Linux-target build from Windows runs the pinned
Linux container. This avoids pretending that a Windows CMake cache can contain
Linux runtime libraries, or vice versa.

### Building the relinker

Clone the repository with all dependencies, or initialize every submodule in an
existing checkout:

```sh
git submodule sync --recursive
git submodule update --init --recursive
```

On Linux, configure and build directly with the canonical preset:

```sh
cmake --preset linux-clang-lld-release
cmake --build --preset linux-clang-lld-release --parallel
ctest --preset linux-clang-lld-release
```

AnyPS1 requires Clang and LLD for both builds:

- Linux: Clang, `clang++`, `ld.lld`, `llvm-ar`, and `llvm-ranlib`.
- Windows: clang-cl with `lld-link`.

For a native Windows relinker, run from a Visual Studio Developer Command
Prompt so the pinned LLVM tools and Windows SDK environment are available:

```sh
cmake --preset windows-clang-lld-release
cmake --build --preset windows-clang-lld-release --parallel
ctest --preset windows-clang-lld-release
```

CMake builds host tools and tests below the corresponding canonical
`build/<host-x64>/<configuration>` directory. Windows PE relinking resolves
SDL3 from that exact build directory. Set `ANYPS1_SDL3_DIR` only when using an
externally supplied SDL3 import library and DLL.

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

The package contains a versioned aggregate manifest, extracted files, a raw
2352-byte sector image, a per-disc LBA/file manifest, and SHA-256 integrity data:

```text
game-package/
  manifest.json
  disc1/
    manifest.json
    disc.bin
    SYSTEM.CNF
    ...
  disc2/
    manifest.json
    disc.bin
    SYSTEM.CNF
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
./build/linux-x64/release/anyps1 --target windows "/path/to/game-package"
```

Windows output is PE32+ and uses the same native lowering IR, host-device
catalog, and explicit unsupported-state reporting as Linux. It has fixture
coverage for native instructions, BIOS dispatch, GPU/VRAM, CD-ROM, DMA/MMIO,
and interrupt hooks.

Native outputs select disc 1 from the neighboring package by default. Set
`ANYPS1_DISC_NUMBER` to select another packaged disc. Without a package, the
legacy runtime still accepts `ANYPS1_CD_RAW_TRACK`, `ANYPS1_DISC_IMAGE`, a
neighboring `disc.bin`, or a neighboring `discN/disc.bin`.
Guest `sim:` and `cdrom:` file paths are resolved case-insensitively in the
selected package disc, the executable's working directory, and neighboring
directories, including common `c:\bin\...` prefixes. Referenced payloads whose
entry word matches an indirect RAM call slot are lowered as additional native
code regions.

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
ANYPS1_ALLOW_SYSTEM_TOOLCHAIN=1 bash tools/build.sh linux Release
```

Tests use generated executables materialized from JSON fixtures under
`tests/fixtures/json/`. Generated binaries remain build artifacts.

The `native_playable_milestone` test is the minimum end-to-end acceptance
milestone: relink, execute guest GPU writes, present a nonempty deterministic
frame, and execute SPU DMA4 output with nonzero frames, voices, and peak audio.

## Reference conversion validation

The optional `tools/report_relink_gaps.py` helper scans locally extracted
executables found through `SYSTEM.CNF` and reports their first native conversion
gap. It is format-generic and contains no title-specific relinker behavior.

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
