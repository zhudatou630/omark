import QtQuick
import QtQuick.Controls

Flickable {
    id: page
    readonly property bool scrolling: wheel.active || glide.running
    property real bandY: 0
    property real bandHeight: Math.ceil(height * 2.2)
    property real bandTop: 0
    property real bandBottom: 0
    property var bandSnapper: null
    signal bandChanged()
    onVisibleChanged: if (!visible) glide.stop()
    onContentYChanged: syncBand(false)
    onContentHeightChanged: syncBand(false)
    onHeightChanged: syncBand(true)

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    acceptedButtons: Qt.NoButton
    ScrollBar.vertical: ScrollBar {
        active: pressed || hovered || page.movingVertically || page.scrolling
        onPressedChanged: if (pressed) glide.stop()
    }

    // Keep a clipped window around the viewport with hysteresis, directional lookahead and
    // block-snapped bounds so QQuickTextEdit never rebuilds on scroll frames inside the band.
    function syncBand(force: bool): bool {
        const h = height
        if (h <= 0) return false
        const span = Math.ceil(h * 2.2)
        const margin = Math.min(96, h * 0.15)
        const y = contentY
        if (!force && bandBottom > bandTop
                && (y >= bandTop + margin || bandTop <= 0)
                && (y + h <= bandBottom - margin || bandBottom >= contentHeight))
            return false
        const maxBand = Math.max(0, contentHeight - span)
        let target
        if (!force && y + h > bandBottom - margin && y < bandBottom)
            target = y - h * 0.3
        else if (!force && y < bandTop + margin && y + h > bandTop)
            target = y - h * 0.9
        else
            target = y - (span - h) / 2
        const rawTop = Math.max(0, Math.min(Math.round(target), maxBand))
        const rawBottom = Math.min(Math.max(contentHeight, span), rawTop + span)
        bandTop = rawTop
        bandBottom = rawBottom
        let top = rawTop
        let bottom = rawBottom
        if (bandSnapper) {
            const snapped = bandSnapper(top, bottom)
            top = snapped.x
            bottom = snapped.y
        }
        const nextH = Math.max(1, bottom - top)
        if (top !== bandY || nextH !== bandHeight) {
            bandY = top
            bandHeight = nextH
            bandChanged()
            return true
        }
        return false
    }
    function stopGlide() { glide.stop() }
    function bounded(y: real): real {
        return Math.max(0, Math.min(y, contentHeight - height))
    }
    function scrollTo(y: real) {
        glide.stop()
        cancelFlick()
        contentY = bounded(y)
    }
    function scrollBy(dy: real) {
        cancelFlick()
        const carry = glide.running && (glide.goal - contentY) * dy > 0
        glide.goal = bounded((carry ? glide.goal : contentY) + dy)
        // Move on the input event itself, then ease out the remaining distance.
        contentY = bounded(contentY + dy / 6)
        if (!glide.running && glide.goal !== contentY)
            glide.start()
    }
    // Follow one moving target instead of restarting an animation on every tick.
    FrameAnimation {
        id: glide
        property real goal
        onTriggered: {
            const remaining = page.bounded(goal) - page.contentY
            if (Math.abs(remaining) < 0.5)
                page.scrollTo(goal)
            else
                page.contentY += remaining * (1 - Math.exp(-Math.min(frameTime, 0.05) / 0.042))
        }
    }
    WheelHandler {
        id: wheel
        target: null
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            if (page.contentWidth > page.width && (event.angleDelta.x || event.pixelDelta.x || event.modifiers & Qt.ShiftModifier)) {
                const dx = event.pixelDelta.x || (event.angleDelta.x || event.angleDelta.y) * 0.8
                page.contentX = Math.max(0, Math.min(page.contentWidth - page.width, page.contentX - dx))
                if (!event.angleDelta.y || event.modifiers & Qt.ShiftModifier) return
            }
            // Wayland supplies pixel deltas even for a notched wheel. Only gestures have phases.
            if (event.phase !== Qt.NoScrollPhase || !event.angleDelta.y) {
                if (event.pixelDelta.y)
                    page.scrollTo(page.contentY - event.pixelDelta.y)
                return
            }
            page.scrollBy(-event.angleDelta.y / 120 * Application.styleHints.wheelScrollLines * 32)
        }
    }
}
