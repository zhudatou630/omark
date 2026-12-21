import QtQuick
import QtQuick.Controls

// The modal card every dialog shares: one dim, background, padding, font and size
// limit. Set implicitWidth/implicitHeight (or let the content set them); the
// card never grows past the window less `inset` on each side.
Popup {
    property int inset: 16
    readonly property real maxWidth: Math.max(0, (Overlay.overlay ? Overlay.overlay.width : 0) - 2 * inset)
    readonly property real maxHeight: Math.max(0, (Overlay.overlay ? Overlay.overlay.height : 0) - 2 * inset)

    anchors.centerIn: Overlay.overlay
    width: Math.min(implicitWidth, maxWidth)
    height: Math.min(implicitHeight, maxHeight)
    modal: true
    focus: true
    padding: 20
    font.pixelSize: theme.textSize + 1
    Overlay.modal: Rectangle { color: "#60000000" }
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }
}
