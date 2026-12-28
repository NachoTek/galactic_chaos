import QtQuick
import QtTest
import "../../runtime/viewer"

// Single-window event timeline (#60).
//
// The timeline opens on demand from the shortcut legend, lists recorded
// events with elapsed simulation time and exact tick, filters by event kind
// without touching the underlying log, seeks to an event or shortly before
// it, and centers the View only on events with a recorded location.
Item {
    id: testRoot
    width: 800
    height: 600

    SingleWindowView {
        id: view
        objectName: "singleWindowViewUnderTest"
        x: 0
        y: 0
        width: 640
        height: 480
        world: viewerWorld
    }

    Item {
        id: fakeHost
        width: 640
        height: 480
        property real zoom: 1.5
        property real centerX: 960
        property real centerY: 540
        property bool seedEntryOpen: false
        property bool seekEntryOpen: false
        property int resetStops: 0
        function stopResetAnimation() { resetStops += 1 }
    }

    QtObject {
        id: fakeWorld
        property var eventLog: []
        property int eventLogRun: 0
        property var historyReads: []
        function eventLogSince(offset) {
            historyReads.push(offset)
            return eventLog.slice(offset)
        }
        property var eventLogGaps: []
        property string eventLogError: ""
        property string eventLogPath: "/tmp/fake-timeline.jsonl"
        property bool paused: true
        property bool seeking: false
        property int tick: 0
        property var seekRequests: []
        function seekFromText(text) {
            seekRequests.push(String(text))
            paused = true
            return true
        }
        function seekToTick(target) {
            seekRequests.push(String(target))
            paused = true
            return true
        }
    }

    TimelineOverlay {
        id: fakeTimeline
        width: 640
        height: 480
        world: fakeWorld
        viewHost: fakeHost
        keyboardEnabled: false
    }

    TestCase {
        id: testCase
        name: "SingleWindowTimeline"
        when: windowShown

        function init() {
            if (viewerWorld.seeking)
                viewerWorld.cancelSeek()
            if (view.seekEntryOpen)
                view.closeSeekEntry()
            if (view.seedEntryOpen)
                view.closeSeedEntry()
            var timeline = findChild(view, "timelineOverlay")
            if (timeline)
                timeline.close()
            fakeTimeline.close()
            fakeTimeline.kindFilter = "all"
            fakeWorld.eventLog = []
            ++fakeWorld.eventLogRun
            fakeWorld.historyReads = []
            fakeWorld.eventLogGaps = []
            fakeWorld.eventLogError = ""
            fakeWorld.eventLogPath = "/tmp/fake-timeline.jsonl"
            fakeWorld.seekRequests = []
            fakeWorld.paused = true
            fakeWorld.tick = 0
            fakeHost.centerX = 960
            fakeHost.centerY = 540
            fakeHost.zoom = 1.5
            fakeHost.resetStops = 0
            view.width = 640
            view.height = 480
            view.zoom = 1.0
            view.centerX = 960
            view.centerY = 540
            view.resetView(false)
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
        }

        function filteredModel() {
            return findChild(fakeTimeline, "timelineEventList").model
        }

        function filteredEvent(row) {
            return filteredModel().get(row).eventRecord
        }

        function sampleEvents() {
            return [
                {
                    type: "event", sequence: 0, kind: "star-formed",
                    tick: 10, tickText: "10", elapsedSeconds: 10 / 120,
                    hasObjectId: true, objectId: 101, objectIdText: "101",
                    hasLocation: true, x: 100.5, y: 200.25,
                    details: {}
                },
                {
                    type: "event", sequence: 1, kind: "cycle-phase-changed",
                    tick: 10, tickText: "10", elapsedSeconds: 10 / 120,
                    hasObjectId: false, objectId: 0, objectIdText: "0",
                    hasLocation: false, x: 0, y: 0,
                    details: { phaseName: "collapse" }
                },
                {
                    type: "event", sequence: 2, kind: "star-formed",
                    tick: 11, tickText: "11", elapsedSeconds: 11 / 120,
                    hasObjectId: true, objectId: 102, objectIdText: "102",
                    hasLocation: true, x: 300.5, y: 400.25,
                    details: {}
                },
                {
                    type: "event", sequence: 3, kind: "supernova-dust-cloud",
                    tick: 12, tickText: "12", elapsedSeconds: 12 / 120,
                    hasObjectId: true, objectId: 103, objectIdText: "103",
                    hasLocation: true, x: 500.5, y: 600.25,
                    details: {}
                }
            ]
        }

        function test_01_timeline_opens_on_demand_from_legend_outside_capture_scene() {
            var timeline = findChild(view, "timelineOverlay")
            verify(timeline !== null, "SingleWindowView hosts the timeline overlay")
            compare(timeline.open, false, "timeline starts hidden")

            var scene = findChild(view, "captureScene")
            verify(scene !== null, "captureScene exists")
            verify(findChild(scene, "timelineOverlay") === null,
                   "timeline overlay is outside the captured scene")
            verify(timeline.parent !== scene,
                   "timeline overlay is a sibling of captureScene")

            var legend = findChild(view, "shortcutLegendText")
            verify(legend !== null)
            verify(legend.text.indexOf("T timeline") >= 0,
                   "shortcut legend advertises the timeline control")

            keyClick(Qt.Key_T)
            verify(timeline.open, "T opens the timeline")
            keyClick(Qt.Key_T)
            verify(!timeline.open, "T closes the timeline")

            keyClick(Qt.Key_T)
            verify(timeline.open)
            keyClick(Qt.Key_Escape)
            verify(!timeline.open, "Escape closes the timeline")
        }

        function test_02_kind_filter_keeps_order_and_log_intact() {
            fakeWorld.eventLog = sampleEvents()
            var original = fakeWorld.eventLog
            var originalJson = JSON.stringify(original)
            fakeTimeline.open = true

            compare(filteredModel().count, 4)
            for (var i = 0; i < 4; ++i) {
                compare(filteredEvent(i).sequence, i, "all events keep log order")
            }
            compare(fakeTimeline.availableKinds.length, 3)
            compare(fakeTimeline.availableKinds[0], "star-formed")
            compare(fakeTimeline.availableKinds[1], "cycle-phase-changed")
            compare(fakeTimeline.availableKinds[2], "supernova-dust-cloud")

            fakeTimeline.setKindFilter("star-formed")
            compare(fakeTimeline.kindFilter, "star-formed")
            compare(filteredModel().count, 2, "only matching kind is shown")
            compare(filteredEvent(0).sequence, 0)
            compare(filteredEvent(0).tickText, "10")
            compare(filteredEvent(1).sequence, 2)
            compare(filteredEvent(1).tickText, "11")
            verify(filteredEvent(0).sequence < filteredEvent(1).sequence,
                   "filtered events remain ordered")
            compare(fakeTimeline.eventCount, 4,
                    "filtering does not change the underlying log")
            compare(fakeWorld.eventLog, original)
            compare(JSON.stringify(fakeWorld.eventLog), originalJson,
                    "underlying event records are untouched")

            var list = findChild(fakeTimeline, "timelineEventList")
            verify(list !== null, "timeline event list exists")
            tryVerify(function() { return list.count === 2 && list.itemAtIndex(0) !== null }, 1000)
            var rowText = findChild(list.itemAtIndex(0), "timelineEventText")
            verify(rowText !== null)
            verify(rowText.text.indexOf("elapsed 0.083333 s") >= 0,
                   "row displays elapsed simulation time")
            verify(rowText.text.indexOf("tick 10") >= 0,
                   "row displays exact tick")
            verify(rowText.text.indexOf("star-formed") >= 0,
                   "row displays event kind")

            var chip = findChild(fakeTimeline, "timelineFilter_supernova-dust-cloud")
            verify(chip !== null, "kind filter chip exists")
            mouseClick(chip, chip.width / 2, chip.height / 2)
            compare(fakeTimeline.kindFilter, "supernova-dust-cloud")
            compare(filteredModel().count, 1)
            compare(filteredEvent(0).sequence, 3)

            fakeTimeline.setKindFilter("all")
            compare(filteredModel().count, 4)
            compare(JSON.stringify(fakeWorld.eventLog), originalJson)
            fakeTimeline.close()
        }

        function test_03_location_availability_and_center_action() {
            var events = sampleEvents()
            events.push({
                type: "event", sequence: 4, kind: "big-bang",
                tick: 1, tickText: "1", elapsedSeconds: 1 / 120,
                hasObjectId: false, objectId: 0, objectIdText: "0",
                hasLocation: true, x: 960, y: 540, details: {}
            })
            events.push({
                type: "event", sequence: 5, kind: "dust-depleted",
                tick: 2, tickText: "2", elapsedSeconds: 2 / 120,
                hasObjectId: false, objectId: 0, objectIdText: "0",
                hasLocation: false, x: 999, y: 888, details: {}
            })
            fakeWorld.eventLog = events
            fakeTimeline.open = true

            var star = events[0]
            var phase = events[1]
            var bang = events[4]
            var dust = events[5]
            verify(fakeTimeline.hasLocation(star), "star event carries a location")
            verify(!fakeTimeline.hasLocation(phase),
                   "cycle phase change has no event location")
            verify(fakeTimeline.hasLocation(bang), "Big Bang carries its centre location")
            verify(!fakeTimeline.hasLocation(dust),
                   "an event marked without location is unavailable")

            fakeHost.centerX = 960
            fakeHost.centerY = 540
            fakeHost.zoom = 1.5
            verify(fakeTimeline.centerOnEvent(star),
                   "centering works for an event with a recorded location")
            fuzzyCompare(fakeHost.centerX, 100.5, 1e-9)
            fuzzyCompare(fakeHost.centerY, 200.25, 1e-9)
            fuzzyCompare(fakeHost.zoom, 1.5, 1e-9,
                         "centering preserves zoom")
            compare(fakeHost.resetStops, 1)

            var heldX = fakeHost.centerX
            var heldY = fakeHost.centerY
            verify(!fakeTimeline.centerOnEvent(phase),
                   "no center action without a recorded location")
            fuzzyCompare(fakeHost.centerX, heldX, 1e-9)
            fuzzyCompare(fakeHost.centerY, heldY, 1e-9)
            compare(fakeHost.resetStops, 1)
            verify(!fakeTimeline.centerOnEvent(dust))
            fuzzyCompare(fakeHost.centerX, heldX, 1e-9)
            fuzzyCompare(fakeHost.centerY, heldY, 1e-9)

            var list = findChild(fakeTimeline, "timelineEventList")
            list.forceLayout()
            tryVerify(function() {
                return list.count === 6 && list.itemAtIndex(0) !== null
                    && list.itemAtIndex(1) !== null
            }, 1000)
            var starCenter = findChild(list.itemAtIndex(0), "timelineEventCenter")
            var phaseCenter = findChild(list.itemAtIndex(1), "timelineEventCenter")
            verify(starCenter !== null && phaseCenter !== null)
            compare(starCenter.enabled, true, "center is available with a location")
            compare(phaseCenter.enabled, false,
                    "center is unavailable without a location")

            fakeHost.centerX = 12
            fakeHost.centerY = 34
            mouseClick(phaseCenter, phaseCenter.width / 2, phaseCenter.height / 2)
            fuzzyCompare(fakeHost.centerX, 12, 1e-9,
                         "pressing an unavailable center action does nothing")
            fuzzyCompare(fakeHost.centerY, 34, 1e-9)
            mouseClick(starCenter, starCenter.width / 2, starCenter.height / 2)
            fuzzyCompare(fakeHost.centerX, 100.5, 1e-9,
                         "pressing center uses the recorded location")
            fuzzyCompare(fakeHost.centerY, 200.25, 1e-9)
            fakeTimeline.close()
        }

        function test_04_event_and_pre_event_seek_land_paused_at_resolved_ticks() {
            var events = sampleEvents()
            events.push({
                type: "event", sequence: 4, kind: "star-formed",
                tick: Number.MAX_SAFE_INTEGER, tickText: "9007199254740993",
                elapsedSeconds: 0, hasObjectId: true, objectId: 9,
                objectIdText: "9", hasLocation: true, x: 1, y: 2, details: {}
            })
            events.push({
                type: "event", sequence: 5, kind: "big-bang",
                tick: 0, tickText: "0", elapsedSeconds: 0,
                hasObjectId: false, objectId: 0, objectIdText: "0",
                hasLocation: true, x: 960, y: 540, details: {}
            })
            fakeWorld.eventLog = events
            fakeTimeline.open = true

            compare(fakeTimeline.preEventTickText(events[0]), "9",
                    "pre-event resolves shortly before the event tick")
            compare(fakeTimeline.preEventTickText(events[4]), "9007199254740992",
                    "large exact ticks subtract without rounding")
            compare(fakeTimeline.preEventTickText(events[5]), "0",
                    "pre-event clamps at tick zero")

            fakeWorld.paused = false
            verify(fakeTimeline.seekToEvent(events[0]))
            compare(fakeWorld.seekRequests[fakeWorld.seekRequests.length - 1], "10")
            compare(fakeWorld.paused, true, "event seek lands paused")

            fakeWorld.paused = false
            verify(fakeTimeline.seekBeforeEvent(events[0]))
            compare(fakeWorld.seekRequests[fakeWorld.seekRequests.length - 1], "9")
            compare(fakeWorld.paused, true, "pre-event seek lands paused")

            var list = findChild(fakeTimeline, "timelineEventList")
            list.forceLayout()
            tryVerify(function() { return list.count === 6 && list.itemAtIndex(0) !== null }, 1000)
            var seekButton = findChild(list.itemAtIndex(0), "timelineEventSeek")
            var beforeButton = findChild(list.itemAtIndex(0), "timelineEventBefore")
            verify(seekButton !== null && beforeButton !== null)
            mouseClick(seekButton, seekButton.width / 2, seekButton.height / 2)
            compare(fakeWorld.seekRequests[fakeWorld.seekRequests.length - 1], "10")
            mouseClick(beforeButton, beforeButton.width / 2, beforeButton.height / 2)
            compare(fakeWorld.seekRequests[fakeWorld.seekRequests.length - 1], "9")
            fakeTimeline.close()

            // Real #58 seek over the #59 log: both actions land paused on the
            // resolved tick and leave the append-only log file untouched.
            if (viewerWorld.seed === 24301)
                viewerWorld.setSeed(24302)
            viewerWorld.setSeed(24301)
            var timeline = findChild(view, "timelineOverlay")
            verify(viewerWorld.seekToTick(9700))
            tryVerify(function() { return !viewerWorld.seeking }, 120000)
            compare(viewerWorld.tick, 9700)
            verify(viewerWorld.eventLog.length > 0, "run recorded events")
            var realEvent = viewerWorld.eventLog[0]
            var logPath = viewerWorld.eventLogPath
            verify(logPath.length > 0)
            var beforeFile = viewerTest.fileText(logPath)
            verify(beforeFile.length > 0)

            view.forceActiveFocus()
            keyClick(Qt.Key_T)
            verify(timeline.open)
            timeline.setKindFilter(realEvent.kind)
            compare(JSON.stringify(timeline.historyEvents),
                    JSON.stringify(viewerWorld.eventLog))
            compare(viewerTest.fileText(logPath), beforeFile,
                    "filtering leaves the log file intact")

            verify(timeline.seekToEvent(realEvent))
            tryVerify(function() { return !viewerWorld.seeking }, 120000)
            compare(viewerWorld.tick, Number(realEvent.tickText))
            compare(viewerWorld.paused, true, "event action lands paused")
            compare(viewerTest.fileText(logPath), beforeFile,
                    "event seek leaves the existing log file intact")

            verify(timeline.seekBeforeEvent(realEvent))
            tryVerify(function() { return !viewerWorld.seeking }, 120000)
            compare(viewerWorld.tick, Number(timeline.preEventTickText(realEvent)))
            compare(viewerWorld.paused, true, "pre-event action lands paused")
            compare(viewerTest.fileText(logPath), beforeFile,
                    "pre-event seek leaves the existing log file intact")
        }

        function test_05_displays_gaps_and_errors_and_updates_on_new_records() {
            fakeWorld.eventLog = sampleEvents()
            fakeWorld.eventLogGaps = [{
                type: "gap", fromSequence: 0, fromSequenceText: "0",
                toSequence: 12, toSequenceText: "12",
                missingCount: 12, missingCountText: "12",
                tick: 1, tickText: "1",
                elapsedSeconds: 1 / 120, elapsedText: "0.008333"
            }]
            fakeWorld.eventLogError = "Cannot write event log /bad/path"
            fakeTimeline.open = true

            var errorText = findChild(fakeTimeline, "timelineError")
            verify(errorText !== null, "timeline displays log errors")
            compare(errorText.visible, true)
            verify(errorText.text.indexOf("Cannot write event log /bad/path") >= 0)
            var gapText = findChild(fakeTimeline, "timelineGapText")
            verify(gapText !== null, "timeline displays gaps")
            verify(gapText.text.indexOf("12") >= 0, "gap shows missing count")
            verify(gapText.text.indexOf("seq 0") >= 0, "gap shows sequence range")
            verify(gapText.text.indexOf("tick 1") >= 0, "gap shows tick")
            verify(gapText.text.indexOf("0.008333") >= 0, "gap shows elapsed time")
            compare(filteredModel().count, 4,
                    "events remain available alongside errors and gaps")

            fakeTimeline.setKindFilter("galaxy-merged")
            compare(filteredModel().count, 0)
            var emptyText = findChild(fakeTimeline, "timelineEmptyText")
            verify(emptyText !== null && emptyText.visible)
            verify(emptyText.text.indexOf("galaxy-merged") >= 0)
            fakeTimeline.setKindFilter("all")

            // New records appear in order; a new run clears the timeline.
            var extended = sampleEvents()
            extended.push({
                type: "event", sequence: 4, kind: "big-bang",
                tick: 13, tickText: "13", elapsedSeconds: 13 / 120,
                hasObjectId: false, objectId: 0, objectIdText: "0",
                hasLocation: true, x: 960, y: 540, details: {}
            })
            fakeWorld.eventLog = extended
            compare(filteredModel().count, 5)
            compare(filteredEvent(4).sequence, 4)
            verify(fakeTimeline.availableKinds.indexOf("big-bang") >= 0,
                   "new event kinds appear in the filter options")
            verify(findChild(fakeTimeline, "timelineFilter_big-bang") !== null,
                   "new event kinds get a filter control")

            fakeWorld.eventLogGaps = []
            fakeWorld.eventLogError = ""
            var gapsSection = findChild(fakeTimeline, "timelineGapsSection")
            verify(gapsSection !== null)
            compare(errorText.visible, false, "error hides when cleared")
            compare(gapsSection.visible, false, "gaps hide when cleared")

            ++fakeWorld.eventLogRun
            fakeWorld.eventLog = []
            compare(filteredModel().count, 0)
            verify(findChild(fakeTimeline, "timelineEmptyText").text
                   .indexOf("No recorded events") >= 0)
            fakeTimeline.close()
        }

        function test_06_hidden_changes_defer_rebuild_and_open_catches_up() {
            fakeTimeline.open = true
            compare(filteredModel().count, 0)
            fakeTimeline.close()
            fakeWorld.historyReads = []

            fakeWorld.eventLog = sampleEvents()
            compare(filteredModel().count, 0,
                    "hidden timeline does not rebuild history on log changes")
            compare(fakeTimeline.availableKinds.length, 0,
                    "hidden timeline does not rescan event kinds")

            var extended = sampleEvents()
            extended.push({
                type: "event", sequence: 4, kind: "big-bang",
                tick: 13, tickText: "13", elapsedSeconds: 13 / 120,
                hasObjectId: false, objectId: 0, objectIdText: "0",
                hasLocation: true, x: 960, y: 540, details: {}
            })
            fakeWorld.eventLog = extended
            compare(filteredModel().count, 0)

            compare(fakeWorld.historyReads, [],
                    "hidden timeline never requests event history")
            fakeTimeline.open = true
            compare(fakeWorld.historyReads, [0])
            compare(filteredModel().count, 5,
                    "opening rebuilds the history accumulated while hidden")
            compare(fakeTimeline.availableKinds.length, 4,
                    "opening recollects kinds from hidden updates")
            compare(fakeTimeline.availableKinds[3], "big-bang")

            fakeTimeline.setKindFilter("star-formed")
            compare(filteredModel().count, 2)
            var more = extended.slice()
            more.push({
                type: "event", sequence: 5, kind: "star-formed",
                tick: 14, tickText: "14", elapsedSeconds: 14 / 120,
                hasObjectId: true, objectId: 104, objectIdText: "104",
                hasLocation: true, x: 640, y: 360, details: {}
            })
            const model = filteredModel()
            fakeWorld.eventLog = more
            compare(fakeWorld.historyReads, [0, 5], "open timeline reads only the new row")
            compare(filteredModel(), model, "appending preserves the list model")
            compare(filteredModel().count, 3,
                    "open timeline incrementally appends matching events")
            compare(filteredEvent(2).sequence, 5)
            compare(fakeTimeline.availableKinds.length, 4,
                    "existing kinds are not duplicated by incremental updates")
            compare(fakeWorld.eventLog.length, 6)
            fakeTimeline.close()
            const additional = sampleEvents()[0]
            additional.sequence = 6
            fakeWorld.eventLog = more.concat([additional])
            compare(fakeWorld.historyReads, [0, 5])
            fakeTimeline.open = true
            compare(fakeWorld.historyReads, [0, 5, 6], "reopening catches up from its offset")
            compare(filteredModel().count, 4)
            fakeTimeline.close()
        }

        function test_07_reseed_with_empty_log_path_rebuilds_instead_of_appending() {
            fakeWorld.eventLogPath = ""
            var firstRun = sampleEvents().slice(0, 2)
            fakeWorld.eventLog = firstRun
            fakeTimeline.open = true
            compare(fakeTimeline.historyEvents.length, 2)
            compare(fakeTimeline.historyEvents[0].objectId, 101)
            fakeTimeline.close()

            var secondRun = sampleEvents().slice(0, 3)
            secondRun[0].objectId = 901
            secondRun[1].objectId = 902
            secondRun[2].objectId = 903
            ++fakeWorld.eventLogRun
            fakeWorld.eventLog = secondRun
            compare(fakeTimeline.historyEvents.length, 2,
                    "hidden timeline keeps its cached history until reopening")
            compare(fakeTimeline.historyEvents[0].objectId, 101)
            fakeTimeline.open = true
            compare(fakeTimeline.historyEvents.length, 3,
                    "a new run resets history even without a file path")
            compare(fakeTimeline.historyEvents[0].objectId, 901,
                    "first event comes from the new run")
            compare(fakeTimeline.historyEvents[1].objectId, 902,
                    "second event comes from the new run")
            compare(fakeTimeline.historyEvents[2].objectId, 903,
                    "new trailing event is included")
            compare(filteredModel().count, 3)
            compare(fakeTimeline.availableKinds.length, 2)
            fakeTimeline.close()
        }

        function test_08_timeline_center_overrides_real_follow() {
            if (viewerWorld.seeking)
                viewerWorld.cancelSeek()
            viewerWorld.setSeed(24301)
            verify(viewerWorld.seekToTick(9700))
            tryVerify(function() { return !viewerWorld.seeking }, 120000)
            compare(viewerWorld.tick, 9700)

            var star = null
            for (var i = 0; i < viewerWorld.objects.length; ++i) {
                if (viewerWorld.objects[i].kind === "star") {
                    star = viewerWorld.objects[i]
                    break
                }
            }
            verify(star !== null, "tick 9700 has a Star to follow")

            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            var inspector = findChild(view, "objectInspector")
            verify(inspector !== null)
            if (!inspector.open)
                keyClick(Qt.Key_I)
            tryVerify(function() { return inspector.open === true }, 500)
            view.zoom = 1.25
            view.centerX = star.x
            view.centerY = star.y
            mouseClick(view, view.width / 2, view.height / 2, Qt.LeftButton)
            tryVerify(function() {
                return viewerWorld.objectInspector.hasSelection === true
            }, 500)
            view.forceActiveFocus()
            keyClick(Qt.Key_F)
            tryVerify(function() {
                return viewerWorld.objectInspector.following === true
            }, 500, "F enables follow before timeline center")

            var event = null
            for (var e = 0; e < viewerWorld.eventLog.length; ++e) {
                if (viewerWorld.eventLog[e].hasLocation === true) {
                    event = viewerWorld.eventLog[e]
                    break
                }
            }
            verify(event !== null, "the run log has an event with a location")
            var zoomBefore = view.zoom
            var timeline = findChild(view, "timelineOverlay")
            verify(timeline !== null)
            verify(timeline.centerOnEvent(event),
                   "center accepts the recorded event location")
            compare(viewerWorld.objectInspector.following, false,
                    "explicit timeline center releases follow")
            fuzzyCompare(view.centerX, event.x, 1e-9)
            fuzzyCompare(view.centerY, event.y, 1e-9)
            fuzzyCompare(view.zoom, zoomBefore, 1e-9,
                         "centering preserves zoom")

            // A later publish must not pull the View back to the old object.
            verify(viewerWorld.stepOnce())
            wait(40)
            fuzzyCompare(view.centerX, event.x, 1e-9)
            fuzzyCompare(view.centerY, event.y, 1e-9)
            if (timeline.open)
                timeline.close()
            if (inspector.open)
                inspector.close()
        }

        function test_09_timeline_handles_black_hole_coalescence() {
            var events = [
                {
                    type: "event", sequence: 0, kind: "black-hole-formed",
                    tick: 100, tickText: "100", elapsedSeconds: 100 / 120,
                    hasObjectId: true, objectId: 4, objectIdText: "4",
                    hasLocation: true, x: 400.5, y: 300.25,
                    mass: 5000, radius: 2.5, details: {}
                },
                {
                    type: "event", sequence: 1, kind: "black-hole-merged",
                    tick: 120, tickText: "120", elapsedSeconds: 120 / 120,
                    hasObjectId: true, objectId: 2, objectIdText: "2",
                    hasLocation: true, x: 839.5, y: 451.53,
                    mass: 22134.79, radius: 11.067, details: {}
                }
            ]
            fakeWorld.eventLog = events
            fakeWorld.seekRequests = []
            fakeTimeline.open = true

            compare(filteredModel().count, 2)
            verify(fakeTimeline.availableKinds.indexOf("black-hole-merged") >= 0,
                   "coalescence appears as its own timeline kind")
            verify(findChild(fakeTimeline, "timelineFilter_black-hole-merged") !== null,
                   "coalescence has its own kind filter")
            fakeTimeline.setKindFilter("black-hole-merged")
            compare(filteredModel().count, 1)
            compare(filteredEvent(0).kind, "black-hole-merged")
            compare(filteredEvent(0).objectIdText, "2")
            compare(fakeTimeline.preEventTickText(filteredEvent(0)), "119")
            verify(fakeTimeline.hasLocation(filteredEvent(0)),
                   "coalescence carries its World location")
            verify(fakeTimeline.seekToEvent(filteredEvent(0)))
            compare(fakeWorld.seekRequests[fakeWorld.seekRequests.length - 1], "120")
            verify(fakeTimeline.seekBeforeEvent(filteredEvent(0)))
            compare(fakeWorld.seekRequests[fakeWorld.seekRequests.length - 1], "119")

            verify(fakeTimeline.centerOnEvent(filteredEvent(0)))
            fuzzyCompare(fakeHost.centerX, 839.5, 1e-9)
            fuzzyCompare(fakeHost.centerY, 451.53, 1e-9)

            fakeTimeline.setKindFilter("black-hole-formed")
            compare(filteredModel().count, 1)
            compare(filteredEvent(0).kind, "black-hole-formed")
            verify(fakeTimeline.formatEventLine(filteredEvent(0))
                   .indexOf("black-hole-formed") >= 0)
            fakeTimeline.setKindFilter("black-hole-merged")
            var list = findChild(fakeTimeline, "timelineEventList")
            list.forceLayout()
            tryVerify(function() {
                return list.count === 1 && list.itemAtIndex(0) !== null
            }, 1000)
            var rowText = findChild(list.itemAtIndex(0), "timelineEventText")
            verify(rowText !== null)
            verify(rowText.text.indexOf("black-hole-merged") >= 0)
            verify(rowText.text.indexOf("tick 120") >= 0)
            verify(rowText.text.indexOf("839.5") >= 0)
            fakeTimeline.setKindFilter("all")
            fakeTimeline.close()
        }
    }
}
