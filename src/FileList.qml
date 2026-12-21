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
            Layout.preferredHeight: Math.max(34, theme.textSize + 18)
            leftPadding: 10
            rightPadding: 10
            topPadding: 0
            bottomPadding: 0
            verticalAlignment: TextInput.AlignVCenter
            font.pixelSize: theme.textSize + 1
            // Avoid Material's floating placeholder, which sits on the top border of a compact box.
            readonly property string hint: qsTr("Search files and folders")
            Accessible.name: hint
            Label {
                x: filter.leftPadding
                width: filter.width - filter.leftPadding - filter.rightPadding
                anchors.verticalCenter: parent.verticalCenter
                visible: !filter.text && !filter.inputMethodComposing
                text: filter.hint
                font: filter.font
                color: Qt.alpha(theme.foreground, 0.75)
                elide: Text.ElideRight
                Accessible.ignored: true
            }
            background: Rectangle {
                color: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.075))
                border.color: filter.activeFocus ? theme.accent : theme.colors.selection
                border.width: 1
                radius: theme.radius
            }
            Keys.onDownPressed: files.move(1)
            Keys.onUpPressed: files.move(-1)
            onAccepted: files.openCurrent()
            Keys.onEscapePressed: event => {
                if (files.quick) event.accepted = false
                else clear()
            }
        }
        IconButton {
            implicitWidth: 34
            implicitHeight: 34
            glyph: "\u{f0257}"
            text: qsTr("Favorite folder") + "  Ctrl+Shift+D"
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
                height: Math.max(28, theme.textSize + 12)
                Label {
                    Layout.fillWidth: true
                    leftPadding: 8
                    text: row.modelData.favorite ? qsTr("Favorites") : qsTr("Recently opened")
                    font.pixelSize: theme.textSize
                    elide: Text.ElideRight
                    font.bold: true
                    color: theme.accent
                }
                ToolButton {
                    visible: !filter.text && (!row.modelData.favorite || files.onlyFavorites)
                    text: qsTr("Clear recent")
                    implicitHeight: Math.max(26, theme.textSize + 10)
                    topPadding: 0
                    bottomPadding: 0
                    leftPadding: 8
                    rightPadding: 8
                    Material.roundedScale: theme.radius
                    font.pixelSize: theme.textSize
                    onClicked: library.clearRecent()
                }
            }
            ItemDelegate {
                id: entry
                width: parent.width
                height: Math.max(34, implicitHeight)
                topPadding: 3
                bottomPadding: 3
                leftPadding: 8
                rightPadding: 6
                readonly property bool wide: width >= 440
                readonly property bool current: list.currentIndex === row.index && (files.quick || filter.activeFocus || list.activeFocus)
                // Row actions stay out of the way until the row is hovered or selected by keyboard.
                readonly property bool actions: hovered || current || activeFocus || starButton.activeFocus || removeButton.activeFocus
                highlighted: current
                Accessible.name: row.modelData.name || "/"
                Accessible.description: row.modelData.path
                ToolTip.visible: hovered && !starButton.hovered && !removeButton.hovered
                ToolTip.delay: 700
                ToolTip.text: row.modelData.path
                onClicked: files.chosen(row.modelData)
                contentItem: RowLayout {
                    spacing: 8
                    Label {
                        Layout.preferredWidth: theme.textSize * 1.5
                        horizontalAlignment: Text.AlignHCenter
                        font.family: "JetBrainsMono Nerd Font"
                        text: row.modelData.folder ? "\uf07b" : row.modelData.markdown ? "\uf48a" : "\uf0f6"
                        color: row.modelData.folder ? theme.accent : Qt.alpha(theme.foreground, row.modelData.markdown ? 1 : 0.65)
                        Accessible.ignored: true
                    }
                    // Wide rows keep one line for density; narrow rows put the parent folder below the name.
                    GridLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        columns: entry.wide ? 2 : 1
                        columnSpacing: 10
                        rowSpacing: 0
                        Label {
                            Layout.fillWidth: !entry.wide
                            Layout.maximumWidth: entry.wide ? entry.width * 0.39 : Number.POSITIVE_INFINITY
                            font.pixelSize: theme.textSize + 1
                            text: row.modelData.name || "/"
                            textFormat: Text.PlainText
                            elide: Text.ElideMiddle
                        }
                        Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            visible: text !== ""
                            text: row.modelData.parentPath
                            textFormat: Text.PlainText
                            horizontalAlignment: entry.wide ? Text.AlignRight : Text.AlignLeft
                            elide: Text.ElideMiddle
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            color: Qt.alpha(theme.foreground, 0.65)
                        }
                    }
                    IconButton {
                        id: starButton
                        implicitWidth: 28
                        implicitHeight: 28
                        enabled: row.modelData.favorite || entry.actions
                        opacity: enabled ? 1 : 0
                        glyph: row.modelData.favorite ? "\uf005" : "\uf006"
                        checked: row.modelData.favorite
                        text: row.modelData.favorite ? qsTr("Remove favorite") : qsTr("Add favorite")
                        onClicked: library.toggle(row.modelData.path, row.modelData.folder)
                    }
                    IconButton {
                        id: removeButton
                        objectName: "removeRecent" + row.index
                        implicitWidth: 28
                        implicitHeight: 28
                        visible: !row.modelData.favorite
                        enabled: entry.actions
                        opacity: enabled ? 1 : 0
                        glyph: "\uf00d"
                        text: qsTr("Remove from recent")
                        onClicked: library.forget(row.modelData.path)
                    }
                }
            }
        }
        Label {
            anchors.centerIn: parent
            visible: !list.count
            text: filter.text ? qsTr("No matches") : qsTr("No recent files")
            color: Qt.alpha(theme.foreground, 0.7)
        }
    }
}
