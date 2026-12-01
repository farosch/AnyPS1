# TODO

## Status

- [ ] Complete cross-game gameplay-frame verification for Tekken, Tony Hawk,
  Spyro, Castlevania, FFVII, and MGS. GP0/VRAM lowering and SDL presentation
  bridge, DMA delivery, and BIOS fixture paths now pass. FFVII currently
  advances beyond the startup RAM clear, `SYS(1/2)` critical-section calls, and
  SPU initialization, A0 GPU/flush/cache calls, and stopped DMA1 setup. The
  current extracted-files-only blocker is the first CD read, so continue with a
  real track before claiming graphics progress.
  Real-disc XA/CD-DA inventory is reproducible across repeated runs, with
  deterministic sector, peak, FNV-1a, and SHA-256 evidence. Relinked
  cross-game SDL audio output remains open until real gameplay smoke is verified.
- [x] Correct MGS static coverage classification. The 145 reported gaps were
  data-table words falsely reached because the Python audit treated the
  fallthrough after an unconditional `J` as code; it now matches native CFG
  semantics. Reserved opcode-0x34 and COP0 encoding checks also match the C++
  payload classifier. Disc 1 and Disc 2 MGS executables now report zero
  unsupported reachable instructions; five conservative unknown words remain
  in a clearly data-shaped table rather than lowerable instructions.
- [ ] Restore Tony Hawk past JR `0x800AF504`; the native runtime incorrectly
  reaches embedded data at `0x800AF510`. GPU output remains zero.
  Zero/JALR targets and low return addresses are reported explicitly; preserve
  this as a runtime pointer/stack-state gap, not a title-specific bypass.
  Trace the loaded `$ra`/JR target provenance and heap/pointer initialization
  generically until execution leaves the payload-range gap.
- [ ] Restore Tekken startup past the live loop and dynamic JALR target zero;
  `0x42081FBA` at `0x800B999C` is table data surrounded by non-code words,
  not a reachable COP0 instruction. Current 20-second smokes progress through
  IRQ delivery and repeatedly execute the startup poll path with zero GPU/VRAM
  output; continue tracing the missing CD/pointer state rather than adding a
  reserved COP0 lowering.
- [ ] Restore Castlevania startup past live PC `0x80015BF4` and B0 vector
  `0x15`; the game emitted frame/DMA counters but no GPU counter.
  The 20-second smoke now advances to a JALR from `0x80011110` with target zero;
  RAM pointer `0x800A0000` remains to be remeasured after generic payload
  pointer-table initialization. The relinker now discovers payload pointer
  slots and seeds RAM for supported executable targets; verify live evidence
  before closing this item. Original-track verification now honors the
  generic B0 `sim:`/`cdrom:` file aliases, loads `DRA.BIN`, and jumps to
  its authentic overlay entry `0x800E3988`. Matching `sim:`/`cdrom:`
  payloads are now discovered and directly lowered as additional native
  code regions. No-IRQ B0 `ReturnFromException` calls now return to the
  caller; the original-disc ELF then reaches MMIO `0x1F801020` value
  `0x1325`, which is now latched as generic PS1 memory-control state.
  Direct-call and post-return entry discovery now covers native BIOS
  return continuations and dynamically entered functions. The reference
  ELF progresses through multiple IRQ entries. A0 file buffer addresses
  are now normalized from KSEG pointers; the original-disc ELF reaches a
  stable poll loop instead of faulting, but still has no GPU writes.
  Linux CD ReadN now shares the common sector/FIFO/DMA3 state machine,
  and HBlank/VBlank timing advances through explicit clock and I_STAT
  state; the guest worker still waits for its CD callback completion.
- [ ] Verify first-frame progress with a matching raw disc 1 track. The
  extracted-files-only Windows smoke reaches the sector reader, with zero
  VRAM writes and changed frames before the missing-track diagnostic.
  The real-style GPU block CHCR `0x01000001` guard passes host/PE fixtures;
  live FFVII repeats CHCR `0x401`, while MADR/BCR remain zero and VRAM stays
  unchanged. The checked-in CD-sector PE fixture now observes INT1, completes
  DMA3, writes VRAM, and presents a changed frame. Real disc sectors remain
  required for first-frame gameplay verification. FFVII now accepts repeated
  `Setmode` after INT3 acknowledgement and reaches the first sector read at
  LBA 16.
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
  image boots `SLES_013.24` on Windows with CD/SPU/DMA and IRQ/BIOS progress.
  Native A0 `memcpy` and `strcpy` semantics now pass both Linux and Windows
  fixtures; the live path reaches DMA2 progress and the first CD read at LBA
  16. GPU/VRAM remain zero until a matching real track is supplied.

