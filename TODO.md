# TODO

## Formats and persistence

- [ ] Add CHD support through the shared sector-reader interface. BIN/CUE and
  extracted packages remain the primary relinker inputs.
- [ ] Add direct CUE parsing to generated Windows output. It must match the
  Linux track, pregap, and raw-sector geometry without requiring extraction.
- [ ] Add import/export for PocketStation, GME, VMP, and vendor-specific
  memory-card containers while keeping raw 128 KiB `.mcd` persistence as the
  internal format.

## Native lowering

- [ ] Replace synchronous GPU DMA with resumable slices. Preserve MADR,
  BCR, CHCR, DREQ, DICR, and IRQ completion state across host ticks, and fail
  explicitly if a malformed transfer cannot make progress.
- [ ] Preserve partial-row and held-halfword behavior when a VRAM upload is
  cancelled with GP1(01h).
- [ ] Model PAL/NTSC CRTC scanline, alternating interlace-field, VBlank, and
  DREQ timing independently from host presentation cadence.
- [ ] Implement nonzero MDEC RLE dequantization, IDCT, and YUV macroblock output
  through DMA1; zero-coefficient output is already covered.
- [ ] Implement the BIOS C0 `SysInitMemory` function `0x08` state and table
  initialization needed by real guests.
- [ ] Add hardware-derived GTE vectors for overflow, division, color, and
  perspective edge cases beyond the current synthetic conformance coverage.
- [ ] Add narrow diagnostic coverage for unsupported COP0, GTE, BIOS, and
  instruction states only when a real guest reaches each state.

## Reference-game progression

- [ ] Verify the first gameplay frame and sustained input progression for
  Tekken 3, Tony Hawk, Spyro, Castlevania, FFVII, MGS, and Tomorrow Never Dies.
- [ ] Resolve the common indirect-target-zero startup path at `0x8003D138` in
  FFVII, then verify all discs using an original-layout raw disc.
- [ ] Verify PAD/MMIO initialization and menu progression from Spyro's
  streamed FMV sequence.
- [ ] Verify Tomorrow Never Dies beyond its nonzero MDEC/DMA1 blocker.
- [ ] Verify common timer and interrupt startup progression for Tony Hawk,
  Castlevania, and Tekken without title-specific compatibility code.

## Gameplay media

- [ ] Verify sustained gameplay SPU output: active voices, nonzero samples,
  peak, and checksum from the available reference games. CD-DA/XA transport,
  decoding, resampling, and synthetic SPU/DMA4 coverage already exist.
