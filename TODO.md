# TODO

## Status

- [ ] Complete cross-game gameplay-frame verification for Tekken, Tony Hawk,
  Spyro, Castlevania, FFVII, and MGS. GP0/VRAM lowering and SDL presentation
  bridge pass fixtures, but no live smoke has observed a nonzero GPU/VRAM write
  counter so far.
- [ ] Restore MGS1/MGS2 startup past COP0 instruction
  `0x42080154` at reachable PC `0x800A2874`; both discs stopped before GPU
  activity in 10-second smokes.
- [ ] Restore Tony Hawk past JR `0x800AF504`; the native runtime incorrectly
  reaches embedded data at `0x800AF510`. GPU output remains zero.
- [ ] Restore Tekken startup past the live loop and dynamic JALR target zero;
  the remaining first instruction gap is COP0 `0x42081FBA` at
  `0x800B999C`, and GPU output remained zero.
- [ ] Restore Spyro startup past runtime PC `0x80062FD4`/`0x8005E4C4`;
  two remaining COP0 gaps must be closed before reliable GPU feed verification.
- [ ] Restore Castlevania startup past live PC `0x80015BF4` and B0 vector
  `0x15`; the game emitted frame/DMA counters but no GPU counter.
- [ ] Restore FFVII disc 1-3 startup past COP0 instruction
  `0x4208FBCC` at reachable PC `0x8004A520`; GPU output remained zero.
- [ ] Verify real gameplay audio relinking across the same reference games.
  SDL3 audio and SPU state bridges exist, but XA/CD-DA source writes and
  timing need cross-game verification.

## Real gameplay output

- [ ] Implement real game graphics through relinking: lower PS1 VRAM/framebuffer
  writes and GP0/GP1 drawing commands into native framebuffer presentation,
  preserve no emulator-style MIPS or BIOS runtime, and verify gameplay frames
  for the available reference games.
- [ ] Implement real game audio through relinking: lower PS1 SPU/XA/CD-DA state
  into native SDL3 audio output, preserve no emulator-style runtime loop, and
  verify audio generation for the available reference games.
