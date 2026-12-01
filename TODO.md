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
  Guest MMIO store tracing identified two live FFVII DMA-range writes:
  PC `0x8003D2AC` stores `0x33333333` at `0x1F8010F0`, and PC `0x8003D924`
  stores `0` at `0x1F8010F4`. No guest store to GPU DMA2 MADR/BCR/CHCR
  `0x1F8010A0/A4/A8` was observed; resolve the startup CFG/address sequence
  that should precede those GPU DMA writes.
- [x] Restore MGS1/MGS2 startup past COP0 instruction
  `0x42080154` at reachable PC `0x800A2874`; both discs stopped before GPU
  activity in 20-second smokes; live GPU/VRAM output remained zero.
- [ ] Restore Tony Hawk past JR `0x800AF504`; the native runtime incorrectly
  reaches embedded data at `0x800AF510`. GPU output remains zero.
  Zero/JALR targets and low return addresses are reported explicitly; preserve
  this as a runtime pointer/stack-state gap, not a title-specific bypass.
- [ ] Restore Tekken startup past the live loop and dynamic JALR target zero;
  the remaining first instruction gap is COP0 `0x42081FBA` at
  `0x800B999C`, and 20-second smokes remain at `0x80086280`,
  `0x8008E574`, `0x8007AAF8`, zero DMA source, and zero GPU/VRAM output.
  Keep `0x42081FBA` unsupported until its exact COP0 semantics are
  implemented and covered by a synthetic fixture.
- [x] Restore Spyro startup past runtime PC `0x80062FD4`/`0x8005E4C4`;
  startup advanced to runtime `0x8005E4C4` with DMA activity, but GPU/VRAM
  output remained zero in the 20-second smoke.
- [ ] Restore Castlevania startup past live PC `0x80015BF4` and B0 vector
  `0x15`; the game emitted frame/DMA counters but no GPU counter.
  The 20-second smoke now advances to a JALR from `0x80011110` with target zero;
  RAM pointer `0x800A0000` remains zero. Implement runtime pointer-table
  initialization, not a title-specific address patch.
- [x] Load MDEC quantization and scale tables from DMA0. FFVII disc 1 on
  Windows passes decoder setup, CD Setmode and Setloc.
- [x] Deliver Windows ReadN data for a single MODE2/2352 track. Set
  `ANYPS1_CD_RAW_TRACK` to the raw track file (file sector zero corresponds
  to 00:02:00). The sector viewport fixture waits for INT1 and overwrites
  a RAM sentinel via DMA3 before drawing. Extracted directories are not
  sector images. Pregap reads, XA decoding and multi-track addressing are
  not supported by this path.
- [x] Correct the FFVII disc 1 Setloc on Windows: signed multiply now
  retains the high product and return-delay byte stores preserve adjacent
  fields. The relinked game requests LBA 16 (00:02:16).
- [ ] Verify first-frame progress with a matching raw disc 1 track. The
  extracted-files-only Windows smoke reaches the sector reader, with zero
  VRAM writes and changed frames before the missing-track diagnostic.
  The real-style GPU block CHCR `0x01000001` guard passes host/PE fixtures;
  live FFVII repeats CHCR `0x401`, while MADR/BCR remain zero and VRAM stays
  unchanged.
- [x] Deliver consecutive ReadN sectors while the CPU still has unread FIFO
  bytes, and complete Pause with INT3 followed by INT2.
- [ ] Resolve the startup overlay on an original-layout disc. A rebuilt
  data-track smoke on Windows read the volume descriptor, directories, and
  consecutive LBAs `0x1efa9` through `0x1efc7`, then reached an undispatched
  PC `0x800a0030` without a changed frame. Those LBAs fall inside a movie
  file on the rebuilt track; do not lower that payload as executable code.
  Repeated host presentations are not game-produced frames:
  compare `runtime_changed_frames` and `runtime_viewport_checksum` rather
  than `runtime_steps` or `runtime_frame` alone. Discs 2-3 remain unverified.
