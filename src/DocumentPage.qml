import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

FocusScope {
    id: win
    required property var backend
    required property var tabs
    readonly property bool active: tabs.current === win
    property alias tabHost: tabHost
    property string target: ""
    property string pendingError: ""
    property bool staleTheme: false
    visible: active
    width: tabs.width
    height: tabs.height
    readonly property string caption: (backend.modified ? "●  " : "") + (backend.name || "Omark")
    property bool editing: false
    readonly property bool starting: !loaded && backend.busy
    property bool immersive: false
    property bool peek: false
    onReadingOnlyChanged: peek = false
    readonly property bool readingOnly: immersive && loaded && !editing && !search.visible
    readonly property bool starred: library.entries.some(e => e.favorite && e.path === backend.path)
    property var reloadAnchor
    property var reloadCursor
    readonly property bool available: active && !backend.busy && !quick.visible && !unsaved.visible && !error.visible && !help.visible && !lightbox.visible
    readonly property var field: editing ? editor.item.field : body
    property int anchorPosition
    property real anchorY
    property real returnY: -1
    property real returnX: 0
    property var afterSave: null

    readonly property bool rtl: Application.layoutDirection === Qt.RightToLeft
    readonly property bool loaded: backend.name !== ""
    readonly property color surface: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.075))
    readonly property bool navigating: loaded && available && !editing && !search.visible && !outline.visible
    property bool raw: false
    readonly property bool sourceView: raw || !backend.markdown
    property bool wordWrap: true
    readonly property bool canWrap: loaded && (editing || sourceView)
    readonly property int sourceWrap: !wordWrap ? TextEdit.NoWrap : backend.longLines ? TextEdit.WrapAnywhere : TextEdit.Wrap
    readonly property int zoom: tabs.zoom

    function display(reset: bool) {
        const fraction = reset ? 0 : page.contentY / Math.max(1, page.contentHeight - page.height)
        lightbox.close()
        if (reset) page.contentX = 0
        if (sourceView && reset) body.reflow()
        backend.render(body.textDocument, raw, surface, (!theme.light && theme.colors.bright_blue) || theme.colors.blue, theme.colors)
        if (search.visible && !editing) search.refresh()
        page.scrollTo(fraction * (page.contentHeight - page.height))
    }

    function capture() {
        const view = editing ? editor.item : page
        if (view.contentY <= 0 && view.contentX <= 0) return {}
        const top = editing ? 0 : body.y
        const pos = field.positionAt(view.contentX + (editing ? field.leftPadding : 1), view.contentY - top + 36)
        const mark = backend.anchor(field.textDocument, pos)
        mark.offset = top + field.positionToRectangle(pos).y - view.contentY
        mark.source = editing || sourceView
        return mark
    }
    function remember() {
        if (backend.path) library.remember(backend.path, capture())
    }
    function restore(mark) {
        const view = editing ? editor.item : page
        if (!mark.key) return view.scrollTo(0)
        const mapSource = mark.source && !editing && !sourceView
        let pos = backend.locate(mapSource ? null : field.textDocument, mark)
        if (mapSource) pos = backend.mapPosition(body.textDocument, pos, false)
        view.scrollTo((editing ? 0 : body.y) + field.positionToRectangle(pos).y - mark.offset)
        revealColumn(pos)
    }
    function showFiles() {
        Qt.inputMethod.commit()
        outline.close()
        if (search.visible) search.close()
        library.refresh()
        if (!loaded && home.item) home.item.start()
        else quick.open()
    }
    function chooseEntry(entry) {
        quick.close()
        if (entry.folder) backend.choose(entry.path)
        else tabs.openPath(entry.path)
    }
    function addFolder() {
        Qt.inputMethod.commit()
        quick.close()
        backend.chooseFolder()
    }
    function enterEditor(pos = -1) {
        if (backend.busy || editing) return
        if (search.visible) search.close()
        outline.close()
        page.scrollTo(page.contentY)
        if (!editor.active) {
            editor.active = true
            const input = editor.item.field
            input.text = backend.editorText()
            if (!backend.attach(input.textDocument, theme.colors)) {
                editor.active = false
                return
            }
        }
        let sourcePos = 0
        let offset = 24
        if (pos < 0 && returnY === page.contentY && returnX === page.contentX) {
            sourcePos = anchorPosition
            offset = anchorY
        } else if (pos >= 0 || page.contentY > 0 || page.contentX > 0) {
            if (pos < 0) pos = body.positionAt(page.contentX + 1, page.contentY + page.height / 3 - body.y)
            offset = body.y + body.positionToRectangle(pos).y - page.contentY
            sourcePos = sourceView ? pos : backend.mapPosition(body.textDocument, pos, true)
        }
        editing = true
        editor.item.place(sourcePos, offset)
        revealColumn(sourcePos)
    }

    function toggleEdit() {
        if (!editing) return enterEditor()
        if (search.visible) search.close()
        Qt.inputMethod.commit()
        const view = editor.item
        anchorPosition = field.cursorPosition
        anchorY = field.cursorRectangle.y - view.contentY
        if (anchorY < 0 || anchorY > view.height - field.cursorRectangle.height
                || field.cursorRectangle.x < view.contentX || field.cursorRectangle.x > view.contentX + view.width) {
            anchorPosition = field.positionAt(view.contentX + field.leftPadding, view.contentY + view.height / 3)
            anchorY = field.positionToRectangle(anchorPosition).y - view.contentY
        }
        backend.preparePreview()
    }

    function save(asCopy: bool) {
        Qt.inputMethod.commit()
        backend.save(asCopy)
    }
    function guard(action) {
        Qt.inputMethod.commit()
        if (!backend.modified) return action()
        unsaved.action = action
        unsaved.open()
    }
    function leave() {
        peek = false
        outline.close()
        page.stopGlide()
        if (editor.active) editor.item.stopGlide()
    }
    function resume() {
        if (staleTheme) {
            staleTheme = false
            backend.recolor(theme.colors)
            if (loaded && !raw) display(false)
        }
        if (pendingError) {
            message.text = pendingError
            pendingError = ""
            error.open()
        } else if (search.visible) query.forceActiveFocus()
        else if (editing) field.forceActiveFocus()
        else if (loaded) page.forceActiveFocus()
        else if (home.item) home.item.start()
    }

    function revealColumn(pos: int) {
        if (wordWrap || !canWrap) return
        const view = editing ? editor.item : page
        const x = field.x + field.positionToRectangle(pos).x
        if (x < view.contentX + 16 || x > view.contentX + view.width - 32)
            view.contentX = Math.max(0, Math.min(view.contentWidth - view.width, x - view.width / 3))
    }
    function toggleWrap() {
        const view = editing ? editor.item : page
        const top = editing ? 0 : body.y
        let pos = field.cursorPosition
        const caret = field.cursorRectangle
        if ((!editing && !search.matches.length) || caret.y + top < view.contentY || caret.y + top > view.contentY + view.height
                || caret.x < view.contentX || caret.x > view.contentX + view.width)
            pos = field.positionAt(view.contentX + (editing ? field.leftPadding : 1), view.contentY - top + 36)
        const offset = field.positionToRectangle(pos).y - view.contentY
        returnY = -1
        wordWrap = !wordWrap
        view.contentX = 0
        view.scrollTo(field.positionToRectangle(pos).y - offset)
        revealColumn(pos)
    }
    function toggleSource() {
        page.contentX = 0
        returnY = -1
        raw = !raw
        display(false)
    }

    Connections {
        target: backend
        function onOpenRequested(url: url) { win.tabs.openUrl(url) }
        function onAboutToReplace() { win.remember() }
        function onAboutToReload() {
            win.reloadAnchor = win.capture()
            win.reloadCursor = win.editing ? backend.anchor(win.field.textDocument, win.field.cursorPosition) : null
        }
        function onReloaded() {
            const searching = search.showing
            if (searching) search.close()
            win.editing = false
            editor.active = false
            win.returnY = -1
            win.display(true)
            if (win.reloadCursor) {
                win.enterEditor()
                if (win.editing) win.field.cursorPosition = backend.locate(win.field.textDocument, win.reloadCursor)
            }
            win.restore(win.reloadAnchor)
            if (searching) search.show()
        }
        function onFolderSelected(path: string) {
            if (!library.entries.some(e => e.favorite && e.folder && e.path === path)) library.toggle(path, true)
        }
        function onConfirmOpen(url: url) { win.guard(() => backend.open(url, true)) }
        function onCanceled() { win.afterSave = null }
        function onSaved() {
            if (!backend.markdown) win.raw = false
            library.visit(backend.path)
            const next = win.afterSave
            win.afterSave = null
            if (next) next()
            else if (!win.editing) backend.preparePreview()
        }
        function onPreviewReady(changed: bool) {
            const wasEditing = win.editing
            win.editing = false
            if (wasEditing && win.raw) { win.raw = false; changed = true }
            if (changed) win.display(false)
            if (!wasEditing) return
            const pos = win.sourceView || win.anchorPosition === 0 ? win.anchorPosition : backend.mapPosition(body.textDocument, win.anchorPosition, false)
            page.scrollTo(win.anchorPosition === 0 ? 0 : body.y + body.positionToRectangle(pos).y - win.anchorY)
            if (win.sourceView) win.revealColumn(pos)
            else page.contentX = 0
            win.returnY = page.contentY
            win.returnX = page.contentX
            if (win.active) page.forceActiveFocus()
        }
        function onLoaded() {
            win.target = ""
            win.wordWrap = true
            win.editing = false
            editor.active = false
            win.returnY = -1
            error.close()
            disclosure.checked = false
            outline.close()
            if (search.visible) search.close()
            win.raw = false
            win.display(true)
            if (backend.path) {
                library.visit(backend.path)
                win.restore(library.position(backend.path))
            }
            if (win.active) page.forceActiveFocus()
        }
        function onFailed(reason: string) {
            win.target = ""
            win.afterSave = null
            if (!win.active) { win.pendingError = reason; return }
            message.text = reason
            error.open()
        }
    }
    Connections {
        target: win.active ? library : null
        function onFailed(reason: string) { message.text = reason; error.open() }
    }
    Connections {
        target: theme
        function onChanged() {
            if (!win.active) { win.staleTheme = true; return }
            backend.recolor(theme.colors)
            if (win.loaded && !win.raw) Qt.callLater(win.display, false)
        }
    }

    Shortcut { sequence: "Ctrl+P"; enabled: win.available; onActivated: win.showFiles() }
    Shortcut { sequence: "Ctrl+D"; enabled: win.available && backend.path !== ""; onActivated: library.toggle(backend.path, false) }
    Shortcut { sequence: "Ctrl+Shift+D"; enabled: win.available || (win.active && quick.opened); onActivated: win.addFolder() }
    Shortcut { sequence: "F11"; enabled: win.loaded && !win.editing && win.available; onActivated: win.immersive = !win.immersive }
    Shortcut { sequence: "Escape"; enabled: win.readingOnly && win.navigating; onActivated: win.immersive = false }

    Shortcut { sequence: "Ctrl+O"; enabled: win.available; onActivated: { Qt.inputMethod.commit(); backend.choose() } }
    Shortcut { sequence: "Ctrl+S"; enabled: win.available && win.loaded; onActivated: win.save(false) }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: win.available && win.loaded; onActivated: win.save(true) }
    Shortcut { sequence: "Ctrl+E"; enabled: win.available && win.loaded; onActivated: win.toggleEdit() }
    Shortcut { sequence: "Alt+Z"; enabled: win.canWrap && win.available; onActivated: win.toggleWrap() }
    Shortcut { sequence: "Ctrl+U"; enabled: backend.markdown && win.available && win.loaded && !win.editing; onActivated: win.toggleSource() }
    Shortcut { sequence: "Ctrl+F"; enabled: win.loaded && win.available; onActivated: { outline.close(); search.show() } }
    Shortcut { sequence: "Escape"; enabled: win.active && search.visible && !query.activeFocus; onActivated: search.close() }
    Shortcut { sequence: "Ctrl+B"; enabled: win.available && !win.editing && backend.outline.length > 0 && !search.visible; onActivated: outline.visible ? outline.close() : outline.open() }
    Shortcut { sequences: win.editing || !win.loaded ? ["F1"] : ["F1", "Ctrl+?", "?"]; enabled: win.active && !quick.visible && !query.activeFocus && !unsaved.visible; onActivated: help.visible ? help.close() : help.open() }

    Shortcut { enabled: win.navigating; sequences: ["Down", "J"]; onActivated: page.scrollBy(40) }
    Shortcut { enabled: win.navigating; sequences: ["Up", "K"]; onActivated: page.scrollBy(-40) }
    Shortcut { enabled: win.navigating; sequences: ["Space", "PgDown"]; onActivated: page.scrollBy(page.height * 0.9) }
    Shortcut { enabled: win.navigating; sequence: "PgUp"; onActivated: page.scrollBy(-page.height * 0.9) }
    Shortcut { enabled: win.navigating; sequence: "Home"; onActivated: page.scrollTo(0) }
    Shortcut { enabled: win.navigating; sequence: "End"; onActivated: page.scrollTo(page.contentHeight) }

    component ActionButton: ToolButton {
        id: actionButton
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
            font.pixelSize: 16
            text: actionButton.glyph
            color: actionButton.checked ? theme.accent : theme.foreground
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rtl
        LayoutMirroring.childrenInherit: true

        HoverHandler {
            enabled: win.readingOnly
            onPointChanged: {
                if (point.position.y < 6) win.peek = true
                else if (point.position.y > bar.height) win.peek = false
            }
            onHoveredChanged: if (!hovered) win.peek = false
        }
        Rectangle {
            z: 1
            width: parent.width
            height: bar.height + 1
            visible: bar.visible || search.visible
            color: theme.background
            MouseArea { anchors.fill: parent }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: win.surface }
        }
        RowLayout {
            id: bar
            objectName: "toolbar"
            z: 2
            visible: !search.visible && (!win.readingOnly || win.peek || outline.visible)
            height: 44
            anchors { left: parent.left; right: parent.right; margins: 10 }
            spacing: 2
            ActionButton {
                objectName: "open"
                glyph: "\uf07c"
                text: qsTr("Open file") + "  Ctrl+O"
                enabled: !backend.busy
                onClicked: { Qt.inputMethod.commit(); backend.choose() }
            }
            ActionButton {
                visible: tabs.count === 1 && (!win.loaded || win.width >= 580)
                glyph: "\uf067"
                text: qsTr("New") + "  Ctrl+N"
                enabled: !backend.busy
                onClicked: tabs.newFile()
            }
            ActionButton {
                visible: win.loaded
                glyph: "\uf017"
                text: qsTr("Quick open") + "  Ctrl+P"
                onClicked: win.showFiles()
            }
            ActionButton {
                visible: !win.editing && backend.outline.length > 0
                glyph: "\uf03a"
                text: qsTr("Outline") + "  Ctrl+B"
                onClicked: outline.open()
            }
            Item {
                id: tabHost
                visible: tabs.count > 1
                Layout.fillWidth: true
                Layout.preferredHeight: 34
            }
            ActionButton {
                visible: tabs.count > 1
                glyph: "\uf067"
                text: qsTr("New tab") + "  Ctrl+T"
                enabled: win.available
                onClicked: tabs.addPage()
            }
            Label {
                visible: tabs.count === 1
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: win.caption + (backend.busy ? "  …" : "")
                font.pixelSize: theme.textSize + 1
                elide: Text.ElideMiddle
            }
            ActionButton {
                visible: backend.path !== "" && win.width >= 450
                glyph: win.starred ? "\uf005" : "\uf006"
                text: (win.starred ? qsTr("Remove favorite") : qsTr("Add favorite")) + "  Ctrl+D"
                onClicked: library.toggle(backend.path, false)
            }
            ActionButton {
                visible: win.loaded && !win.editing && win.width >= 580
                glyph: win.immersive ? "\uf066" : "\uf065"
                text: qsTr("Immersive reading") + "  F11"
                onClicked: win.immersive = !win.immersive
            }
            ActionButton {
                objectName: "wordWrap"
                visible: win.canWrap && win.width >= 580
                enabled: !backend.busy
                glyph: "↩"
                text: qsTr("Word wrap") + "  Alt+Z"
                checked: win.wordWrap
                Accessible.checkable: true
                Accessible.checked: win.wordWrap
                focusPolicy: Qt.NoFocus
                onClicked: win.toggleWrap()
            }
            ActionButton {
                visible: win.loaded
                glyph: "\uf002"
                text: qsTr("Find in document") + "  Ctrl+F"
                onClicked: search.show()
            }
            ActionButton {
                visible: win.loaded
                enabled: win.available
                glyph: win.editing ? "\uf02d" : "\uf040"
                text: (win.editing ? qsTr("Read") : qsTr("Edit source")) + "  Ctrl+E"
                onClicked: win.toggleEdit()
            }
            ActionButton {
                visible: win.editing || backend.modified
                enabled: !backend.busy
                glyph: "\uf0c7"
                text: qsTr("Save") + "  Ctrl+S"
                onClicked: win.save(false)
            }
            ActionButton {
                visible: win.width >= 450 || !win.loaded
                glyph: "\uf059"
                text: qsTr("Shortcuts") + "  F1"
                onClicked: help.open()
            }
        }
        RowLayout {
            id: search
            z: 2
            anchors.fill: bar
            property bool showing: false
            visible: showing
            spacing: 4
            property var matches: []
            property int current: -1
            property bool stale: false
            Connections {
                target: win.editing && search.visible ? win.field : null
                function onTextChanged() { search.stale = true }
            }

            function show() {
                showing = true
                if (win.active) query.forceActiveFocus()
                query.selectAll()
                refresh()
            }
            function close() {
                showing = false
                matches = []
                if (!win.editing) body.deselect()
                if (win.active) (win.editing ? win.field : page).forceActiveFocus()
            }
            function refresh() {
                stale = false
                matches = backend.matches(win.field.textDocument, query.text)
                current = -1
                if (!matches.length) win.field.deselect()
                else step(1)
            }
            function step(delta: int) {
                if (stale) {
                    matches = backend.matches(win.field.textDocument, query.text)
                    stale = false
                    current = Math.min(current, matches.length - 1)
                }
                if (!matches.length) return
                current = (current + delta + matches.length) % matches.length
                const pos = matches[current]
                win.field.select(pos, pos + query.text.length)
                if (!win.editing) page.scrollTo(body.y + body.positionToRectangle(pos).y - page.height / 3)
                win.revealColumn(pos)
            }
            TextField {
                id: query
                Material.containerStyle: Material.Filled
                objectName: "query"
                Layout.fillWidth: true
                Layout.minimumWidth: 60
                Layout.preferredHeight: 36
                placeholderText: qsTr("Find in document")
                Accessible.name: placeholderText
                Material.roundedScale: theme.radius
                onTextEdited: search.refresh()
                Keys.onEscapePressed: search.close()
                Keys.onReturnPressed: event => search.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                Keys.onEnterPressed: event => search.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
            }
            Label {
                visible: query.text.length > 0
                text: search.stale ? "…" : (search.current + 1) + " / " + search.matches.length
                color: search.matches.length ? theme.foreground : theme.colors.red
            }
            ActionButton {
                glyph: "\uf106"
                text: qsTr("Previous match") + "  Shift+Enter"
                enabled: search.stale || search.matches.length > 0
                focusPolicy: Qt.NoFocus
                onClicked: search.step(-1)
            }
            ActionButton {
                glyph: "\uf107"
                text: qsTr("Next match") + "  Enter"
                enabled: search.stale || search.matches.length > 0
                focusPolicy: Qt.NoFocus
                onClicked: search.step(1)
            }
            ActionButton {
                glyph: "\uf00d"
                text: qsTr("Close") + "  Esc"
                onClicked: search.close()
            }
        }
        Popup {
            id: outline
            objectName: "outline"
            x: win.rtl ? win.width - width - 10 : 10
            y: bar.height
            width: Math.min(320, win.width - 20)
            height: Math.min(win.height - bar.height - 12, headings.contentHeight + 16)
            padding: 8
            focus: true
            background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
            onOpened: {
                const pos = body.positionAt(0, page.contentY - body.y + 24)
                let active = 0
                for (let i = 1; i < headings.count && headings.model[i].position <= pos; ++i) active = i
                headings.currentIndex = active
                headings.positionViewAtIndex(active, ListView.Contain)
                headings.forceActiveFocus()
            }
            contentItem: ListView {
                id: headings
                clip: true
                model: outline.visible ? backend.outline : []
                ScrollBar.vertical: ScrollBar {}
                function go(i: int) {
                    if (i < 0) return
                    const pos = model[i].position
                    outline.close()
                    page.jump(pos)
                    page.forceActiveFocus()
                }
                Keys.onReturnPressed: go(currentIndex)
                Keys.onEnterPressed: go(currentIndex)
                delegate: ItemDelegate {
                    id: entry
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: Math.max(34, theme.textSize + 18)
                    leftPadding: 8 + (modelData.level - 1) * 13
                    highlighted: ListView.isCurrentItem
                    Accessible.name: modelData.title
                    contentItem: Label {
                        textFormat: Text.PlainText
                        text: entry.modelData.title
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                        font.bold: entry.modelData.level <= 2
                        color: entry.highlighted ? theme.accent : theme.foreground
                    }
                    onClicked: headings.go(index)
                }
            }
        }
        Label {
            id: notice
            objectName: "diskNotice"
            y: win.readingOnly ? 0 : bar.height
            width: parent.width
            visible: text.length > 0
            padding: 8
            horizontalAlignment: Text.AlignHCenter
            text: backend.diskNotice || (backend.largeMarkdown ? qsTr("Large Markdown file · Showing source only") : "")
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: theme.colors.orange
            background: Rectangle { color: win.surface }
        }
        SmoothPage {
            id: page
            objectName: "page"
            anchors.fill: parent
            anchors.topMargin: notice.y + (notice.visible ? notice.height : 0)
            visible: win.loaded && !backend.empty && !win.editing
            contentWidth: Math.max(width, body.contentWidth + 32)
            contentHeight: body.y + body.height + 50
            ScrollBar.horizontal: ScrollBar {}

            function jump(position: int) {
                scrollTo(position === 0 ? 0 : body.y + body.positionToRectangle(position).y - 16)
            }
            Column {
                id: metadata
                visible: !win.raw && backend.frontmatter.length > 0
                x: body.x
                y: 12
                width: body.width
                ToolButton {
                    id: disclosure
                    objectName: "frontmatter"
                    height: 32
                    checkable: true
                    text: (checked ? "▾  " : "▸  ") + qsTr("Document metadata")
                    font.pixelSize: theme.textSize
                    Material.roundedScale: theme.radius
                }
                TextEdit {
                    objectName: "metadataText"
                    width: parent.width
                    visible: disclosure.checked
                    text: visible ? backend.frontmatter : ""
                    color: theme.foreground
                    textFormat: TextEdit.PlainText
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    font.family: "monospace"
                    font.pixelSize: theme.textSize + 1
                    padding: 10
                    Rectangle { anchors.fill: parent; z: -1; color: win.surface; radius: theme.radius }
                }
            }
            // Keep a page above and below the visible text: Qt can omit partially visible blocks on jumps.
            Item {
                id: band
                width: page.contentWidth
                height: page.height * 3
                y: (Math.floor(page.contentY / Math.max(1, page.height)) - 1) * page.height
                clip: true
                Item {
                    id: sheet
                    width: band.width
                    height: page.contentHeight
                    y: -band.y
                }
            }
            TextEdit {
                id: body
                parent: sheet
                objectName: "body"
                x: wrapMode === TextEdit.NoWrap ? 16 : Math.max(16, (page.width - width) / 2)
                y: metadata.visible ? metadata.y + metadata.height + 12 : 30
                readonly property int textSize: Math.max(11, theme.textSize + (win.sourceView ? 3 : 5) + win.zoom)
                readonly property real columnWidth: Math.min(page.width - Math.min(80, page.width * 0.1), textSize * 45)
                onColumnWidthChanged: Qt.callLater(reflow)
                onTextSizeChanged: Qt.callLater(reflow)
                Component.onCompleted: reflow()
                function reflow() {
                    const resized = font.pixelSize !== textSize
                    if (!resized && width === columnWidth) return
                    // Capture before the text rewraps, not on every scroll frame.
                    const pos = page.visible && page.contentY > 0 ? positionAt(1, page.contentY - y + 36) : -1
                    const offset = pos < 0 ? 0 : positionToRectangle(pos).y - page.contentY
                    font.pixelSize = textSize
                    width = columnWidth
                    if (resized && backend.hasMath && !win.raw) win.display(false)
                    if (pos >= 0) page.scrollTo(positionToRectangle(pos).y - offset)
                }
                readOnly: true
                selectByMouse: true
                persistentSelection: search.visible
                wrapMode: win.sourceView ? win.sourceWrap : TextEdit.Wrap
                textFormat: TextEdit.RichText
                font.family: win.sourceView ? "monospace" : "Sarasa UI SC"
                color: theme.foreground
                selectionColor: theme.colors.selection
                selectedTextColor: theme.foreground
                function rectAt(pos: int): rect {
                    return pos <= length && contentHeight > 0 && width > 0 ? positionToRectangle(pos) : Qt.rect(0, 0, 0, 0)
                }
                Repeater {
                    model: backend.quotes
                    delegate: Rectangle {
                        required property var modelData
                        width: 3
                        y: body.rectAt(modelData.start).y
                        height: Math.max(0, body.rectAt(modelData.end).bottom - y)
                        color: Qt.alpha(theme.accent, 0.6)
                    }
                }
                Repeater {
                    model: backend.codeBlocks
                    delegate: Loader {
                        id: header
                        required property var modelData
                        x: 0
                        width: body.width
                        height: 31
                        y: body.rectAt(modelData.position).y - height - 12
                        active: y + height > page.contentY - body.y - 100 && y < page.contentY + page.height + 100
                        sourceComponent: Rectangle {
                            color: win.surface
                            Label {
                                anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                                width: parent.width - 64
                                textFormat: Text.PlainText
                                text: header.modelData.language || qsTr("Code")
                                elide: Text.ElideRight
                                color: theme.accent
                                font.pixelSize: theme.textSize
                                font.family: "monospace"
                            }
                            ActionButton {
                                objectName: "copyCode"
                                anchors.right: parent.right
                                height: parent.height
                                glyph: copied.running ? "\uf00c" : "\uf0c5"
                                text: qsTr("Copy code")
                                onClicked: {
                                    backend.copyCode(body.textDocument, header.modelData.position)
                                    copied.restart()
                                }
                                Timer { id: copied; interval: 1200 }
                            }
                        }
                    }
                }
                TapHandler {
                    onDoubleTapped: point => {
                        const p = point.position
                        if (win.available && !body.linkAt(p.x, p.y)) win.enterEditor(body.positionAt(p.x, p.y))
                    }
                }
                onLinkActivated: link => {
                    if (link.startsWith("omark-image:")) {
                        picture.source = "image://" + backend.objectName + "/" + link.slice(12)
                        lightbox.open()
                    } else if (link.startsWith("#")) {
                        const pos = backend.headingPosition(link)
                        if (pos >= 0)
                            page.jump(pos)
                    } else if (/^(https?:\/\/|mailto:)/i.test(link)) {
                        Qt.openUrlExternally(link)
                    }
                }
            }
        }
        Label {
            anchors { bottom: parent.bottom; left: parent.left }
            visible: body.hoveredLink !== "" && page.visible && !win.raw && !page.scrolling
            text: body.hoveredLink.startsWith("omark-image:") ? qsTr("Enlarge image") : body.hoveredLink
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            width: Math.min(implicitWidth, parent.width - 18)
            padding: 5
            font.pixelSize: theme.textSize
            background: Rectangle { color: win.surface; radius: theme.radius }
        }
        Label {
            anchors.centerIn: parent
            visible: win.starting || (win.loaded && backend.empty && !win.editing)
            text: backend.busy || win.starting ? qsTr("Opening…") : qsTr("Empty file")
            font.pixelSize: theme.textSize + 5
        }
        ColumnLayout {
            anchors.centerIn: page
            width: Math.min(640, page.width - 44)
            height: Math.min(580, page.height - 44)
            visible: !win.loaded && !win.starting
            spacing: 14
            Loader {
                id: home
                Layout.fillWidth: true
                Layout.fillHeight: true
                active: parent.visible
                sourceComponent: FileList {
                    onChosen: entry => win.chooseEntry(entry)
                    onAddFolder: win.addFolder()
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                Button {
                    text: qsTr("Open file") + "  Ctrl+O"
                    Material.roundedScale: theme.radius
                    onClicked: backend.choose()
                }
                Button {
                    text: qsTr("New") + "  Ctrl+N"
                    Material.roundedScale: theme.radius
                    onClicked: tabs.newFile()
                }
            }
        }
        Loader {
            id: editor
            anchors.fill: page
            active: false
            visible: win.editing
            sourceComponent: Editor { backend: win.backend; zoom: win.zoom; searching: search.visible; sourceWrap: win.sourceWrap }
        }
        DropArea {
            anchors.fill: parent
            enabled: win.available
            onEntered: drag => drag.accepted = drag.hasUrls
            onDropped: drop => {
                Qt.inputMethod.commit()
                for (const url of drop.urls) tabs.openUrl(url)
            }
            Rectangle {
                anchors.fill: parent
                visible: parent.containsDrag
                color: Qt.alpha(theme.accent, 0.1)
                border.color: theme.accent
                border.width: 2
            }
        }
    }

    Popup {
        id: lightbox
        objectName: "lightbox"
        anchors.centerIn: Overlay.overlay
        width: win.width
        height: win.height
        modal: true
        focus: true
        padding: 0
        background: Rectangle { color: Qt.alpha(theme.background, 0.97) }
        onClosed: picture.source = ""
        contentItem: Item {
            Image {
                id: picture
                anchors.fill: parent
                anchors.margins: 24
                cache: false
                fillMode: Image.PreserveAspectFit
                mipmap: true
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: lightbox.close()
            }
            ActionButton {
                anchors { right: parent.right; top: parent.top; margins: 8 }
                glyph: "\uf00d"
                text: qsTr("Close") + "  Esc"
                background: Rectangle { color: theme.background; radius: theme.radius }
                onClicked: lightbox.close()
            }
        }
    }
    component Panel: Popup {
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: "#60000000" }
        focus: true
        padding: 20
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
    }
    Panel {
        id: quick
        objectName: "quickOpen"
        width: Math.min(640, win.width - 24)
        height: Math.min(480, win.height - 32)
        padding: 12
        contentItem: Loader {
            id: recent
            active: quick.visible
            sourceComponent: FileList {
                quick: true
                onChosen: entry => win.chooseEntry(entry)
                onAddFolder: win.addFolder()
            }
        }
        onOpened: recent.item.start()
    }
    Panel {
        id: unsaved
        objectName: "unsaved"
        property var action
        property var continuation: null
        onClosed: {
            const next = continuation
            continuation = null
            if (next) next()
        }
        ColumnLayout {
            Label { text: qsTr("Save changes?"); font.bold: true }
            Label {
                Layout.maximumWidth: win.width - 80
                textFormat: Text.PlainText
                text: backend.name
                elide: Text.ElideMiddle
            }
            RowLayout {
                Button { text: qsTr("Cancel"); onClicked: unsaved.close() }
                Button {
                    objectName: "discard"
                    text: qsTr("Discard")
                    onClicked: { unsaved.continuation = unsaved.action; unsaved.close() }
                }
                Button {
                    objectName: "confirmSave"
                    text: qsTr("Save")
                    onClicked: {
                        unsaved.continuation = () => { win.afterSave = unsaved.action; win.save(false) }
                        unsaved.close()
                    }
                }
            }
        }
    }
    Panel {
        id: error
        objectName: "error"
        width: Math.min(win.width - 32, message.implicitWidth + 40)
        contentItem: Label { id: message; textFormat: Text.PlainText; wrapMode: Text.Wrap }
    }
    Panel {
        id: help
        objectName: "help"
        ColumnLayout {
            spacing: 10
            LayoutMirroring.enabled: win.rtl
            LayoutMirroring.childrenInherit: true
            Repeater {
                model: !help.visible ? [] : [
                    ["Ctrl+N / Ctrl+O", qsTr("New") + " / " + qsTr("Open file")],
                    ["Ctrl+T / Ctrl+W", qsTr("New tab") + " / " + qsTr("Close tab")],
                    ["Ctrl+Tab / +Shift", qsTr("Next / previous tab")],
                    ["Ctrl+1 … 9", qsTr("Switch tab")],
                    ["Ctrl+P", qsTr("Quick open")],
                    ["Ctrl+D / Ctrl+Shift+D", qsTr("Add favorite") + " / " + qsTr("Favorite folder")],
                    ["Ctrl+E", qsTr("Edit source") + " / " + qsTr("Read")],
                    ["Ctrl+S / Ctrl+Shift+S", qsTr("Save") + " / " + qsTr("Save as")],
                    ...(win.editing ? [["Ctrl+Z / Ctrl+Shift+Z", qsTr("Undo / redo")]] : []),
                    ...(!backend.markdown ? [] : win.editing
                        ? [["Ctrl+B / I / K / `", qsTr("Bold, italic, link, code")]]
                        : [["Ctrl+U", qsTr("View source")], ["Ctrl+B", qsTr("Outline")]]),
                    ...(win.canWrap ? [["Alt+Z", qsTr("Word wrap")]] : []),
                    ["Ctrl+F", qsTr("Find in document")],
                    ["Ctrl + / − / 0", qsTr("Text size")],
                    ...(win.editing ? [] : [["F11", qsTr("Immersive reading")],
                                            ["J / K · ↓ / ↑", qsTr("Scroll")],
                                            ["Space · PgUp / PgDn", qsTr("Turn page")],
                                            ["Home / End", qsTr("Start / end")]]),
                    [win.editing ? "F1" : "F1 · ? · Ctrl+?", qsTr("Shortcuts")],
                    ["Ctrl+Q", qsTr("Quit")]
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 16
                    Label { Layout.preferredWidth: 152; text: modelData[0]; color: theme.accent }
                    Label { text: modelData[1] }
                }
            }
        }
    }
}
