# TODO

## Disc containers

- [ ] Add CHD support behind the shared sector-reader interface. CHD is not
  required for executable relinking; BIN/CUE and extracted packages remain
  the primary inputs.
- [ ] Add direct CUE parsing to generated Windows output. Packaged raw
  `disc.bin` images already use shared manifest-backed multi-track geometry;
  direct `ANYPS1_DISC_IMAGE=*.cue` parsing is currently Linux-only and fails
  explicitly on Windows.

## Memory cards

- [ ] Add wrapper import/export support for PocketStation, GME, VMP, and
  vendor-specific memory-card containers. Native runtime persistence remains
  deliberately limited to exact raw 128 KiB `.mcd` images.

## Gameplay startup

- [ ] Verify cross-game first gameplay frames for Tekken, Tony Hawk, Spyro,
  Castlevania, FFVII, MGS, and Tomorrow Never Dies.
  - **Tony Hawk:** advances past callback stack corruption and materialized
    BIOS-table dereferences. It now remains in its VBlank work loop around
    `0x8004E8AC` after issuing one black rectangle and GPU linked-list
    traffic, with zero nonzero VRAM output.
  - **Tekken:** now executes the ASCII-looking `addu` target at `0x8008F8C8`,
    accepts `GetTD` command `0x14` with manifest-backed multi-track timing, and
    advances through repeated CD DMA3, GP1 setup, 62K SPU-DMA words, linked-list
    GPU DMA, and 5K+ IRQ entries. It remains in active startup/device polling
    before nonzero VRAM or audio gameplay output.
  - **Castlevania:** a fresh run reaches CD traffic and one IRQ entry, then
    remains in a timer-read loop around `0x8001532C` with no GPU/SPU writes or
    PAD initialization.
  - **FFVII discs 1–3:** all accept the initial GPU queries, then exit at
    `0x8003D138` with an indirect target of zero. Resolve the common startup
    function/table initialization path before adding title-specific work.
  - **Spyro:** now advances through VBlank callbacks after correct branch
    closure/load-delay lowering, materialized BIOS vector tables, wrapped
    packed-arithmetic operations, and preserved native-call guest stacks. The
    full 512x480 24-bit display is visible. Interlaced 480i scanout now
    repeats the 240 stored rows instead of exposing unrelated VRAM, and the
    logo sequence remains readable through the next transfer sequence. Current
    native Windows runs reach 39 GPU transfers, four linked-list nodes, and
    0x196EF nonzero VRAM texels. SPU DMA4 also wraps at the 512 KiB SPU RAM
    boundary, and Windows PE output can stage an explicitly configured
    `SDL3.dll`. BIOS file writes to handles 1 and 2 now use host stdout/stderr
    so unsupported-handle retries do not mask later guest event and menu/input
    progress. CD sectors observe a shared media-rate interval after each
    whole-sector transfer. HookEntryInt contexts keep the dedicated handler
    stack separate from the interrupted guest stack.     Raw relocated executable modules found in referenced or packaged data
    containers are now discovered for both Linux and Windows, and Linux
    preserves the PS1 load-delay-slot write that selects their initialized
    register state. CD DMA3 can target scratchpad, SetFilter/ReadS stream XA
    sectors, and Getparam/Getloc responses keep the loader synchronized.
    Interrupt stacks are selected by physical address so scratchpad and KSEG
    ranges do not overlap. Current Linux runs advance through 1,100+ changed
    frames, 500+ linked-list transfers, 190+ polygons, and nonzero XA audio
    without CD, VSync, load-time, or runtime gaps in a bounded 60-second run.
    PAD/MMIO input remains uninitialized during that streamed sequence.
    Continue tracing menu completion and guest input progression toward the
    first gameplay frame.
  - **Tomorrow Never Dies:** advances through repeated IRQ dispatch, real
    24,592-word SPU-DMA upload, GPU linked-list traffic, 200+ changed frames,
    and sustained media/audio activity. Standalone `0xFFFFFFFF` GP0 padding
    remains distinct from transfer payload. GP0 `0x00` now preserves display
    state, and GP1 mode bits correctly distinguish NTSC/PAL, 15/24-bit color,
    and interlace so its 640x240 15-bit PAL loading frame is complete, clean,
    and centered when the SDL window is resized. Scripted Cross input advances
    through repeated DMA6 OTC table clears, 738 presented frames, and 555
    changed frames without a runtime gap in a fresh bounded run. Table commands
    and compressed input now reach MDEC request DMA, and the post-loading title
    transition is reached. Zero-coefficient MDEC blocks now complete DMA1 output;
    the current blocker is decoding nonzero RLE/YUV macroblocks through DMA1
    control `0x01000200`. Keyed SPU output also remains silent.
  - **MGS discs 1–2:** stop on unsupported C0 `SysInitMemory` function `0x08`
    from `0x8009AECC`; implement the shared BIOS semantic state needed by this
    startup path.
  - Fresh 8- and 15-second headless sweeps, including scripted Cross input,
    produced no nonzero mixed-audio peak. Spyro is now the first available
    reference with fresh nonzero VRAM and changed framebuffer evidence.
