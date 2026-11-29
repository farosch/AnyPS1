# TODO

## Status

- [ ] Complete cross-game gameplay-frame verification for Tekken, Tony Hawk,
  Spyro, Castlevania, FFVII, and MGS. GP0/VRAM lowering and SDL presentation
  bridge pass fixtures. FFVII is the first live case with DMA/GP1 state and
  VRAM lowering, but it remains at zero nonzero-VRAM pixels in the startup
  smoke.
- [x] Restore MGS1/MGS2 startup past COP0 instruction
  `0x42080154` at reachable PC `0x800A2874`; both discs stopped before GPU
  activity in 20-second smokes; live GPU/VRAM output remained zero.
- [ ] Restore Tony Hawk past JR `0x800AF504`; the native runtime incorrectly
  reaches embedded data at `0x800AF510`. GPU output remains zero.
- [ ] Restore Tekken startup past the live loop and dynamic JALR target zero;
  the remaining first instruction gap is COP0 `0x42081FBA` at
  `0x800B999C`, and 20-second smokes remain at `0x80086280`,
  `0x8008E574`, `0x8007AAF8`, zero DMA source, and zero GPU/VRAM output.
- [x] Restore Spyro startup past runtime PC `0x80062FD4`/`0x8005E4C4`;
  startup advanced to runtime `0x8005E4C4` with DMA activity, but GPU/VRAM
  output remained zero in the 20-second smoke.
- [ ] Restore Castlevania startup past live PC `0x80015BF4` and B0 vector
  `0x15`; the game emitted frame/DMA counters but no GPU counter.
- [ ] Trace FFVII disc 1 before its first started DMA2 transfer. A 20-second
  Windows smoke with the corrected path reached PC `0x8003CF00`, with last
  CHCR `0x401` (start clear), MADR/BCR zero, zero words transferred, and zero
  VRAM writes. Repeated host presentations are not game-produced frames:
  compare `runtime_changed_frames` and `runtime_viewport_checksum` rather
  than `runtime_steps` or `runtime_frame` alone. Discs 2-3 remain unverified.
- [x] Deliver the CD `Getstat` response through the indexed status port.
  `relinked_cd_status_viewport` checks FIFO readiness, INT3 and I_STAT.CDROM
  before drawing its first pixel on both Linux and Windows.
- [ ] Resolve the pre-draw CD interrupt wait. In FFVII disc 1 the caller at
  `0x8003F14C` queries the VBlank count while waiting for CD completion.
  In a 20-second Windows smoke `Getstat` now produced INT3; the CD interrupt
  enable remained zero even though the CPU interrupt mask reached `0x0D`.
  The pending response was not serviced and VRAM stayed zero. Verify the
  expected post-boot CD enable state and delivery to the registered native
  interrupt handler; do not bypass the wait or force gameplay state.
- [x] Verify direct GP0 and GPU DMA delivery through relinked Linux and
  Windows executables. `relinked_gpu_viewport` checks a known two-color
  scanout, including opcode-like upload data, a DMA2 source at zero, and a
  multi-block request interleaved with other channels' register writes.
  VRAM-to-RAM DMA and transfers over the synchronous 1M-word limit are
  unsupported. Cross-game gameplay verification remains outstanding.
- [x] Correct host and Windows GP0 odd-size transfers and triangle rasterization;
  audit fixtures cover both, but live FFVII verification remains blocked before
  any payload-bearing DMA chain.
- [ ] Verify real gameplay audio relinking across the same reference games.
  SDL3 audio and SPU state bridges exist, but XA/CD-DA source writes and
  timing need cross-game verification.

## Real gameplay output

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
