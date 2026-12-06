import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 760
    height: 760
    minimumWidth: 560
    minimumHeight: 420
    visible: true
    title: "Street Cleaner"
    color: theme.background

    Material.theme: theme.dark ? Material.Dark : Material.Light
    Material.accent: theme.accent
    Material.foreground: theme.foreground
    Material.background: theme.background
    Material.roundedScale: theme.radius

    // All text in the window is one size, 15 pixels as drawn, and the window
    // is scaled so that it comes out the size of the text in Omarchy's bar
    // and panels, as in the other apps.
    readonly property real zoom: theme.fontSize / 15

    property bool helpVisible: false
    property bool showAbsent: false
    property int selected: 0
    readonly property var leftovers: backend.leftovers
    readonly property var current: leftovers.length > 0 ? leftovers[Math.min(selected, leftovers.length - 1)] : null
    readonly property var installed: backend.known.filter(app => app.state !== "absent")
    readonly property var absent: backend.known.filter(app => app.state === "absent")
    readonly property var knownRows: showAbsent ? installed.concat(absent) : installed

    onLeftoversChanged: selected = Math.max(0, Math.min(selected, leftovers.length - 1))

    function memory(megabytes) {
        if (megabytes >= 1024)
            return qsTr("%1 GB").arg((megabytes / 1024).toLocaleString(Qt.locale(), 'f', 1))
        return qsTr("%1 MB").arg(megabytes.toLocaleString(Qt.locale(), 'f', 0))
    }

    // Memory held, and the share of one processor core in use right now.
    function percent(value) {
        const rounded = Math.round(value * 10) / 10
        return qsTr("%1%").arg(rounded.toLocaleString(Qt.locale(), 'f', rounded % 1 === 0 ? 0 : 1))
    }

    // Memory held with its share of the machine's memory, and the share of
    // the whole processor in use right now.
    function usage(app) {
        const total = backend.system.memoryTotalMb || 0
        let held = memory(app.megabytes || 0)
        if (total > 0)
            held = qsTr("%1 (%2)").arg(held).arg(percent(Math.round((app.megabytes || 0) * 100 / total)))
        if (app.cpu === undefined || app.cpu < 0)
            return held
        return qsTr("%1 · CPU %2").arg(held).arg(percent(app.cpu))
    }

    // The machine as a whole, to read each app against.
    readonly property string totalsText: {
        translator.language
        const system = backend.system
        if (!(system.memoryTotalMb > 0))
            return ""
        const line = qsTr("Memory %1 of %2 (%3)").arg(memory(system.memoryUsedMb || 0)).arg(memory(system.memoryTotalMb))
            .arg(percent(Math.round((system.memoryUsedMb || 0) * 100 / system.memoryTotalMb)))
        return system.cpu >= 0 ? qsTr("%1 · CPU %2").arg(line).arg(percent(system.cpu)) : line
    }

    // Look often only while this window is the one in use.
    Binding { target: backend; property: "watching"; value: win.active }

    function age(minutes) {
        if (minutes < 1)
            return qsTr("under a minute")
        if (minutes < 60)
            return qsTr("%1 min").arg(minutes)
        if (minutes < 60 * 24)
            return qsTr("%1 h").arg(Math.floor(minutes / 60))
        return qsTr("%1 d").arg(Math.floor(minutes / 60 / 24))
    }

    function leftoverDetail(app) {
        // Read so that the line follows a language switch.
        translator.language
        const where = app.tray ? qsTr("No window, icon in the tray") : qsTr("No window, no tray icon")
        const line = qsTr("%1 · %2 · running for %3").arg(where).arg(usage(app)).arg(age(app.minutes))
        return app.allowed ? qsTr("Allowed to stay · %1").arg(line) : line
    }

    function habit(kind) {
        if (kind === "tray")
            return qsTr("Closing the window hides it in the tray.")
        if (kind === "setting")
            return qsTr("Stays in the background when its own setting says so.")
        if (kind === "helper")
            return qsTr("Leaves a helper running after the window is closed.")
        return qsTr("Keeps running with no window and no tray icon.")
    }

    function stateText(state) {
        if (state === "background")
            return qsTr("Running, no window")
        if (state === "open")
            return qsTr("Open")
        if (state === "stopped")
            return qsTr("Not running")
        return qsTr("Not installed")
    }

    function quitCurrent() {
        if (!current)
            return
        if (current.stubborn)
            backend.forceQuit(current.unit)
        else
            backend.quit(current.unit)
    }

    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; enabled: win.helpVisible; onActivated: win.helpVisible = false }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; onActivated: win.quitCurrent() }
    Shortcut { sequence: "A"; context: Qt.ApplicationShortcut; onActivated: backend.sweep() }
    Shortcut { sequence: "L"; context: Qt.ApplicationShortcut; onActivated: if (win.current) backend.setAllowed(win.current.key, !win.current.allowed) }
    Shortcut { sequence: "N"; context: Qt.ApplicationShortcut; onActivated: win.showAbsent = !win.showAbsent }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; onActivated: backend.refresh() }
    Shortcut { sequence: "O"; context: Qt.ApplicationShortcut; onActivated: if (win.current && win.current.desktop) backend.open(win.current.desktop) }
    Shortcut { sequence: "K"; context: Qt.ApplicationShortcut; enabled: backend.background; onActivated: backend.autokill = !backend.autokill }
    Shortcut { sequence: "B"; context: Qt.ApplicationShortcut; onActivated: backend.background = !backend.background }
    Shortcut { sequence: "Down"; context: Qt.ApplicationShortcut; onActivated: win.selected = Math.min(win.selected + 1, win.leftovers.length - 1) }
    Shortcut { sequence: "Up"; context: Qt.ApplicationShortcut; onActivated: win.selected = Math.max(win.selected - 1, 0) }

    // A tick box with its label and a quiet note beside it.
    component CheckLine: Row {
        id: check
        property bool checked: false
        property bool available: true
        property string label
        property string note
        signal toggled()

        spacing: 8
        opacity: available ? 1 : 0.5

        Rectangle {
            width: 18
            height: 18
            anchors.verticalCenter: parent.verticalCenter
            radius: Math.min(4, theme.radius)
            color: check.checked ? theme.accent : "transparent"
            border.width: 1
            border.color: check.checked ? theme.accent : theme.dim

            // The tick: two strokes, drawn rather than typed so it does not
            // depend on the font.
            Rectangle { visible: check.checked; x: 3.5; y: 9; width: 6; height: 2; rotation: 45; color: theme.accentForeground }
            Rectangle { visible: check.checked; x: 6; y: 8; width: 10; height: 2; rotation: -50; color: theme.accentForeground }
        }

        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: check.label
            font.pixelSize: 15
        }

        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: check.note
            font.pixelSize: 15
            color: theme.dim
        }

        TapHandler { enabled: check.available; onTapped: check.toggled() }
        HoverHandler { cursorShape: check.available ? Qt.PointingHandCursor : Qt.ArrowCursor }
    }

    component SectionTitle: Label {
        Layout.fillWidth: true
        Layout.topMargin: 14
        Layout.leftMargin: 12
        font.pixelSize: 15
        font.bold: true
        font.capitalization: Font.AllUppercase
        font.letterSpacing: 1
        color: theme.dim
    }

    component Note: Label {
        Layout.fillWidth: true
        Layout.leftMargin: 12
        Layout.rightMargin: 12
        wrapMode: Text.WordWrap
        font.pixelSize: 15
        color: theme.dim
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        // Drawn at the window's size divided by the zoom and then scaled by
        // it, so everything changes together and still fills the window.
        width: win.contentItem.width / win.zoom
        height: win.contentItem.height / win.zoom
        scale: win.zoom
        transformOrigin: Item.TopLeft
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 12
                Layout.rightMargin: 12
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    Label {
                        text: "Street Cleaner"
                        font.pixelSize: 15
                        font.bold: true
                    }

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Apps that keep running after you close them")
                        font.pixelSize: 15
                        color: theme.dim
                        elide: Text.ElideRight
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        visible: text !== ""
                        text: win.totalsText
                        font.pixelSize: 15
                        elide: Text.ElideRight
                    }

                    // On: the crosshair stays in the bar and keeps count
                    // after this window is closed. Off: closing this window
                    // ends Street Cleaner altogether.
                    CheckLine {
                        Layout.topMargin: 8
                        checked: backend.background
                        label: qsTr("Run in the background")
                        note: backend.background ? qsTr("The icon stays in the bar after this window is closed")
                                                 : qsTr("No icon in the bar; closing this window ends Street Cleaner")
                        onToggled: backend.background = !backend.background
                    }

                    // The bar panel does the quitting, so this needs the
                    // setting above.
                    CheckLine {
                        Layout.topMargin: 2
                        available: backend.background
                        checked: backend.autokill
                        label: qsTr("Autokill")
                        note: !backend.background ? qsTr("Needs Run in the background")
                            : backend.autokill ? qsTr("An app is quit a few seconds after its last window is closed, unless you let it stay")
                                               : qsTr("Apps keep running after their window is closed until you quit them")
                        onToggled: backend.autokill = !backend.autokill
                    }
                }

                AccentButton {
                    text: qsTr("Quit all")
                    visible: backend.sweepable > 0
                    onClicked: backend.sweep()
                }
            }

            Flickable {
                id: flick
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 6
                contentHeight: content.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { id: scroll }

                ColumnLayout {
                    id: content
                    // The scrollbar gets its own strip beside the rows.
                    width: flick.width - (flick.contentHeight > flick.height ? scroll.width + 8 : 0)
                    spacing: 2

                    SectionTitle { text: qsTr("Still running without a window") }

                    Note {
                        visible: backend.problem !== ""
                        color: theme.urgent
                        text: qsTr("Hyprland is not answering, so open windows cannot be told from closed ones. Nothing is listed until it answers.")
                    }

                    Note {
                        visible: backend.problem === "" && win.leftovers.length === 0
                        text: qsTr("The street is clean: every running app has a window.")
                    }

                    // Rows follow the count, not the report itself, so a row
                    // under the pointer is not rebuilt at every look.
                    Repeater {
                        model: win.leftovers.length

                        AppRow {
                            required property int index
                            readonly property var modelData: win.leftovers[index] || ({})

                            Layout.fillWidth: true
                            name: modelData.name || ""
                            icon: modelData.icon || ""
                            detail: win.leftoverDetail(modelData)
                            selected: index === win.selected
                            dimmed: modelData.allowed === true

                            TapHandler { onTapped: win.selected = index }

                            Button {
                                flat: true
                                font.pixelSize: 15
                                visible: (modelData.desktop || "") !== ""
                                text: qsTr("Open")
                                Material.roundedScale: theme.radius
                                onClicked: {
                                    win.selected = index
                                    backend.open(modelData.desktop)
                                }
                            }

                            Button {
                                flat: true
                                font.pixelSize: 15
                                text: modelData.allowed ? qsTr("Stop allowing") : qsTr("Let it stay")
                                Material.roundedScale: theme.radius
                                onClicked: {
                                    win.selected = index
                                    backend.setAllowed(modelData.key, !modelData.allowed)
                                }
                            }

                            AccentButton {
                                text: modelData.stubborn ? qsTr("Force quit") : modelData.closing ? qsTr("Quitting…") : qsTr("Quit")
                                enabled: !modelData.closing
                                onClicked: {
                                    win.selected = index
                                    win.quitCurrent()
                                }
                            }
                        }
                    }

                    SectionTitle { text: qsTr("Known for staying") }

                    Note {
                        visible: win.installed.length === 0
                        text: qsTr("None of the known apps is installed here.")
                    }

                    Repeater {
                        model: win.knownRows.length

                        AppRow {
                            required property int index
                            readonly property var modelData: win.knownRows[index] || ({})
                            readonly property bool running: modelData.state === "background" || modelData.state === "open"

                            Layout.fillWidth: true
                            name: modelData.name || ""
                            icon: modelData.icon || ""
                            detail: (translator.language, win.habit(modelData.habit))
                            dimmed: modelData.state === "absent"

                            ColumnLayout {
                                spacing: 2

                                Label {
                                    Layout.alignment: Qt.AlignRight
                                    text: (translator.language, win.stateText(modelData.state))
                                    font.pixelSize: 15
                                    font.bold: modelData.state === "background"
                                    color: modelData.state === "background" ? theme.accent : theme.dim
                                }

                                Label {
                                    Layout.alignment: Qt.AlignRight
                                    visible: running
                                    text: running ? (translator.language, win.usage(modelData)) : ""
                                    font.pixelSize: 15
                                    color: theme.dim
                                }
                            }
                        }
                    }

                    Button {
                        Layout.leftMargin: 4
                        flat: true
                        font.pixelSize: 15
                        visible: win.absent.length > 0
                        Material.roundedScale: theme.radius
                        text: win.showAbsent ? qsTr("Hide the apps that are not installed")
                                             : qsTr("Show %1 more that are not installed").arg(win.absent.length)
                        onClicked: win.showAbsent = !win.showAbsent
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.topMargin: 10
                Layout.leftMargin: 12
                text: qsTr("Space quit · A quit all · L let it stay · ? all shortcuts")
                font.pixelSize: 15
                color: theme.dim
                elide: Text.ElideRight
            }
        }

        Rectangle {
            anchors.fill: parent
            visible: win.helpVisible
            color: Qt.alpha(theme.background, 0.9)

            TapHandler { onTapped: win.helpVisible = false }

            Rectangle {
                anchors.centerIn: parent
                width: Math.min(parent.width - 40, 520)
                height: help.implicitHeight + 48
                radius: theme.radius
                color: theme.surface
                border.width: 1
                border.color: theme.line

                GridLayout {
                    id: help
                    anchors.fill: parent
                    anchors.margins: 24
                    columns: 2
                    columnSpacing: 24
                    rowSpacing: 10

                    Repeater {
                        model: ["↑ ↓", "Space", "O", "A", "L", "N", "R", "B", "K", "?", "Q"]

                        Label {
                            required property string modelData
                            required property int index
                            Layout.row: index
                            Layout.column: 0
                            text: modelData
                            font.pixelSize: 15
                            font.bold: true
                            color: theme.accent
                        }
                    }

                    Repeater {
                        model: [
                            qsTr("Pick an app"),
                            qsTr("Quit the picked app"),
                            qsTr("Open the picked app's window again"),
                            qsTr("Quit all, except those allowed to stay"),
                            qsTr("Let the picked app stay, or stop allowing it"),
                            qsTr("Show known apps that are not installed"),
                            qsTr("Look again now"),
                            qsTr("Run in the background, on or off"),
                            qsTr("Autokill, on or off"),
                            qsTr("Show or hide this list"),
                            qsTr("Close Street Cleaner")
                        ]

                        Label {
                            required property string modelData
                            required property int index
                            Layout.row: index
                            Layout.column: 1
                            Layout.fillWidth: true
                            text: modelData
                            font.pixelSize: 15
                            wrapMode: Text.WordWrap
                        }
                    }
                }
            }
        }
    }
}
