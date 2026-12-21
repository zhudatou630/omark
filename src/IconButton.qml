import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

ToolButton {
    id: button
    required property string glyph
    implicitWidth: 38
    implicitHeight: 36
    Accessible.name: text
    ToolTip.visible: hovered
    ToolTip.text: text
    ToolTip.delay: 450
    Material.roundedScale: theme.radius
    contentItem: Label {
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        font.family: "JetBrainsMono Nerd Font"
        font.pixelSize: Math.min(20, Math.max(16, theme.textSize + 2))
        text: button.glyph
        color: !button.enabled ? Qt.alpha(theme.foreground, 0.38) : button.checked ? theme.accent : theme.foreground
    }
}
