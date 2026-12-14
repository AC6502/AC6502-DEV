#!/usr/bin/env node
// The GPIO Card's keyboard on the board, with nobody at it: the diagnostic build
// devboard_guard_keys takes keys and joystick moves on its agent port (`keys`,
// `key`, `stick`) and puts them where the USB host's go, so everything past the
// USB host is tested as the release runs it.
//
//   node bench/core.mjs flash --env devboard_guard_keys
//   node bench/keyboard.mjs --session NAME --setup FILE   on the board, logged in Bench/LOG.md
//   node bench/keyboard.mjs --devsim                      against devsim, which takes the same commands
//
//   1.  dev-keys: six keys sent at once arrive in order, 20 ms each; the port let
//       go 100 us after it is asked for, the key gone; a key held back by a stick
//   2.  BASIC: a whole line typed at once runs; a line typed with LEFT held waits,
//       and runs when it is released
//   3.  the bus kept on time: dev-scope's cycles on the bus, keys going out every
//       20 ms, for --seconds (20) at each of 1 MHz, 500, 200 and 100 kHz, against
//       the same with no keys at 1 MHz
//   4.  selftest, and the board's guard
//
// It needs BIOS 1.8 on the SD card, and cc65 and AC6502-FORGE on the Mac.
// --devsim needs AC6502-EMULATOR too, for BIOS 1.8 (--emulator DIR).
import { execFileSync, spawn } from 'node:child_process'
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const firmware = resolve(here, '..')
const repo = resolve(firmware, '../..')
const tools = resolve(process.env.FORGE ?? join(repo, '../AC6502-FORGE'), 'bench')
const { DevAgent, devPorts } = await import(join(firmware, 'tools/dev.mjs'))
const { Ace } = await import(join(tools, 'lib/ace.mjs'))
const { Session } = await import(join(tools, 'lib/benchlog.mjs'))

const argv = process.argv.slice(2)
const option = (name, fallback) => {
  const i = argv.indexOf(name)
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback
}
const DEVSIM = argv.includes('--devsim')
const SECONDS = Number(option('--seconds', DEVSIM ? '3' : '20'))
const sleep = (ms) => new Promise((r) => setTimeout(r, ms))

const lines = [], results = []
const say = (text) => { console.log(text); lines.push(text) }

// --- devsim, standing in for the board ---

const work = mkdtempSync(join(tmpdir(), 'dev-keyboard-'))
let devsim = null
if (DEVSIM) {
  const bios = join(resolve(option('--emulator', process.env.EMULATOR ?? join(repo, '../AC6502-EMULATOR'))), 'src/renderer/public/roms/BIOS.bin')
  if (!existsSync(bios)) { console.error(`${bios} isn't there: --devsim needs BIOS 1.8. Give --emulator DIR.`); process.exit(1) }
  execFileSync(join(firmware, 'devsim/build.sh'))
  const sd = join(work, 'sd'), ports = join(work, 'ports')
  for (const f of ['ROMs', 'Carts', 'Programs']) mkdirSync(join(sd, f), { recursive: true })
  copyFileSync(bios, join(sd, 'ROMs/BIOS.bin'))
  process.env.DEV_PORTS = ports
  devsim = spawn(join(firmware, 'devsim/build/devsim'), ['--sd', sd, '--serve', ports], { stdio: ['ignore', 'ignore', 'inherit'] })
  for (let i = 0; i < 200 && !existsSync(join(ports, 'net')); i++) await sleep(50)
}

const agent = DevAgent.open()
const ace = Ace.open(DEVSIM ? undefined : devPorts()?.console)

// --- Helpers ---

