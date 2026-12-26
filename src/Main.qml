import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

ApplicationWindow {
    id: tabs
    width: 940
    height: 720
    minimumWidth: 340
    minimumHeight: 320
    visible: true
    color: theme.background
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    title: current && current.loaded ? current.caption + " — Omark" : "Omark"

    property var pages: []
    property Item current
    readonly property int count: pages.length
    readonly property int index: pages.indexOf(current)
    readonly property bool available: current && current.available
    property int zoom: 0
    property bool liveEdit: true

    Component { id: document; DocumentPage {} }
    Component.onCompleted: addPage()

    function activate(tab) {
        if (!tab || tab === current) return
        Qt.inputMethod.commit()
        if (current) current.leave()
        current = tab
        tab.resume()
    }
    function addPage() {
        const tab = document.createObject(contentItem, {backend: documents.create(), tabs: tabs})
        pages = pages.concat([tab])
        activate(tab)
        return tab
    }
    function emptyPage() {
        return current && !current.loaded && !current.backend.busy ? current : addPage()
    }
    function newFile() {
        const tab = emptyPage()
        tab.backend.newFile()
        tab.enterEditor()
    }
    function openPath(path: string) { openUrl(documents.localUrl(path)) }
    function openUrl(url: url) {
        const key = documents.canonical(url)
        const existing = key && pages.find(p => p.target === key || documents.canonicalPath(p.backend.path) === key)
        if (existing) {
            activate(existing)
            if (existing.backend.diskNotice && !existing.backend.busy) existing.backend.open(url)
            return
        }
        const tab = emptyPage()
        tab.target = key
        tab.backend.open(url)
    }
    function removePage(tab) {
        tab.remember()
        const at = pages.indexOf(tab)
        pages = pages.filter(p => p !== tab)
        if (!count) addPage()
        else if (current === tab) activate(pages[Math.min(at, count - 1)])
        const backend = tab.backend
        tab.destroy()
        documents.release(backend)
    }
    function closePage(tab) {
        if (!available || tab.backend.busy) return
        if (tab.backend.modified) activate(tab)
        tab.guard(() => removePage(tab))
    }
    onClosing: event => {
        Qt.inputMethod.commit()
        const dirty = pages.find(p => p.backend.modified)
        if (dirty) {
            event.accepted = false
            if (!available || dirty.backend.busy) return
            activate(dirty)
            dirty.guard(() => { removePage(dirty); tabs.close() })
            return
        }
        for (const tab of pages) tab.remember()
        event.accepted = true
    }

    readonly property var appearances: ({system: qsTr("Follow system"), light: qsTr("Light"), dark: qsTr("Dark")})
    readonly property var modes: Object.keys(appearances)
    function showAppearance(button) {
        appearance.popup(button, button.width - appearance.width, button.height)
    }
    Menu {
        id: appearance
        objectName: "appearanceMenu"
        width: Math.min(tabs.width - 20, Math.max(156, implicitWidth))
        font.pixelSize: theme.textSize
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        Repeater {
            model: tabs.modes
            delegate: MenuEntry {
                required property string modelData
                text: tabs.appearances[modelData]
                checkable: true
                autoExclusive: true
                checked: theme.mode === modelData
                onTriggered: theme.mode = modelData
            }
        }
    }
    Shortcut {
        sequence: "Ctrl+Shift+L"
        enabled: tabs.available
        onActivated: theme.mode = tabs.modes[(tabs.modes.indexOf(theme.mode) + 1) % tabs.modes.length]
    }
    Shortcut { sequence: "Ctrl+T"; enabled: tabs.available; onActivated: tabs.addPage() }
    Shortcut { sequence: "Ctrl+N"; enabled: tabs.available; onActivated: tabs.newFile() }
    Shortcut { sequence: "Ctrl+W"; enabled: tabs.available; onActivated: tabs.closePage(tabs.current) }
    Shortcut { sequence: "Ctrl+Q"; onActivated: tabs.close() }
    Shortcut { sequence: "Ctrl+Tab"; enabled: tabs.available; onActivated: tabs.activate(tabs.pages[(tabs.index + 1) % tabs.count]) }
    Shortcut { sequence: "Ctrl+Shift+Tab"; enabled: tabs.available; onActivated: tabs.activate(tabs.pages[(tabs.index + tabs.count - 1) % tabs.count]) }
    component TabKey: Shortcut {
        required property int digit
        sequence: "Ctrl+" + digit
        enabled: tabs.available
        onActivated: tabs.activate(tabs.pages[digit === 9 ? tabs.count - 1 : digit - 1])
    }
    TabKey { digit: 1 }
    TabKey { digit: 2 }
    TabKey { digit: 3 }
    TabKey { digit: 4 }
    TabKey { digit: 5 }
    TabKey { digit: 6 }
    TabKey { digit: 7 }
    TabKey { digit: 8 }
    TabKey { digit: 9 }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; onActivated: tabs.zoom = Math.min(12, tabs.zoom + 1) }
    Shortcut { sequence: "Ctrl+-"; onActivated: tabs.zoom = Math.max(-4, tabs.zoom - 1) }
    Shortcut { sequence: "Ctrl+0"; onActivated: tabs.zoom = 0 }

    TabStrip {
        parent: tabs.current ? tabs.current.tabHost : null
        anchors.fill: parent
        visible: tabs.count > 1
        manager: tabs
    }
}
