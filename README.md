# AnyPS1

AnyPS1 converts PlayStation 1 PS-X executables into native Linux x86-64
programs or Windows x64 executables. It is a relinker, not an emulator: guest
MIPS/GTE code is lowered directly and unsupported states fail explicitly.

## Build

All compiler, linker, CMake, and CTest work runs in the pinned Linux toolchain
container. Host compilers are never used.

```powershell
# Windows host
.\tools\build.ps1 -Target windows
.\tools\build.ps1 -Target linux
```

```bash
# Linux host
./tools/build.sh linux
./tools/build.sh windows
```

The build:

- pins the Ubuntu base image and validated Clang/LLVM/CMake/Ninja versions;
- fingerprints the Dockerfile and lock file, rebuilding the image only when the
  toolchain changes;
- validates submodules and their locked commits;
- reuses CMake/Ninja outputs and runs CTest;
- performs one clean rebuild when the toolchain fingerprint changes.

Use `-Reconfigure` or `--reconfigure` to force CMake configuration. Use
`-SkipTests` on PowerShell for build-only runs. For an explicit setup pass:

```powershell
.\tools\bootstrap.ps1
```

```bash
./tools/bootstrap.sh
```

Debug builds are under `build/linux-x64/debug`; Release builds are under
`build/linux-x64/release`. Pass `Release` to `build.sh`, or
`-Configuration Release` to `build.ps1`.

## Relink a game package

Prepare extracted disc data with the checked-in helper:

```bash
python3 tools/extract_psx_game.py "/path/to/game.cue" \
  --output "/path/to/game-package"
```

Build and relink through the same workflow:

```powershell
.\tools\build.ps1 -Target windows `
  -RelinkPackage .\path\to\game-package
```

```bash
./tools/build.sh windows --relink-package /path/to/game-package
```

`-RelinkJobs` controls PE compilation concurrency. Native PE chunks are
content-addressed, so unchanged chunks are reused on the next relink. Add
`-DisableRelinkCache` or `ANYPS1_DISABLE_CACHE=1` only for a deliberate full
rebuild.

The direct relinker interface is:

```bash
./build/linux-x64/debug/anyps1 --target windows /path/to/game-package
./build/linux-x64/debug/anyps1 --target linux /path/to/game-package
```

Windows output is `game.exe`; Linux output is `game.elf`.

## Package format

Packages use the versioned aggregate manifest and one extracted directory per
disc:

```text
game-package/
  manifest.json
  disc1/
    manifest.json
    SYSTEM.CNF
    <PS-X executable>
    media/
    ...
```

Raw CUE/BIN inputs and legacy monolithic `disc.bin` packages are not accepted
by the relinker. The aggregate manifest supports multiple discs while the
disc locator keeps sector and media metadata compact.

## Runtime

- GPU scanout uses Vulkan/SDL3 and scales to the current render-output size.
- The native runtime covers host MMIO, GPU, SPU, CD-ROM, DMA, timers,
  controllers, memory cards, and supported BIOS entry points.
- Real executable/format fixtures are checked in as reproducible JSON
  descriptions under `tests/fixtures/json`; generated binaries stay in the
  build tree.
- AnyPS1 uses Vulkan/SPIR-V for cross-platform graphics work.

See [TODO.md](TODO.md) for known format and platform gaps. Unsupported formats
and unsupported lowering states are errors, never silent success paths.

## Testing

```powershell
.\tools\build.ps1 -Target linux
.\tools\build.ps1 -Target windows
```

The CTest suite covers format parsing, MIPS/GTE lowering, BIOS/MMIO behavior,
GPU/VRAM, audio, CD-ROM, DMA, native output, and target parity. GitHub Actions
builds the same pinned container and runs the same build scripts.

## Diagnostics and input

Native tools use structured logging:

```bash
./build/linux-x64/debug/anyps1 --target windows /path/to/package \
  --log-level warning --log-format jsonl --log-stderr
```

Create `anyps1-input.ini` beside a relinked executable to override controller
bindings. The `[devices]` section accepts `digital`, `analog`, `mouse`, or
`multitap` for `port0`/`port1`, plus `port0_sub0` through `port1_sub3` for
multitap subports.

## Disclaimer

This project contains no game binaries or copyrighted game assets. Users must
supply lawfully obtained executable and disc images.

## License

See [LICENSE](LICENSE).
