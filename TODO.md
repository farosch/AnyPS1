# TODO

## Status

- [ ] Complete cross-game gameplay-frame verification for Tekken, Tony Hawk,
  Spyro, Castlevania, FFVII, and MGS. GP0/VRAM lowering and SDL presentation
  bridge pass fixtures; live PS1 GPU command feeds still need cross-game
  visual verification.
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
