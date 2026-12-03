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
  assert.deepStrictEqual(Model.parseReport("not json"), { problem: "", leftovers: [], known: [], failed: true })
  assert.strictEqual(Model.parseReport("[]").failed, true)
})

test("a report keeps its lists and the problem", () => {
  const report = Model.parseReport(JSON.stringify({ problem: "hyprland", leftovers: [{ unit: "a" }], known: [] }))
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

test("the detail line names the tray, the memory and the age", () => {
  assert.strictEqual(Model.leftoverDetail({ tray: true, megabytes: 420, minutes: 600 }, 3), "In the tray · 420 MB · 3% CPU · 10 h")
  assert.strictEqual(Model.leftoverDetail({ tray: false, megabytes: 60, minutes: 5, allowed: true }, -1), "Allowed to stay · 60 MB · 5 min")
})

test("processor share is the time used between two looks", () => {
  assert.strictEqual(Model.cpuShare(undefined, 5, 2000), -1)
  assert.strictEqual(Model.cpuShare({ cpuSeconds: 5, at: 0 }, 5.5, 2000), 25)
  // A helper that exited takes its time with it; never a negative share.
  assert.strictEqual(Model.cpuShare({ cpuSeconds: 5, at: 0 }, 4, 2000), 0)
  const samples = Model.cpuSamples({ leftovers: [{ unit: "u", cpuSeconds: 2 }], known: [{ id: "discord", cpuSeconds: 2 }, { id: "zoom", cpuSeconds: 0 }] }, 10)
  assert.deepStrictEqual(samples, { u: { cpuSeconds: 2, at: 10 }, "known:discord": { cpuSeconds: 2, at: 10 } })
  assert.strictEqual(Model.usage(1150, 12), "1.1 GB · 12% CPU")
  assert.strictEqual(Model.usage(1150, -1), "1.1 GB")
})

test("force quit is offered only after the app had its time", () => {
  assert.strictEqual(Model.quitState(undefined, 9000), "idle")
  assert.strictEqual(Model.quitState(5000, 9000), "closing")
  assert.strictEqual(Model.quitState(1000, 9000), "stubborn")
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
