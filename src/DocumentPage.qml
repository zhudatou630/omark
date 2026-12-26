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
    // The hidden view of the active tab follows a theme change when it is shown again.
    property bool staleEditorTheme: false
    property bool stalePreviewTheme: false
    visible: active
    width: tabs.width
    height: tabs.height
    readonly property string caption: (backend.modified ? "●  " : "") + (backend.name || "Omark")
    property bool editing: false
    readonly property bool starting: !loaded && backend.busy
    property alias immersive: immersiveAction.checked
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

    readonly property bool loaded: backend.name !== ""
    readonly property color surface: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.075))
    readonly property color linkColor: (!theme.light && theme.colors.bright_blue) || theme.colors.blue
    property bool editorLive: true
    Component.onCompleted: editorLive = tabs.liveEdit
    readonly property bool liveEditing: editing && backend.markdown && editorLive
    readonly property bool navigating: loaded && available && !editing && !search.visible && !outline.visible
    property bool raw: false
    readonly property bool sourceView: raw || !backend.markdown
    property bool wordWrap: true
    readonly property bool canWrap: loaded && (editing || sourceView)
    readonly property int sourceWrap: !wordWrap ? TextEdit.NoWrap : backend.longLines ? TextEdit.WrapAnywhere : TextEdit.Wrap
    readonly property int zoom: tabs.zoom
    readonly property real columnWidth: Math.round(Math.min(width - Math.min(80, width * 0.1), Math.max(11, theme.textSize + 5 + zoom) * 45))

    function display(reset: bool) {
        const fraction = reset ? 0 : page.contentY / Math.max(1, page.contentHeight - page.height)
        lightbox.close()
        if (reset) page.contentX = 0
        if (sourceView && reset) body.reflow()
        stalePreviewTheme = false
        backend.render(body.textDocument, raw, surface, linkColor, theme.colors)
        if (search.visible && !editing) search.refresh(search.current)
        page.scrollTo(fraction * (page.contentHeight - page.height))
    }

    function capture() {
        const view = editing ? editor.item : page
        if (view.contentY <= 0 && view.contentX <= 0) return {}
        const top = field.y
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
        view.scrollTo(field.y + field.positionToRectangle(pos).y - mark.offset)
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
            editorLive = tabs.liveEdit
            editor.active = true
            staleEditorTheme = false
            if (!backend.attachEditor(editor.item.field.textDocument, theme.colors, editorLive, surface, linkColor)) {
                editor.active = false
                return
            }
        } else {
            if (staleEditorTheme) {
                staleEditorTheme = false
                editor.item.restyling = true
                backend.recolor(theme.colors, surface, linkColor)
                editor.item.restyling = false
            }
            if (editorLive !== tabs.liveEdit)
                applyEditorLive(tabs.liveEdit)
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
        anchorY = field.y + field.cursorRectangle.y - view.contentY
        if (anchorY < 0 || anchorY > view.height - field.cursorRectangle.height
                || field.cursorRectangle.x < view.contentX || field.cursorRectangle.x > view.contentX + view.width) {
            anchorPosition = field.positionAt(view.contentX + field.leftPadding, view.contentY - field.y + view.height / 3)
            anchorY = field.y + field.positionToRectangle(anchorPosition).y - view.contentY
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
    function applyTheme(later: bool) {
        if (editing) {
            if (editor.item) editor.item.restyling = true
            backend.recolor(theme.colors, surface, linkColor)
            if (editor.item) editor.item.restyling = false
            stalePreviewTheme = loaded && !raw
        } else {
            staleEditorTheme = editor.active
            if (loaded && !raw) later ? Qt.callLater(display, false) : display(false)
        }
    }
    function resume() {
        if (staleTheme) {
            staleTheme = false
            applyTheme(false)
        }
        if (editing && editorLive !== tabs.liveEdit)
            applyEditorLive(tabs.liveEdit)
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
    function setWrap(wrap: bool) {
        const view = editing ? editor.item : page
        const top = field.y
        let pos = field.cursorPosition
        const caret = field.cursorRectangle
        if ((!editing && !search.matches.length) || caret.y + top < view.contentY || caret.y + top > view.contentY + view.height
                || caret.x < view.contentX || caret.x > view.contentX + view.width)
            pos = field.positionAt(view.contentX + (editing ? field.leftPadding : 1), view.contentY - top + 36)
        const offset = top + field.positionToRectangle(pos).y - view.contentY
        returnY = -1
        wordWrap = wrap
        view.contentX = 0
        view.scrollTo(top + field.positionToRectangle(pos).y - offset)
        revealColumn(pos)
    }
    function applyEditorLive(live: bool) {
        if (!editor.active) {
            editorLive = live
            return
        }
        const view = editor.item
        const f = view.field
        const top = f.y
        let pos = f.cursorPosition
        const caret = f.cursorRectangle
        if (caret.y + top < view.contentY || caret.y + top > view.contentY + view.height
                || caret.x < view.contentX || caret.x > view.contentX + view.width)
            pos = f.positionAt(view.contentX + f.leftPadding, view.contentY - top + 36)
        const offset = top + f.positionToRectangle(pos).y - view.contentY
        if (editing) returnY = -1 // A hidden editor keeps the caret to return to.
        editorLive = live
        view.restyling = true
        backend.setEditorLive(live)
        view.restyling = false
        view.syncActiveBlock()
        view.scrollTo(top + f.positionToRectangle(pos).y - offset)
        view.syncBand(true)
        view.scheduleOverlays()
        if (editing) revealColumn(pos)
    }
    function toggleSource() {
        if (editing) {
            if (!backend.markdown) return
            tabs.liveEdit = !editorLive
            applyEditorLive(tabs.liveEdit)
            return
        }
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
            if (!win.afterSave && win.active) saved.restart()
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
            if (win.stalePreviewTheme) changed = true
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
            saved.stop()
            win.target = ""
            win.wordWrap = true
            win.editorLive = tabs.liveEdit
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
        function onSaveFailed(reason: string) {
            if (win.active) { message.text = reason; error.open() }
        }
        function onChanged() {
            if (!win.active) win.staleTheme = true
            else win.applyTheme(true)
        }
    }

    // Keep shortcuts on the page even when their only visible control is in the lazy menu.
    component ToolAction: Action {
        id: command
        required property string label
        required property string keys
        text: label + "  " + keys
        readonly property Shortcut hotkey: Shortcut {
            sequence: command.keys
            enabled: command.enabled
            onActivated: command.trigger()
        }
    }
    ToolAction {
        id: openAction
        label: qsTr("Open file")
        keys: "Ctrl+O"
        enabled: win.available
        onTriggered: { Qt.inputMethod.commit(); backend.choose() }
    }
    ToolAction {
        id: filesAction
        label: qsTr("Quick open")
        keys: "Ctrl+P"
        enabled: win.available
        onTriggered: win.showFiles()
    }
    ToolAction {
        id: favoriteAction
        label: win.starred ? qsTr("Remove favorite") : qsTr("Add favorite")
        keys: "Ctrl+D"
        enabled: win.available && backend.path !== ""
        onTriggered: library.toggle(backend.path, false)
    }
    ToolAction {
        id: outlineAction
        label: qsTr("Outline")
        keys: "Ctrl+B"
        enabled: win.available && !win.editing && backend.outline.length > 0 && !search.visible
        onTriggered: outline.visible ? outline.close() : outline.open()
    }
    ToolAction {
        id: findAction
        label: qsTr("Find in document")
        keys: "Ctrl+F"
        enabled: win.available && win.loaded
        onTriggered: { outline.close(); search.show() }
    }
    ToolAction {
        id: wrapAction
        label: qsTr("Word wrap")
        keys: "Alt+Z"
        enabled: win.available && win.canWrap
        checkable: true
        checked: win.wordWrap
        onTriggered: win.setWrap(checked)
    }
    ToolAction {
        id: immersiveAction
        label: qsTr("Immersive reading")
        keys: "F11"
        enabled: win.available && win.loaded && !win.editing
        checkable: true
    }

    Shortcut { sequence: "Ctrl+Shift+D"; enabled: win.available; onActivated: win.addFolder() }
    Shortcut { sequence: "Escape"; enabled: win.readingOnly && win.navigating; onActivated: win.immersive = false }

    Shortcut { sequence: "Ctrl+S"; enabled: win.available && win.loaded; onActivated: win.save(false) }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: win.available && win.loaded; onActivated: win.save(true) }
    Shortcut { sequence: "Ctrl+E"; enabled: win.available && win.loaded; onActivated: win.toggleEdit() }
    Shortcut { sequence: "Ctrl+U"; enabled: backend.markdown && win.available && win.loaded; onActivated: win.toggleSource() }
    Shortcut { sequence: "Escape"; enabled: win.active && search.visible && !query.activeFocus; onActivated: search.close() }
    Shortcut {
        id: showHelp
        sequences: win.editing || !win.loaded ? ["F1", "Ctrl+?"] : ["F1", "Ctrl+?", "?"]
        enabled: win.available && !query.activeFocus
        onActivated: help.open()
    }

    Shortcut { enabled: win.navigating; sequences: ["Down", "J"]; onActivated: page.scrollBy(40) }
    Shortcut { enabled: win.navigating; sequences: ["Up", "K"]; onActivated: page.scrollBy(-40) }
    Shortcut { enabled: win.navigating; sequences: ["Space", "PgDown"]; onActivated: page.scrollBy(page.height * 0.9) }
    Shortcut { enabled: win.navigating; sequence: "PgUp"; onActivated: page.scrollBy(-page.height * 0.9) }
    Shortcut { enabled: win.navigating; sequence: "Home"; onActivated: page.scrollTo(0) }
    Shortcut { enabled: win.navigating; sequence: "End"; onActivated: page.scrollTo(page.contentHeight) }

    Item {
        anchors.fill: parent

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
            // Keep the document, mode switch and Save reachable even in a narrow tile.
            readonly property bool compact: win.width < 640 + Math.max(0, theme.textSize - 16) * 10
            // The home page already offers Open and New when there is no history.
            readonly property bool bare: !win.loaded && !win.starting && library.entries.length === 0
            visible: !search.visible && (!win.readingOnly || win.peek || outline.visible || moreButton.menu?.visible === true)
            height: Math.max(44, implicitHeight + 8)
            anchors { left: parent.left; right: parent.right; margins: 10 }
            spacing: 2
            IconButton {
                objectName: "open"
                visible: !bar.compact && !bar.bare
                glyph: "\uf07c"
                action: openAction
            }
            IconButton {
                visible: !win.canWrap && backend.outline.length > 0 && !bar.compact
                glyph: "\uf03a"
                action: outlineAction
            }
            IconButton {
                objectName: "wordWrap"
                visible: win.canWrap && !bar.compact
                glyph: "\ueb80"
                action: wrapAction
                focusPolicy: Qt.NoFocus
            }
            Item {
                id: tabHost
                visible: tabs.count > 1
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(34, Math.ceil(theme.textSize * 2.6))
            }
            Label {
                visible: tabs.count === 1
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: win.caption + (backend.busy ? "  …" : "")
                font.pixelSize: theme.textSize + 1
                elide: Text.ElideMiddle
            }
            IconButton {
                visible: tabs.count > 1 && !bar.compact
                glyph: "\uf067"
                text: qsTr("New tab") + "  Ctrl+T"
                enabled: win.available
                onClicked: tabs.addPage()
            }
            IconButton {
                visible: win.loaded && (backend.modified || !backend.path)
                enabled: !backend.busy
                glyph: "\uf0c7"
                text: qsTr("Save") + "  Ctrl+S"
                onClicked: win.save(false)
            }
            IconButton {
                visible: win.raw && !win.editing
                glyph: "\uf121"
                checked: true
                text: qsTr("Read-only source") + "  Ctrl+U"
                onClicked: win.toggleSource()
            }
            IconButton {
                objectName: "sourceMode"
                visible: win.editing && backend.markdown && !bar.compact
                glyph: "\uf121"
                checkable: true
                checked: !win.editorLive
                text: (win.editorLive ? qsTr("Plain source") : qsTr("Live preview")) + "  Ctrl+U"
                focusPolicy: Qt.NoFocus
                onClicked: {
                    win.toggleSource()
                    checked = Qt.binding(() => !win.editorLive)
                }
            }
            IconButton {
                visible: win.loaded && !bar.compact
                glyph: "\uf002"
                action: findAction
            }
            IconButton {
                objectName: "editMode"
                visible: win.loaded
                enabled: win.available
                glyph: "\uf040"
                checked: win.editing
                Accessible.checkable: true
                Accessible.checked: win.editing
                text: (win.editing ? qsTr("Read") : qsTr("Edit source")) + "  Ctrl+E"
                ToolTip.text: text + (hovered && win.editing ? "   ·   " + backend.cursorLocation(win.field.cursorPosition) : "")
                onClicked: win.toggleEdit()
            }
            IconButton {
                id: appearanceButton
                objectName: "appearance"
                focusPolicy: Qt.TabFocus
                visible: !bar.compact
                glyph: theme.mode === "system" ? "\uf042" : theme.light ? "\uf185" : "\uf186"
                text: qsTr("Appearance") + "  Ctrl+Shift+L"
                onClicked: tabs.showAppearance(appearanceButton)
            }
            IconButton {
                id: moreButton
                objectName: "more"
                focusPolicy: Qt.TabFocus
                property Menu menu: null
                glyph: "\uf142"
                text: qsTr("More")
                onClicked: {
                    if (!menu) menu = moreMenu.createObject(moreButton)
                    menu.open()
                }
                component OverflowItem: MenuEntry {
                    splitShortcut: true
                    height: visible ? implicitHeight : 0
                    enabled: visible && (action ? action.enabled : !backend.busy)
                }
                Component {
                    id: moreMenu
                    Menu {
                        id: more
                        // Let the overflow menu release keyboard focus before opening the next one.
                        property bool showAppearance: false
                        onClosed: {
                            if (showAppearance) tabs.showAppearance(moreButton)
                            showAppearance = false
                        }
                        y: moreButton.height
                        x: moreButton.width - width
                        width: Math.min(win.width - 20, Math.max(220, implicitWidth))
                        font.pixelSize: theme.textSize
                        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
                        // Stays below the bar in short windows; the Material list scrolls past this height.
                        height: Math.min(implicitHeight, win.height - bar.height - 8)
                        Material.roundedScale: theme.radius
                        // Instantiator objects go first, so the tab list sits above the actions.
                        // Only while shown, so other tabs' menus do not rebuild as tabs open.
                        Instantiator {
                            model: more.visible && bar.compact && tabs.count > 1 ? tabs.pages : []
                            delegate: MenuEntry {
                                required property var modelData
                                text: modelData.loaded ? modelData.caption : modelData.starting ? qsTr("Opening…") : qsTr("Home")
                                font.bold: modelData === tabs.current
                                enabled: tabs.available
                                onTriggered: tabs.activate(modelData)
                            }
                            onObjectAdded: (index, object) => more.insertItem(index, object)
                            onObjectRemoved: (index, object) => more.removeItem(object)
                        }
                        MenuSeparator { visible: bar.compact && tabs.count > 1; height: visible ? implicitHeight : 0 }
                        OverflowItem {
                            visible: bar.compact && !bar.bare
                            action: openAction
                        }
                        OverflowItem {
                            visible: !bar.bare
                            text: qsTr("New") + "  Ctrl+N"
                            onTriggered: tabs.newFile()
                        }
                        OverflowItem {
                            visible: bar.compact || tabs.count === 1
                            text: qsTr("New tab") + "  Ctrl+T"
                            onTriggered: tabs.addPage()
                        }
                        OverflowItem { action: filesAction; visible: win.loaded }
                        OverflowItem { action: outlineAction; visible: bar.compact && !win.editing && backend.outline.length > 0 }
                        OverflowItem { action: findAction; visible: bar.compact && win.loaded }
                        OverflowItem { objectName: "moreWrap"; action: wrapAction; visible: bar.compact && win.canWrap }
                        OverflowItem {
                            objectName: "moreSourceMode"
                            visible: bar.compact && win.editing && backend.markdown
                            checkable: true
                            checked: !win.editorLive
                            text: (win.editorLive ? qsTr("Plain source") : qsTr("Live preview")) + "  Ctrl+U"
                            onTriggered: {
                                win.toggleSource()
                                checked = Qt.binding(() => !win.editorLive)
                            }
                        }
                        OverflowItem { action: immersiveAction; visible: win.loaded && !win.editing }
                        OverflowItem { action: favoriteAction; visible: backend.path !== "" }
                        OverflowItem {
                            visible: bar.compact
                            objectName: "moreAppearance"
                            text: qsTr("Appearance") + "  Ctrl+Shift+L"
                            onTriggered: more.showAppearance = true
                        }
                        OverflowItem {
                            text: qsTr("Shortcuts") + "  F1"
                            onTriggered: help.open()
                        }
                    }
                }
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
                function onTextChanged() { if (!editor.item?.restyling) search.stale = true }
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
            function refresh(index = 0) {
                stale = false
                matches = backend.matches(win.field.textDocument, query.text)
                current = Math.min(Math.max(0, index), matches.length - 1)
                if (!matches.length) win.field.deselect()
                else step(0)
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
                if (win.editing) editor.item.ensureVisible(win.field.cursorRectangle)
                else page.scrollTo(body.y + body.positionToRectangle(pos).y - page.height / 3)
                win.revealColumn(pos)
            }
            TextField {
                id: query
                objectName: "query"
                Layout.fillWidth: true
                Layout.minimumWidth: 60
                Layout.preferredHeight: bar.height - 10
                leftPadding: 10
                rightPadding: 10
                topPadding: 0
                bottomPadding: 0
                verticalAlignment: TextInput.AlignVCenter
                font.pixelSize: theme.textSize + 1
                // Avoid Material's floating placeholder, which sits on the top border of a compact box.
                readonly property string hint: qsTr("Find in document")
                Accessible.name: hint
                Label {
                    x: query.leftPadding
                    width: query.width - query.leftPadding - query.rightPadding
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !query.text && !query.inputMethodComposing
                    text: query.hint
                    font: query.font
                    color: Qt.alpha(theme.foreground, 0.75)
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }
                background: Rectangle {
                    color: win.surface
                    border.color: query.activeFocus ? theme.accent : theme.colors.selection
                    border.width: 1
                    radius: theme.radius
                }
                onTextEdited: search.refresh()
                Keys.onEscapePressed: search.close()
                Keys.onReturnPressed: event => search.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                Keys.onEnterPressed: event => search.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
            }
            Label {
                objectName: "searchCount"
                visible: query.text.length > 0
                text: search.stale ? "…" : (search.current + 1) + " / " + search.matches.length
                color: search.matches.length ? theme.foreground : theme.colors.red
            }
            IconButton {
                glyph: "\uf106"
                text: qsTr("Previous match") + "  Shift+Enter"
                enabled: search.stale || search.matches.length > 0
                focusPolicy: Qt.NoFocus
                onClicked: search.step(-1)
            }
            IconButton {
                glyph: "\uf107"
                text: qsTr("Next match") + "  Enter"
                enabled: search.stale || search.matches.length > 0
                focusPolicy: Qt.NoFocus
                onClicked: search.step(1)
            }
            IconButton {
                glyph: "\uf00d"
                text: qsTr("Close") + "  Esc"
                onClicked: search.close()
            }
        }
        Popup {
            id: outline
            objectName: "outline"
            x: 10
            y: bar.height
            width: Math.min(280, win.width - 20)
            height: Math.min(win.height - bar.height - 12, headings.contentHeight + 2 * padding)
            padding: 6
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
                    height: Math.max(28, theme.textSize + 12)
                    topPadding: 0
                    bottomPadding: 0
                    leftPadding: 8 + (modelData.level - 1) * 12
                    rightPadding: 8
                    highlighted: ListView.isCurrentItem
                    Accessible.name: modelData.title
                    contentItem: Label {
                        textFormat: Text.PlainText
                        text: entry.modelData.title
                        font.pixelSize: theme.textSize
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
            bandSnapper: (top, bottom) => {
                if (body.contentHeight <= 0) return Qt.point(top, bottom)
                const s = backend.snapBand(body.textDocument, top - body.y, bottom - body.y)
                return Qt.point(s.x + body.y, s.y + body.y)
            }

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
                    height: Math.max(32, theme.textSize + 16)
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
                    font.hintingPreference: Font.PreferNoHinting
                    padding: 10
                    Rectangle { anchors.fill: parent; z: -1; color: win.surface; radius: theme.radius }
                }
            }
            // Clipped buffer band managed by SmoothPage: prevents per-frame TextEdit rebuilds.
            Item {
                id: band
                width: page.contentWidth
                height: page.bandHeight
                y: page.bandY
                clip: true
                Item {
                    id: sheet
                    width: band.width
                    height: page.contentHeight
                    y: -band.y
                    // Code boxes go under the text and its selection.
                    Repeater {
                        model: ListModel { id: codeBoxes }
                        delegate: Rectangle {
                            required property real y0
                            required property real y1
                            objectName: "codeBox"
                            z: -1
                            x: body.x
                            y: body.y + y0
                            width: body.width
                            height: y1 - y0
                            color: win.surface
                        }
                    }
                }
            }
            TextEdit {
                id: body
                parent: sheet
                objectName: "body"
                x: wrapMode === TextEdit.NoWrap ? 16 : Math.round(Math.max(16, (page.width - width) / 2))
                y: metadata.visible ? metadata.y + metadata.height + 12 : 30
                readonly property int textSize: Math.max(11, theme.textSize + (win.sourceView ? 3 : 5) + win.zoom)
                readonly property real columnWidth: win.columnWidth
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
                renderType: TextEdit.NativeRendering
                font.family: win.sourceView ? "monospace" : Qt.application.font.family
                font.hintingPreference: Font.PreferNoHinting
                color: theme.foreground
                selectionColor: theme.colors.selection
                selectedTextColor: theme.foreground
                // Only what lies in the band; it moves a screen at a time, not on every scroll step.
                function placeOverlays() {
                    const found = contentHeight > 0 && width > 0 ? backend.overlays(textDocument, band.y - y, band.y + band.height - y) : {}
                    // Update rows in place, so the delegates move with the band instead of being made again.
                    for (const [rows, items] of [[quoteBars, found.quotes], [codeBoxes, found.codes], [codeHeaders, found.headers]]) {
                        const list = items || []
                        while (rows.count > list.length) rows.remove(rows.count - 1)
                        list.forEach((item, i) => i < rows.count ? rows.set(i, item) : rows.append(item))
                    }
                }
                function syncOverlays() { if (!page.syncBand(true)) placeOverlays() }
                onContentHeightChanged: syncOverlays()
                onWidthChanged: syncOverlays()
                onYChanged: syncOverlays()
                Connections {
                    target: page
                    function onBandChanged() { body.placeOverlays() }
                }
                property int copiedPosition: -1
                Timer { id: copiedTimer; interval: 1200; onTriggered: body.copiedPosition = -1 }
                Connections {
                    target: backend
                    function onIndexed() {
                        body.copiedPosition = -1
                        copiedTimer.stop()
                        body.placeOverlays()
                    }
                }
                Repeater {
                    model: ListModel { id: quoteBars }
                    delegate: Rectangle {
                        required property real y0
                        required property real y1
                        objectName: "quoteBar"
                        width: 3
                        y: y0
                        height: y1 - y0
                        color: Qt.alpha(theme.accent, 0.6)
                    }
                }
                Repeater {
                    model: ListModel { id: codeHeaders }
                    delegate: Rectangle {
                        id: header
                        required property real y0
                        required property string language
                        required property int position
                        width: body.width
                        height: 31
                        y: y0
                        color: win.surface
                        Label {
                            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                            width: parent.width - 64
                            textFormat: Text.PlainText
                            text: header.language || qsTr("Code")
                            elide: Text.ElideRight
                            color: theme.accent
                            font.pixelSize: theme.textSize
                            font.family: "monospace"
                        }
                        IconButton {
                            objectName: "copyCode"
                            anchors.right: parent.right
                            height: parent.height
                            glyph: body.copiedPosition === header.position ? "\uf00c" : "\uf0c5"
                            text: qsTr("Copy code")
                            onClicked: {
                                backend.copyCode(body.textDocument, header.position)
                                body.copiedPosition = header.position
                                copiedTimer.restart()
                            }
                        }
                    }
                }
                TapHandler {
                    onPressedChanged: if (pressed) page.stopGlide()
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
        Loader {
            id: home
            anchors.centerIn: page
            width: Math.min(640, page.width - 44)
            height: Math.min(580, page.height - 44)
            visible: !win.loaded && !win.starting
            active: visible
            sourceComponent: Home {
                onChosen: entry => win.chooseEntry(entry)
                onAddFolder: win.addFolder()
                onOpenFile: openAction.trigger()
                onNewFile: tabs.newFile()
            }
        }
        Loader {
            id: editor
            anchors.fill: page
            active: false
            visible: win.editing
            sourceComponent: Editor {
                backend: win.backend
                zoom: win.zoom
                columnWidth: win.columnWidth
                searching: search.visible
                sourceWrap: win.sourceWrap
                live: backend.markdown && win.editorLive
                surface: win.surface
            }
        }
        Timer { id: saved; interval: 1200 }
        Label {
            objectName: "saveFeedback"
            anchors { bottom: parent.bottom; bottomMargin: 12; horizontalCenter: parent.horizontalCenter }
            visible: saved.running && !backend.modified
            text: qsTr("Saved")
            padding: 8
            background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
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
            IconButton {
                anchors { right: parent.right; top: parent.top; margins: 8 }
                glyph: "\uf00d"
                text: qsTr("Close") + "  Esc"
                background: Rectangle { color: theme.background; radius: theme.radius }
                onClicked: lightbox.close()
            }
        }
    }
    Panel {
        id: quick
        objectName: "quickOpen"
        implicitWidth: 540
        // Size from the unfiltered list so typing a filter never makes the popup jump.
        readonly property int sectionCount: (library.entries.some(e => e.favorite) ? 1 : 0)
                                          + (library.entries.some(e => !e.favorite) ? 1 : 0)
        readonly property bool narrowList: Math.min(implicitWidth, maxWidth) - 2 * padding - 10 < 440
        readonly property real rowHeight: narrowList
            ? Math.max(40, (theme.textSize + 1) * 1.45 + Math.max(10, theme.textSize - 1) * 1.45 + 10)
            : Math.max(40, theme.textSize + 24)
        implicitHeight: Math.min(420, Math.max(190, 2 * padding + Math.max(34, theme.textSize + 18) + 6
                                               + sectionCount * Math.max(28, theme.textSize + 12)
                                               + library.entries.length * rowHeight + 12))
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
        Shortcut { sequence: "Ctrl+Shift+D"; enabled: quick.opened; onActivated: win.addFolder() }
        onOpened: recent.item.start()
    }
    Panel {
        id: unsaved
        objectName: "unsaved"
        padding: 14
        // Leave room for the title, filename and up to three rows of actions.
        font.pixelSize: Math.max(1, Math.min(theme.textSize, Math.floor(maxHeight / 10)))
        property var action
        property var continuation: null
        // Focus starts on Save, never Discard: a stray key press can't throw edits away; Esc cancels.
        onOpened: confirmSave.forceActiveFocus(Qt.TabFocusReason)
        onClosed: {
            const next = continuation
            continuation = null
            if (next) next()
        }
        contentItem: ColumnLayout {
            spacing: 6
            Label { Layout.fillWidth: true; text: qsTr("Save changes?"); font.bold: true; wrapMode: Text.Wrap }
            Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: backend.name
                elide: Text.ElideMiddle
            }
            GridLayout {
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: 6
                columnSpacing: 6
                rowSpacing: 4
                readonly property real pairWidth: cancel.implicitWidth + discard.implicitWidth + columnSpacing
                readonly property real room: unsaved.maxWidth - unsaved.leftPadding - unsaved.rightPadding
                columns: pairWidth + columnSpacing + confirmSave.implicitWidth <= room ? 3 : pairWidth <= room ? 2 : 1
                Button {
                    id: cancel
                    objectName: "cancel"
                    text: qsTr("Cancel")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: unsaved.close()
                }
                Button {
                    id: discard
                    objectName: "discard"
                    text: qsTr("Discard")
                    flat: true
                    Material.foreground: theme.colors.red
                    Material.roundedScale: theme.radius
                    onClicked: { unsaved.continuation = unsaved.action; unsaved.close() }
                }
                PrimaryButton {
                    id: confirmSave
                    objectName: "confirmSave"
                    Layout.columnSpan: parent.columns === 2 ? 2 : 1
                    Layout.fillWidth: parent.columns < 3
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
        onOpened: errorOk.forceActiveFocus(Qt.TabFocusReason)
        contentItem: ColumnLayout {
            spacing: 12
            ScrollView {
                id: errorScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Set by hand: the default follows contentWidth, which follows our width.
                implicitWidth: Math.min(message.implicitWidth, 32 * error.font.pixelSize)
                implicitHeight: message.implicitHeight
                contentWidth: availableWidth
                Label { id: message; width: errorScroll.availableWidth; textFormat: Text.PlainText; wrapMode: Text.Wrap }
            }
            PrimaryButton {
                id: errorOk
                Layout.alignment: Qt.AlignRight
                text: qsTr("OK")
                onClicked: error.close()
            }
        }
    }
    Panel {
        id: help
        objectName: "help"
        Shortcut { sequences: showHelp.sequences; enabled: help.opened; onActivated: help.close() }
        readonly property bool reading: win.loaded && !win.editing
        // Only what works in this tab right now; the home page has no document group.
        // Each heading spans both columns of the shortcut grid.
        readonly property var rows: !visible ? [] : [
            [qsTr("Files"), [
                ["Ctrl+N / " + openAction.keys, qsTr("New") + " / " + openAction.label],
                [filesAction.keys, filesAction.label],
                backend.path ? [favoriteAction.keys + " / Ctrl+Shift+D", favoriteAction.label + " / " + qsTr("Favorite folder")]
                             : ["Ctrl+Shift+D", qsTr("Favorite folder")],
                ...(win.loaded ? [["Ctrl+S / Ctrl+Shift+S", qsTr("Save") + " / " + qsTr("Save as")]] : [])
            ]],
            [qsTr("Tabs"), [
                ["Ctrl+T / Ctrl+W", qsTr("New tab") + " / " + qsTr("Close tab")],
                ["Ctrl+Tab / +Shift", qsTr("Next / previous tab")],
                ["Ctrl+1 … 9", qsTr("Switch tab")]
            ]],
            ...(!reading ? [] : [[qsTr("Read"), [
                ["Ctrl+E", qsTr("Edit source")],
                ...(backend.markdown ? [["Ctrl+U", qsTr("View source")]] : []),
                ...(backend.outline.length > 0 ? [[outlineAction.keys, outlineAction.label]] : []),
                [findAction.keys, findAction.label],
                ...(win.canWrap ? [[wrapAction.keys, wrapAction.label]] : []),
                [immersiveAction.keys, immersiveAction.label],
                ["J / K · ↓ / ↑", qsTr("Scroll")],
                ["Space · PgUp / PgDn", qsTr("Turn page")],
                ["Home / End", qsTr("Start / end")]
            ]]]),
            ...(!win.editing ? [] : [[qsTr("Editing"), [
                ["Ctrl+E", qsTr("Read")],
                ...(backend.markdown ? [["Ctrl+U", qsTr("Live preview") + " / " + qsTr("Plain source")]] : []),
                ["Ctrl+Z / Ctrl+Shift+Z", qsTr("Undo / redo")],
                ...(backend.markdown ? [["Ctrl+B / I / K / `", qsTr("Bold, italic, link, code")]] : []),
                [findAction.keys, findAction.label],
                ...(win.canWrap ? [[wrapAction.keys, wrapAction.label]] : [])
            ]]]),
            [qsTr("General"), [
                ["Ctrl+Shift+L", qsTr("Appearance")],
                ...(win.loaded ? [["Ctrl + / − / 0", qsTr("Text size")]] : []),
                [reading ? "F1 · ? · Ctrl+?" : "F1 · Ctrl+?", qsTr("Shortcuts")],
                ["Ctrl+Q", qsTr("Quit")]
            ]]
        ].reduce((cells, g) => cells.concat({text: g[0], head: true},
                                            ...g[1].map(row => [{text: row[0], key: true}, {text: row[1]}])), [])
        contentItem: ScrollView {
            id: helpScroll
            implicitWidth: Math.max(320, helpKeys.implicitWidth)
            implicitHeight: helpKeys.implicitHeight
            contentWidth: availableWidth
            focus: true
            Keys.onUpPressed: ScrollBar.vertical.decrease()
            Keys.onDownPressed: ScrollBar.vertical.increase()
            GridLayout {
                id: helpKeys
                width: helpScroll.availableWidth
                // Narrow windows stack each description under its keys.
                columns: help.maxWidth - 2 * help.padding >= 28 * help.font.pixelSize ? 2 : 1
                columnSpacing: 20
                rowSpacing: 4
                Repeater {
                    model: help.rows
                    delegate: Label {
                        required property var modelData
                        required property int index
                        Layout.columnSpan: modelData.head ? helpKeys.columns : 1
                        Layout.topMargin: modelData.head && index > 0 ? 8 : 0
                        Layout.leftMargin: helpKeys.columns === 1 && !modelData.head && !modelData.key ? 16 : 0
                        Layout.fillWidth: !modelData.key || helpKeys.columns === 1
                        text: modelData.text
                        font.bold: !!modelData.head
                        color: modelData.key ? theme.accent : theme.foreground
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
