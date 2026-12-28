import QtQuick

// TimelineOverlay — Single-window event timeline (#60).
//
// Opens on demand with T from the shortcut legend. Lists the ordered records
// from ViewerWorld's per-run event log (#59), filters them by event kind
// without touching the underlying log, seeks to an event or shortly before
// it through the exact-seek path (#58), and centers the View on an event's
// recorded location when its kind carries one. Viewer Worlds omit routine
// individual Star formation, capture, fling and consumption from the event
// log by default; --record-routine-star-events opts in for the session. When
// routine rows are present (or recording was requested at startup) the
// timeline offers its "Show routine Star events" visibility filter, and a run
// launched with the flag shows those rows by default.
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
    property bool showRoutineStarEvents: world && world.recordRoutineStarEvents === true
    readonly property bool routineRecordingRequested:
        world && world.recordRoutineStarEvents === true
    property int preEventLeadTicks: 1

    readonly property bool seedEntryOpen: viewHost ? viewHost.seedEntryOpen === true : false
    readonly property bool seekEntryOpen: viewHost ? viewHost.seekEntryOpen === true : false
    readonly property bool shortcutsEnabled: keyboardEnabled && !seedEntryOpen
                                             && !seekEntryOpen

    readonly property var gaps: open && world ? world.eventLogGaps : []
    readonly property string errorText: open && world ? world.eventLogError : ""

    // Read only the new rows of this run. Hiding the panel suspends reads and
    // reopening catches up from the same offset, even if file output failed.
    property var availableKinds: []
    readonly property var filterOptions: ["all"].concat(availableKinds)
    property var historyEvents: []
    property int eventCount: 0
    property int routineEventCount: 0
    readonly property bool showRoutineControls:
        routineEventCount > 0 || routineRecordingRequested
    readonly property int hiddenRoutineEventCount:
        !showRoutineStarEvents && kindFilter === "all" ? routineEventCount : 0
    readonly property string hintText:
        "T or Esc close · filter by kind"
        + (showRoutineControls ? " · toggle routine Star events" : "")
        + " · event actions seek paused"
    property var historyRun: undefined
    property bool initialized: false

    ListModel {
        id: filteredRows
        dynamicRoles: true
    }

    Component.onCompleted: {
        initialized = true
        if (open)
            refreshHistory()
    }
    onOpenChanged: if (initialized && open) refreshHistory()
    onWorldChanged: {
        if (initialized) {
            resetHistory()
            if (open)
                refreshHistory()
        }
    }
    onKindFilterChanged: if (initialized) rebuildFiltered()
    onShowRoutineStarEventsChanged: if (initialized) rebuildFiltered()

    Connections {
        target: overlay.open ? overlay.world : null
        function onEventLogChanged() {
            overlay.refreshHistory()
        }
    }

    function resetHistory() {
        filteredRows.clear()
        historyEvents = []
        historyRun = undefined
        availableKinds = []
        eventCount = 0
        routineEventCount = 0
    }

    function isRoutineStarKind(kind) {
        var value = String(kind || "")
        return value === "star-formed" || value === "star-captured"
                || value === "star-flung" || value === "star-consumed"
    }

    function matchesFilter(event) {
        if (!event)
            return false
        var kind = String(event.kind || "")
        if (kindFilter !== "all")
            return kind === kindFilter
        return showRoutineStarEvents || !isRoutineStarKind(kind)
    }

    function appendIfMatching(event) {
        if (matchesFilter(event))
            filteredRows.append({eventRecord: event})
    }

    function toggleRoutineStarEvents() {
        showRoutineStarEvents = !showRoutineStarEvents
    }

    function routineStatusText() {
        if (showRoutineStarEvents)
            return "Routine Star events shown (formation, capture, fling, consumption)."
        if (kindFilter !== "all" && isRoutineStarKind(kindFilter))
            return "Showing explicit kind filter " + kindFilter
                    + " despite the default hide."
        if (hiddenRoutineEventCount > 0)
            return hiddenRoutineEventCount
                    + " routine Star events hidden (formation, capture, fling, consumption)."
        return "Routine Star events hidden (formation, capture, fling, consumption)."
    }

    function rebuildFiltered() {
        filteredRows.clear()
        for (var i = 0; i < historyEvents.length; ++i)
            appendIfMatching(historyEvents[i])
    }

    function refreshHistory() {
        if (!initialized || !world)
            return
        const run = world.eventLogRun
        if (run !== historyRun) {
            resetHistory()
            historyRun = run
        }
        const events = world.eventLogSince(eventCount)
        if (events.length === 0)
            return

        // Keep the ListView model stable. Inserting rows leaves existing
        // rows and their delegates in place as the active filter receives events.
        const kinds = availableKinds.slice()
        for (var i = 0; i < events.length; ++i) {
            const event = events[i]
            const kind = String(event.kind)
            if (kinds.indexOf(kind) < 0)
                kinds.push(kind)
            if (isRoutineStarKind(kind))
                routineEventCount += 1
            historyEvents.push(event)
            appendIfMatching(event)
        }
        if (availableKinds.length !== kinds.length)
            availableKinds = kinds
        eventCount = historyEvents.length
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
                text: "Event timeline · " + filteredRows.count
                      + " / " + overlay.eventCount + " events"
            }

            Text {
                objectName: "timelineHint"
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#5f7d9c"
                font.pixelSize: 10
                text: overlay.hintText
            }

            Row {
                id: routineRow
                objectName: "timelineRoutineRow"
                visible: overlay.showRoutineControls
                width: parent.width
                spacing: 8

                Rectangle {
                    id: routineToggle
                    objectName: "timelineRoutineStarToggle"
                    property bool checked: overlay.showRoutineStarEvents
                    width: routineToggleLabel.implicitWidth + 16
                    height: 22
                    radius: 3
                    color: checked ? "#1c3b5c" : "#12233a"
                    border.color: checked ? "#5f9bd0" : "#2b4a6f"

                    Text {
                        id: routineToggleLabel
                        objectName: "timelineRoutineStarToggleText"
                        anchors.centerIn: parent
                        text: (routineToggle.checked ? "☑ " : "☐ ")
                              + "Show routine Star events"
                        color: "#d5e6ff"
                        font.pixelSize: 10
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: overlay.toggleRoutineStarEvents()
                    }
                }

                Text {
                    objectName: "timelineRoutineStatus"
                    visible: overlay.showRoutineControls
                             && (overlay.showRoutineStarEvents
                                 || overlay.routineEventCount > 0)
                    width: parent.width - routineToggle.width - parent.spacing
                    wrapMode: Text.WordWrap
                    color: "#7f9fbe"
                    font.pixelSize: 10
                    text: overlay.routineStatusText()
                }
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
            model: filteredRows

            delegate: Rectangle {
                required property var eventRecord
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
                        text: overlay.formatEventLine(eventRecord)
                    }

                    Row {
                        spacing: 4
                        height: 22

                        PanelButton {
                            objectName: "timelineEventSeek"
                            width: 56
                            height: 22
                            label: "Seek"
                            onClicked: overlay.seekToEvent(eventRecord)
                        }
                        PanelButton {
                            objectName: "timelineEventBefore"
                            width: 68
                            height: 22
                            label: "Before"
                            onClicked: overlay.seekBeforeEvent(eventRecord)
                        }
                        PanelButton {
                            objectName: "timelineEventCenter"
                            width: 64
                            height: 22
                            label: "Center"
                            enabled: overlay.hasLocation(eventRecord)
                            onClicked: {
                                if (enabled)
                                    overlay.centerOnEvent(eventRecord)
                            }
                        }
                    }
                }
            }
        }

        Text {
            objectName: "timelineEmptyText"
            visible: filteredRows.count === 0
            anchors.centerIn: eventList
            color: "#6f8eae"
            font.pixelSize: 11
            text: {
                if (overlay.eventCount === 0)
                    return "No recorded events yet."
                if (overlay.kindFilter === "all")
                    return "No non-routine events. "
                            + overlay.hiddenRoutineEventCount
                            + " routine Star events hidden — enable"
                            + " Show routine Star events to see them."
                return "No events of kind " + overlay.kindFilter + "."
            }
        }
    }
}
