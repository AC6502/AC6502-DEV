# 2027-01-01: DB Controller 1.0.2 before its release, notes on the runs

The rules were written in AC6502-DEV issue #2 before the first run. The builds:

- **1.0.1:** the release on the board at the start.
- **A:** 1.0.2's code with the bus parked at `$FFFF` after each access, as 1.0.1 parks it (`-DDBC_IDLE_FFFF`).
- **B:** 1.0.2 parking at the last access's address with A14 and A15 high. **B2** is the same, writing only the two
  ports those lines are on. B2 is the release.

## The 65C22's extra counts (issue #2)

`dev-via` (step 1.5), the issue's own test: timer 1 read twice, 8 cycles apart, 256 times. 0 registers read back wrong in
every run.

| The GPIO Card | Build, in the order run | Pairs not 8 |
|---|---|---|
| Backplane | B, B | 0, 0 |
| Backplane | A | 256 |
| Backplane | B | 0 |
| Backplane | B2, B2 | 0, 0 |
| J4, no ribbon | B2, B2 | 0, 0 |

`idle.mjs`, the stricter test, times stretches with 20 accesses in each. On the Backplane, against the quiet stretch:

| Build | 20 writes to `$9C00` | 20 writes to `$9FFE` | 20 reads of `$9C00` |
|---|---|---|---|
| 1.0.1 | 1 to 11 more, once 16 fewer | 1 more | the same |
| A | 2 to 11 more | 0 to 1 more | 0 to 1 fewer |
| B | 1 more | 1 to 2 more | the same |
| B2 | 1 more | 2 fewer to 2 more | the same |
| B2, in J4 | the same | the same | the same |

- **Not as predicted:** the reads never gained a count, and the writes gained up to 11, not 20. So address lines alone
  aren't the whole of it: a write drives the eight data lines too.
- **The rule said B must have no extra counts at all, and in this test it has one or two a stretch.** On the bus-log
  build, the DEV's own record gave 126 periods for a stretch, and the 65C22 should count one fewer: it counted 125 for
  reads, and 126 or 127 for writes to `$9FFE`. So these are extra counts, not cycles the DEV moved.
- What is left fits many lines switching at once: the first `$00` written after an `$FF` switches all eight data lines.
  That isn't shown. In J4 there is none, on the same build.
- **An experiment, dropped:** the four port writes 27 ns apart, with the bus log. The BIOS never reached its prompt.

## The moved cycles and the late batches (issue #4)

On `devboard_guard_moves`, a BIOS start with every stand-in inside: **0 late batches** and 9 cycles moved. 1.0.0 had
four at each start, from writing the clock back. Loading a program gives one of about 1.55 ms: the SD card is read with
the 6502 held, so its memory changes at one moment.

**The 144,100 moved cycles** come at a BIOS start with IO 6 switched to the bus. Nearly every one in the record is a read of
`$940D`, the 65C22's flag register, which the BIOS polls. With the bus that busy the core can't run ahead of `PHI2`, so the
batch never ends by itself. After 100 µs it stops for 20 µs, as it is meant to, to give the rest of the firmware its
turn. 142,000 to 142,300 on 1.0.1 and 1.0.2 alike. With the GPIO Card's stand-in inside: 49.

`dev-scope`'s pattern for a second, with the GPIO Card on the bus (`selftest`):

| Build | Cycles run | Moved | CPU |
|---|---|---|---|
| 1.0.1 | 943,653 and 944,878 | 55,380 and 55,189 | 92% |
| A | 951,660 and 951,201 | 48,155 and 48,230 | 93% |
| B | 935,187 and 935,289 | 64,357 and 64,566 | 91% |
| B2 | 958,239 and 958,494 | 40,964 and 40,870 | 93% |

## The rest, on B2

- A line with no end sent to the agent port, then a command 6.5 s later: answered.
- The century register (`$8807`): `$99` reads `$19`, `$40` reads `$00`, `$3F` and `$20` as written.
- The clock across four BIOS starts: 16 s, against the Mac's 16.8.

`teensy_loader_cli` missed the bootloader or failed its first write at nearly every upload, and worked on the next try.