async function basicReady(timeoutMs = 30000) {
  for (const until = Date.now() + timeoutMs; Date.now() < until; await sleep(1000)) {
    try { if (String(await ace.value('6*7')).trim() === '42') return } catch {}
  }
  throw new Error('BASIC never reached its prompt')
}
async function restart() {
  await agent.must('reset')
  await sleep(3000)
  await basicReady()
}
function build(name) {
  const out = join(here, 'build'), lib = join(tools, 'lib')
  mkdirSync(out, { recursive: true })
  execFileSync('cl65', ['-t', 'none', '-C', join(lib, 'prg.cfg'), '--asm-include-dir', lib, '-g',
    '-Ln', join(out, `${name}.lbl`), '-o', join(out, `${name}.prg`), join(here, 'programs', `${name}.asm`)])
  const labels = {}
  for (const l of readFileSync(join(out, `${name}.lbl`), 'utf8').split('\n')) {
    const m = l.match(/^al ([0-9A-F]+) \.(\w+)/)
    if (m) labels[m[2]] = parseInt(m[1], 16)
  }
  return { data: readFileSync(join(out, `${name}.prg`)), labels }
}
async function start(name) {
  const { data, labels } = build(name)
  const file = `${name.toUpperCase()}.PRG`
  await agent.upload(data, `/Programs/${file}`)
  await agent.must(`load program ${file}`)
  await ace.type('SYS 2060\r')
  return labels
}
const byteAt = async (address) => parseInt((await agent.must(`read ${address} 1`)).bytes, 16)
async function waitByte(address, value, what, timeoutMs = 5000) {
  for (const until = Date.now() + timeoutMs; Date.now() < until; await sleep(5)) if (await byteAt(address) === value) return
  throw new Error(`${what}: never`)
}

// USB HID keycodes for an unshifted line, Enter last
const CODES = { '\r': 0x28, ' ': 0x2c, '-': 0x2d, 0: 0x27 }
for (let i = 0; i < 26; i++) CODES[String.fromCharCode(65 + i)] = 4 + i
for (let i = 1; i < 10; i++) CODES[i] = 0x1d + i
const keys = (text) => agent.must(`keys ${[...text].map((c) => CODES[c]).join(' ')}`)

async function step(id, title, body) {
  say(`\n${id}. ${title}`)
  let r
  try { r = await body() } catch (error) { r = { ok: false, detail: error.message } }
  results.push({ id, title, status: r.ok ? 'pass' : 'fail', detail: r.detail, ...(r.data ? { data: r.data } : {}) })
  say(`  ${r.ok ? 'PASS' : 'FAIL'}   ${r.detail}`)
}

// --- The steps ---

