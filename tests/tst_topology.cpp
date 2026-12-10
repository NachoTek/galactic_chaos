#include "topology.h"

#include <QSignalSpy>
#include <QtTest>

// Unit tests for the output-topology/view model math (Ticket #19 slice 2).
// Covers: negative origins, a gap, mixed DPR, half-open seam clipping, atomic
// hotplug/rearrangement updates and coordinate preservation. No D-Bus, no QML
// engine: this is the geometry contract only.
class TestTopology : public QObject
{
    Q_OBJECT

private:
    struct Rig {
        JsonTopologySource source;
        TopologyModel model;
        Rig()
        {
            model.setSource(&source);
        }
    };

    static QVariantMap out(const QString &id, qreal x, qreal y, qreal w, qreal h, qreal dpr = 1.0)
    {
        QVariantMap map;
        map.insert(QStringLiteral("id"), id);
        map.insert(QStringLiteral("x"), x);
        map.insert(QStringLiteral("y"), y);
        map.insert(QStringLiteral("w"), w);
        map.insert(QStringLiteral("h"), h);
        map.insert(QStringLiteral("dpr"), dpr);
        return map;
    }

    static QVariantList fixture()
    {
        // Negative origin on the left, a gap between R and G, mixed DPR.
        return {
            out(QStringLiteral("L"), -1920, 0, 1920, 1080, 1.0),
            out(QStringLiteral("R"), 0, 0, 2560, 1440, 2.0),
            out(QStringLiteral("G"), 3000, -100, 1000, 1000, 1.25),
        };
    }

private Q_SLOTS:
    void transformsWithNegativeOrigins()
    {
        Rig rig;
        rig.source.setOutputs(fixture());

        QCOMPARE(rig.model.toWorld(QStringLiteral("L"), 0, 0), QPointF(-1920, 0));
        QCOMPARE(rig.model.toWorld(QStringLiteral("L"), 1919, 1079), QPointF(-1, 1079));
        QCOMPARE(rig.model.toView(QStringLiteral("L"), -1920, 0), QPointF(0, 0));
        QCOMPARE(rig.model.toView(QStringLiteral("L"), -1, 5), QPointF(1919, 5));

        // Round trip in the negative-origin view.
        const QPointF local(37, 42);
        const QPointF world = rig.model.toWorld(QStringLiteral("L"), local.x(), local.y());
        QCOMPARE(rig.model.toView(QStringLiteral("L"), world.x(), world.y()), local);
    }

    void worldBoundsAreTheUnionAndKeepTheGap()
    {
        Rig rig;
        rig.source.setOutputs(fixture());

        QCOMPARE(rig.model.count(), 3);
        QCOMPARE(rig.model.worldX(), qreal(-1920));
        QCOMPARE(rig.model.worldY(), qreal(-100));
        QCOMPARE(rig.model.worldWidth(), qreal(5920));  // -1920 .. 4000
        QCOMPARE(rig.model.worldHeight(), qreal(1540)); // -100 .. 1440
        // The gap is not compressed: no view covers world x 2560..3000.
        QVERIFY(rig.model.viewAt(2700, 500).isEmpty());
    }

    void mixedDprDoesNotScaleLogicalCoordinates()
    {
        Rig rig;
        rig.source.setOutputs(fixture());

        // Both views' origins are logical desktop coordinates regardless of DPR.
        QCOMPARE(rig.model.toWorld(QStringLiteral("R"), 0, 0), QPointF(0, 0));
        QCOMPARE(rig.model.toWorld(QStringLiteral("R"), 10, 10), QPointF(10, 10));
        // Same World point, same logical local coordinates on either side.
        QCOMPARE(rig.model.toView(QStringLiteral("R"), 10, 10), QPointF(10, 10));
        QCOMPARE(rig.model.toView(QStringLiteral("L"), 0, 10), QPointF(1920, 10));

        // DPR is carried through clips for rasterisation only.
        const QVariantList clips = rig.model.localClipsFor(-10, 10, 40, 10);
        QCOMPARE(clips.size(), 2);
        bool sawR = false;
        for (const QVariant &entry : clips) {
            const QVariantMap clip = entry.toMap();
            if (clip.value(QStringLiteral("id")).toString() == QLatin1String("R")) {
                sawR = true;
                QCOMPARE(clip.value(QStringLiteral("dpr")).toDouble(), 2.0);
                QCOMPARE(clip.value(QStringLiteral("x")).toDouble(), 0.0);
                QCOMPARE(clip.value(QStringLiteral("w")).toDouble(), 30.0);
            }
        }
        QVERIFY(sawR);
    }

