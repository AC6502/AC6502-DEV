// What the keyboard costs the bus: the time it takes of a cycle's end and of a batch's start, what the bus code has
// learned to allow for a cycle's end (endBudget, which only grows), and WizardsLab's speed, quiet and with keys sent.
//   node speed.mjs NAME    (on a build with DBC_KEYS; NAME says which)
import { fileURLToPath } from 'node:url'
const dev = fileURLToPath(new URL('../../../Firmware/DB Controller/tools/dev.mjs', import.meta.url))
const { DevAgent } = await import(dev)
const sleep = (ms) => new Promise((r) => setTimeout(r, ms))
const a = DevAgent.open()
const stats = async () => (await a.must('keystats clear')).keystats
const show = (what, o) => console.log(`${what.padEnd(34)} ${JSON.stringify(o)}`)
console.log(`${process.argv[2] ?? ''}: ${new Date().toISOString()}, build ${(await a.must('guard')).build}`)
show('since power-on', await stats())
async function window(what, typing) {
  await stats()
  const p = (await a.must('counts')).counts
  for (const until = Date.now() + 5000, n = { k: 0 }; Date.now() < until; await sleep(40)) {
    if (typing) { await a.must(`keys ${4 + n.k % 26}`); await a.must(`stick ${n.k % 5 ? 0 : 1}`); n.k++ }
  }
  const q = (await a.must('counts')).counts
  const d = (k) => q[k] - p[k]
  show(what, { percent: +(d('cycles') / d('millis') / 10).toFixed(2), externals: d('externals'), moves: d('moves'), lateIdles: d('lateIdles'),
    lateLatches: d('lateLatches'), cpu: +(100 * d('busyClocks') / (d('millis') * 600000)).toFixed(1), ...(await stats()) })
}
for (const cart of ['BankedDemo-512K.crt', 'WizardsLab.crt']) {
  await a.must(`load cart ${cart}`)
  await a.must('reset')
  await sleep(4000)
  for (const [w, t] of [['quiet', false], ['quiet', false], ['keys', true], ['keys', true], ['quiet again', false]]) await window(`${cart}, ${w}`, t)
}
await a.must('unload')
await a.must('reset')
a.close()
process.exit(0)
