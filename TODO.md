# TODO

## Current runtime blockers

- [ ] Advance Tekken 3 beyond B0 BIOS function `0x7F48`.
- [ ] Advance Tony Hawk's Pro Skater 2 beyond B0 BIOS function `0x2A`.
- [ ] Record Spyro's first concrete post-marker runtime blocker. The current
  10-second smoke times out without emitting a diagnostic exit or PC.

## Required implementation gaps

- [ ] Implement generic COP0 operations still counted as unsupported in real
  executable inventories: Tekken 378 words and Tony Hawk 131 words.
- [ ] Complete Linux lowering parity for the new BIOS, JALR, and dynamic-JR
  continuation paths currently verified on Windows.
- [ ] Improve JR/JALR runtime tracing so dynamic zero and out-of-range targets
  report the source PC, target register, target value, and stack depth.
