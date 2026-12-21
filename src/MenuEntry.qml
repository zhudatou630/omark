import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

MenuItem {
    id: item
    property bool splitShortcut: false
    readonly property int splitAt: splitShortcut ? text.lastIndexOf("  ") : -1
    readonly property string labelText: splitAt > 0 ? text.slice(0, splitAt) : text
    readonly property string shortcutText: splitAt > 0 ? text.slice(splitAt + 2) : ""

    implicitHeight: Math.max(30, theme.textSize + 16)
    leftPadding: 10
    rightPadding: 12
    topPadding: 0
    bottomPadding: 0
    indicator: Item { visible: false }
    contentItem: RowLayout {
        spacing: 8
        Label {
            Layout.preferredWidth: Math.max(14, theme.textSize)
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: Math.max(11, theme.textSize)
            text: item.checkable && item.checked ? "\uf00c" : ""
            color: item.enabled ? theme.accent : Qt.alpha(theme.foreground, 0.38)
            Accessible.ignored: true
        }
        Label {
            Layout.fillWidth: true
            verticalAlignment: Text.AlignVCenter
            textFormat: Text.PlainText
            text: item.labelText
            font: item.font
            elide: Text.ElideRight
            color: item.enabled ? theme.foreground : Qt.alpha(theme.foreground, 0.38)
        }
        Label {
            visible: item.shortcutText !== ""
            Layout.leftMargin: 12
            verticalAlignment: Text.AlignVCenter
            textFormat: Text.PlainText
            text: item.shortcutText
            font.pixelSize: Math.max(10, theme.textSize - 1)
            color: Qt.alpha(theme.foreground, item.enabled ? 0.62 : 0.3)
        }
    }
}