    void halfOpenSeamClipping()
    {
        Rig rig;
        rig.source.setOutputs({
            out(QStringLiteral("L"), -100, 0, 100, 100, 1.0),
            out(QStringLiteral("R"), 0, 0, 100, 100, 2.0),
        });

        // A rect straddling the seam at world x=0 splits at exactly 0.
        const QVariantList clips = rig.model.localClipsFor(-10, 10, 40, 10);
        QCOMPARE(clips.size(), 2);
        const QVariantMap left = clips.at(0).toMap();
        const QVariantMap right = clips.at(1).toMap();
        QCOMPARE(left.value(QStringLiteral("id")).toString(), QStringLiteral("L"));
        QCOMPARE(left.value(QStringLiteral("x")).toDouble(), 90.0);
        QCOMPARE(left.value(QStringLiteral("w")).toDouble(), 10.0);
        QCOMPARE(right.value(QStringLiteral("id")).toString(), QStringLiteral("R"));
        QCOMPARE(right.value(QStringLiteral("x")).toDouble(), 0.0);
        QCOMPARE(right.value(QStringLiteral("w")).toDouble(), 30.0);

        // Touching edges are not an intersection (half-open).
        QVERIFY(rig.model.localClipsFor(100, 0, 10, 10).isEmpty());
        QVERIFY(rig.model.localClipsFor(-100, 0, 0, 10).isEmpty());

        // A point exactly on the seam belongs to the right-hand view only.
        QCOMPARE(rig.model.viewAt(0, 50).value(QStringLiteral("id")).toString(),
                 QStringLiteral("R"));
        QCOMPARE(rig.model.viewAt(-0.0001, 50).value(QStringLiteral("id")).toString(),
                 QStringLiteral("L"));
    }

    void hotplugUpdatesAtomicallyAndPreservesObjectCoordinates()
    {
        Rig rig;
        QSignalSpy viewsSpy(&rig.model, &TopologyModel::viewsChanged);
        QSignalSpy boundsSpy(&rig.model, &TopologyModel::boundsChanged);

        rig.source.setOutputs({
            out(QStringLiteral("L"), -100, 0, 100, 100, 1.0),
            out(QStringLiteral("R"), 0, 0, 100, 100, 1.0),
        });
        QCOMPARE(viewsSpy.count(), 1);
        QCOMPARE(boundsSpy.count(), 1);

        // Object state lives in World coordinates and must not be touched by a
        // topology change. Simulate an object at World (50, 40).
        const QPointF objectWorld(50, 40);
        QCOMPARE(rig.model.toView(QStringLiteral("R"), objectWorld.x(), objectWorld.y()),
                 QPointF(50, 40));

        viewsSpy.clear();
        boundsSpy.clear();

        // Rearrangement: left output moves and a third output is added. The
        // update is a single atomic notification, not one per output.
        rig.source.setOutputs({
            out(QStringLiteral("L"), -500, 0, 400, 300, 1.5),
            out(QStringLiteral("R"), 0, 0, 100, 100, 1.0),
            out(QStringLiteral("G"), 700, 200, 100, 100, 1.0),
        });
        QCOMPARE(viewsSpy.count(), 1);
        QCOMPARE(boundsSpy.count(), 1);
        QCOMPARE(rig.model.count(), 3);

        // The object's World position is unchanged and still projects locally.
        QCOMPARE(rig.model.toView(QStringLiteral("R"), objectWorld.x(), objectWorld.y()),
                 QPointF(50, 40));
        QCOMPARE(rig.model.toWorld(QStringLiteral("R"), 50, 40), objectWorld);

        // Bounds moved with the new arrangement (union of -500..800, 0..300
        // for R? R is 0..100/0..100; union is -500..800 x 0..300).
        QCOMPARE(rig.model.worldX(), qreal(-500));
        QCOMPARE(rig.model.worldWidth(), qreal(1300));
        QCOMPARE(rig.model.worldHeight(), qreal(300));
    }

    void invalidOutputsAreDropped()
    {
        Rig rig;
        rig.source.setOutputs({
            out(QStringLiteral(""), 0, 0, 100, 100),
            out(QStringLiteral("zero"), 0, 0, 0, 100),
            out(QStringLiteral("negDpr"), 0, 0, 10, 10, -1.0),
            out(QStringLiteral("ok"), 5, 5, 10, 10),
            out(QStringLiteral("ok"), 0, 0, 1, 1), // duplicate id ignored
        });
        QCOMPARE(rig.model.count(), 1);
        QCOMPARE(rig.model.views().first().toMap().value(QStringLiteral("id")).toString(),
                 QStringLiteral("ok"));
    }

    void jsonProviderParsesAndFeedsModel()
    {
        Rig rig;
        rig.source.setJson(QStringLiteral(
            "[{\"id\":\"DP-1\",\"x\":-1920,\"y\":0,\"width\":1920,\"height\":1080,\"dpr\":1},"
            " {\"id\":\"DP-2\",\"x\":0,\"y\":0,\"width\":2560,\"height\":1440,\"dpr\":2}]"));
        QCOMPARE(rig.model.count(), 2);
        QCOMPARE(rig.model.worldX(), qreal(-1920));
        QCOMPARE(rig.model.worldWidth(), qreal(4480));
        QCOMPARE(rig.model.viewForScreen(QStringLiteral("dp-2"))
                     .value(QStringLiteral("dpr"))
                     .toDouble(),
                 qreal(2.0));
        // Malformed JSON yields an empty set rather than stale geometry.
        rig.source.setJson(QStringLiteral("not json"));
        QCOMPARE(rig.model.count(), 0);
        QVERIFY(rig.model.worldBounds().isNull());
    }

    void clipForIsLocalHalfOpenRect()
    {
        Rig rig;
        rig.source.setOutputs(fixture());
        const QRectF clip = rig.model.clipFor(QStringLiteral("L"));
        QCOMPARE(clip, QRectF(0, 0, 1920, 1080));
        QVERIFY(rig.model.clipFor(QStringLiteral("missing")).isNull());
    }
};

QTEST_GUILESS_MAIN(TestTopology)
#include "tst_topology.moc"
