const test = require("node:test")
const assert = require("node:assert")
const fs = require("node:fs")
const path = require("node:path")

// Model.js is a QML library: drop its pragma line and load the rest.
const source = fs.readFileSync(path.join(__dirname, "..", "Model.js"), "utf8").replace(/^\.pragma library\s*$/m, "")
const model = { exports: {} }
new Function("module", source)(model)
const Model = model.exports

test("a broken report is empty and marked as failed", () => {
  assert.deepStrictEqual(Model.parseReport("not json"), { problem: "", leftovers: [], known: [], system: {}, windowed: [], failed: true })
  assert.strictEqual(Model.parseReport("[]").failed, true)
})

test("a report keeps its lists and the problem", () => {
  const report = Model.parseReport(JSON.stringify({ problem: "hyprland", leftovers: [{ unit: "a" }], known: [], system: { cores: 4 } }))
  assert.strictEqual(report.system.cores, 4)
  assert.deepStrictEqual(Model.parseReport("{}").system, {})
  assert.strictEqual(report.failed, false)
  assert.strictEqual(report.problem, "hyprland")
  assert.strictEqual(report.leftovers.length, 1)
})

test("allowed apps are not counted for quit all", () => {
  assert.strictEqual(Model.sweepable([{ allowed: false }, { allowed: true }, { allowed: false }]), 2)
})

test("memory and age read in the largest fitting unit", () => {
  assert.strictEqual(Model.memory(420), "420 MB")
  assert.strictEqual(Model.memory(1150), "1.1 GB")
  assert.strictEqual(Model.age(0), "under a minute")
  assert.strictEqual(Model.age(16), "16 min")
  assert.strictEqual(Model.age(19 * 60 + 5), "19 h")
  assert.strictEqual(Model.age(3 * 24 * 60), "3 d")
})

test("the tray and the permission sit beside the name, the numbers under it", () => {
  assert.strictEqual(Model.leftoverTag({ tray: true }), "In the tray")
  assert.strictEqual(Model.leftoverTag({ tray: true, allowed: true }), "In the tray · Allowed to stay")
  assert.strictEqual(Model.leftoverTag({}), "")
  assert.strictEqual(Model.leftoverDetail({ tray: true, megabytes: 420, minutes: 600 }, 3, 7000), "420 MB (6%) · CPU 3% · 10 h")
  assert.strictEqual(Model.leftoverDetail({ megabytes: 60, minutes: 5, allowed: true }, -1, 0), "60 MB · 5 min")
})

test("processor share is the time used between two looks, of all cores", () => {
  assert.strictEqual(Model.cpuShare(undefined, 5, 2000, 4), -1)
  assert.strictEqual(Model.cpuShare({ cpuSeconds: 5, at: 0 }, 5.5, 2000, 1), 25)
  assert.strictEqual(Model.cpuShare({ cpuSeconds: 5, at: 0 }, 5.5, 2000, 4), 6.3)
  // A helper that exited takes its time with it; never a negative share.
  assert.strictEqual(Model.cpuShare({ cpuSeconds: 5, at: 0 }, 4, 2000, 4), 0)
  const samples = Model.cpuSamples({ leftovers: [{ unit: "u", cpuSeconds: 2 }], known: [{ id: "discord", cpuSeconds: 2 }, { id: "zoom", cpuSeconds: 0 }], system: { cpuBusySeconds: 9 } }, 10)
  assert.deepStrictEqual(samples, { u: { cpuSeconds: 2, at: 10 }, "known:discord": { cpuSeconds: 2, at: 10 }, "known:zoom": { cpuSeconds: 0, at: 10 }, system: { cpuSeconds: 9, at: 10 } })
})

