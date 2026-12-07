.pragma library

// Pure helpers for the Street Cleaner panel: parsing the program's report
// and wording its numbers. Tested with `node --test`.

var GLYPHS = {
  // Two crossed lines.
  crosshair: String.fromCodePoint(0xF0415),
  pin: String.fromCodePoint(0xF0403),
  pinOff: String.fromCodePoint(0xF0404),
  open: String.fromCodePoint(0xF03CC),
  checked: String.fromCodePoint(0xF0132),
  unchecked: String.fromCodePoint(0xF0131),
  more: String.fromCodePoint(0xF0140),
  less: String.fromCodePoint(0xF0143)
}

// How long an app gets to quit by itself before force quit is offered.
var PATIENCE_MS = 5000

function translator(tr) {
  return typeof tr === "function" ? tr : function(key, fallback) { return fallback }
}

function formatter(fmt) {
  return typeof fmt === "function" ? fmt : function(value) { return String(value) }
}

function fill(text, value) {
  return String(text).replace("%1", value)
}

// The program's JSON report, or an empty one with `failed` set.
function parseReport(raw) {
  var empty = { problem: "", leftovers: [], known: [], system: {}, windowed: [], failed: true }
  try {
    var data = JSON.parse(raw)
    if (!data || typeof data !== "object" || Array.isArray(data)) return empty
    return {
      problem: String(data.problem || ""),
      leftovers: Array.isArray(data.leftovers) ? data.leftovers : [],
      known: Array.isArray(data.known) ? data.known : [],
      system: data.system && typeof data.system === "object" ? data.system : {},
      windowed: Array.isArray(data.windowed) ? data.windowed : [],
      failed: false
    }
  } catch (e) {
    return empty
  }
}

function sweepable(leftovers) {
  var count = 0
  for (var i = 0; i < leftovers.length; i++) if (!leftovers[i].allowed) count++
  return count
}

function memory(megabytes, tr, fmt) {
  var t = translator(tr), f = formatter(fmt)
  if (megabytes >= 1024) return fill(t("unit.gb", "%1 GB"), f(Math.round(megabytes / 102.4) / 10))
  return fill(t("unit.mb", "%1 MB"), f(megabytes))
}

function age(minutes, tr, fmt) {
  var t = translator(tr), f = formatter(fmt)
  if (minutes < 1) return t("age.moment", "under a minute")
  if (minutes < 60) return fill(t("age.minutes", "%1 min"), f(minutes))
  if (minutes < 60 * 24) return fill(t("age.hours", "%1 h"), f(Math.floor(minutes / 60)))
  return fill(t("age.days", "%1 d"), f(Math.floor(minutes / 60 / 24)))
}

// Share of the whole processor (all cores) between two looks, in percent
// with one decimal; -1 when there is no earlier look to compare with.
function cpuShare(before, cpuSeconds, at, cores) {
  if (!before || !(at > before.at)) return -1
  var percent = Math.max(0, cpuSeconds - before.cpuSeconds) * 100000 / (at - before.at) / Math.max(1, cores || 1)
  return Math.round(Math.min(100, percent) * 10) / 10
}

// Processor time of every running app in a report, by unit or known-app id,
// and of the machine as a whole under "system".
function cpuSamples(report, at) {
  var samples = {}
  var rows = (report.leftovers || []).map(function(app) { return [app.unit, app] })
    .concat((report.known || []).map(function(app) { return ["known:" + app.id, app] }))
  if (report.system) rows.push(["system", { cpuSeconds: report.system.cpuBusySeconds }])
  for (var i = 0; i < rows.length; i++)
    // An app that has used no processor time at all still counts: it shows 0%.
    if (rows[i][1].cpuSeconds >= 0) samples[rows[i][0]] = { cpuSeconds: rows[i][1].cpuSeconds, at: at }
  return samples
}

function percent(value, tr, fmt) {
  return fill(translator(tr)("percent", "%1%"), formatter(fmt)(Math.round(value * 10) / 10))
}

// Memory held, with its share of the machine's memory, and the share of the
// processor in use: "420 MB (6%) · CPU 0.3%".
function usage(megabytes, cpu, totalMb, tr, fmt) {
  var t = translator(tr)
  var held = memory(megabytes || 0, tr, fmt)
  if (totalMb > 0) held += " (" + percent(Math.round((megabytes || 0) * 100 / totalMb), tr, fmt) + ")"
  return cpu >= 0 ? held + " · " + fill(t("cpu", "CPU %1"), percent(cpu, tr, fmt)) : held
}

