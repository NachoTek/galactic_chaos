#include "topology.h"

#include <QGuiApplication>
#include <QScreen>
#include <QSet>
#include <QSignalSpy>
#include <QtTest>

// Unit tests for ScreenTopologySource (the in-process QScreen topology
// provider, #14/#19). Runs with the offscreen QPA plugin, which exposes one
// screen (name is empty there, so the provider assigns a deterministic id).
// The test cross-checks the provider against QGuiApplication::screens() rather
// than hard-coding a platform screen name, so it is portable across the
// offscreen, minimal and Wayland platforms used by CI.
class TestScreenTopology : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void outputsMatchApplicationScreens()
    {
        ScreenTopologySource provider;

        const QList<QScreen *> screens = QGuiApplication::screens();
        QVERIFY(!screens.isEmpty());
        QCOMPARE(provider.outputs().size(), screens.size());
        QCOMPARE(provider.count(), screens.size());

        // Every provider view is a real screen rect with a positive size and
        // DPR, expressed in logical desktop coordinates.
        QList<OutputSnapshot> views = provider.outputs();
        QSet<QString> ids;
        for (const OutputSnapshot &view : views) {
            QVERIFY(!view.id.isEmpty());
            QVERIFY(!ids.contains(view.id));
            ids.insert(view.id);
            QVERIFY(view.rect.width() > 0);
            QVERIFY(view.rect.height() > 0);
            QVERIFY(view.dpr > 0);
        }

        // The provider's describing helper reports every view.
        for (const QString &id : provider.screenNames()) {
            QVERIFY(provider.describe().contains(id));
        }

        // Rect/DPR match the Qt screens (matched by name when the platform
        // gives one, otherwise by the documented screen-<index> fallback).
        for (int i = 0; i < screens.size(); ++i) {
            QScreen *screen = screens.at(i);
            const QString expectedId = screen->name().isEmpty()
                    ? QStringLiteral("screen-%1").arg(i)
                    : screen->name();
            const OutputSnapshot *match = nullptr;
            for (const OutputSnapshot &view : views) {
                if (view.id == expectedId) {
                    match = &view;
                    break;
                }
            }
            QVERIFY2(match != nullptr, qPrintable(expectedId));
            QCOMPARE(match->rect, QRectF(screen->geometry()));
            QCOMPARE(match->dpr, screen->devicePixelRatio());
            QCOMPARE(match->enabled, true);
        }
    }

    void idsAreSortedAndStable()
    {
        ScreenTopologySource provider;
        QStringList names = provider.screenNames();
        QStringList sorted = names;
        sorted.sort();
        QCOMPARE(names, sorted);

        // Re-reading the provider is idempotent and never emits spuriously.
        QSignalSpy spy(&provider, &TopologySource::outputsChanged);
        QCOMPARE(provider.outputs().size(), names.size());
        QCOMPARE(spy.count(), 0);
    }

    void modelIsFedFromProvider()
    {
        ScreenTopologySource provider;
        TopologyModel model;
        model.setSource(&provider);

        QCOMPARE(model.count(), provider.count());
        for (const OutputSnapshot &view : provider.outputs()) {
            const QVariantMap matched = model.viewForScreen(view.id);
            QCOMPARE(matched.value(QStringLiteral("id")).toString(), view.id);
            QCOMPARE(matched.value(QStringLiteral("x")).toDouble(), view.rect.x());
            QCOMPARE(matched.value(QStringLiteral("y")).toDouble(), view.rect.y());
            QCOMPARE(matched.value(QStringLiteral("w")).toDouble(), view.rect.width());
            QCOMPARE(matched.value(QStringLiteral("h")).toDouble(), view.rect.height());
            QCOMPARE(matched.value(QStringLiteral("dpr")).toDouble(), view.dpr);
        }

        // No World-origin fallback for an unknown screen.
        QVERIFY(model.viewForScreen(QStringLiteral("does-not-exist")).isEmpty());
    }

    void startupSpeedWriterClaimedOnce()
    {
        ScreenTopologySource first;
        ScreenTopologySource second;
        QCOMPARE(first.claimStartupSpeedWriter(), true);
        QCOMPARE(first.claimStartupSpeedWriter(), false);
        QCOMPARE(second.claimStartupSpeedWriter(), false);
    }

    void emptySourceYieldsEmptyModel()
    {
        ScreenTopologySource provider;
        TopologyModel model;
        model.setSource(&provider);
        model.setSource(nullptr);
        QCOMPARE(model.count(), 0);
        QVERIFY(model.worldBounds().isNull());
    }
};

QTEST_MAIN(TestScreenTopology)
#include "tst_screentopology.moc"
