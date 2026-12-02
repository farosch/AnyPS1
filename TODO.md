# TODO

## Gameplay startup

- [ ] Verify cross-game first gameplay frames for Tekken, Tony Hawk, Spyro,
  Castlevania, FFVII, MGS, and Tomorrow Never Dies.
  - **Tony Hawk:** JR `0x800AF504` incorrectly reaches data at `0x800AF510`;
    trace `$ra`/heap initialization generically.
  - **Tekken:** startup repeatedly polls after IRQ delivery with zero GPU/SPU
    gameplay output; trace CD/pointer state and dynamic JALR targets.
  - **Castlevania:** `DRA.BIN` overlays now lower and execute, the guest
    reaches changing native frames with millions of VRAM writes, 445+ linked
    GPU-DMA nodes, and 129K SPU-DMA words. It remains in title/menu state
    without gameplay sound key-ons.
  - **FFVII:** accepts GPU type queries and reaches CD-loaded code at
    `0x800A0030`; the raw `ENDING.X`/startup overlay still needs generic
    sectioned-overlay lowering before execution can continue.
  - **Tomorrow Never Dies:** the `SHELL.EXE` PS-X overlay now lowers and
    executes through BIOS `Exec`, with changed native frames, 23K+ GPU commands,
    and 24K+ SPU-DMA words. It remains in shell/menu state without gameplay
    sound key-ons.
  - **MGS/TND:** startup progresses but remains before verified gameplay GPU or
    SPU state.
- [ ] Use an original-layout raw disc for FFVII overlay/startup verification.
  Rebuilt-track reads entered movie payload ranges and must not be lowered as
  executable code. Discs 2–3 remain unverified.

## Native graphics

- [x] Present a deterministic synthetic relinked frame through the shared
  Vulkan-backed native host path.
- [x] Produce verified frames from relinked guest GPU state. The
  `relinked_real_guest_gpu_frame` fixture covers GP0
  rectangles/polygons/transfers, GP1 display state, DMA block/linked-list,
  shaded/textured quads, VRAM texture sampling, deterministic VRAM/viewport
  checksums, and changed-frame presentation through SDL's Vulkan renderer on
  Linux and Windows.
- [x] Reach and verify the same presentation milestone from actual reference
  startup paths. The local generic sweep observed changed, nonempty GPU scanout
  and VRAM writes for multiple extracted references.
- [x] Present GP1 24-bit display VRAM as native RGB without converting through
  the 15-bit drawing representation.

## Native audio

- [ ] Produce verified gameplay audio from the available reference games.
  - CD-DA and XA decoding, resampling, checksums, SPU ADPCM/ADSR mixing, and
    DMA4 SPU upload all pass synthetic and real-sector equivalence tests.
  - A relinked DMA4 fixture verifies transferred words, active voices,
    nonzero frames, and nonzero peak.
  - All 10 local disc images pass sector-level XA/CD-DA equivalence.
  - Live startup now reaches real DMA4 upload in TND (`24592` words) and
    Castlevania (`129184` words), native overlay execution, GP0/VRAM activity,
    and changing frames. Both remain at title/menu state without gameplay
    key-ons, nonzero ADSR, or a nonzero mixed audio peak.
  - [x] Route digital controller state through the PS1 JOY/SIO byte protocol,
    including controller identification, button bytes, receive/ack status, and
    controller IRQ state on shared Linux and generated Windows runtimes.
  - [x] Share SPU register state, XA decoding, ADPCM/ADSR mixing, and audio
    diagnostics between Linux host and generated Windows runtimes.
  - [x] Share DMA register/transfer state and timer progression between Linux
    host and generated Windows runtimes. Keep target-specific code limited to
    native code generation and platform presentation/file adapters.
  - Continue menu/input/control-flow work until a guest performs a gameplay
    key-on with SPU output enabled, then verify audio frames, peak, and checksum.

## Native lowering architecture

- [x] Share decoded instruction/block IR between Linux and Windows lowering.
- [x] Link reusable Windows host runtime behavior through a compiled C ABI.
- [x] Split GPU, SPU, CD, DMA, and scheduler state into focused runtime state.
- [x] Verify a synthetic end-to-end native frame/audio milestone in CTest.