// The machine as a whole: "Memory 4.1 of 6.6 GB (62%) · CPU 12%".
function totals(system, cpu, tr, fmt) {
  var t = translator(tr)
  if (!system || !(system.memoryTotalMb > 0)) return ""
  var line = t("totals.memory", "Memory %1 of %2")
    .replace("%1", memory(system.memoryUsedMb || 0, tr, fmt).replace(/\s*\S+$/, system.memoryUsedMb >= 1024 === system.memoryTotalMb >= 1024 ? "" : "$&"))
    .replace("%2", memory(system.memoryTotalMb, tr, fmt))
    + " (" + percent(Math.round((system.memoryUsedMb || 0) * 100 / system.memoryTotalMb), tr, fmt) + ")"
  return cpu >= 0 ? line + " · " + fill(t("cpu", "CPU %1"), percent(cpu, tr, fmt)) : line
}

// Where the memory share can stand in the bar: beside the crosshair, or in
// its place.
var MEMORY_POSITIONS = ["left", "right", "instead"]

function memoryPosition(value) {
  return MEMORY_POSITIONS.indexOf(value) >= 0 ? value : "right"
}

// How often the bar's memory figure is brought up to date, at the least.
var MEMORY_LOOK_SEC = 30

// Share of the machine's memory in whole percent; -1 when the machine's
// memory is not known.
function memoryShare(megabytes, totalMb) {
  return totalMb > 0 ? Math.round((megabytes || 0) * 100 / totalMb) : -1
}

// What the listed apps hold together.
function together(apps, shareOf) {
  var megabytes = 0, cpu = -1
  for (var i = 0; i < apps.length; i++) {
    megabytes += apps[i].megabytes || 0
    var share = shareOf(apps[i])
    if (share >= 0) cpu = Math.max(cpu, 0) + share
  }
  return { megabytes: megabytes, cpu: cpu < 0 ? -1 : Math.round(cpu * 10) / 10 }
}

// Beside a leftover's name: the tray if it hides there, and whether it is
// allowed to stay.
function leftoverTag(app, tr) {
  var t = translator(tr), parts = []
  if (app.tray) parts.push(t("where.tray", "In the tray"))
  if (app.allowed) parts.push(t("allowed", "Allowed to stay"))
  return parts.join(" · ")
}

// The line under a leftover's name: the memory it holds, the processor it
// uses, and for how long it has run.
function leftoverDetail(app, cpu, totalMb, tr, fmt) {
  return usage(app.megabytes, cpu, totalMb, tr, fmt) + " · " + age(app.minutes || 0, tr, fmt)
}

// "idle", "closing" while the app has its few seconds to quit, "stubborn" after.
function quitState(askedAt, now) {
  if (!askedAt) return "idle"
  return now - askedAt < PATIENCE_MS ? "closing" : "stubborn"
}

// How long an app must have been without a window before autokill quits it.
// Some apps close one window and open the next a moment later (a sign-in or
// update window, then the main one); those must not be caught in between.
var AUTOKILL_MS = 4000

// Autokill's memory of the apps without a window, by unit: when each was
// first found that way. An app that has a window again, or is gone, is dropped.
function trackWindows(tracked, report, now) {
  var next = {}
  for (var j = 0; j < report.leftovers.length; j++) {
    var unit = report.leftovers[j].unit
    next[unit] = tracked[unit] || now
  }
  return next
}

function autokillCandidate(app, asked) {
  return !app.allowed && !asked[app.unit]
}

// The apps autokill should quit now: without a window for long enough, not
// allowed to stay, and not asked already.
function autokillTargets(tracked, leftovers, asked, now) {
  return leftovers.filter(function(app) {
    return autokillCandidate(app, asked) && tracked[app.unit] > 0 && now - tracked[app.unit] >= AUTOKILL_MS
  })
}

// True while autokill is counting down on some app, so the panel keeps looking.
function autokillWaiting(leftovers, asked) {
  return leftovers.some(function(app) { return autokillCandidate(app, asked) })
}

// Forget the apps that are gone, so a later launch starts clean.
function pruneAsked(asked, leftovers) {
  var kept = {}
  for (var i = 0; i < leftovers.length; i++) {
    var unit = leftovers[i].unit
    if (asked[unit]) kept[unit] = asked[unit]
  }
  return kept
}

function installed(known) {
  return known.filter(function(app) { return app.state !== "absent" })
}

function absent(known) {
  return known.filter(function(app) { return app.state === "absent" })
}

if (typeof module !== "undefined") {
  module.exports = { GLYPHS, PATIENCE_MS, parseReport, sweepable, memory, age, cpuShare, cpuSamples, percent, usage, totals, MEMORY_POSITIONS, MEMORY_LOOK_SEC, memoryPosition, memoryShare, together, leftoverTag, leftoverDetail, quitState, AUTOKILL_MS, trackWindows, autokillTargets, autokillWaiting, pruneAsked, installed, absent }
}
