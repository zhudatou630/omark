import QtQuick
import QtQuick.Controls

SmoothPage {
    id: view
    objectName: "editPage"
    required property var backend
    property alias field: source
    property int zoom
    required property int sourceWrap
    required property real columnWidth
    ScrollBar.horizontal: ScrollBar {}
    property bool searching

    function place(pos: int, offset: real) {
        source.cursorPosition = Math.max(0, Math.min(pos, source.length))
        if (visible) source.forceActiveFocus()
        scrollTo(source.cursorRectangle.y - offset)
    }

    TextArea.flickable: TextArea {
        id: source
        objectName: "editor"
        background: null
        textFormat: TextEdit.PlainText
        renderType: TextEdit.NativeRendering
        wrapMode: view.sourceWrap
        persistentSelection: view.searching
        selectByMouse: true
        readOnly: backend.busy
        font.family: "monospace"
        font.pixelSize: Math.max(11, theme.textSize + 3 + view.zoom)
        color: theme.foreground
        selectionColor: theme.colors.selection
        selectedTextColor: theme.foreground
        leftPadding: wrapMode === TextEdit.NoWrap ? 16 : Math.max(16, (view.width - view.columnWidth) / 2)
        rightPadding: leftPadding
        topPadding: 24
        bottomPadding: 48
        onInputMethodComposingChanged: backend.setComposing(inputMethodComposing)
        onCursorPositionChanged: view.stopGlide()
        onPressed: view.stopGlide()
        Keys.onPressed: event => {
            if (readOnly || inputMethodComposing) return
            if (!(event.modifiers & Qt.ControlModifier) && event.key !== Qt.Key_Return
                    && event.key !== Qt.Key_Enter && event.key !== Qt.Key_Tab && event.key !== Qt.Key_Backtab) return
            const result = backend.editKey(cursorPosition, selectionStart, selectionEnd, event.key, event.modifiers)
            if (result.x < 0) return
            select(result.x, result.y)
            event.accepted = true
        }
    }
}
