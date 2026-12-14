; The GPIO Card's keyboard, timed from the 6502's side with the 65C22's timer 1.
; Interrupts are off throughout, so the BIOS takes no key. keyboard.mjs sends the
; keys and moves the stick when `phase` says so:
;
;   phase 1  six keys at once: each one's code, and the cycles it stayed on the
;            port, in `codes` and `holds`
;   phase 2  a key: CB2 is raised as soon as it is seen (as KBDisable does), and
;            `release` is the cycles until the port reads idle. CB2 low again,
;            `resent` is what the port reads 1 ms later: $FF, if the key is gone
;   phase 3  LEFT held, then H: `early` is the 65C22's flag for a key after 65 ms
;   phase 4  LEFT released: `late` is the code that then arrives
;
; `done` is $A5 at the end. A count is within 25 cycles or so: the loops take 7 to
; see a change, and the timer some to read and start.
.setcpu "65C02"
.include "machine.inc"

VIA_ORB   = $9400
VIA_DDRB  = $9402
VIA_T1CL  = $9404
VIA_T1CH  = $9405
VIA_ACR   = $940B
VIA_PCR   = $940C
VIA_IFR   = $940D
KEYS      = 6
ENABLED   = $CC              ; CA2 and CB2 low: both keyboards
TAKEN     = $EE              ; both high: the ports asked for
CB1_FLAG  = $10
T1_FLAG   = $40
LEFT_HELD = $BF              ; PB6 low

; Timer 1 from $FFFF
.macro StartTimer
  lda #$FF
  sta VIA_T1CL
  sta VIA_T1CH
.endmacro

.segment "CODE"
  BasicStub
  sei
  stz VIA_DDRB
  stz VIA_ACR                ; timer 1 one-shot
  lda #ENABLED
  sta VIA_PCR
  ldx #(results_end - results - 1)
: stz results, x
  dex
  bpl :-
: lda VIA_ORB                ; the Enter that started this, off the port
  cmp #$FF
  bne :-

  lda #1
  sta phase
  ldx #0
: lda VIA_ORB
  cmp #$FF
  beq :-
keyLoop:                     ; A is the key on the port
  sta codes, x
  StartTimer
hold:
  lda codes, x
: cmp VIA_ORB
  beq :-
  lda VIA_T1CL               ; the timer read, and started for the next key at
  ldy VIA_T1CH               ; once, as it may be there already
  pha
  StartTimer
  pla
  jsr counted
  txa
  asl
  tay
  lda count
  sta holds, y
  lda count + 1
  sta holds + 1, y
  inx
  cpx #KEYS
  beq released
  lda VIA_ORB
  cmp #$FF
  beq gap
  sta codes, x
  bra hold
gap:                         ; no key yet
  lda VIA_ORB
  cmp #$FF
  beq gap
  bra keyLoop

released:
  lda #2
  sta phase
: lda VIA_ORB
  cmp #$FF
  beq :-
  lda #TAKEN
  sta VIA_PCR
  StartTimer
  lda #$FF
: cmp VIA_ORB
  bne :-
  lda VIA_T1CL
  ldy VIA_T1CH
  jsr counted
  lda count
  sta release
  lda count + 1
  sta release + 1
  lda #ENABLED
  sta VIA_PCR
  ldx #200                   ; 1 ms
: dex
  bne :-
  lda VIA_ORB
  sta resent

  lda #3
  sta phase
: lda VIA_ORB
  cmp #LEFT_HELD
  bne :-
  StartTimer
: lda VIA_IFR                ; 65 ms, the port left alone: reading it clears the flag
  and #T1_FLAG
  beq :-
  lda VIA_IFR
  and #CB1_FLAG
  sta early

  lda #4
  sta phase
: lda VIA_IFR
  and #CB1_FLAG
  beq :-
  lda VIA_ORB
  sta late

  lda #$A5
  sta done
  cli
  rts

; The timer's low byte in A and high byte in Y: the cycles since StartTimer, in count
counted:
  eor #$FF
  sta count
  tya
  eor #$FF
  sta count + 1
  rts

.segment "RESULTS"
results:
phase:   .byte 0
codes:   .res KEYS
holds:   .res 2 * KEYS
release: .word 0
resent:  .byte 0
early:   .byte 0
late:    .byte 0
count:   .word 0
done:    .byte 0
results_end:
