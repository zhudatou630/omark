import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

Button {
    id: button
    Material.roundedScale: theme.radius
    Material.foreground: theme.accentForeground
    // Material's elevation layer is not painted by the Qt Quick software renderer.
    background: Rectangle {
        implicitWidth: 72
        implicitHeight: Math.max(36, button.font.pixelSize + 18)
        radius: theme.radius
        color: Qt.tint(theme.accent, Qt.alpha(theme.accentForeground, button.down ? 0.18 : button.hovered ? 0.08 : 0))
        border.width: button.visualFocus ? 2 : 0
        border.color: theme.foreground
    }
    Keys.onReturnPressed: click()
    Keys.onEnterPressed: click()
}
