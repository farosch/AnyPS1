# TODO

## Status

- [ ] Complete cross-game gameplay-frame verification for Tekken, Tony Hawk,
  Spyro, Castlevania, FFVII, and MGS. GP0/VRAM lowering and SDL presentation
  bridge pass fixtures. FFVII is the first live case with DMA/GP1 state and
  VRAM lowering, but it remains at zero nonzero-VRAM pixels in the startup
  smoke.
  Linux cross-game smokes now relink and advance without instruction gaps for
  FFVII, Castlevania, and MGS. In unchanged-source host smokes, FFVII emitted
  247 repeated viewport checksums, Castlevania 406, and MGS 94, all at the
  unchanged checksum `0x2dfd0383`; Spyro stopped at reserved SPECIAL
  `0x004236AD`, and Tekken stopped at COP0 `LWC0 0xC000C000`. Generic timer
  MMIO, runtime/MMIO gap tracing, chunk-safe JALR BIOS labels, and C0
  CardAuto return lowering now pass fixtures and the 20-second FFVII smoke
  completes, but no live changed VRAM frame is claimed.
  Live FFVII DMA tracing now reports MADR/BCR/CHCR all zero, with GPU DMA
  counter 1 and zero GPU VRAM writes across 247 viewport samples. This isolates
  the live blocker before the GPU DMA registers, not in linked-list payload
  execution: store lowering and DMA register delivery must be verified next.
  A broader live DMA-range trace observed stores to `0x1F8010F0` and
  `0x1F8010F4`, but no writes to GPU DMA2 MADR/BCR/CHCR `0x1F8010A0`,
  `0x1F8010A4`, or `0x1F8010A8`. The live executable is therefore not reaching
  the GPU DMA2 register sequence; this gap must be fixed generically in
  effective-address construction/store lowering, not by assuming DMA activation.
  Guest-PC tracing resolved these live writes: FFVII PC `0x8003D2AC` stores
  `0x33333333` to IRQ/MMIO-adjacent `0x1F8010F0`, and PC `0x8003D924` stores
  `0` to `0x1F8010F4`. Their executable pointer table contains IRQ/timer
  addresses, so these are peripheral control writes rather than GPU DMA2 setup.
  A synthetic MADR/BCR/CHCR setup fixture now verifies Linux host MMIO delivery
  for MADR `0x00100000`, BCR/CHCR setup `0x00000401`, and Windows PE source
  state for the DMA register fields. The live FFVII smoke remains unchanged:
  the fixture proves lowering, while the live executable still never delivers
  nonzero GPU DMA2 register writes.
  Current remote baseline: all 92 CTest tests pass, including host integration,
  COP0 LWC0, DMA2 setup, BIOS execution and PE staging fixtures. FFVII still
  emits 247 unchanged viewport checksums, MADR/BCR/CHCR remain zero, GPU DMA
  remains zero VRAM writes, and no GP0/GP1 write is traced. Guest stores reach
  only IRQ/DMA-adjacent peripheral addresses `0x1F8010F0/0x1F8010F4`.
  Live guest-PC MMIO tracing identified only peripheral writes:
  `0x8003D2AC -> 0x1F8010F0 = 0x33333333` and
  `0x8003D924 -> 0x1F8010F4 = 0`. No direct GP0/GP1 or GPU DMA2 MADR/BCR/CHCR
  writes were observed across 247 viewport samples.
  Guest MMIO store tracing identified two live FFVII DMA-range writes:
  PC `0x8003D2AC` stores `0x33333333` at `0x1F8010F0`, and PC `0x8003D924`
  stores `0` at `0x1F8010F4`. No guest store to GPU DMA2 MADR/BCR/CHCR
  `0x1F8010A0/A4/A8` was observed; resolve the startup CFG/address sequence
  that should precede those GPU DMA writes.
  Real-disc XA/CD-DA inventory is reproducible across repeated runs, with
  deterministic sector, peak, FNV-1a, and SHA-256 evidence. Relinked
  cross-game SDL audio output remains open until real gameplay smoke is verified.
- [ ] Restore Tony Hawk past JR `0x800AF504`; the native runtime incorrectly
  reaches embedded data at `0x800AF510`. GPU output remains zero.
  Zero/JALR targets and low return addresses are reported explicitly; preserve
  this as a runtime pointer/stack-state gap, not a title-specific bypass.
  Trace the loaded `$ra`/JR target provenance and heap/pointer initialization
  generically until execution leaves the payload-range gap.
- [ ] Restore Tekken startup past the live loop and dynamic JALR target zero;
  the remaining first instruction gap is COP0 `0x42081FBA` at
  `0x800B999C`, and 20-second smokes remain at `0x80086280`,
  `0x8008E574`, `0x8007AAF8`, zero DMA source, and zero GPU/VRAM output.
  Keep `0x42081FBA` unsupported until its exact COP0 semantics are
  implemented and covered by a synthetic fixture.
- [ ] Restore Castlevania startup past live PC `0x80015BF4` and B0 vector
  `0x15`; the game emitted frame/DMA counters but no GPU counter.
  The 20-second smoke now advances to a JALR from `0x80011110` with target zero;
  RAM pointer `0x800A0000` remains to be remeasured after generic payload
  pointer-table initialization. The relinker now discovers payload pointer
  slots and seeds RAM for supported executable targets; verify live evidence
  before closing this item.
