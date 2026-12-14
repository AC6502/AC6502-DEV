// Late bytes at slow clocks, the clock set anew before every window, as keyboard.mjs's K3 does: commands that change
// nothing against keys, dev-scope running. Each late byte's record: how late its batch woke, and the keys it had taken.
// (The void-*.txt runs measured nothing: the program wasn't running. This one checks.)
//   node margin.mjs NAME [WINDOWS] [SECONDS]
import { readFileSync } from 'node:fs'
import { fileURLToPath } from 'node:url'
const fw = new URL('../../../Firmware/DB Controller/', import.meta.url)
const { DevAgent, devPorts } = await import(fileURLToPath(new URL('tools/dev.mjs', fw)))
const { Ace } = await import(fileURLToPath(new URL('../../../../AC6502-FORGE/bench/lib/ace.mjs', import.meta.url)))
const [name = '', windows = '8', seconds = '20'] = process.argv.slice(2)
const sleep = (ms) => new Promise((r) => setTimeout(r, ms))
const a = DevAgent.open(), ace = Ace.open(devPorts().console)
let lost = 0
// A line whose end is lost on the way leaves the board waiting for it (seen once, 2026-12-14): end it, and send it again
const ask = async (line) => {
  for (let t = 1; ; t++) {
    try { return await a.must(line, 3000) } catch (e) { if (t === 3) throw e; lost++; a.port.write('\n'); await sleep(200) }
  }
}
await ask('reset'); await sleep(3000)
for (let t = 0; ; t++) {   // BASIC at its prompt: typed at too soon, the SYS below is lost, and the bus stays quiet
  if (String(await ace.value('6*7').catch(() => '')).trim() === '42') break
  if (t === 20) throw new Error('BASIC never reached its prompt')
  await sleep(1000)
}
await a.upload(readFileSync(new URL('bench/build/dev-scope.prg', fw)), '/Programs/DEV-SCOPE.PRG')
await ask('load program DEV-SCOPE.PRG')
await ace.type('SYS 2060\r'); await sleep(1000)
console.log(`${name}: build ${(await ask('guard')).build}`)
const totals = {}
for (let w = 0; w < 2 * Number(windows); w++) {
  const what = w % 2 ? 'keys' : 'commands', hertz = w & 2 ? 100000 : 200000
  await ask('clock 1000000'); await ask(`clock ${hertz}`); await sleep(200)
  const p = (await ask('counts')).counts
  let n = 0
  for (const until = Date.now() + Number(seconds) * 1000; Date.now() < until; await sleep(50), n++) {
    if (what === 'commands') { await ask('registers'); await ask('registers') }
    else { await ask(`keys ${4 + n % 26} ${5 + n % 25} ${6 + n % 24}`); await ask(`stick ${n % 7 ? 0 : 1 << (n % 8)}`) }
  }
  const q = (await ask('counts')).counts
  if (q.externals - p.externals < 1000) throw new Error(`only ${q.externals - p.externals} cycles on the bus: dev-scope isn't running`)
  const late = q.lateLatches - p.lateLatches, idles = q.lateIdles - p.lateIdles
  const records = late ? (await ask('keystats')).keystats.late.slice(-late) : []
  const t = (totals[what] ??= { windows: 0, externals: 0, lateBytes: 0, lateIdles: 0 })
  t.windows++; t.externals += q.externals - p.externals; t.lateBytes += late; t.lateIdles += idles
  console.log(`${hertz / 1000} kHz ${what.padEnd(9)} late bytes ${late}, late idles ${idles}, ${(q.externals - p.externals).toLocaleString()} on the bus ${records.map((r) => JSON.stringify(r)).join(' ')}`)
}
console.log(`totals ${JSON.stringify(totals)}${lost ? `, ${lost} lines sent again` : ''}`)
for (const c of ['clock 1000000', 'stick 0', 'reset']) await ask(c)
a.close(); ace.close(); process.exit(0)