## Real gameplay output

- [ ] Supply real-disc sectors to live CD-dependent startup and continue
  FFVII gameplay verification. The live PE now passes A0 `CdRemove`,
  `printf`, `GPU_cw`, and `FlushCache`, accepts stopped DMA1 setup, and
  passes the first CD data read at LBA 16. Windows now accepts
  `ANYPS1_DISC_IMAGE`, `ANYPS1_CD_RAW_TRACK`, or a neighboring `disc.bin`;
  synthetic 2352-byte raw and 2048-byte user-data tracks both complete
  CD-to-RAM DMA3 and change the GPU viewport. A rebuilt 2048-byte FFVII
  disc also advances beyond that read and reaches 0x18 DMA register
  accesses, but still has no GPU writes. Generic A0 `strncmp` (`0x18`)
  is now implemented and verified by Linux/Windows fixtures; live
  A0 `strcmp` (`0x17`) and result-preserving BIOS returns are implemented
  and fixture-verified. The live runtime reaches `PC 0x800a0030` after
  `0x130` DMA register writes and `0x4cd` IRQ entries; that address lies
  outside the original executable and is disc-loaded code. The original
  raw track reproduces that state, and matching guest overlays can now be
  directly lowered; continue verifying the FFVII overlay mapping before
  claiming a changed first frame.
- [x] Implement generic COP0 `LWC0` lowering. A synthetic fixture now
  verifies Linux ELF and Windows PE lowering.

- [x] Automate DMA0/DMA1/DMA2/DMA3 and linked-list audits across Linux and
  Windows. Host state counters exist, but channel completion, blocking
  transfers, SPU DMA, MDEC chains, and VRAM-to-RAM limits need fixture parity.
  Verify channel completion/IRQ state and reject truncated or unbounded
  DMA chains explicitly.
  Started DMA3 CD-to-RAM transfers now execute on both host targets and
  complete CHCR/completion/IRQ state; odd CD interrupt-index aliases are
  covered by host fixtures. Raw-track/full-sector reads are auto-detected
  independently of working directory, and PE relinking pairs each SDL import
  library with the matching runtime DLL. The response-ready state no longer
  blocks a subsequent command after CD interrupt acknowledgement.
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
  Native SPU DMA now fills shared SPU RAM, key-on/off voices decode PS-X
  ADPCM with tracked ADSR envelopes, and CD-DA/XA sectors are scaled and
  resampled to SDL's 44.1-kHz stereo output. XA Form 2 payloads are decoded
  rather than interpreted as raw PCM. Linux and Windows emit audio frame,
  peak, and FNV-1a checksum counters, with host and relinker fixtures covering
  SPU DMA, ADSR/key state, XA half/full-rate decoding, and CD/peak/checksum
  progression. A real Tomorrow Never Dies MODE2 XA audio sector now matches an
  independent reference decoder exactly after native relinking:
  588 frames, peak `0x2000`, checksum `0xc376c6ba`. The inventory now requires
  the XA audio submode bit instead of classifying all MODE2 sectors as audio.
  Repeat inventories and cross-reference analysis pass deterministically.
  All 10 local CUE/BIN disc images now pass native relink audio equivalence:
  the first non-silent XA sector from every disc matches an independent
  decoder, and both Tekken 3 and Castlevania CD-DA tracks match raw PCM
  output. Fresh extraction and live relinking cover the current regional
  executables; MGS renders a changed GPU frame and reaches a static
  executable overlay, while THPS reaches GPU VRAM output and Spyro initializes
  SPU state. Those live games still report zero active SPU voices because
  their startup paths have not yet reached a verified key-on after SPU DMA.
  A cross-game CTest now records those counters and the next BIOS/runtime gap
  from freshly extracted CUE images.