test("usage and totals put each number against the machine", () => {
  assert.strictEqual(Model.usage(1150, 12, 8192), "1.1 GB (14%) · CPU 12%")
  assert.strictEqual(Model.usage(1150, -1, 0), "1.1 GB")
  assert.strictEqual(Model.totals({ memoryTotalMb: 6738, memoryUsedMb: 4110 }, 12.4), "Memory 4 of 6.6 GB (61%) · CPU 12.4%")
  assert.strictEqual(Model.totals({ memoryTotalMb: 6738, memoryUsedMb: 900 }, -1), "Memory 900 MB of 6.6 GB (13%)")
  assert.strictEqual(Model.totals({}, 5), "")
  assert.deepStrictEqual(Model.together([{ megabytes: 400, u: 1 }, { megabytes: 200, u: 2 }], app => app.u === 1 ? 0.5 : -1), { megabytes: 600, cpu: 0.5 })
})

test("the bar's memory share is whole percent of the machine, on a known side", () => {
  assert.strictEqual(Model.memoryShare(1638, 32768), 5)
  assert.strictEqual(Model.memoryShare(0, 32768), 0)
  assert.strictEqual(Model.memoryShare(500, 0), -1)
  assert.strictEqual(Model.memoryPosition("instead"), "instead")
  assert.strictEqual(Model.memoryPosition("left"), "left")
  assert.strictEqual(Model.memoryPosition(undefined), "right")
  assert.strictEqual(Model.memoryPosition("above"), "right")
})

test("force quit is offered only after the app had its time", () => {
  assert.strictEqual(Model.quitState(undefined, 9000), "idle")
  assert.strictEqual(Model.quitState(5000, 9000), "closing")
  assert.strictEqual(Model.quitState(1000, 9000), "stubborn")
})

test("autokill quits an app once it has been without a window for a short while", () => {
  const closed = { leftovers: [{ unit: "a" }] }
  let tracked = Model.trackWindows({}, closed, 2000)
  assert.deepStrictEqual(tracked, { a: 2000 })
  assert.deepStrictEqual(Model.autokillTargets(tracked, closed.leftovers, {}, 3000), [])
  assert.strictEqual(Model.autokillWaiting(closed.leftovers, {}), true)

  tracked = Model.trackWindows(tracked, closed, 6500)
  assert.deepStrictEqual(tracked, { a: 2000 })
  assert.deepStrictEqual(Model.autokillTargets(tracked, closed.leftovers, {}, 6500).map(app => app.unit), ["a"])
  // Not twice, and not an app that is allowed to stay.
  assert.deepStrictEqual(Model.autokillTargets(tracked, closed.leftovers, { a: 6500 }, 7000), [])
  assert.deepStrictEqual(Model.autokillTargets(tracked, [{ unit: "a", allowed: true }], {}, 7000), [])
  assert.strictEqual(Model.autokillWaiting([{ unit: "a", allowed: true }], {}), false)
})

test("a window that comes back resets autokill's wait", () => {
  assert.deepStrictEqual(Model.trackWindows({ a: 2000 }, { leftovers: [] }, 3000), {})
})

test("apps that are gone are forgotten", () => {
  assert.deepStrictEqual(Model.pruneAsked({ a: 1, b: 2 }, [{ unit: "b" }]), { b: 2 })
})

test("known apps split into installed and not installed", () => {
  const known = [{ name: "A", state: "open" }, { name: "B", state: "absent" }, { name: "C", state: "stopped" }]
  assert.deepStrictEqual(Model.installed(known).map(app => app.name), ["A", "C"])
  assert.deepStrictEqual(Model.absent(known).map(app => app.name), ["B"])
})

test("every panel string has a Russian translation", () => {
  const read = name => JSON.parse(fs.readFileSync(path.join(__dirname, "..", "i18n", name), "utf8"))
  const english = read("en.json"), russian = read("ru.json")
  assert.deepStrictEqual(Object.keys(russian).sort(), Object.keys(english).sort())
  const panel = fs.readFileSync(path.join(__dirname, "..", "Panel.qml"), "utf8") + source
  for (const match of panel.matchAll(/\bt\("([a-zA-Z.]+)"[,)]/g)) assert.ok(match[1] in english, match[1])
})
