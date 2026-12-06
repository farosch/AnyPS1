# TODO

## Formats and persistence

- [ ] Add CHD extraction/import support as an input to the extraction tool;
  native runtimes must continue to consume only extracted package data.

## Reference-game progression

- [ ] Verify the first gameplay frame and sustained input progression for
  Tekken 3, Tony Hawk, Spyro, Castlevania, FFVII, MGS, and Tomorrow Never Dies.
- [ ] Verify PAD/MMIO initialization and menu progression from Spyro's
  streamed FMV sequence.
- [ ] Verify Tomorrow Never Dies beyond the newly completed MDEC/DMA1 path.
## Gameplay media

- [ ] Verify sustained gameplay SPU output: active voices, nonzero samples,
  peak, and checksum from the available reference games. CD-DA/XA transport,
  decoding, resampling, and synthetic SPU/DMA4 coverage already exist.

## Diagnostics

- [ ] Correlate verified guest call-stack frames with source/overlay symbols
  when symbol information becomes available.
