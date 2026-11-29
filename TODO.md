# TODO

## Status

- [ ] Complete real graphics relinking for the live startup loops:
  Spyro/THPS/Tekken currently progress frames but GP0/VRAM write counters
  remain at or near zero.

## Real gameplay output

- [ ] Implement real game graphics through relinking: lower PS1 VRAM/framebuffer
  writes and GP0/GP1 drawing commands into native framebuffer presentation,
  preserve no emulator-style MIPS or BIOS runtime, and verify gameplay frames
  for the available reference games.
- [ ] Implement real game audio through relinking: lower PS1 SPU/XA/CD-DA state
  into native SDL3 audio output, preserve no emulator-style runtime loop, and
  verify audio generation for the available reference games.
