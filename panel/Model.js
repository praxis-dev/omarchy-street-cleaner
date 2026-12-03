.pragma library

// Pure helpers for the Street Cleaner panel: parsing the program's report
// and wording its numbers. Tested with `node --test`.

var GLYPHS = {
  broom: String.fromCodePoint(0xF00E2),
  pin: String.fromCodePoint(0xF0403),
  pinOff: String.fromCodePoint(0xF0404),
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
  var empty = { problem: "", leftovers: [], known: [], failed: true }
  try {
    var data = JSON.parse(raw)
    if (!data || typeof data !== "object" || Array.isArray(data)) return empty
    return {
      problem: String(data.problem || ""),
      leftovers: Array.isArray(data.leftovers) ? data.leftovers : [],
      known: Array.isArray(data.known) ? data.known : [],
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

// The line under a leftover's name: the tray if it hides there, the memory
// it holds, and for how long it has run.
function leftoverDetail(app, tr, fmt) {
  var t = translator(tr)
  var parts = [memory(app.megabytes || 0, tr, fmt), age(app.minutes || 0, tr, fmt)]
  if (app.tray) parts.unshift(t("where.tray", "In the tray"))
  if (app.allowed) parts.unshift(t("allowed", "Allowed to stay"))
  return parts.join(" · ")
}

// "idle", "closing" while the app has its few seconds to quit, "stubborn" after.
function quitState(askedAt, now) {
  if (!askedAt) return "idle"
  return now - askedAt < PATIENCE_MS ? "closing" : "stubborn"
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
  module.exports = { GLYPHS, PATIENCE_MS, parseReport, sweepable, memory, age, leftoverDetail, quitState, pruneAsked, installed, absent }
}
