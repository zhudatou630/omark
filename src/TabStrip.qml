import QtQuick
import QtQuick.Controls

ListView {
    id: strip
    required property var manager
    orientation: ListView.Horizontal
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    enabled: manager.available
    spacing: 2
    model: visible ? manager.pages : []
    currentIndex: -1
    readonly property int activeIndex: manager.index
    readonly property int minimumTabWidth: 108
    readonly property real tabWidth: width < 2 * minimumTabWidth + spacing ? width
        : Math.max(minimumTabWidth, Math.min(196, (width + spacing) / Math.max(1, count) - spacing))
    onWidthChanged: Qt.callLater(reveal)
    onActiveIndexChanged: Qt.callLater(reveal)
    onCountChanged: Qt.callLater(reveal)
    onVisibleChanged: Qt.callLater(reveal)
    function reveal() {
        if (activeIndex >= 0 && activeIndex < count) positionViewAtIndex(activeIndex, ListView.Contain)
    }
    WheelHandler {
        target: null
        enabled: strip.contentWidth > strip.width
        onWheel: event => {
            const delta = event.pixelDelta.x || event.pixelDelta.y || event.angleDelta.y
            strip.contentX = Math.max(strip.originX, Math.min(strip.originX + strip.contentWidth - strip.width, strip.contentX - delta))
        }
    }
    delegate: ItemDelegate {
        id: tab
        required property int index
        required property var modelData
        objectName: "tab" + index
        width: strip.tabWidth
        height: strip.height
        leftPadding: 10
        rightPadding: 30
        focusPolicy: Qt.NoFocus
        readonly property bool selected: strip.manager.current === modelData
        readonly property string name: modelData.loaded ? modelData.backend.name : modelData.starting ? qsTr("Opening…") : qsTr("Home")
        Accessible.name: name
        Accessible.role: Accessible.PageTab
        Accessible.selected: selected
        ToolTip.visible: hovered && !closeButton.hovered
        ToolTip.delay: 450
        ToolTip.text: modelData.backend.path || name
        onClicked: strip.manager.activate(modelData)
        TapHandler {
            acceptedButtons: Qt.MiddleButton
            onTapped: strip.manager.closePage(tab.modelData)
        }
        background: Rectangle {
            radius: theme.radius
            color: Qt.alpha(theme.foreground, tab.selected ? 0.1 : tab.hovered ? 0.05 : 0)
            Rectangle {
                anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
                visible: tab.selected
                height: 2
                color: theme.accent
            }
        }
        contentItem: Label {
            text: tab.name + (tab.modelData.loaded && tab.modelData.backend.busy ? "  …" : "")
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: theme.textSize
            color: theme.foreground
        }
        IconButton {
            id: closeButton
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: 28
            height: 28
            focusPolicy: Qt.NoFocus
            visible: tab.hovered || hovered || tab.selected || tab.modelData.backend.modified
            glyph: tab.modelData.backend.modified && !hovered ? "●" : "×"
            text: qsTr("Close tab") + ": " + tab.name
            onClicked: strip.manager.closePage(tab.modelData)
        }
    }
}
