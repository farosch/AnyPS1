# TODO

## Status

- [ ] Complete cross-game gameplay-frame verification for Tekken, Tony Hawk,
  Spyro, Castlevania, FFVII, and MGS. GP0/VRAM lowering and SDL presentation
  bridge, DMA delivery, and BIOS fixture paths now pass. FFVII currently
  advances beyond the startup RAM clear, `SYS(1/2)` critical-section calls, and
  SPU initialization. It reaches live GPU DMA2 CHCR writes but still produces
  no VRAM write or changed frame. The current generic control-flow blocker is a
  JALR at `0x8003D138` whose target is loaded as zero from guest pointer slot
  `0x80051518`; identify the missing pointer/callback initialization or state
  transition instead of bypassing the null target.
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

- [ ] Supply real-disc sectors to live CD-dependent startup and continue
  FFVII gameplay verification. The live PE now passes A0 `CdRemove`,
  `printf`, `GPU_cw`, and `FlushCache`, accepts stopped DMA1 setup, and
  reaches the first CD data read at LBA 16. Windows now accepts
  `ANYPS1_DISC_IMAGE`, `ANYPS1_CD_RAW_TRACK`, or a neighboring `disc.bin`;
  verify real raw/user-data tracks and resulting DMA3/GPU progress.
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
