import QtQuick
import QtTest
import org.nachotek.galacticchaos 1.0

// Integration test for the project QML bridge (Ticket #19 slice 2).
// Runs under dbus-run-session against the real galactic-chaos-worldservice
// binary; the CTest command sets QML_IMPORT_PATH to the build-tree module and
// WORLDSERVICE to the built service executable (see tests/run-qml-bridge.sh).
TestCase {
    name: "WorldServiceQmlBridge"

    WorldServiceClient {
        id: client
    }

    JsonTopologySource {
        id: topologySource
    }

    TopologyModel {
        id: topology
        source: topologySource
    }

    SignalSpy {
        id: viewsSpy
        target: topology
        signalName: "viewsChanged"
    }

    function test_01_serviceBecomesReady() {
        compare(client.status, WorldServiceClient.Disconnected,
                "client starts disconnected before start()")
        client.start()
        tryCompare(client, "status", WorldServiceClient.Ready, 8000)
        tryVerify(function() { return client.tick > 0 }, 8000, "tick advanced")
        verify(client.revision >= 1, "snapshot revision present")
        verify(client.objects.length > 1, "real simulation publishes many objects")
        verify(client.objects[0].id.length > 0, "objects carry stable string ids")
        verify(client.objects[0].x !== undefined)
        verify(client.objects[0].y !== undefined)
        compare(client.lastError, "")
    }

    function test_02_liveFramesAdvanceTick() {
        var before = client.tick
        tryVerify(function() { return client.tick > before }, 8000,
                  "Live Frame advanced the tick")
        // Applying a live Frame also advances the local cursor.
        verify(client.cursor > 0)
    }

    function test_02b_liveObjectsMove() {
        // The service hosts the real core simulation, so object positions must
        // change between published ticks under the fixed seed.
        var snapshot = {}
        for (var i = 0; i < client.objects.length; ++i)
            snapshot[client.objects[i].id] = { x: client.objects[i].x, y: client.objects[i].y }
        var startTick = client.tick
        tryVerify(function() { return client.tick > startTick + 2 }, 8000,
                  "several published ticks elapse")
        var moved = 0
        for (var j = 0; j < client.objects.length; ++j) {
            var o = client.objects[j]
            var was = snapshot[o.id]
            if (was && (was.x !== o.x || was.y !== o.y))
                ++moved
        }
        verify(moved > 0, "live simulation objects moved between snapshots")
    }

    function test_03_catchUpFromCursor() {
        var before = client.tick
        client.catchUp()
        tryVerify(function() { return client.cursor >= before }, 8000,
                  "QueryDelta catch-up moved the cursor")
        compare(client.lastError, "")
        compare(client.status, WorldServiceClient.Ready)
    }

    function test_04_refreshFetchesSnapshot() {
        var before = client.tick
        var firstId = client.objects[0].id
        client.refresh()
        tryVerify(function() { return client.tick >= before }, 8000,
                  "Snapshot refresh completed")
        compare(client.objects[0].id, firstId)
        verify(client.objects.length > 1)
    }

    function test_05_topologyTransformsAndSeam() {
        topologySource.setOutputs([
            { id: "L", x: -1920, y: 0, width: 1920, height: 1080, dpr: 1.0 },
            { id: "R", x: 0, y: 0, width: 2560, height: 1440, dpr: 2.0 }
        ])
        compare(topology.count, 2)
        compare(topology.worldX, -1920)
        compare(topology.worldWidth, 4480)

        var world = topology.toWorld("L", 0, 0)
        compare(world.x, -1920)
        compare(world.y, 0)
        var local = topology.toView("L", -1, 5)
        compare(local.x, 1919)

        // Half-open seam at world x = 0 belongs to R only.
        var seam = topology.viewAt(0, 500)
        compare(seam.id, "R")
        var clips = topology.localClipsFor(-10, 10, 40, 10)
        compare(clips.length, 2)
        compare(clips[0].id, "L")
        compare(clips[0].w, 10)
        compare(clips[1].id, "R")
        compare(clips[1].w, 30)
        compare(clips[1].dpr, 2.0)
    }

    function test_06_hotplugIsAtomic() {
        viewsSpy.clear()
        topologySource.setOutputs([
            { id: "A", x: 0, y: 0, width: 800, height: 600, dpr: 1.0 },
            { id: "B", x: 800, y: 0, width: 800, height: 600, dpr: 2.0 },
            { id: "C", x: 1600, y: 0, width: 800, height: 600, dpr: 1.0 }
        ])
        compare(viewsSpy.count, 1, "one atomic viewsChanged for a whole new topology")
        compare(topology.count, 3)
        compare(topology.worldWidth, 2400)
        // Existing object World coordinates are untouched by the change.
        compare(topology.toView("B", 800, 100).x, 0)
    }
}
