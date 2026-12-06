import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One app: icon, name, a line about it, and whatever sits on the right.
Rectangle {
    id: row

    property string name
    property string icon
    property string detail
    property bool selected: false
    property bool dimmed: false
    default property alias actions: actionRow.data

    implicitHeight: 60
    radius: theme.radius
    color: selected ? theme.surface : "transparent"
    border.width: selected ? 1 : 0
    border.color: theme.accent

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 12
        opacity: row.dimmed ? 0.5 : 1

        Item {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36

            Image {
                anchors.fill: parent
                source: row.icon
                sourceSize: Qt.size(72, 72)
                visible: row.icon !== ""
            }

            // An app without an icon gets its initial instead.
            Rectangle {
                anchors.fill: parent
                radius: Math.min(4, theme.radius)
                color: theme.line
                visible: row.icon === ""

                Label {
                    anchors.centerIn: parent
                    text: row.name.charAt(0).toUpperCase()
                    font.pixelSize: 17
                    font.bold: true
                    color: theme.dim
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            Label {
                Layout.fillWidth: true
                text: row.name
                color: theme.foreground
                font.pixelSize: 15
                font.bold: true
                elide: Text.ElideRight
            }

            Label {
                Layout.fillWidth: true
                text: row.detail
                font.pixelSize: 15
                color: theme.dim
                elide: Text.ElideRight
            }
        }

        RowLayout {
            id: actionRow
            spacing: 8
        }
    }
}
