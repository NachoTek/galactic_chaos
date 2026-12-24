pragma Singleton
import QtQuick

// One real-time sample for all Views in the QML engine.
QtObject {
    id: clock
    property real seconds: Date.now() / 1000

    property Timer sampler: Timer {
        interval: 50
        repeat: true
        running: true
        onTriggered: clock.seconds = Date.now() / 1000
    }
}
