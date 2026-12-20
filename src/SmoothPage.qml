import QtQuick
import QtQuick.Controls

Flickable {
    id: page
    readonly property bool scrolling: wheel.active || glide.running
    onVisibleChanged: if (!visible) glide.stop()

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    acceptedButtons: Qt.NoButton
    ScrollBar.vertical: ScrollBar {
        active: pressed || hovered || page.movingVertically || page.scrolling
        onPressedChanged: if (pressed) glide.stop()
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
                page.contentY += remaining * (1 - Math.exp(-frameTime / 0.042))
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