- [ ] Use an original-layout raw disc for FFVII overlay/startup verification.
  Rebuilt-track reads entered movie payload ranges and must not be lowered as
  executable code. Discs 2–3 remain unverified.

## Video lowering

- [ ] Replace synchronous GPU DMA with a resumable timing model. Gate block
  transfers on GPUSTAT/DREQ, preserve MADR/BCR/CHCR between slices, and
  defer DICR/I_STAT assertion until transfer completion. Keep a defensive
  transfer limit only as an explicit malformed-state error.
- [ ] Finish P1 partial A0 row flush semantics. GP1(01h) now terminates an
  incomplete upload, but it must also preserve and commit the held
  halfword/partial row behavior measured by the GPU variants being modeled.
- [ ] Use display-range-derived dimensions in generated Windows output as
  well as shared scanout. Preserve the current 640x480 host presentation
  surface while sizing/sampling the guest viewport from GP1(06h)/(07h).
- [ ] Record exact CRTC field/scanline timing independently of host frame
  cadence, including PAL/NTSC alternating interlace lengths and VBlank level
  behavior.
- [ ] Add asynchronous GPU DMA and VBlank/IRQ scheduling to the generated
  Windows runtime, matching the shared runtime event progression.

- [x] Drive flat, opaque, unmasked GPU primitives through Vulkan directly.
  GP0 polygons, rectangles, sprites, and lines are rasterized into a
  1024x512 Vulkan render target and copied back into authoritative CPU VRAM;
  textured, blended, dithered, shaded, and mask-dependent draws retain the
  verified software fallback.
- [ ] Extend direct Vulkan primitive shading to textured, Gouraud, dithered,
  semi-transparent, and mask-dependent PS1 commands, then retire the
  corresponding per-primitive software fallback paths.
- [ ] Add independent hardware-derived GTE vectors for cycle- and flag-exact
  overflow, division, color, and perspective edge cases. The shared Linux
  and generated Windows runtimes now use one implementation, but current
  coverage is synthetic conformance coverage rather than full hardware traces.

## Relinker core

- [ ] Implement nonzero MDEC RLE/YUV macroblock decoding through DMA1
  output control `0x01000200`; zero-coefficient blocks already complete.
- [ ] Implement shared BIOS `C0 SysInitMemory` function `0x08` and the
  state/table setup it depends on.
- [ ] Resolve FFVII indirect target zero at `0x8003D138` and classify the
  original-layout/raw-disc overlay path separately from rebuilt track input.
- [ ] Complete common timer/interrupt startup progression for Tony Hawk,
  Castlevania, and Tekken before adding title-specific compatibility rules.
- [ ] Verify PAD/MMIO input initialization during streamed Spyro sequences,
  then continue through menu selection to the first gameplay frame.
- [ ] Preserve explicitly unsupported COP0/GTE/BIOS/instruction states with
  visible diagnostics; add coverage only when a real guest reaches them.

## Native audio

- [ ] Produce verified gameplay audio from the available reference games.
  - CD-DA and XA decoding, resampling, checksums, SPU ADPCM/ADSR mixing, and
    DMA4 SPU upload all pass synthetic and real-sector equivalence tests.
  - A relinked DMA4 fixture verifies transferred words, active voices,
    nonzero frames, and nonzero peak.
  - All 10 local disc images pass sector-level XA/CD-DA equivalence.
  - Live startup now reaches real DMA4 upload in TND (`24592` words) and
    Castlevania (`129184` words), native overlay execution, GP0/VRAM activity,
    and changing frames in dedicated longer runs. The fresh common cross-game
    startup sweep still stalls earlier on its traced timer/interrupt blockers;
    preserve these longer-run regressions as coverage for overlay startup.
  - [x] Route digital JOY/SIO input and BIOS PAD buffers through shared
    Linux/Windows runtime state, including scripted headless input.
  - [x] Snapshot HookEntryInt contexts, isolate IRQ native call depth, and
    canonicalize physical-RAM JALR/JR targets without title-specific paths.
  - [x] Skip unchanged headless framebuffer rasterization while continuing
    timer, CD, IRQ, and audio progression.
  - Continue menu/input/control-flow work until a guest performs a gameplay
    key-on with SPU output enabled, then verify audio frames, peak, and checksum.
  - The relinker now schedules SPU samples from CPU cycles, decodes complete
    XA sound groups with persistent predictors, and retains CD audio in a
    bounded FIFO. Remaining verification is actual gameplay output and
    reference comparisons, not missing register or transport infrastructure.