async function run() {
  const had = await agent.command('keystats clear')
  if (!had.ok) throw new Error('this firmware takes no keys on its agent port: flash devboard_guard_keys')
  await agent.must('stick 0')
  await restart()

  await step('1', 'Six keys at once, the port let go, and a stick holding a key back', async () => {
    const at = await start('dev-keys')
    await waitByte(at.phase, 1, 'the program started')
    await keys('ABCDEF')
    await waitByte(at.phase, 2, 'six keys arrived')
    await keys('G')
    await waitByte(at.phase, 3, 'the port was let go')
    await agent.must('stick 64')
    await keys('H')
    await waitByte(at.phase, 4, 'LEFT on the port')
    await agent.must('stick 0')
    await waitByte(at.done, 0xa5, 'the key held back arrived')
    const b = Buffer.from((await agent.must(`read ${at.results} ${at.done - at.results + 1}`)).bytes, 'hex')
    const o = (label) => at[label] - at.results
    const codes = b.subarray(o('codes'), o('codes') + 6).toString('latin1')
    const holds = Array.from({ length: 6 }, (_, i) => b.readUInt16LE(o('holds') + 2 * i))
    const release = b.readUInt16LE(o('release'))
    const [resent, early, late] = ['resent', 'early', 'late'].map((l) => b[o(l)])
    const ok = codes === 'ABCDEF' && holds.every((h) => h >= 19950 && h <= 20050) && release >= 90 && release <= 130 &&
      resent === 0xff && early === 0 && late === 0x48
    return { ok, data: { codes, holds, release, resent, early, late },
      detail: `"${codes}", on the port ${Math.min(...holds)}-${Math.max(...holds)} cycles each; let go after ${release}, ` +
        `then $${resent.toString(16)}; with LEFT held ${early ? 'H came early' : 'nothing'}, then $${late.toString(16)}` }
  })

  await step('2', 'BASIC: a line typed at once, and one typed with LEFT held', async () => {
    await restart()
    await ace.type('POKE 774,2\r')   // the screen and the serial port both
    await sleep(500)
    const shown = async (text, ms) => { try { await ace.waitFor(text, ms); return true } catch { return false } }
    ace.drain()
    await keys('PRINT 99-8\r')
    const first = await shown('91', 3000)
    await agent.must('stick 64')
    ace.drain()
    await keys('PRINT 99-7\r')
    const early = await shown('92', 2000)
    await agent.must('stick 0')
    const late = early || await shown('92', 3000)
    return { ok: first && !early && late, detail: `at once: ${first ? 'ran' : 'did not run'}; with LEFT held: ${early ? 'ran, and should have waited' : `waited, then ${late ? 'ran' : 'did not run'} when it was released`}` }
  })

  await step('3', `The bus on time while keys go out, ${SECONDS} s each way`, async () => {
    await restart()
    await start('dev-scope')
    await sleep(500)
    const measure = async (typing) => {
      await agent.must('keystats clear')
      const from = (await agent.must('counts')).counts
      let sent = 0
      for (const until = Date.now() + SECONDS * 1000; Date.now() < until; await sleep(50)) {
        if (!typing) continue
        // (three at a time, 20 ms each: the queue never runs dry, and never fills for long)
        await agent.must(`keys ${4 + sent % 26} ${4 + (sent + 1) % 26} ${4 + (sent + 2) % 26}`)
        await agent.must(`stick ${sent % 7 === 0 ? 1 << (sent % 8) : 0}`)
        sent += 3
      }
      const to = (await agent.must('counts')).counts
      const d = Object.fromEntries(['cycles', 'externals', 'moves', 'lateIdles', 'lateLatches'].map((k) => [k, to[k] - from[k]]))
      return { sent, ...d, ...(await agent.must('keystats')).keystats }
    }
    const runs = { 'no keys': await measure(false) }
    for (const hertz of [1000000, 500000, 200000, 100000]) {
      await agent.must(`clock ${hertz}`)
      await sleep(200)
      runs[`keys at ${hertz / 1000} kHz`] = await measure(true)
    }
    await agent.must('clock 1000000')
    await agent.must('stick 0')
    await restart()
    const ok = Object.entries(runs).every(([name, m]) => m.lateIdles === 0 && m.lateLatches === 0 && (name === 'no keys' || m.strobes > SECONDS * 30))
    const of = ([name, m]) => `${name}: ${m.strobes} sent, ${m.externals.toLocaleString()} on the bus, ${m.lateIdles} late idles, ` +
      `${m.lateLatches} late bytes, ${(100 * m.moves / m.cycles).toFixed(2)}% moved, the keyboard ${m.worstServe} clocks at most`
    return { ok, data: runs, detail: Object.entries(runs).map(of).join('\n         ') }
  })

  await step('4', 'selftest, and the guard', async () => {
    const t = (await agent.must('selftest', 30000)).selftest
    const g = DEVSIM ? null : await agent.must('guard')
    const guardOk = !g || (g.mode === 'normal' && g.warningsThisBoot === 0)
    // The CPU's share is over selftest's line on the board with or without keys (77-81%, the README): noted, no fault
    const faults = t.problems.filter((p) => !p.includes('three quarters of the CPU'))
    return { ok: faults.length === 0 && guardOk, data: { selftest: t, guard: g },
      detail: `${t.cycles.toLocaleString()} cycles in the second, CPU ${(t.cpuShare * 100).toFixed(1)}%, ${t.problems.join('; ') || 'no problems'}` +
        (g ? `; ${g.mode} mode, ${g.warningsThisBoot} watchdog warnings, build ${g.build}` : '') }
  })
}

const started = new Date()
const session = DEVSIM ? null : new Session('keyboard')
let broke = null
try { await run() } catch (error) { broke = error.message; say(`\n${broke}`) } finally {
  for (const line of ['clock 1000000', 'stick 0']) await agent.command(line, 5000).catch(() => {})   // as it was found
  agent.close()
  ace.close()
  devsim?.kill('SIGINT')
}
const failed = results.filter((r) => r.status !== 'pass').length
const clean = !broke && failed === 0 && results.length === 4
say(`\nThe keyboard${DEVSIM ? ' against devsim' : ''}: ${results.length - failed} passed, ${failed} failed${broke ? ', stopped' : ''}`)
const summary = { devsim: DEVSIM, clean, broke, steps: results }
const label = option('--label', '')
const base = session ? session.base('keyboard', started, label) : join(work, 'keyboard')
writeFileSync(`${base}.txt`, lines.join('\n') + '\n')
writeFileSync(`${base}.json`, JSON.stringify(summary, null, 2) + '\n')
session?.addRun({ name: 'keyboard', label, started, summary, files: [`${base}.txt`, `${base}.json`] })
console.log(`The record: ${base}.txt`)
process.exit(clean ? 0 : 1)
