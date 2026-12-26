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
    required property bool live
    required property color surface
    ScrollBar.horizontal: ScrollBar {}
    property bool searching
    property bool restyling: false
    property bool pointerDown: false
    property bool overlaysPending: false
    contentWidth: source.width
    contentHeight: Math.max(height, source.y + source.height + 48)
    bandSnapper: (top, bottom) => {
        if (source.contentHeight <= 0) return Qt.point(top, bottom)
        const s = backend.snapBand(source.textDocument, top - source.y, bottom - source.y)
        return Qt.point(s.x + source.y, s.y + source.y)
    }

    Timer {
        id: revealTimer
        interval: Application.styleHints.mouseDoubleClickInterval
        onTriggered: view.syncActiveBlock()
    }

    function syncActiveBlock() {
        if (!view.live) return
        const hadFocus = source.activeFocus
        const oldY = source.cursorRectangle.y
        restyling = true
        const changed = backend.setEditorActiveBlock(source.cursorPosition)
        restyling = false
        if (!changed) return
        const dy = source.cursorRectangle.y - oldY
        if (hadFocus && Math.abs(dy) >= 0.5)
            view.contentY = view.bounded(view.contentY + dy)
        if (hadFocus && source.wrapMode === TextEdit.NoWrap)
            ensureHorizontalVisible(source.cursorRectangle)
        scheduleOverlays()
    }

    function scheduleOverlays() {
        if (overlaysPending) return
        overlaysPending = true
        Qt.callLater(placeOverlays)
    }

    function placeOverlays() {
        overlaysPending = false
        if (!view.live || source.contentHeight <= 0 || source.width <= 0) {
            editorCodeBoxes.clear()
            editorQuoteBars.clear()
            return
        }
        const found = backend.editorOverlays(source.textDocument, band.y - source.y, band.y + band.height - source.y)
        for (const [rows, items] of [[editorQuoteBars, found.quotes], [editorCodeBoxes, found.codes]]) {
            const list = items || []
            while (rows.count > list.length) rows.remove(rows.count - 1)
            list.forEach((item, i) => i < rows.count ? rows.set(i, item) : rows.append(item))
        }
    }

    onBandChanged: scheduleOverlays()
    onLiveChanged: {
        revealTimer.stop()
        syncActiveBlock()
        scheduleOverlays()
    }

    function ensureHorizontalVisible(rect: rect) {
        if (contentWidth <= width) return
        if (rect.x < contentX)
            contentX = rect.x <= source.leftPadding ? 0 : Math.max(0, rect.x - 16)
        else if (rect.x + rect.width > contentX + width)
            contentX = Math.min(contentWidth - width, rect.x + rect.width - width + 32)
    }

    function ensureVisible(rect: rect) {
        const top = source.y + rect.y
        const bottom = top + rect.height
        if (top < contentY)
            scrollTo(rect.y <= 1 ? 0 : top)
        else if (bottom > contentY + height)
            scrollTo(bottom >= source.y + source.contentHeight - 1 ? contentHeight - height : bottom - height)
        ensureHorizontalVisible(rect)
    }

    function place(pos: int, offset: real) {
        source.cursorPosition = Math.max(0, Math.min(pos, source.length))
        revealTimer.stop()
        syncActiveBlock()
        if (visible) source.forceActiveFocus()
        scrollTo(source.y + source.cursorRectangle.y - offset)
        syncBand(true)
        scheduleOverlays()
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
            Repeater {
                model: ListModel { id: editorCodeBoxes }
                delegate: Rectangle {
                    required property real y0
                    required property real y1
                    objectName: "editorCodeBox"
                    visible: view.live
                    z: -1
                    x: Math.max(4, source.leftPadding - 10)
                    width: Math.max(0, Math.min(band.width - 8, source.width - source.leftPadding - source.rightPadding + 20))
                    y: source.y + y0 - 4
                    height: y1 - y0 + 8
                    radius: theme.radius
                    color: view.surface
                }
            }
            Repeater {
                model: ListModel { id: editorQuoteBars }
                delegate: Rectangle {
                    required property real y0
                    required property real y1
                    objectName: "editorQuoteBar"
                    visible: view.live
                    z: -1
                    x: Math.max(4, source.leftPadding - 10)
                    width: 3
                    y: source.y + y0
                    height: y1 - y0
                    color: Qt.alpha(theme.accent, 0.6)
                }
            }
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
                font.family: view.live ? Qt.application.font.family : "monospace"
                font.pixelSize: Math.max(11, theme.textSize + (view.live ? 5 : 3) + view.zoom)
                font.hintingPreference: Font.PreferNoHinting
                color: theme.foreground
                selectionColor: theme.colors.selection
                selectedTextColor: theme.foreground
                leftPadding: wrapMode === TextEdit.NoWrap ? 16 : Math.round(Math.max(16, (view.width - view.columnWidth) / 2))
                rightPadding: leftPadding
                topPadding: 0
                bottomPadding: 0
                onContentHeightChanged: { view.syncBand(true); view.scheduleOverlays() }
                onWidthChanged: { view.syncBand(true); view.scheduleOverlays() }
                onWrapModeChanged: { view.syncBand(true); view.scheduleOverlays() }
                onTextChanged: {
                    if (!view.restyling && view.live && revealTimer.running) {
                        revealTimer.stop()
                        view.syncActiveBlock()
                    }
                    view.scheduleOverlays()
                }
                onInputMethodComposingChanged: {
                    backend.setComposing(inputMethodComposing)
                    if (inputMethodComposing && view.live && revealTimer.running) {
                        revealTimer.stop()
                        view.syncActiveBlock()
                    }
                }
                onCursorPositionChanged: {
                    view.stopGlide()
                    if (!view.live || view.pointerDown) return
                    if (!source.activeFocus || !revealTimer.running) {
                        revealTimer.stop()
                        view.syncActiveBlock()
                    }
                }
                onCursorRectangleChanged: if (activeFocus && !view.restyling) view.ensureVisible(cursorRectangle)
                onPressed: {
                    view.pointerDown = true
                    revealTimer.stop()
                    view.stopGlide()
                }
                onReleased: {
                    view.pointerDown = false
                    if (view.live) revealTimer.restart()
                }
                Keys.onPressed: event => {
                    if (view.live && revealTimer.running && event.key !== Qt.Key_Shift
                            && event.key !== Qt.Key_Control && event.key !== Qt.Key_Alt
                            && event.key !== Qt.Key_Meta) {
                        revealTimer.stop()
                        view.syncActiveBlock()
                    }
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
