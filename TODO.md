# TODO

## Status

- [ ] Verify real gameplay graphics relinking across Tekken, Tony Hawk, Spyro,
  Castlevania, FFVII, and MGS. The VRAM presentation bridge is implemented,
  but live GP0/VRAM write counters and rendered gameplay frames need
  cross-game verification.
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
