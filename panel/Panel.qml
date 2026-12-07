import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Model.js" as Model

// Street Cleaner in the bar: a crosshair with the number of apps that kept
// running after their window was closed, and a panel to quit them. On
// request, also how much of the machine's memory is in use. The
// street-cleaner program does the looking and the quitting; this file only
// shows its report.
//
// It costs nothing while idle: it looks when a window opens or closes, and
// otherwise only at a long interval, and not at all when "Run in the
// background" is off in the Street Cleaner window.
Panel {
  id: root
  moduleName: "praxis-dev.street-cleaner"
  ipcTarget: "praxis-dev.street-cleaner"
  manageIpc: false

  readonly property color foreground: bar ? bar.foreground : Commons.Color.foreground
  readonly property color urgent: bar ? bar.urgent : Commons.Color.urgent
  readonly property color dim: Qt.darker(foreground, 1.55)
  readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family

  // The program's last report.
  property var leftovers: []
  property var known: []
  property string problem: ""
  property bool missing: false
  property var system: ({})
  // "Run in the background" from the Street Cleaner window. Off, the bar
  // icon is gone and nothing runs.
  property bool background: true
  // "Autokill": quit an app by itself once its last window has been closed.
  property bool autokill: false
  // Since when each app has been without a window.
  property var tracked: ({})
  readonly property bool autokillWaiting: autokill && Model.autokillWaiting(leftovers, asked)
  // When each app was asked to quit, by unit, to offer force quit later.
  property var asked: ({})
  property double now: Date.now()
  // Processor time of each app at the look before the last and its share
  // since then, by unit (leftovers) or "known:<id>".
  property var samples: ({})
  property var shares: ({})
  property bool showAbsent: false

  readonly property int sweepable: Model.sweepable(leftovers)
  readonly property var installed: Model.installed(known)
  readonly property var absent: Model.absent(known)
  readonly property var knownRows: showAbsent ? installed.concat(absent) : installed

  // Keyboard cursor over the leftovers, then the row that shows the rest of
  // the known apps.
  property bool cursorActive: false
  property int cursorIndex: 0
  readonly property int targetCount: leftovers.length + (absent.length > 0 ? 1 : 0)
  readonly property var cursorApp: cursorActive && cursorIndex < leftovers.length ? leftovers[cursorIndex] : null

  readonly property Item panelFlick: panel.loadedContent ? panel.loadedContent.panelFlick : null

  readonly property int refreshIntervalSec: {
    var n = parseInt(String(settings && settings.refreshIntervalSec !== undefined ? settings.refreshIntervalSec : 120), 10)
    return Math.max(10, Math.min(3600, isFinite(n) ? n : 120))
  }
  readonly property real totalMb: system && system.memoryTotalMb > 0 ? system.memoryTotalMb : 0
  readonly property string totalsText: Model.totals(system, shareOf("system"), strings.t, Commons.I18n.formatNumber)
  readonly property var leftoverSum: Model.together(leftovers, function(app) { return root.shareOf(app.unit) })

  // "Memory in the bar": how much of the machine's memory is in use, in
  // percent, left or right of the crosshair or in its place.
  // Kept with the widget's own settings in shell.json.
  readonly property bool showMemory: setting("showMemory", false) === true
  readonly property string memoryPosition: Model.memoryPosition(setting("memoryPosition", "right"))
  readonly property int memoryShare: Model.memoryShare(system ? system.memoryUsedMb : 0, totalMb)
  readonly property bool vertical: bar ? bar.vertical === true : false
  // Not on a vertical bar, which has no room for it, and not while the
  // report is in doubt: then the crosshair is back, in its warning color.
  readonly property bool memoryShown: showMemory && !vertical && memoryShare >= 0 && !missing && problem === ""
  readonly property bool crosshairShown: !(memoryShown && memoryPosition === "instead")
  readonly property string countText: sweepable > 0 ? Commons.I18n.formatNumber(sweepable) : ""
  readonly property string memoryText: Model.percent(Math.max(0, memoryShare), strings.t, Commons.I18n.formatNumber)
  // Each of the two bar buttons keeps an icon's margin either side of its
  // ink; side by side they overlap, so a plain gap is left between them.
  readonly property real inkMargin: button.slotSize - button.visualIconSize
  readonly property real memoryOverlap: Math.round(inkMargin - Style.space(7))
  // Screen pixels per unit of the bar this widget is on.
  readonly property real pixelRatio: root.QsWindow.window && root.QsWindow.window.devicePixelRatio > 0 ? root.QsWindow.window.devicePixelRatio : 1

  function saveSettings(change) {
    root.settings = Object.assign({}, root.settings, change)
    if (root.bar && root.bar.shell) root.bar.shell.updateEntryInline(root.moduleName, root.settings)
  }
  function toggleMemory() { saveSettings({ showMemory: !showMemory }) }
  function setMemoryPosition(position) { saveSettings({ memoryPosition: Model.memoryPosition(position) }) }

  function barPressed(buttonCode) {
    if (buttonCode === Qt.MiddleButton) sweep()
    else toggle()
  }

  // The program may live in ~/.local/bin, which a service's PATH can lack.
  readonly property var program: ["sh", "-c", "PATH=\"$HOME/.local/bin:$PATH\"; exec street-cleaner \"$@\"", "street-cleaner"]

  readonly property string metaText: missing ? strings.t("meta.missing")
    : problem !== "" ? strings.t("meta.problem")
    : leftovers.length === 0 ? strings.t("meta.clean")
    : strings.t("meta.count").replace("%1", Commons.I18n.formatNumber(leftovers.length))

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  function refresh() {
    if (background && !listProcess.running) {
      listProcess.command = program.concat(["list", "--json"])
      listProcess.running = true
    }
  }

  function applyReport(raw) {
    var report = Model.parseReport(raw)
    if (report.failed) return
    missing = false
    problem = report.problem
    leftovers = report.leftovers
    known = report.known
    system = report.system || ({})
    asked = Model.pruneAsked(asked, report.leftovers)
    now = Date.now()
    tracked = Model.trackWindows(tracked, report, now)
    if (autokill) {
      var targets = Model.autokillTargets(tracked, leftovers, asked, now)
      for (var i = 0; i < targets.length; i++) quit(targets[i])
    }
    var fresh = Model.cpuSamples(report, now), share = {}
    var cores = system.cores || 1
    for (var key in fresh) share[key] = Model.cpuShare(samples[key], fresh[key].cpuSeconds, now, cores)
    samples = fresh
    shares = share
  }

  // Commands run one at a time, in the order they were asked for.
  property var _queue: []
  function run(args) {
    _queue = _queue.concat([args])
    _next()
  }
  function _next() {
    if (actionProcess.running || _queue.length === 0) return
    var args = _queue[0]
    _queue = _queue.slice(1)
    actionProcess.command = program.concat(args)
    actionProcess.running = true
  }

  function shareOf(key) { return shares[key] === undefined ? -1 : shares[key] }

  function quitState(app) { return Model.quitState(asked[app.unit], now) }

  // Asks the app to quit; once it has had its time and is still there, the
  // same action force quits it.
  function quit(app) {
    var state = quitState(app)
    if (state === "closing") return
    var next = {}
    for (var unit in asked) next[unit] = asked[unit]
    if (state === "idle") next[app.unit] = Date.now()
    asked = next
    now = Date.now()
    run([state === "stubborn" ? "force" : "quit", app.unit])
  }

  function sweep() {
    for (var i = 0; i < leftovers.length; i++)
      if (!leftovers[i].allowed && quitState(leftovers[i]) !== "closing") quit(leftovers[i])
  }

  // The open panel holds keyboard focus, and a window that comes up without
  // focus stays hidden behind a fullscreen app. Close first.
  function openApp(app) {
    if (!app || !app.desktop) return
    root.close()
    run(["open", app.desktop])
  }

  // Shown at once; the settings file, which the program writes, confirms it.
  function toggleAutokill() {
    autokill = !autokill
    run(["autokill", autokill ? "on" : "off"])
    // Turning it on applies at once to what is already running.
    if (autokill) sweep()
  }

  function toggleAllowed(app) {
    run([app.allowed ? "disallow" : "allow", app.key])
  }

  function iconSource(name) {
    if (!name) return ""
    return name.charAt(0) === "/" ? "file://" + name : Quickshell.iconPath(name, true)
  }

  function hasCursorAt(index) { return cursorActive && cursorIndex === index }

  function setCursor(index) {
    if (targetCount === 0) return
    cursorActive = true
    cursorIndex = Math.max(0, Math.min(targetCount - 1, index))
  }

  function moveCursor(dy) {
    if (!cursorActive) { setCursor(cursorIndex); return }
    if (dy !== 0) setCursor(cursorIndex + dy)
  }

  function activateCursor() {
    if (cursorApp) quit(cursorApp)
    else if (cursorActive && absent.length > 0) showAbsent = !showAbsent
  }

  visible: background
  implicitWidth: !background ? 0
    : !memoryShown ? button.implicitWidth
    : !crosshairShown ? memoryButton.implicitWidth
    : button.implicitWidth + memoryButton.implicitWidth - memoryOverlap
  implicitHeight: background ? button.implicitHeight : 0

  onBackgroundChanged: {
    if (background) refresh()
    else {
      close()
      leftovers = []
      samples = ({})
      shares = ({})
    }
  }

  FileView {
    id: settingsFile
    path: Quickshell.env("HOME") + "/.config/street-cleaner/settings.json"
    watchChanges: true
    printErrors: false
    onLoaded: {
      var on = true, kill = false
      try {
        var saved = JSON.parse(text())
        on = saved.background !== false
        kill = saved.autokill === true
      } catch (e) {}
      root.background = on
      root.autokill = kill
    }
    onFileChanged: reload()
    onLoadFailed: { root.background = true; root.autokill = false }
  }

  // A window that opens or closes is the moment something can change: look
  // shortly after, and once more when a just-started app is old enough to
  // count as left over.
  Connections {
    target: Hyprland
    enabled: root.background
    function onRawEvent(event) {
      var name = event && event.name ? String(event.name) : ""
      if (name === "closewindow" || name === "openwindow") {
        soonTimer.restart()
        laterTimer.restart()
      }
    }
  }

  Timer { id: soonTimer; interval: 1200; onTriggered: root.refresh() }
  Timer { id: laterTimer; interval: 10000; onTriggered: root.refresh() }

  onTargetCountChanged: {
    if (cursorIndex >= targetCount) cursorIndex = Math.max(0, targetCount - 1)
    if (targetCount === 0) cursorActive = false
  }
  onOpenedChanged: if (opened) {
    cursorActive = false
    cursorIndex = 0
    if (panelFlick) panelFlick.contentY = 0
    refresh()
    Qt.callLater(function() { if (panel.loadedContent) panel.loadedContent.forceActiveFocus() })
  }

  // Often while the panel is open or an app is quitting; otherwise only as
  // a safety net behind the window events, a shorter one while the bar shows
  // the memory in use, which moves without any window opening or closing.
  Timer {
    interval: root.opened || root.autokillWaiting || Object.keys(root.asked).length > 0 ? 2000
      : Math.min(root.refreshIntervalSec, root.showMemory ? Model.MEMORY_LOOK_SEC : root.refreshIntervalSec) * 1000
    running: root.background
    repeat: true
    triggeredOnStart: true
    onTriggered: root.refresh()
  }

  Process {
    id: listProcess
    stdout: StdioCollector { id: listOut; waitForEnd: true }
    onExited: function(exitCode) {
      // The shell answers 127 when it cannot find the program.
      if (exitCode === 127) {
        root.missing = true
        root.leftovers = []
        root.known = []
      } else {
        root.applyReport(listOut.text)
      }
    }
  }

  Process {
    id: actionProcess
    stdout: StdioCollector { waitForEnd: true }
    stderr: StdioCollector { waitForEnd: true }
    onExited: function(exitCode) {
      root._next()
      if (root._queue.length === 0 && !running) root.refresh()
    }
  }

  ShellIpc {
    target: root.ipcTarget
    function open(): void { root.open() }
    function close(): void { root.close() }
    function toggle(): void { root.toggle() }
    function refresh(): string { root.refresh(); return "ok" }
    function sweep(): string { root.sweep(); return "ok" }
    function status(): string {
      if (!root.background) return "off"
      if (root.problem === "" && !root.missing && root.autokill) return root.leftovers.length + " without a window, " + root.sweepable + " to quit, autokill on"
      if (root.missing) return "missing"
      if (root.problem !== "") return "problem"
      return root.leftovers.length + " without a window, " + root.sweepable + " to quit"
    }
  }

  BarIconButton {
    id: button
    visible: root.crosshairShown
    x: root.memoryShown && root.memoryPosition === "left" ? memoryButton.width - root.memoryOverlap : 0
    // The font's box for the crosshair is higher than the crosshair, with
    // the spare room under it, so the bar centers it too high. Its lines are
    // as long as each other: half of what the box has over the width is the
    // way down to the middle.
    y: Math.max(0, glyphPaintedHeight - glyphPaintedWidth) / 2
    width: root.memoryShown ? implicitWidth : parent.width
    height: parent.height
    bar: root.bar
    text: Model.GLYPHS.crosshair
    labelText: root.countText
    active: root.missing || root.problem !== ""
    onPressed: function(buttonCode) { root.barPressed(buttonCode) }
  }

  // The memory share: beside the crosshair, or in its place with the count
  // before it.
  WidgetButton {
    id: memoryButton
    visible: root.memoryShown
    x: root.crosshairShown && root.memoryPosition === "right" ? button.width - root.memoryOverlap : 0
    width: implicitWidth
    height: parent.height
    bar: root.bar
    text: !root.crosshairShown && root.countText !== "" ? root.countText + "  " + root.memoryText : root.memoryText
    fontSize: Style.font.body
    fixedWidth: Math.round(memoryFigure.implicitWidth + root.inkMargin)
    onPressed: function(buttonCode) { root.barPressed(buttonCode) }

    // The button's own label is centered by the figure height the font
    // reports, which is not the height painted on a screen with a fractional
    // scale: there the figures come out a pixel below the crosshair's middle.
    // So the figures are drawn here, with their baseline on the screen pixel
    // that puts the painted figure in the middle of the bar.
    labelVisible: false

    Text {
      id: memoryFigure
      textFormat: Text.PlainText
      text: memoryButton.text
      color: memoryButton.foreground
      font.family: memoryButton.fontFamily
      font.pixelSize: memoryButton.fontSize
      renderType: Text.NativeRendering
      scale: memoryButton.pressScale
      anchors.horizontalCenter: parent.horizontalCenter
      y: Math.round((memoryButton.height * root.pixelRatio + paintedFigure.tightBoundingRect.height / 100) / 2) / root.pixelRatio - baselineOffset
    }

    // A figure at the size the screen paints it, measured a hundred times
    // larger: at its own size the bounds come back a pixel too high.
    TextMetrics {
      id: paintedFigure
      font.family: memoryFigure.font.family
      font.pixelSize: Math.max(1, Math.round(memoryFigure.font.pixelSize * root.pixelRatio * 100))
      text: "0"
    }
  }

  KeyboardPanel {
    id: panel
    anchorItem: root.crosshairShown ? button : memoryButton
    owner: root
    bar: root.bar
    open: root.opened
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Style.space(500))
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight, Style.space(620))

    content: PanelKeyCatcher {
      property alias panelFlick: panelFlick
      implicitHeight: column.implicitHeight
      anchors.fill: parent
      onMoveRequested: function(dx, dy) { root.moveCursor(dy) }
      onActivateRequested: root.activateCursor()
      onCloseRequested: root.close()
      onTabRequested: function(direction) { root.switchPanel(direction) }
      onTextKey: function(t) {
        if (t === "r" || t === "R") root.refresh()
        else if (t === "a" || t === "A") root.sweep()
        else if (t === "n" || t === "N") root.showAbsent = !root.showAbsent
        else if ((t === "l" || t === "L") && root.cursorApp) root.toggleAllowed(root.cursorApp)
        else if ((t === "o" || t === "O") && root.cursorApp) root.openApp(root.cursorApp)
        else if (t === "k" || t === "K") root.toggleAutokill()
        else if (t === "m" || t === "M") root.toggleMemory()
      }

      Flickable {
        id: panelFlick
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        interactive: contentHeight > height
        ScrollBar.vertical: ScrollBar { id: scroll; policy: ScrollBar.AsNeeded }

        Column {
          id: column
          // Leave the scrollbar its own strip, so it never lies over the text.
          width: panelFlick.width - (panelFlick.interactive ? scroll.width + Style.space(8) : 0)
          spacing: Style.space(12)

          Item {
            id: header
            width: parent.width
            implicitHeight: hero.implicitHeight
            // The hero's trailingControl resolves `root` to PanelHero, so it
            // reaches panel state through this item instead.
            readonly property bool canSweep: root.sweepable > 0
            readonly property string sweepLabel: strings.t("quitAll")
            function sweep() { root.sweep() }

            PanelHero {
              id: hero
              width: parent.width
              title: strings.t("title")
              meta: root.metaText
              foreground: root.foreground
              fontFamily: root.fontFamily
              iconOpacity: root.leftovers.length > 0 ? 1.0 : 0.5
              iconComponent: Component {
                Text {
                  textFormat: Text.PlainText
                  text: Model.GLYPHS.crosshair
                  color: hero.foreground
                  font.family: hero.fontFamily
                  font.pixelSize: Style.font.display
                }
              }

              trailingControl: Component {
                Button {
                  visible: header.canSweep
                  text: header.sweepLabel
                  bordered: true
                  foreground: hero.foreground
                  fontFamily: hero.fontFamily
                  onClicked: header.sweep()
                }
              }
            }
          }

          // The machine as a whole, to read each app's share against.
          Text {
            textFormat: Text.PlainText
            visible: text !== "" && !root.missing
            width: parent.width
            text: root.totalsText
            color: root.foreground
            font.family: root.fontFamily
            font.pixelSize: Style.font.bodySmall
            elide: Text.ElideRight
          }

          // Autokill: a tick box, its name, and what it does in one line.
          OptionRow {
            visible: !root.missing
            width: parent.width
            checked: root.autokill
            title: strings.t("autokill")
            detail: root.autokill ? strings.t("autokill.on") : strings.t("autokill.off")
            onClicked: root.toggleAutokill()
          }

          // The memory share in the bar, and the side it stands on.
          Column {
            visible: !root.missing
            width: parent.width
            spacing: Style.space(6)

            OptionRow {
              width: parent.width
              checked: root.showMemory
              title: strings.t("memory")
              detail: root.showMemory ? strings.t("memory.on") : strings.t("memory.off")
              onClicked: root.toggleMemory()
            }

            Row {
              id: memoryPositions
              visible: root.showMemory
              width: parent.width
              spacing: Style.space(6)

              Repeater {
                model: Model.MEMORY_POSITIONS
                Button {
                  required property string modelData
                  width: (memoryPositions.width - memoryPositions.spacing * 2) / 3
                  text: strings.t("memory." + modelData)
                  fontSize: Style.font.bodySmall
                  bordered: true
                  active: root.memoryPosition === modelData
                  foreground: root.foreground
                  fontFamily: root.fontFamily
                  onClicked: root.setMemoryPosition(modelData)
                }
              }
            }
          }

          Text {
            textFormat: Text.PlainText
            visible: root.missing || root.problem !== ""
            width: parent.width
            text: root.missing ? strings.t("missing") : strings.t("problem")
            color: root.urgent
            font.family: root.fontFamily
            font.pixelSize: Style.font.bodySmall
            wrapMode: Text.WordWrap
          }

          Column {
            visible: !root.missing && root.problem === ""
            width: parent.width
            spacing: Style.space(6)

            PanelSectionHeader {
              text: strings.t("leftovers.title")
              foreground: root.foreground
              fontFamily: root.fontFamily
            }

            Text {
              textFormat: Text.PlainText
              visible: root.leftovers.length === 0
              width: parent.width
              text: strings.t("leftovers.empty")
              color: root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.body
            }

            // Rows follow the count, not the report itself, so the row under
            // the pointer is not rebuilt at every look.
            Text {
              textFormat: Text.PlainText
              visible: root.leftovers.length > 1
              width: parent.width
              text: strings.t("together").replace("%1", Model.usage(root.leftoverSum.megabytes, root.leftoverSum.cpu, root.totalMb, strings.t, Commons.I18n.formatNumber))
              color: root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.caption
            }

            Repeater {
              model: root.leftovers.length
              LeftoverRow {
                required property int index
                width: column.width
                app: root.leftovers[index] || ({})
                targetIndex: index
              }
            }
          }

          PanelSeparator {
            visible: !root.missing
            foreground: root.foreground
          }

          Column {
            visible: !root.missing
            width: parent.width
            spacing: Style.space(6)

            PanelSectionHeader {
              text: strings.t("known.title")
              foreground: root.foreground
              fontFamily: root.fontFamily
            }

            Text {
              textFormat: Text.PlainText
              visible: root.installed.length === 0
              width: parent.width
              text: strings.t("known.none")
              color: root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.body
            }

            Repeater {
              model: root.knownRows.length
              AppLine {
                id: knownLine
                required property int index
                readonly property var modelData: root.knownRows[index] || ({})
                readonly property bool running: modelData.state === "background" || modelData.state === "open"
                width: column.width
                name: modelData.name || ""
                icon: modelData.icon || ""
                // A running app shows what it uses; the others, their habit.
                detail: running ? Model.usage(modelData.megabytes, root.shareOf("known:" + modelData.id), root.totalMb, strings.t, Commons.I18n.formatNumber)
                  : (modelData.habit ? strings.t("habit." + modelData.habit) : "")
                opacity: modelData.state === "absent" ? 0.5 : 1.0

                Text {
                  textFormat: Text.PlainText
                  text: knownLine.modelData.state ? strings.t("state." + knownLine.modelData.state) : ""
                  color: knownLine.modelData.state === "background" ? root.foreground : root.dim
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                  font.bold: knownLine.modelData.state === "background"
                }
              }
            }

            CursorSurface {
              id: moreRow
              visible: root.absent.length > 0
              width: parent.width
              hasCursor: root.hasCursorAt(root.leftovers.length)
              foreground: root.foreground
              implicitHeight: moreText.implicitHeight + Style.spacing.rowPaddingX

              MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onEntered: root.setCursor(root.leftovers.length)
                onClicked: root.showAbsent = !root.showAbsent
              }

              Text {
                textFormat: Text.PlainText
                id: moreText
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: Style.space(10)
                anchors.rightMargin: Style.space(10)
                text: (root.showAbsent ? Model.GLYPHS.less : Model.GLYPHS.more) + "  "
                  + (root.showAbsent ? strings.t("known.less")
                                     : strings.t("known.more").replace("%1", Commons.I18n.formatNumber(root.absent.length)))
                color: root.dim
                font.family: root.fontFamily
                font.pixelSize: Style.font.bodySmall
                elide: Text.ElideRight
              }
            }
          }

          Text {
            textFormat: Text.PlainText
            visible: root.leftovers.length > 0
            width: parent.width
            text: strings.t("keys")
            color: root.dim
            font.family: root.fontFamily
            font.pixelSize: Style.font.caption
            wrapMode: Text.WordWrap
          }
        }
      }
    }
  }

  // A tick box, its name, and what it does in one line.
  component OptionRow: Item {
    id: option
    property bool checked: false
    property string title: ""
    property string detail: ""
    signal clicked()

    implicitHeight: optionRow.implicitHeight + Style.space(6)

    Rectangle {
      anchors.fill: parent
      visible: optionHover.containsMouse
      color: Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.08)
    }

    MouseArea {
      id: optionHover
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onClicked: option.clicked()
    }

    RowLayout {
      id: optionRow
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.verticalCenter: parent.verticalCenter
      spacing: Style.space(8)

      Text {
        textFormat: Text.PlainText
        text: option.checked ? Model.GLYPHS.checked : Model.GLYPHS.unchecked
        color: root.foreground
        font.family: root.fontFamily
        font.pixelSize: Style.font.icon
        Layout.alignment: Qt.AlignTop
      }

      ColumnLayout {
        Layout.fillWidth: true
        spacing: Style.space(1)

        Text {
          textFormat: Text.PlainText
          Layout.fillWidth: true
          text: option.title
          color: root.foreground
          font.family: root.fontFamily
          font.pixelSize: Style.font.body
        }

        Text {
          textFormat: Text.PlainText
          Layout.fillWidth: true
          text: option.detail
          color: root.dim
          font.family: root.fontFamily
          font.pixelSize: Style.font.caption
          wrapMode: Text.WordWrap
        }
      }
    }
  }

  // An app's icon (or its initial), name and one dim line, with room on the
  // right for whatever the row adds.
  component AppLine: Item {
    id: line
    property string name: ""
    property string icon: ""
    property string detail: ""
    // A short dim note on the name's own line.
    property string tag: ""
    // Wrap the dim line rather than cut it: for numbers that must all show.
    property bool wrapDetail: false
    default property alias trailing: trailingRow.data
    readonly property string source: root.iconSource(icon)

    implicitHeight: Math.max(Style.space(40), lineText.implicitHeight + Style.spacing.rowPaddingX)

    RowLayout {
      anchors.fill: parent
      anchors.leftMargin: Style.space(10)
      anchors.rightMargin: Style.space(10)
      spacing: Style.space(10)

      Item {
        Layout.preferredWidth: Style.space(28)
        Layout.preferredHeight: Style.space(28)
        Layout.alignment: Qt.AlignVCenter

        Image {
          anchors.fill: parent
          visible: line.source !== ""
          source: line.source
          sourceSize: Qt.size(64, 64)
          fillMode: Image.PreserveAspectFit
          asynchronous: true
        }

        Rectangle {
          anchors.fill: parent
          visible: line.source === ""
          radius: Style.cornerRadius
          color: Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.12)

          Text {
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: line.name.charAt(0).toUpperCase()
            color: root.dim
            font.family: root.fontFamily
            font.pixelSize: Style.font.body
            font.bold: true
          }
        }
      }

      ColumnLayout {
        id: lineText
        Layout.fillWidth: true
        spacing: Style.space(1)

        RowLayout {
          Layout.fillWidth: true
          spacing: Style.space(8)

          Text {
            textFormat: Text.PlainText
            Layout.fillWidth: line.tag === ""
            Layout.maximumWidth: lineText.width
            text: line.name
            color: root.foreground
            font.family: root.fontFamily
            font.pixelSize: Style.font.body
            elide: Text.ElideRight
          }

          Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: line.tag !== ""
            text: line.tag
            color: root.dim
            font.family: root.fontFamily
            font.pixelSize: Style.font.caption
            elide: Text.ElideRight
          }
        }

        Text {
          textFormat: Text.PlainText
          Layout.fillWidth: true
          visible: text !== ""
          text: line.detail
          color: root.dim
          font.family: root.fontFamily
          font.pixelSize: Style.font.caption
          elide: line.wrapDetail ? Text.ElideNone : Text.ElideRight
          wrapMode: line.wrapDetail ? Text.WordWrap : Text.NoWrap
        }
      }

      RowLayout {
        id: trailingRow
        spacing: Style.space(6)
        Layout.alignment: Qt.AlignVCenter
      }
    }
  }

  // One app running without a window: the cursor row, a pin that lets it
  // stay, and the button that quits it.
  component LeftoverRow: CursorSurface {
    id: row
    property var app: ({})
    property int targetIndex: 0
    readonly property string state: root.quitState(app)

    hasCursor: root.hasCursorAt(targetIndex)
    foreground: root.foreground
    implicitHeight: appLine.implicitHeight

    MouseArea {
      anchors.fill: parent
      hoverEnabled: true
      onEntered: root.setCursor(row.targetIndex)
    }

    AppLine {
      id: appLine
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.verticalCenter: parent.verticalCenter
      name: row.app.name || ""
      icon: row.app.icon || ""
      tag: Model.leftoverTag(row.app, strings.t)
      detail: Model.leftoverDetail(row.app, root.shareOf(row.app.unit), root.totalMb, strings.t, Commons.I18n.formatNumber)
      wrapDetail: true
      opacity: row.app.allowed ? 0.6 : 1.0

      Button {
        iconText: row.app.allowed ? Model.GLYPHS.pin : Model.GLYPHS.pinOff
        tooltipText: row.app.allowed ? strings.t("stopAllowing") : strings.t("letStay")
        foreground: root.foreground
        fontFamily: root.fontFamily
        onHovered: function(on) { if (on) root.setCursor(row.targetIndex) }
        onClicked: root.toggleAllowed(row.app)
      }

      Button {
        visible: (row.app.desktop || "") !== ""
        text: strings.t("open")
        bordered: true
        foreground: root.foreground
        fontFamily: root.fontFamily
        onHovered: function(on) { if (on) root.setCursor(row.targetIndex) }
        onClicked: root.openApp(row.app)
      }

      Button {
        text: row.state === "stubborn" ? strings.t("forceQuit") : row.state === "closing" ? strings.t("quitting") : strings.t("quit")
        bordered: true
        enabled: row.state !== "closing"
        opacity: enabled ? 1.0 : 0.5
        foreground: row.state === "stubborn" ? root.urgent : root.foreground
        fontFamily: root.fontFamily
        onHovered: function(on) { if (on) root.setCursor(row.targetIndex) }
        onClicked: root.quit(row.app)
      }
    }
  }
}
