# TODO

## Disc containers

- [ ] Add CHD support behind the shared sector-reader interface. CHD is not
  required for executable relinking; BIN/CUE and extracted packages remain
  the primary inputs.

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
    stack separate from the interrupted guest stack. Current runs then exit
    explicitly at undispatched PC `0x8008159C`, outside the statically lowered
    executable. Raw relocated executable modules found in referenced or
    packaged data containers are now pre-lowered on Windows as runtime-verified
    word variants, including internal entries and delay slots. Current native
    runs execute that overlay, advance beyond the logo sequence, and remain
    running through additional changed frames. Linux continues to fail
    explicitly for these raw relocated modules. Continue tracing menu/input
    and guest state progression toward the first gameplay frame.
  - **Tomorrow Never Dies:** advances through repeated IRQ dispatch, real
    24,592-word SPU-DMA upload, GPU linked-list traffic, 70+ changed frames,
    and sustained mixed-audio sampling. A standalone `0xFFFFFFFF` GP0 padding
    marker is now accepted as a no-op while the same value remains valid
    transfer payload. The current blocker is absence of a keyed SPU voice
    (mixed-audio output remains at peak zero), not the earlier timer loop or
    GPU termination.
  - **MGS discs 1–2:** stop on unsupported C0 `SysInitMemory` function `0x08`
    from `0x8009AECC`; implement the shared BIOS semantic state needed by this
    startup path.
  - Fresh 8- and 15-second headless sweeps, including scripted Cross input,
    produced no nonzero mixed-audio peak. Spyro is now the first available
    reference with fresh nonzero VRAM and changed framebuffer evidence.
- [ ] Use an original-layout raw disc for FFVII overlay/startup verification.
  Rebuilt-track reads entered movie payload ranges and must not be lowered as
  executable code. Discs 2–3 remain unverified.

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
