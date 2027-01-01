#!/usr/bin/env node
// Does switching address lines make a 65C22 on the bus count PHI2 wrong (issue
// #2)? Runs dev-idle, which times the same stretch of cycles four ways with the
// GPIO Card's timer 1: nothing on the bus; 20 writes to $9C00; 20 to $9FFE; 20
// reads of $9C00. Each kind should count the same. The GPIO Card at IO 6, and
// nothing at IO 8.
//
//   node bench/idle.mjs --session NAME --setup FILE [--build TEXT]   on the board, logged in Bench/LOG.md
//   node bench/idle.mjs --devsim                                     against devsim
//
// --build TEXT names the firmware flashed: two builds of one version answer
// `info` alike. --runs N runs it N times (2).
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
const RUNS = Number(option('--runs', '2'))
const sleep = (ms) => new Promise((r) => setTimeout(r, ms))
const lines = []
const say = (text) => { console.log(text); lines.push(text) }

let devsim = null
if (DEVSIM) {
  const work = mkdtempSync(join(tmpdir(), 'dev-idle-'))
  const bios = join(resolve(option('--emulator', process.env.EMULATOR ?? join(repo, '../AC6502-EMULATOR'))), 'src/renderer/public/roms/BIOS.bin')
  execFileSync(join(firmware, 'devsim/build.sh'))
  const sd = join(work, 'sd'), ports = join(work, 'ports')
  for (const f of ['ROMs', 'Carts', 'Programs']) mkdirSync(join(sd, f), { recursive: true })
  copyFileSync(bios, join(sd, 'ROMs/BIOS.bin'))
  process.env.DEV_PORTS = ports
  devsim = spawn(join(firmware, 'devsim/build/devsim'), ['--sd', sd, '--serve', ports, '--via'], { stdio: ['ignore', 'ignore', 'inherit'] })
  for (let i = 0; i < 200 && !existsSync(join(ports, 'net')); i++) await sleep(50)
}
const session = DEVSIM ? null : new Session('dbc-idle', ['idle.mjs', ...argv])   // Session's arg() skips the first
const started = new Date()
const agent = DevAgent.open()
const ace = Ace.open(DEVSIM ? undefined : devPorts()?.console)

async function restart() {
  await agent.must('reset')
  await sleep(3000)
  for (const until = Date.now() + 30000; Date.now() < until; await sleep(1000)) {
    try { if (String(await ace.value('6*7')).trim() === '42') return } catch {}
  }
  throw new Error('BASIC never reached its prompt')
}

const KINDS = ['quiet', 'far', 'near', 'read']
const TURNS = 16
const runs = []
try {
  const info = await agent.must('info')
  say(`DB Controller ${info.version}${option('--build') ? `, ${option('--build')}` : ''}`)
  const out = join(here, 'build'), lib = join(tools, 'lib')
  mkdirSync(out, { recursive: true })
  execFileSync('cl65', ['-t', 'none', '-C', join(lib, 'prg.cfg'), '--asm-include-dir', lib, '-g',
    '-Ln', join(out, 'dev-idle.lbl'), '-o', join(out, 'dev-idle.prg'), join(here, 'programs/dev-idle.asm')])
  const at = Object.fromEntries([...readFileSync(join(out, 'dev-idle.lbl'), 'utf8').matchAll(/^al ([0-9A-F]+) \.(\w+)/gm)].map((m) => [m[2], parseInt(m[1], 16)]))
  await agent.must('switch gpio bus')
  await restart()
  await agent.upload(readFileSync(join(out, 'dev-idle.prg')), '/Programs/DEV-IDLE.PRG')
  for (let run = 1; run <= RUNS; run++) {
    await agent.must('load program DEV-IDLE.PRG')   // done is 0 again
    await ace.type('SYS 2060\r')
    for (const until = Date.now() + 10000; (await agent.must(`read ${at.done} 1`)).bytes !== 'A5'; await sleep(100)) {
      if (Date.now() > until) throw new Error('dev-idle never finished')
    }
    const bytes = Buffer.from((await agent.must(`read ${at.counts} ${4 * TURNS}`)).bytes, 'hex')
    const counts = Object.fromEntries(KINDS.map((k, i) => [k, Array.from({ length: TURNS }, (_, t) => bytes[4 * t + i])]))
    runs.push(counts)
    // On devboard_buslog, the DEV's own record of the last turn: the periods
    // from each T1CH write to its T1CL read, which the 65C22 counts one short.
    const log = (await agent.command('buslog 64')).entries
    if (log) {
      const spans = []
      let from = null
      for (const e of log) {
        if (e.address === 0x9405 && !e.rwb) from = e.period
        else if (e.address === 0x9404 && e.rwb && from !== null) { spans.push(e.period - from); from = null }
      }
      const shown = KINDS.slice(-spans.length)
      counts.record = Object.fromEntries(shown.map((k, i) => [k, { periods: spans[i], counted: counts[k][TURNS - 1] }]))
      say(`  the last turn, by the DEV's record: ${shown.map((k, i) => `${k} ${spans[i]} periods, counted ${counts[k][TURNS - 1]}`).join('; ')}`)
    }
    const said = KINDS.map((k) => {
      const lo = Math.min(...counts[k]), hi = Math.max(...counts[k])
      return `${k} ${lo === hi ? lo : `${lo} to ${hi}`}`
    })
    say(`run ${run}: the 65C22 counted ${said.join(', ')}`)
    await sleep(500)
  }
} finally {
  try { await agent.must('switch gpio internal'); await agent.must('reset') } catch {}
  agent.close()
  ace.close()
  devsim?.kill('SIGINT')
}
// Right: every stretch of every run counts as the quiet ones do.
const all = runs.flatMap((r) => KINDS.flatMap((k) => r[k]))
const clean = runs.length === RUNS && new Set(all).size === 1
say(clean ? 'Every kind counted the same.' : 'The counts differ.')
if (session) {
  const base = session.base('idle', started)
  writeFileSync(`${base}.txt`, `${lines.join('\n')}\n`)
  const summary = { clean, build: option('--build') ?? null, runs }
  writeFileSync(`${base}.json`, `${JSON.stringify(summary, null, 2)}\n`)
  session.addRun({ name: 'idle', started, summary, files: [`${base}.txt`, `${base}.json`] })
}
process.exit(clean ? 0 : 1)
