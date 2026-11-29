# TODO

## Current runtime blockers

- [ ] Record Tekken 3's first concrete post-`0x17` runtime PC or host-device
  blocker. The current 10-second smoke times out without emitting a PC.
- [ ] Record Tony Hawk's first concrete post-`0x17` runtime PC or host-device
  blocker. The current 10-second smoke times out without emitting a PC.
- [ ] Record Spyro's first concrete post-marker runtime PC or host-device
  blocker. The current 10-second smoke times out without emitting a PC.

## Required implementation gaps

- [ ] Implement generic COP0 operations still counted as unsupported in real
  executable inventories: Tekken 378 words and Tony Hawk 131 words.
- [ ] Complete Linux lowering parity for the new BIOS, JALR, and dynamic-JR
  continuation paths currently verified on Windows.
- [ ] Improve JR/JALR runtime tracing so dynamic zero and out-of-range targets
  report the source PC, target register, target value, and stack depth.
