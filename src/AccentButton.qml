import QtQuick
import QtQuick.Controls

// The one filled button: the action that quits something.
Rectangle {
    id: button

    property string text
    signal clicked()

    implicitWidth: label.implicitWidth + 32
    implicitHeight: 36
    radius: theme.radius
    color: !enabled ? theme.line : theme.accent
    opacity: hover.hovered && enabled ? 0.85 : 1

    Label {
        id: label
        anchors.centerIn: parent
        text: button.text
        font.pixelSize: 14
        font.bold: true
        color: button.enabled ? theme.accentForeground : theme.dim
    }

    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler { enabled: button.enabled; onTapped: button.clicked() }
}
