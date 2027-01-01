; Does switching address lines make a 65C22 on the bus count PHI2 wrong (issue
; #2)? Timer 1 is started, 20 accesses of one kind run, and T1CL is read: every
; stretch is the same length, so each kind should count the same. Each access is
; 4 cycles with one on the bus:
;
;   quiet   STZ scratch, all inside the DEV: nothing on the bus
;   far     STZ $9C00: from the bus parked at $FFFF, 12 address lines switch
;   near    STZ $9FFE: from $FFFF, only 3 switch (A14, A13 and A0)
;   read    LDA $9C00: as far, with no byte driven by the DEV
;
; $9C00 to $9FFF is IO 8: nothing may be fitted there. The four kinds run in
; turn, 16 times over. counts holds $FF less T1CL for each, four to a turn.
.setcpu "65C02"
.include "machine.inc"
VIA = $9400
TURNS = 16

.macro Stretch kind, address
  lda #$FF
  sta VIA + 6                ; T1LL
  sta VIA + 5                ; T1CH: T1 from $FFFF
  .repeat 20
  .if kind
  lda address
  .else
  stz address
  .endif
  .endrepeat
  lda VIA + 4                ; T1CL
  eor #$FF                   ; $FF less it
  sta counts, x
  inx
.endmacro

.segment "CODE"
  BasicStub
  sei
  stz VIA + 11               ; ACR: timers one-shot
  ldx #0
turn:
  Stretch 0, scratch
  Stretch 0, $9C00
  Stretch 0, $9FFE
  Stretch 1, $9C00
  cpx #4 * TURNS
  bcs :+
  jmp turn
: lda #$A5
  sta done
  cli
  rts

.segment "RESULTS"
results:
counts:  .res 4 * TURNS
scratch: .byte 0
done:    .byte 0
