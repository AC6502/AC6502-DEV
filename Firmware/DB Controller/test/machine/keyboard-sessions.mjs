// Random sessions at the keyboard, for keyboard.cpp: keys pressed and released,
// sticks moved, the 65C22 read and written, the clock changed and the machine
// reset, at random moments, with every answer AC6502-EMULATOR's 65C22 and
// keyboard gave.
//
//   node keyboard-sessions.mjs FILE [SESSIONS] [SEED]
//
// It needs AC6502-EMULATOR beside this repository (or EMULATOR=path) with its
// node_modules.
import { execFileSync } from 'node:child_process'
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { dirname, join } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const emulator = process.env.EMULATOR ?? join(here, '../../../../../AC6502-EMULATOR')
const [file, sessions = '400', seed = '1'] = process.argv.slice(2)
if (!file) { console.error('keyboard-sessions.mjs FILE [SESSIONS] [SEED]'); process.exit(2) }

const out = mkdtempSync(join(tmpdir(), 'keyboard-'))
const io = join(emulator, 'src/core/IO')
writeFileSync(join(out, 'all.ts'), `
export { VIA } from '${io}/VIA'
export { KeyboardMatrixAttachment } from '${io}/Attachments/KeyboardMatrixAttachment'
export { KeyboardEncoderAttachment } from '${io}/Attachments/KeyboardEncoderAttachment'
export { JoystickAttachment } from '${io}/Attachments/JoystickAttachment'
`)
execFileSync(join(emulator, 'node_modules/.bin/esbuild'),
  [join(out, 'all.ts'), '--bundle', '--format=esm', '--platform=node', '--log-level=warning', `--outfile=${join(out, 'all.mjs')}`])
const { VIA, KeyboardMatrixAttachment, KeyboardEncoderAttachment, JoystickAttachment } = await import(join(out, 'all.mjs'))
rmSync(out, { recursive: true })

let s = Number(seed) >>> 0 || 1
const next = () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s }
const one = (list) => list[next() % list.length]
const chance = (percent) => next() % 100 < percent

const KEYS = []
for (let k = 0; k < 256; k++) if (KeyboardMatrixAttachment.positionsOf(k).length) KEYS.push(k)
const MODIFIERS = [0xE0, 0xE1, 0xE4, 0xE5]
const ORB = 0, ORA = 1, DDRB = 2, DDRA = 3, PCR = 12, IFR = 13, IER = 14, ORA_NH = 15
const CLOCKS = [1000000, 1000000, 500000, 200000, 100000, 10000, 1000, 100]

const lines = []
for (let n = 0; n < Number(sessions); n++) {
  // Wired as the emulator's Machine wires them (attachGPIOPeripherals)
  const via = new VIA()
  const matrix = new KeyboardMatrixAttachment(10)
  const encoder = new KeyboardEncoderAttachment(20)
  const stickA = new JoystickAttachment(true, 100), stickB = new JoystickAttachment(false, 100)
  const stickLines = (port) => (port === 'A' ? stickA.readPortA(0, 0xFF) : stickB.readPortB(0, 0xFF))
  encoder.portLines = stickLines
  matrix.stickLows = (port) => ~stickLines(port) & 0xFF
  for (const a of [matrix, encoder, stickA]) via.attachToPortA(a)
  for (const a of [matrix, encoder, stickB]) via.attachToPortB(a)
  via.reset(true)
  lines.push('session')

  let hertz = 1000000, irq = false
  const held = new Set()
  const read = (r) => lines.push(`read ${r} ${via.read(r)}`)
  const write = (r, v) => { via.write(r, v); lines.push(`write ${r} ${v}`) }
  const key = (port, k, down) => {
    matrix.updateKey(k, down)
    encoder.activePort = port
    encoder.updateKey(k, down)
    lines.push(`key${port} ${k} ${down ? 1 : 0}`)
  }
  const tick = (cycles) => {
    for (let i = 0; i < cycles; i++) irq = (via.tick(hertz) & 0x80) !== 0
    lines.push(`tick ${cycles}`)
  }
  const ports = chance(30) ? ['A', 'B'] : ['B']   // some sessions have both keyboards
  const scans = chance(25)                        // some scan the matrix themselves
  if (chance(80)) write(PCR, 0xCC)
  if (chance(50)) write(IER, 0x92)

  for (let step = 0; step < 150; step++) {
    const what = next() % 100
    if (what < 22) {
      if (held.size < 4) {
        const k = chance(20) ? one(MODIFIERS) : one(KEYS)
        held.add(k)
        key(one(ports), k, true)
      }
    } else if (what < 42) {
      if (held.size) { const k = one([...held]); held.delete(k); key(one(ports), k, false) }
    } else if (what < 50) {
      const b = chance(50) ? 0 : chance(80) ? 1 << (next() % 8) : next() & 0xFF
      stickB.updateJoystick(b); lines.push(`stickB ${b}`)
    } else if (what < 54) {
      const b = chance(60) ? 0 : 1 << (next() % 8)
      stickA.updateJoystick(b); lines.push(`stickA ${b}`)
    } else if (what < 64) {
      write(PCR, one([0xCC, 0xCC, 0xCC, 0xEE, 0xEC, 0xCE, 0x00]))
    } else if (what < 67 && scans) {
      write(one([ORB, ORA, DDRB, DDRA]), one([0x00, 0xFF, 1 << (next() % 8), next() & 0xFF]))
    } else if (what < 69) {
      hertz = one(CLOCKS); lines.push(`clock ${hertz}`)
    } else if (what < 70 && chance(30)) {
      via.reset(false); lines.push('reset')
      if (chance(80)) write(PCR, 0xCC)
    } else {
      // Moments just before, at and after each timer's end, and any others
      const ms = hertz / 1000
      const near = one([20 * ms, 50 * ms, ms / 10])
      tick(chance(40) ? 1 + next() % 3 : chance(50) ? Math.max(1, Math.round(near) - 2 + next() % 5) : 1 + next() % Math.max(1, Math.round(30 * ms)))
    }
    read(IFR)
    if (chance(40)) read(ORB)
    if (chance(40)) read(ORA_NH)
    if (chance(15)) read(ORA)
    lines.push(`state ${encoder.queueLength('A') | encoder.queueLength('B') << 8 | (encoder.isHolding('A') ? 0x10000 : 0) | (encoder.isHolding('B') ? 0x20000 : 0) | (irq ? 0x40000 : 0)}`)
  }
}
writeFileSync(file, lines.join('\n') + '\n')
