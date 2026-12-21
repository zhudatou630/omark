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
    contentWidth: source.width
    contentHeight: Math.max(height, source.y + source.height + 48)
    bandSnapper: (top, bottom) => {
        if (source.contentHeight <= 0) return Qt.point(top, bottom)
        const s = backend.snapBand(source.textDocument, top - source.y, bottom - source.y)
        return Qt.point(s.x + source.y, s.y + source.y)
    }

    function ensureVisible(rect: rect) {
        const top = source.y + rect.y
        const bottom = top + rect.height
        if (top < contentY)
            scrollTo(rect.y <= 1 ? 0 : top)
        else if (bottom > contentY + height)
            scrollTo(bottom >= source.y + source.contentHeight - 1 ? contentHeight - height : bottom - height)
        if (contentWidth <= width) return
        if (rect.x < contentX)
            contentX = rect.x <= source.leftPadding ? 0 : Math.max(0, rect.x - 16)
        else if (rect.x + rect.width > contentX + width)
            contentX = Math.min(contentWidth - width, rect.x + rect.width - width + 32)
    }

    function place(pos: int, offset: real) {
        source.cursorPosition = Math.max(0, Math.min(pos, source.length))
        if (visible) source.forceActiveFocus()
        scrollTo(source.y + source.cursorRectangle.y - offset)
        syncBand(true)
    }

    // Keep top/bottom margins clickable to refocus the editor and place the caret,
    // without interfering with TextArea's own selection and drag handling.
    MouseArea {
        z: -1
        width: view.contentWidth
        height: view.contentHeight
        cursorShape: Qt.IBeamCursor
        onPressed: mouse => {
            view.stopGlide()
            source.forceActiveFocus()
            source.cursorPosition = mouse.y < source.y ? source.positionAt(mouse.x, 0) : source.length
        }
    }

    Item {
        id: band
        width: view.contentWidth
        height: view.bandHeight
        y: view.bandY
        clip: true
        Item {
            width: band.width
            height: view.contentHeight
            y: -band.y
            TextArea {
                id: source
                objectName: "editor"
                // Vertical margins live outside TextArea (matching body.y in DocumentPage) so
                // QTextDocument coordinates match QQuickTextNode's viewport check 1:1.
                y: 24
                width: wrapMode === TextEdit.NoWrap
                    ? Math.max(view.width, contentWidth + leftPadding + rightPadding)
                    : view.width
                height: Math.max(0, view.height - y - 48, contentHeight)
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
                topPadding: 0
                bottomPadding: 0
                onContentHeightChanged: view.syncBand(true)
                onWidthChanged: view.syncBand(true)
                onWrapModeChanged: view.syncBand(true)
                onInputMethodComposingChanged: backend.setComposing(inputMethodComposing)
                onCursorPositionChanged: view.stopGlide()
                onCursorRectangleChanged: if (activeFocus) view.ensureVisible(cursorRectangle)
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
    }
}
