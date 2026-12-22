# TODO

## Formats and persistence

- [ ] Add CHD extraction/import support as an input to the extraction tool;
  native runtimes must continue to consume only extracted package data.

## Executable lowering

- [ ] Support arbitrary runtime-loaded and self-modifying code beyond the
  statically discovered PS-X executables and raw overlay word variants.
- [ ] Increase the Windows native lowering chunk limit without materializing
  one monolithic generated compilation unit.

## Gameplay media

- [ ] Verify sustained gameplay SPU output: active voices, nonzero samples,
  peak, and checksum. CD-DA/XA transport, decoding, resampling, and synthetic
  SPU/DMA4 coverage already exist.
- [ ] Validate long-run video timing, display-mode changes, interlace behavior,
  and window resizing with continuous guest input.

## Build and packaging

- [ ] Add a GitHub artifact for the reproducible toolchain image so separate CI
  jobs can consume the same locally verified image instead of rebuilding it.
- [ ] Add cache pruning or size accounting for persistent generated PE chunk
  objects.

## Diagnostics

- [ ] Correlate verified guest call-stack frames with source/overlay symbols
  when symbol information becomes available.