- [x] Deliver the CD `Getstat` response through the indexed status port.
  `relinked_cd_status_viewport` checks FIFO readiness, INT3 and I_STAT.CDROM
  before drawing its first pixel on both Linux and Windows.
- [x] Resolve the Windows pre-draw CD interrupt wait. FFVII disc 1 services
  interrupts and advances through `Getstat`, `Init` and `Demute`.
  `relinked_irq_hook_viewport` checks hook entry and interrupted-code resumption.
- [x] Implement and verify equivalent native interrupt-hook delivery on Linux.
  The Linux interrupt-hook fixture now initializes COP0 with IRQ enable,
  dispatches pending interrupts through the native host MMIO state, preserves
  and restores the interrupted register window, and verifies IRQ entry/resume
  behavior alongside the GPU and CD status viewports.
- [x] Verify direct GP0 and GPU DMA delivery through relinked Linux and
  Windows executables. `relinked_gpu_viewport` checks a four-color
  scanout, including an odd-length multi-row upload, a DMA2 source at zero, and a
  multi-block request interleaved with other channels' register writes.
- [x] Check branch-before-delay-slot ordering in the GPU viewport fixture.
  Windows also verifies signed and unsigned RAM/scratchpad loads, partial
  scratchpad stores, GPUSTAT stability and a multi-row VRAM-to-VRAM copy
  with nonzero source and destination Y coordinates.
  VRAM-to-RAM DMA and transfers over the synchronous 1M-word limit are
  unsupported. Cross-game gameplay verification remains outstanding.
- [x] Correct the Linux REGIMM fixture and BREAK lowering. REGIMM branches
  and all BLTZ/BGEZ link variants now pass native Linux and Windows tests.
  BREAK exits explicitly with the native BREAK status; reserved SPECIAL
  `0x2D` and title-specific `0x004236AD` encodings are no longer silently
  accepted as supported NOP instructions.
- [x] Correct host and Windows GP0 odd-size transfers and triangle rasterization;
  audit fixtures cover both, but live FFVII verification remains blocked before
  any payload-bearing DMA chain.
- [ ] Verify real gameplay audio relinking across the same reference games.
  SDL3 audio and SPU state bridges exist, but XA/CD-DA source writes and
  timing need cross-game verification.
- [x] Implement and verify native VRAM-to-host reads. GP0 C0 starts a
  row-major VRAM read at a supplied origin, C1 supplies width/height, and
  `0x1F801810` returns 16-bit pixels packed two per 32-bit word until the
  rectangle is exhausted. Shared host and Windows PE source checks pass.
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

- [ ] Complete BIOS semantic execution parity for A0/B0/C0 calls. Dispatch
  parity is fixture-enforced, but allocation/layout, event delivery, card,
  pad, timer, cache, and exception state still need cross-platform
  implementation-depth fixtures rather than catalog-only recognition.
- [ ] Automate DMA0/DMA1/DMA2/DMA3 and linked-list audits across Linux and
  Windows. Host state counters exist, but channel completion, blocking
  transfers, SPU DMA, MDEC chains, and VRAM-to-RAM limits need fixture parity.
- [ ] Add CI live-smoke automation that inventories instruction coverage,
  DMA/IRQ/CD/SPU activity, VRAM checksums, presented frames, and changed
  frames for every locally available extracted boot executable.
- [ ] Harden ELF and PE release validation: verify clean-machine runtime
  dependencies, entry points, section/layout invariants, and structured
  unsupported-state exits across both targets.

- [ ] Implement real game graphics through relinking: lower PS1 VRAM/framebuffer
  writes and GP0/GP1 drawing commands into native framebuffer presentation,
  preserve no emulator-style MIPS or BIOS runtime, and verify gameplay frames
  for the available reference games. GP0 rectangles/polygons/transfers, GP1
  display state, DMA block/linked-list fixtures, and changed-frame checksums
  pass; live FFVII still reaches no DMA source/MADR and has zero VRAM writes
  and an unchanged VRAM checksum.
- [ ] Implement real game audio through relinking: lower PS1 SPU/XA/CD-DA state
  into native SDL3 audio output, preserve no emulator-style runtime loop, and
  verify audio generation for the available reference games.
