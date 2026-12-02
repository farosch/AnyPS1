# TODO

## Gameplay startup

- [ ] Verify cross-game first gameplay frames for Tekken, Tony Hawk, Spyro,
  Castlevania, FFVII, MGS, and Tomorrow Never Dies.
  - **Tony Hawk:** JR `0x800AF504` incorrectly reaches data at `0x800AF510`;
    trace `$ra`/heap initialization generically.
  - **Tekken:** startup repeatedly polls after IRQ delivery with zero GPU/SPU
    gameplay output; trace CD/pointer state and dynamic JALR targets.
  - **Castlevania:** `DRA.BIN` overlays now lower and execute, standard GP1
    state commands pass, and the guest fills roughly 400K nonzero VRAM texels;
    it remains in the CD/event polling loop before gameplay draw commands.
  - **FFVII:** accepts GPU type queries and the CD Init/Setmode sequence, then
    remains in its generic CD/event polling loop with no GP0 data, DMA3, or
    VRAM writes. Trace the pending INT3/event queue transition.
  - **Tomorrow Never Dies:** standard GP1 state commands now pass and the guest
    reaches framebuffer clears and SPU DMA4 uploads; it waits on the next CD
    Setloc/INT3 transition before gameplay draw commands.
  - **MGS/TND:** startup progresses but remains before verified gameplay GPU or
    SPU state.
- [ ] Use an original-layout raw disc for FFVII overlay/startup verification.
  Rebuilt-track reads entered movie payload ranges and must not be lowered as
  executable code. Discs 2–3 remain unverified.

## Native graphics

- [x] Present a deterministic synthetic relinked frame through the shared
  Vulkan-backed native host path.
- [ ] Produce verified gameplay frames from real guest GPU state. GP0
  rectangles/polygons/transfers, GP1 display state, DMA block/linked-list,
  shaded/textured quads, VRAM texture sampling, VRAM checksums, and synthetic
  changed-frame presentation pass on Linux and Windows. Native windows require
  SDL's Vulkan renderer; live gameplay output remains open.

## Native audio

- [ ] Produce verified gameplay audio from the available reference games.
  - CD-DA and XA decoding, resampling, checksums, SPU ADPCM/ADSR mixing, and
    DMA4 SPU upload all pass synthetic and real-sector equivalence tests.
  - A relinked DMA4 fixture verifies transferred words, active voices,
    nonzero frames, and nonzero peak.
  - All 10 local disc images pass sector-level XA/CD-DA equivalence.
  - A fresh 10-disc live run reaches only BIOS SPU probes: zero DMA4 transfer,
    pitch `0x3fff`, start `0x1000`, zero ADSR, SPU control `0x0707`.
    Continue startup/control-flow work until a guest performs real DMA4 upload
    and key-on with SPU output enabled, then verify audio peak/checksum.

## Native lowering architecture

- [x] Share decoded instruction/block IR between Linux and Windows lowering.
- [x] Link reusable Windows host runtime behavior through a compiled C ABI.
- [x] Split GPU, SPU, CD, DMA, and scheduler state into focused runtime state.
- [x] Verify a synthetic end-to-end native frame/audio milestone in CTest.
