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
    onVisibleChanged: if (!visible) stopGlide()
    onContentYChanged: syncBand(false)
    onContentHeightChanged: syncBand(false)
    onHeightChanged: syncBand(true)

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    acceptedButtons: Qt.NoButton
    ScrollBar.vertical: ScrollBar {
        active: pressed || hovered || page.movingVertically || page.scrolling
        onPressedChanged: if (pressed) page.stopGlide()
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
    property real padVelocity: 0
    property double padLastTime: 0
    property real padPendingDy: 0

    function stopGlide() {
        glide.stop()
        padVelocity = 0
        padLastTime = 0
        padPendingDy = 0
    }
    function bounded(y: real): real {
        return Math.max(0, Math.min(y, contentHeight - height))
    }
    function scrollTo(y: real) {
        stopGlide()
        cancelFlick()
        contentY = bounded(y)
    }
    function stepContentY(dy: real) {
        glide.stop()
        cancelFlick()
        contentY = bounded(contentY - dy)
    }
    // Qt's Wayland backend keeps 1/12 px precision in angleDelta while error-diffusing
    // pixelDelta to integers; other backends carry native pixel deltas directly.
    property bool waylandScroll: Qt.platform.pluginName.startsWith("wayland") || Qt.platform.pluginName === "offscreen"
    function gestureDelta(pixel: real, angle: real): real {
        return waylandScroll ? (angle ? angle / 12 : pixel) : (pixel || angle / 12)
    }
    function scrollBy(dy: real) {
        cancelFlick()
        padVelocity = 0
        padLastTime = 0
        padPendingDy = 0
        const carry = glide.running && glide.tau === 0.042 && (glide.goal - contentY) * dy > 0
        glide.tau = 0.042
        glide.goal = bounded((carry ? glide.goal : contentY) + dy)
        // Move on the input event itself, then ease out the remaining distance.
        contentY = bounded(contentY + dy / 6)
        if (!glide.running && glide.goal !== contentY)
            glide.start()
    }
    function coast(velocity: real) {
        cancelFlick()
        const maxY = Math.max(0, contentHeight - height)
        if ((velocity < 0 && contentY <= 0) || (velocity > 0 && contentY >= maxY))
            return
        glide.tau = 0.30
        glide.goal = contentY + velocity * glide.tau
        if (!glide.running && Math.abs(glide.goal - contentY) >= 0.5)
            glide.start()
    }
    function padStep(phase: int, dy: real, now: double) {
        if (phase === Qt.ScrollBegin || phase === Qt.ScrollMomentum) {
            stopGlide()
            if (dy) stepContentY(dy)
            if (phase === Qt.ScrollBegin && dy) padLastTime = now
            return
        }
        if (phase === Qt.ScrollEnd) {
            if (!dy && !padLastTime) return
            const fresh = now >= padLastTime && now - padLastTime <= 80
            const reversed = (dy && padVelocity * (-dy) < 0)
                || (padPendingDy && padVelocity * (-padPendingDy) < 0)
            const v = fresh && !reversed ? padVelocity : 0
            stopGlide()
            if (dy) stepContentY(dy)
            if (Math.abs(v) >= 120) coast(v)
            return
        }
        if (!dy) return
        stepContentY(dy)
        if (phase !== Qt.ScrollUpdate) return
        if (padLastTime <= 0) {
            padLastTime = now
            return
        }
        const elapsed = now - padLastTime
        if (elapsed < 0 || elapsed > 80) {
            padVelocity = 0
            padPendingDy = 0
            padLastTime = now
            return
        }
        if (elapsed >= 2) {
            const inst = -(padPendingDy + dy) / (elapsed / 1000)
            padVelocity = padVelocity === 0 || padVelocity * inst < 0
                ? inst : padVelocity * 0.45 + inst * 0.55
            padVelocity = Math.max(-9000, Math.min(9000, padVelocity))
            padPendingDy = 0
            padLastTime = now
        } else {
            padPendingDy = padPendingDy * dy < 0 ? dy : padPendingDy + dy
        }
    }
    // Follow one moving target instead of restarting an animation on every tick.
    FrameAnimation {
        id: glide
        property real goal
        property real tau: 0.042
        onTriggered: {
            const maxY = Math.max(0, page.contentHeight - page.height)
            const remaining = goal - page.contentY
            if (Math.abs(remaining) < 0.5) {
                page.scrollTo(goal)
            } else {
                const next = page.bounded(page.contentY + remaining * (1 - Math.exp(-Math.min(frameTime, 0.05) / tau)))
                page.contentY = next
                if ((remaining < 0 && next <= 0) || (remaining > 0 && next >= maxY))
                    glide.stop()
            }
        }
    }
    WheelHandler {
        id: wheel
        target: null
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            const shift = !!(event.modifiers & Qt.ShiftModifier)
            const hasX = event.angleDelta.x || event.pixelDelta.x
            if (page.contentWidth > page.width && (hasX || shift)) {
                const dx = event.phase !== Qt.NoScrollPhase
                    ? page.gestureDelta(hasX ? event.pixelDelta.x : event.pixelDelta.y,
                                        hasX ? event.angleDelta.x : event.angleDelta.y)
                    : (event.pixelDelta.x || (event.angleDelta.x || event.angleDelta.y) * 0.8)
                if (dx)
                    page.contentX = Math.max(0, Math.min(page.contentWidth - page.width, page.contentX - dx))
                if (shift) {
                    page.stopGlide()
                    return
                }
                if (!event.angleDelta.y && !event.pixelDelta.y) {
                    if (event.phase === Qt.ScrollBegin || event.phase === Qt.ScrollEnd || event.phase === Qt.ScrollMomentum)
                        page.stopGlide()
                    return
                }
            }
            // Wayland supplies pixel deltas even for a notched wheel. Only gestures have phases.
            if (event.phase !== Qt.NoScrollPhase) {
                page.padStep(event.phase, page.gestureDelta(event.pixelDelta.y, event.angleDelta.y), Date.now())
                return
            }
            if (!event.angleDelta.y) {
                if (event.pixelDelta.y)
                    page.scrollTo(page.contentY - event.pixelDelta.y)
                return
            }
            page.scrollBy(-event.angleDelta.y / 120 * Application.styleHints.wheelScrollLines * 32)
        }
    }
}
