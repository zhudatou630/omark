import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ColumnLayout {
    id: files
    property bool quick: false
    signal chosen(var entry)
    signal addFolder()
    spacing: 6
    readonly property bool onlyFavorites: library.entries.every(e => e.favorite) && library.entries.some(e => e.recent)
    readonly property var entries: {
        const term = filter.text.trim().toLowerCase()
        return library.entries.filter(e => !term || e.display.toLowerCase().includes(term) || e.path.toLowerCase().includes(term))
    }

    function start() {
        filter.clear()
        filter.forceActiveFocus()
    }
    function move(step: int) {
        if (list.count) list.currentIndex = (list.currentIndex + step + list.count) % list.count
    }
    function openCurrent() {
        if (list.currentIndex >= 0 && list.currentIndex < entries.length) chosen(entries[list.currentIndex])
    }

    RowLayout {
        Layout.fillWidth: true
        TextField {
            id: filter
            objectName: "fileFilter"
            Layout.fillWidth: true
            Layout.minimumWidth: 80
            placeholderText: qsTr("Search files and folders")
            Accessible.name: placeholderText
            Layout.preferredHeight: 44
            Material.containerStyle: Material.Filled
            Material.roundedScale: theme.radius
            Keys.onDownPressed: files.move(1)
            Keys.onUpPressed: files.move(-1)
            onAccepted: files.openCurrent()
            Keys.onEscapePressed: event => {
                if (files.quick) event.accepted = false
                else clear()
            }
        }
        ToolButton {
            text: "\uf07b +"
            font.family: "JetBrainsMono Nerd Font"
            Accessible.name: qsTr("Favorite folder")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name + "  Ctrl+Shift+D"
            onClicked: files.addFolder()
        }
    }
    ListView {
        id: list
        objectName: "files"
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: files.entries
        onModelChanged: currentIndex = files.entries.length ? 0 : -1
        ScrollBar.vertical: ScrollBar {}
        Keys.onReturnPressed: files.openCurrent()
        Keys.onEnterPressed: files.openCurrent()
        delegate: Column {
            id: row
            required property var modelData
            required property int index
            width: list.width - 10
            RowLayout {
                visible: !row.index || row.modelData.favorite !== files.entries[row.index - 1]?.favorite
                width: parent.width
                height: 38
                Label {
                    Layout.fillWidth: true
                    leftPadding: 8
                    text: row.modelData.favorite ? qsTr("Favorites") : qsTr("Recently opened")
                    font.bold: true
                    color: theme.accent
                }
                ToolButton {
                    visible: !filter.text && (!row.modelData.favorite || files.onlyFavorites)
                    text: qsTr("Clear recent")
                    font.pixelSize: theme.textSize
                    onClicked: library.clearRecent()
                }
            }
            ItemDelegate {
                id: entry
                width: parent.width
                height: Math.max(44, 2 * theme.textSize + 16)
                highlighted: list.currentIndex === row.index && (files.quick || filter.activeFocus || list.activeFocus)
                Accessible.name: row.modelData.display
                onClicked: files.chosen(row.modelData)
                contentItem: RowLayout {
                    spacing: 10
                    Label {
                        font.family: "JetBrainsMono Nerd Font"
                        text: row.modelData.folder ? "\uf07b" : "\uf48a"
                        color: row.modelData.folder ? theme.accent : theme.foreground
                    }
                    Label {
                        text: row.modelData.name || "/"
                        textFormat: Text.PlainText
                        Layout.maximumWidth: entry.width * 0.39
                        elide: Text.ElideMiddle
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        textFormat: Text.PlainText
                        text: row.modelData.display
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideMiddle
                        font.pixelSize: theme.textSize
                        color: Qt.alpha(theme.foreground, 0.65)
                    }
                    ToolButton {
                        implicitWidth: 32
                        font.family: "JetBrainsMono Nerd Font"
                        text: row.modelData.favorite ? "\uf005" : "\uf006"
                        Material.foreground: row.modelData.favorite ? theme.accent : theme.foreground
                        Accessible.name: row.modelData.favorite ? qsTr("Remove favorite") : qsTr("Add favorite")
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        onClicked: library.toggle(row.modelData.path, row.modelData.folder)
                    }
                    ToolButton {
                        visible: !row.modelData.favorite
                        implicitWidth: 30
                        text: "×"
                        Accessible.name: qsTr("Remove from recent")
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        onClicked: library.forget(row.modelData.path)
                    }
                }
            }
        }
        Label {
            anchors.centerIn: parent
            visible: !list.count
            text: filter.text ? qsTr("No matches") : qsTr("Drop a Markdown file here")
            color: Qt.alpha(theme.foreground, 0.7)
        }
    }
}
