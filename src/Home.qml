import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

FocusScope {
    id: home
    signal chosen(var entry)
    signal addFolder()
    signal openFile()
    signal newFile()
    readonly property bool empty: !library.entries.length

    function start() {
        if (empty) openButton.forceActiveFocus()
        else list.start()
    }
    // The focused control disappears when the list fills or empties.
    onEmptyChanged: if (activeFocus) Qt.callLater(start)

    ColumnLayout {
        id: column
        anchors.centerIn: parent
        width: Math.min(parent.width, 420)
        visible: home.empty
        spacing: 12
        Label {
            // Decoration yields to the actions when the window is short, e.g. 340×320.
            visible: home.height >= openButton.implicitHeight + newButton.implicitHeight + hint.implicitHeight
                     + hint.Layout.topMargin + implicitHeight + Layout.bottomMargin + 3 * column.spacing
            Layout.alignment: Qt.AlignHCenter
            Layout.bottomMargin: 8
            text: "\uf48a"
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: theme.textSize * 4
            color: theme.accent
            Accessible.ignored: true
        }
        PrimaryButton {
            id: openButton
            objectName: "homeOpen"
            font.pixelSize: theme.textSize + 2
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: column.width
            text: qsTr("Open file") + "  Ctrl+O"
            onClicked: home.openFile()
        }
        Button {
            id: newButton
            font.pixelSize: theme.textSize + 2
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: column.width
            flat: true
            text: qsTr("New") + "  Ctrl+N"
            Material.roundedScale: theme.radius
            onClicked: home.newFile()
            Keys.onReturnPressed: home.newFile()
            Keys.onEnterPressed: home.newFile()
        }
        Label {
            id: hint
            Layout.fillWidth: true
            Layout.topMargin: 8
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Drop a text file here")
            font.pixelSize: theme.textSize
            color: Qt.alpha(theme.foreground, 0.65)
        }
    }
    FileList {
        id: list
        anchors.fill: parent
        visible: !home.empty
        onChosen: entry => home.chosen(entry)
        onAddFolder: home.addFolder()
    }
}
