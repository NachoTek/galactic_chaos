import QtQuick

// TimelineOverlay — Single-window event timeline (#60).
//
// Opens on demand with T from the shortcut legend. Lists the ordered records
// from ViewerWorld's per-run event log (#59), filters them by event kind
// without touching the underlying log, seeks to an event or shortly before
// it through the exact-seek path (#58), and centers the View on an event's
// recorded location when its kind carries one.
Item {
    id: overlay

    objectName: "timelineOverlay"
    anchors.fill: parent
    z: 18

    property var world: null
    property var viewHost: null
    property bool open: false
    property bool keyboardEnabled: true
    property string kindFilter: "all"
    property int preEventLeadTicks: 1

    readonly property bool seedEntryOpen: viewHost ? viewHost.seedEntryOpen === true : false
    readonly property bool seekEntryOpen: viewHost ? viewHost.seekEntryOpen === true : false
    readonly property bool shortcutsEnabled: keyboardEnabled && !seedEntryOpen
                                             && !seekEntryOpen

    readonly property var allEvents: world && world.eventLog ? world.eventLog : []
    readonly property var gaps: world && world.eventLogGaps ? world.eventLogGaps : []
    readonly property string errorText: world && world.eventLogError
        ? String(world.eventLogError) : ""
    readonly property string logPath: world && world.eventLogPath
        ? String(world.eventLogPath) : ""

    // History is rebuilt only while the timeline is open. Updates arrive as
    // one list change per published batch; an append-only change is merged
    // incrementally into the cached history, kinds and filtered rows instead
    // of rescanning all events twice.
    property var availableKinds: []
    property var filterOptions: ["all"]
    property var filteredEvents: []
    property var historyEvents: []
    property string historyPath: ""
    property var seenKinds: ({})
    property bool historyReady: false

    Component.onCompleted: if (open) refreshHistory()
    onOpenChanged: if (open) refreshHistory()
    onWorldChanged: {
        historyEvents = []
        historyPath = ""
        seenKinds = ({})
        historyReady = false
        if (open)
            refreshHistory()
    }
    onKindFilterChanged: if (open) rebuildFiltered()

    Connections {
        target: overlay.world
        function onEventLogChanged() {
            if (overlay.open)
                overlay.refreshHistory()
        }
    }

    function eventIdentity(event) {
        if (!event)
            return ""
        if (event.sequence !== undefined && event.sequence !== null)
            return "s:" + String(event.sequence)
        if (event.sequenceText !== undefined && event.sequenceText !== null)
            return "s:" + String(event.sequenceText)
        return "k:" + String(event.kind) + ":" + String(event.tickText)
    }

    function filterEvents(events, kind) {
        var result = []
        if (!events)
            return result
        var want = kind === undefined || kind === null || kind === ""
            ? "all" : String(kind)
        for (var i = 0; i < events.length; ++i) {
            var event = events[i]
            if (!event)
                continue
            if (want !== "all" && String(event.kind) !== want)
                continue
            result.push(event)
        }
        return result
    }

    function collectKind(event, kinds, seen) {
        if (!event || event.kind === undefined || event.kind === null)
            return false
        var kind = String(event.kind)
        if (kind.length === 0 || seen[kind] === true)
            return false
        seen[kind] = true
        kinds.push(kind)
        return true
    }

    function rebuildFiltered() {
        filteredEvents = filterEvents(historyEvents, kindFilter)
    }

    function rebuildHistory(events, path) {
        var history = []
        var kinds = []
        var seen = ({})
        var filtered = []
        var want = kindFilter === undefined || kindFilter === null
                || kindFilter === "" ? "all" : String(kindFilter)
        if (events) {
            for (var i = 0; i < events.length; ++i) {
                var event = events[i]
                if (!event)
                    continue
                history.push(event)
                collectKind(event, kinds, seen)
                if (want === "all" || String(event.kind) === want)
                    filtered.push(event)
            }
        }
        historyEvents = history
        historyPath = path
        seenKinds = seen
        availableKinds = kinds
        filterOptions = ["all"].concat(kinds)
        filteredEvents = filtered
        historyReady = true
    }

    function appendHistory(events, oldLength) {
        var kinds = availableKinds.slice()
        var seen = seenKinds
        var addedKinds = false
        var appended = []
        var want = kindFilter === undefined || kindFilter === null
                || kindFilter === "" ? "all" : String(kindFilter)
        var additions = []
        for (var i = oldLength; i < events.length; ++i) {
            var event = events[i]
            if (!event)
                continue
            additions.push(event)
            if (collectKind(event, kinds, seen))
                addedKinds = true
            if (want === "all" || String(event.kind) === want)
                appended.push(event)
        }
        if (additions.length > 0)
            historyEvents = historyEvents.concat(additions)
        if (addedKinds) {
            availableKinds = kinds
            filterOptions = ["all"].concat(kinds)
        }
        if (appended.length > 0)
            filteredEvents = filteredEvents.concat(appended)
    }

    function refreshHistory() {
        var events = allEvents ? allEvents : []
        var path = logPath
        var oldLength = historyEvents.length
        // An empty path (failed log output) cannot identify which run the
        // cached history belongs to, so only a real per-run file path may
        // take the incremental append path.
        var isAppend = historyReady
            && path.length > 0
            && path === historyPath
            && events.length > oldLength
            && (oldLength === 0
                || eventIdentity(historyEvents[oldLength - 1])
                   === eventIdentity(events[oldLength - 1]))
        if (isAppend) {
            appendHistory(events, oldLength)
            return
        }
        if (historyReady && path === historyPath
                && events.length === oldLength
                && oldLength === 0)
            return
        rebuildHistory(events, path)
    }

    function setKindFilter(kind) {
        kindFilter = kind === undefined || kind === null || kind === ""
                || kind === "all" ? "all" : String(kind)
    }

    function toggleOpen() {
        open = !open
    }

    function show() {
        open = true
    }

    function close() {
        open = false
    }

    function hasLocation(event) {
        if (!event || event.type === "gap")
            return false
        var x = Number(event.x)
        var y = Number(event.y)
        if (!isFinite(x) || !isFinite(y))
            return false
        if (typeof event.hasLocation === "boolean")
            return event.hasLocation === true
        // Bare event dictionaries from older records follow EventKind
        // semantics: these kinds carry no World location.
        var kind = String(event.kind || "")
        if (kind === "tick-advanced" || kind === "cycle-phase-changed"
                || kind === "dust-depleted" || kind === "endgame-reached")
            return false
        return true
    }

    function centerOnEvent(event) {
        if (!viewHost || !hasLocation(event))
            return false
        var x = Number(event.x)
        var y = Number(event.y)
        if (!isFinite(x) || !isFinite(y))
            return false
        // An explicit Center is a manual camera override: release object
        // follow first so a later publish cannot pull the View away again.
        if (world && typeof world.setObjectFollow === "function")
            world.setObjectFollow(false)
        if (viewHost.stopResetAnimation)
            viewHost.stopResetAnimation()
        viewHost.centerX = x
        viewHost.centerY = y
        return true
    }

    function subtractDecimal(text, amount) {
        if (typeof text !== "string" || text.length === 0)
            return ""
        for (var c = 0; c < text.length; ++c) {
            if (text.charCodeAt(c) < 48 || text.charCodeAt(c) > 57)
                return ""
        }
        var digits = []
        for (var d = 0; d < text.length; ++d)
            digits.push(text.charCodeAt(d) - 48)
        var borrow = Math.max(0, Math.floor(Number(amount) || 0))
        var index = digits.length - 1
        while (borrow > 0 && index >= 0) {
            var part = borrow % 10
            borrow = Math.floor(borrow / 10)
            var digit = digits[index] - part
            if (digit < 0) {
                digit += 10
                borrow += 1
            }
            digits[index] = digit
            index -= 1
        }
        if (borrow > 0)
            return "0"
        var result = ""
        var leading = true
        for (var i = 0; i < digits.length; ++i) {
            if (leading && digits[i] === 0 && i < digits.length - 1)
                continue
            leading = false
            result += String(digits[i])
        }
        return result.length > 0 ? result : "0"
    }

    function preEventTickText(event) {
        var text = tickTextOf(event)
        if (text.length === 0)
            return ""
        return subtractDecimal(text, preEventLeadTicks)
    }

    function preEventTick(event) {
        var text = preEventTickText(event)
        return text.length > 0 ? Number(text) : NaN
    }

    function requestSeekTick(tickText) {
        if (!world || !tickText || String(tickText).length === 0)
            return false
        if (typeof world.seekFromText === "function")
            return world.seekFromText(String(tickText)) === true
        if (typeof world.seekToTick === "function")
            return world.seekToTick(Number(tickText)) === true
        return false
    }

    function seekToEvent(event) {
        return requestSeekTick(tickTextOf(event))
    }

    function seekBeforeEvent(event) {
        return requestSeekTick(preEventTickText(event))
    }

    function tickTextOf(event) {
        if (!event)
            return ""
        if (event.tickText !== undefined && event.tickText !== null
                && String(event.tickText).length > 0)
            return String(event.tickText)
        if (event.tick !== undefined && event.tick !== null)
            return String(event.tick)
        return ""
    }

    function formatElapsed(seconds) {
        var value = Number(seconds)
        if (!isFinite(value))
            return "—"
        return value.toFixed(6) + " s"
    }

    function formatCoordinate(value) {
        var number = Number(value)
        if (!isFinite(number))
            return "—"
        return number.toFixed(1)
    }

    function formatGapLine(gap) {
        if (!gap)
            return ""
        var missing = gap.missingCountText !== undefined && gap.missingCountText !== null
                ? String(gap.missingCountText) : String(gap.missingCount)
        var from = gap.fromSequenceText !== undefined && gap.fromSequenceText !== null
                ? String(gap.fromSequenceText) : String(gap.fromSequence)
        var to = gap.toSequenceText !== undefined && gap.toSequenceText !== null
                ? String(gap.toSequenceText) : String(gap.toSequence)
        var tick = gap.tickText !== undefined && gap.tickText !== null
                ? String(gap.tickText) : String(gap.tick)
        var elapsed = gap.elapsedText !== undefined && gap.elapsedText !== null
                ? String(gap.elapsedText) : Number(gap.elapsedSeconds).toFixed(6)
        return "Gap: " + missing + " events missing (seq " + from + "–" + to
                + ") · elapsed " + elapsed + " s · tick " + tick
    }

    function formatEventLine(event) {
        if (!event)
            return ""
        var parts = []
        parts.push("elapsed " + formatElapsed(event.elapsedSeconds)
                   + " · tick " + tickTextOf(event))
        parts.push(String(event.kind || "unknown"))
        if (event.hasObjectId === true) {
            var idText = event.objectIdText !== undefined && event.objectIdText !== null
                    ? String(event.objectIdText) : String(event.objectId)
            parts.push("object " + idText)
        }
        if (hasLocation(event)) {
            parts.push("at (" + formatCoordinate(event.x) + ", "
                       + formatCoordinate(event.y) + ")")
        }
        if (event.details && event.details.phaseName)
            parts.push("phase " + String(event.details.phaseName))
        return parts.join(" · ")
    }

    Rectangle {
        objectName: "timelinePanel"
        visible: overlay.open
        anchors.centerIn: parent
        width: Math.min(overlay.width - 24, 600)
        height: Math.min(overlay.height - 24, 420)
        radius: 5
        color: "#ee0a1220"
        border.color: "#2b4a6f"
        z: 19

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onPressed: function(mouse) { mouse.accepted = true }
        }

        Column {
            id: headerColumn
            x: 10
            y: 8
            width: parent.width - 20
            spacing: 4

            Text {
                objectName: "timelineTitle"
                width: parent.width
                color: "#9fc2e8"
                font.pixelSize: 12
                font.bold: true
                text: "Event timeline · " + overlay.filteredEvents.length
                      + " / " + overlay.allEvents.length + " events"
            }

            Text {
                objectName: "timelineHint"
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#5f7d9c"
                font.pixelSize: 10
                text: "T or Esc close · filter by kind · event actions seek paused"
            }

            Text {
                objectName: "timelineError"
                visible: overlay.errorText.length > 0
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#ff8d8d"
                font.pixelSize: 10
                text: "Event log error: " + overlay.errorText
            }

            Rectangle {
                id: gapsSection
                objectName: "timelineGapsSection"
                visible: overlay.gaps.length > 0
                width: parent.width
                height: gapColumn.implicitHeight + 8
                radius: 3
                color: "#241014"
                border.color: "#8a4a4a"

                Column {
                    id: gapColumn
                    x: 6
                    y: 4
                    width: parent.width - 12
                    spacing: 2

                    Repeater {
                        model: overlay.gaps
                        Text {
                            required property var modelData
                            objectName: "timelineGapText"
                            width: gapColumn.width
                            wrapMode: Text.WordWrap
                            color: "#ffb4b4"
                            font.pixelSize: 10
                            text: overlay.formatGapLine(modelData)
                        }
                    }
                }
            }

            Flow {
                id: filterFlow
                objectName: "timelineFilters"
                width: parent.width
                spacing: 4
                height: childrenRect.height

                Repeater {
                    model: overlay.filterOptions
                    Rectangle {
                        required property string modelData
                        objectName: modelData === "all"
                                   ? "timelineFilter_all"
                                   : "timelineFilter_" + modelData
                        width: filterLabel.implicitWidth + 14
                        height: 22
                        radius: 3
                        color: overlay.kindFilter === modelData ? "#1c3b5c" : "#12233a"
                        border.color: overlay.kindFilter === modelData ? "#5f9bd0" : "#2b4a6f"

                        Text {
                            id: filterLabel
                            anchors.centerIn: parent
                            text: modelData === "all" ? "All" : modelData
                            color: "#d5e6ff"
                            font.pixelSize: 10
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: overlay.setKindFilter(modelData)
                        }
                    }
                }
            }
        }

        ListView {
            id: eventList
            objectName: "timelineEventList"
            anchors.top: headerColumn.bottom
            anchors.topMargin: 8
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 10
            clip: true
            spacing: 3
            model: overlay.filteredEvents

            delegate: Rectangle {
                required property var modelData
                objectName: "timelineEventRow"
                width: ListView.view.width
                height: rowColumn.implicitHeight + 8
                radius: 3
                color: "#0a1524"
                border.color: "#1d3350"

                Column {
                    id: rowColumn
                    x: 6
                    y: 4
                    width: parent.width - 12
                    spacing: 3

                    Text {
                        objectName: "timelineEventText"
                        width: parent.width
                        wrapMode: Text.WordWrap
                        color: "#d5e6ff"
                        font.pixelSize: 10
                        text: overlay.formatEventLine(modelData)
                    }

                    Row {
                        spacing: 4
                        height: 22

                        PanelButton {
                            objectName: "timelineEventSeek"
                            width: 56
                            height: 22
                            label: "Seek"
                            onClicked: overlay.seekToEvent(modelData)
                        }
                        PanelButton {
                            objectName: "timelineEventBefore"
                            width: 68
                            height: 22
                            label: "Before"
                            onClicked: overlay.seekBeforeEvent(modelData)
                        }
                        PanelButton {
                            objectName: "timelineEventCenter"
                            width: 64
                            height: 22
                            label: "Center"
                            enabled: overlay.hasLocation(modelData)
                            onClicked: {
                                if (enabled)
                                    overlay.centerOnEvent(modelData)
                            }
                        }
                    }
                }
            }
        }

        Text {
            objectName: "timelineEmptyText"
            visible: overlay.filteredEvents.length === 0
            anchors.centerIn: eventList
            color: "#6f8eae"
            font.pixelSize: 11
            text: overlay.allEvents.length === 0
                  ? "No recorded events yet."
                  : "No events of kind " + overlay.kindFilter + "."
        }
    }
}
