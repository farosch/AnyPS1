# TODO

## Current runtime blockers

- [ ] Resolve Tekken 3's live startup loop: latest PCs cycle through
  `0x8007AA28`–`0x8007ACDC`; frame counter reaches `0x56400`, DMA/GPU/CD
  counters reach 2/0/7.
- [ ] Resolve Tony Hawk's live startup loop: latest PCs cycle through
  `0x8009E1C8`–`0x8009E1D4`; frame counter reaches `0x62C00`, DMA/GPU counters
  reach 1/1.
- [ ] Resolve Spyro's live startup loop: latest PCs cycle through
  `0x80062FCC`–`0x80063018`; frame counter reaches `0x69400`, GPU counter
  reaches 1.
## Required implementation gaps