- [ ] Verify first-frame progress with a matching raw disc 1 track. The
  extracted-files-only Windows smoke reaches the sector reader, with zero
  VRAM writes and changed frames before the missing-track diagnostic.
  The real-style GPU block CHCR `0x01000001` guard passes host/PE fixtures;
  live FFVII repeats CHCR `0x401`, while MADR/BCR remain zero and VRAM stays
  unchanged.
- [ ] Resolve the startup overlay on an original-layout disc. A rebuilt
  data-track smoke on Windows read the volume descriptor, directories, and
  consecutive LBAs `0x1efa9` through `0x1efc7`, then reached an undispatched
  PC `0x800a0030` without a changed frame. Those LBAs fall inside a movie
  file on the rebuilt track; do not lower that payload as executable code.
  Repeated presentations are not game-produced frames; use
  `runtime_changed_frames` and `runtime_viewport_checksum`. Raw 2048/2352
  bounds and host Setloc/ReadN state now pass synthetic coverage, but live
  original-layout startup and Discs 2–3 remain unverified.
- [ ] Verify Tomorrow Never Dies first-frame startup. The PAL Europe disc
  image boots `SLES_013.24` on Windows and advances through 249 host frames
  with real CD/SPU/DMA state. DMA source `0x1e010`, CHCR
  `0x01000401`, DMA count, and IRQ/BIOS delivery progress, but GPU and VRAM
  counters remain zero, the VRAM checksum is unchanged, and no frame changes.
  Stack-frame SW/LW at `0x801FFFFC`/`0x801FFFxx` now passes generic memory
  boundary fixtures on Windows and Linux, so the live stop is not known to be
  a stack setup defect. The live smoke remains unchanged after that check:
  frame 249 still ends at PC/RA `0x07000000`.
  The earlier unresolved PC/RA `0x07000000` stop was followed by a
  later-address trace. At guest PC `0x80019b9c` (`SH`) the effective address
  was `0x1f0039a2`; preceding `ADDU` operands were `0x1f801da2` and
  `0x1f801c00`. Preserve this as a native arithmetic/control-flow and
  host-state gap, not a title-specific bypass or fabricated frame.

## Real gameplay output

- [ ] Resolve live FFVII effective-address store delivery. Synthetic MADR,
  BCR, and CHCR store fixtures pass, but live FFVII has observed only
  `0x1F8010F0`/`0x1F8010F4` peripheral writes and no GPU DMA2
  MADR/BCR/CHCR writes. Trace generic effective-address construction and
  store delay-slot state; do not title-special-case addresses.
- [x] Implement generic COP0 `LWC0` lowering. A synthetic fixture now
  verifies Linux ELF and Windows PE lowering; exact Tekken reserved encodings
  remain open.
- [ ] Implement Tekken reserved COP0 encoding `0x42081FBA` with exact semantics
  and a synthetic fixture; do not classify it as a generic NOP.

- [x] Automate DMA0/DMA1/DMA2/DMA3 and linked-list audits across Linux and
  Windows. Host state counters exist, but channel completion, blocking
  transfers, SPU DMA, MDEC chains, and VRAM-to-RAM limits need fixture parity.
  Verify channel completion/IRQ state and reject truncated or unbounded
  DMA chains explicitly.
- [x] Harden ELF and PE release validation: verify clean-machine runtime
  dependencies, entry points, section/layout invariants, and structured
  unsupported-state exits across both targets.
  Add clean-directory relocation tests, missing-SDL diagnostics, and
  Windows DLL dependency validation.

- [ ] Implement real game graphics through relinking: lower PS1 VRAM/framebuffer
  writes and GP0/GP1 drawing commands into native framebuffer presentation,
  preserve no emulator-style MIPS or BIOS runtime, and verify gameplay frames
  for the available reference games. GP0 rectangles/polygons/transfers, GP1
  display state, DMA block/linked-list fixtures, and changed-frame checksums
  pass on both targets; live gameplay frame verification remains open.
- [ ] Implement real game audio through relinking: lower PS1 SPU/XA/CD-DA state
  into native SDL3 audio output, preserve no emulator-style runtime loop, and
  verify audio generation for the available reference games.
  Cross-game boot-executable analysis now finds CD-ROM, SPU, and DMA references
  in all 10 available reference games. Repeated real-disc inventory finds
  deterministic XA/CD-DA sector, peak, FNV-1a, and SHA-256 evidence across
  984 playable images. Synthetic host, SPU, CD-DA, XA timing, and PE fixtures
  pass, but relinked gameplay audio peak/checksum equivalence remains open.
  Real-disc XA/CD-DA inventory is reproducible across repeated 1263-image
  runs, with deterministic peak and SHA-256 evidence. Cross-game relinked
  SDL/peak/checksum output remains open until real gameplay smoke is verified.
  Real-disc inventory now reports deterministic XA/CD-DA sector, frame,
  peak, FNV-1a, and SHA-256 evidence in `real-audio-inventory.json`, but
  cross-game relinked SDL output peak/checksum verification remains open.
  Add cross-game XA/CD-DA timing fixtures, verify channel volume/ADSR state,
  and compare generated audio peaks/checksums rather than only SPU register
  write counters.
  Generic synthetic timing fixtures are present; real-disc cross-game output
  verification remains open.
