// Integration tests for ViewerWorld + the Qt-free Arrangement:
//   - JSON v1 layout save/load and failure atomicity (outputs, seed, speed);
//   - imports repaired in authoring order;
//   - provisional drags never regenerate the World and never get saved;
//   - cancel restores without regenerating;
//   - a committed drop regenerates only after the 250 ms debounce.
#include "core/visualscene.h"
#include "test_support.h"
#include "viewerworld.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <string>

namespace {

QVariantMap outputMap(const char *id, double x, double y, double width, double height,
                      double dpr = 1.0)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromLatin1(id));
    map.insert(QStringLiteral("x"), x);
    map.insert(QStringLiteral("y"), y);
    map.insert(QStringLiteral("width"), width);
    map.insert(QStringLiteral("height"), height);
    map.insert(QStringLiteral("dpr"), dpr);
    return map;
}

QVariantMap findOutput(const QVariantList &outputs, const QString &id)
{
    for (const QVariant &entry : outputs) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("id")).toString() == id)
            return map;
    }
    return {};
}

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (predicate())
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return predicate();
}

void processFor(int milliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write(data);
    file.close();
    return true;
}

QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    return doc.isObject() ? doc.object() : QJsonObject{};
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    const QByteArray previousStateHome = qgetenv("XDG_STATE_HOME");
    CHECK(qputenv("XDG_STATE_HOME", stateDir.path().toUtf8()));

    // A replacement removes the old row before inserting the new one. Edits
    // from a model observer must wait until both operations have completed.
    {
        ViewerWorld observed(ViewerWorld::Mode::Arrangement);
        const auto a = outputMap("A", 0, 0, 1000, 1000);
        const auto b = outputMap("B", 100, 200, 800, 600);
        const auto c = outputMap("C", 300, 400, 900, 700);
        CHECK(observed.setOutputs({c}));
        observed.setSeed(777);
        observed.setSpeed(3.0);
        const QString layout = observed.saveLayout(QStringLiteral("reentrant-layout"));
        CHECK(!layout.isEmpty());
        CHECK(observed.setOutputs({a}));
        observed.setSeed(24301);
        observed.setSpeed(1.0);

        auto *model = observed.outputModel();
        int removals = 0;
        int outputChanges = 0;
        int layoutsLoaded = 0;
        QObject::connect(&observed, &ViewerWorld::outputsChanged, [&] { ++outputChanges; });
        QObject::connect(&observed, &ViewerWorld::layoutLoaded, [&] { ++layoutsLoaded; });
        const auto observer = QObject::connect(model, &QAbstractItemModel::rowsRemoved, [&] {
            if (++removals != 1)
                return;
            CHECK(!observed.setOutputs({c}));
            CHECK(!observed.removeOutput(QStringLiteral("B")));
            CHECK(observed.addOutput().isEmpty());
            CHECK(observed.dragOutput(QStringLiteral("B"), 600, 0).isEmpty());
            CHECK(observed.dropOutput(QStringLiteral("B")).isEmpty());
            CHECK(observed.cancelDrag(QStringLiteral("B")).isEmpty());
            CHECK(observed.resizeOutput(QStringLiteral("B"), 500, 500, 2).isEmpty());
            CHECK(observed.toggleOrientation(QStringLiteral("B")).isEmpty());
            CHECK(!observed.loadLayout(layout).isEmpty());
        });
        CHECK(observed.setOutputs({b}));
        QObject::disconnect(observer);
        CHECK(removals == 1 && outputChanges == 1 && layoutsLoaded == 0);
        CHECK(observed.outputs() == QVariantList({b}));
        CHECK(model->rowCount() == 1);
        CHECK(model->data(model->index(0), model->roleNames().key("tileId")).toString()
              == QStringLiteral("B"));
        CHECK(observed.seed() == 24301 && observed.speed() == 1.0);

        CHECK(observed.loadLayout(layout).isEmpty());
        CHECK(observed.outputs() == QVariantList({c}));
        CHECK(observed.seed() == 777 && observed.speed() == 3.0);
        CHECK(outputChanges == 2 && layoutsLoaded == 1);
    }

    ViewerWorld viewer;
    CHECK(viewer.outputs().size() == 1);
    CHECK(viewer.ready());

    // --- Persistence round trip, JSON v1 shape -----------------------------
    CHECK(viewer.setOutputs({
        outputMap("V1", -1920, -1080, 1920, 1080, 1.0),
        outputMap("V2", 0, -1080, 1920, 1080, 2.0),
    }));
    viewer.setSpeed(3.0);
    viewer.setSeed(4242);

    const QString saved = viewer.saveLayout(QStringLiteral("roundtrip"));
    CHECK(!saved.isEmpty());
    CHECK(QFile::exists(saved));
    CHECK(viewer.layouts().contains(QStringLiteral("roundtrip")));
    {
        const QJsonObject root = readJson(saved);
        CHECK(root.value(QStringLiteral("version")).toInt() == 1);
        CHECK(root.value(QStringLiteral("seed")).toDouble() == 4242.0);
        CHECK(root.value(QStringLiteral("speed")).toDouble() == 3.0);
        const QJsonArray outs = root.value(QStringLiteral("outputs")).toArray();
        CHECK(outs.size() == 2);
        CHECK(outs.at(0).toObject().value(QStringLiteral("x")).toDouble() == -1920.0);
        CHECK(outs.at(0).toObject().value(QStringLiteral("y")).toDouble() == -1080.0);
        CHECK(outs.at(1).toObject().value(QStringLiteral("dpr")).toDouble() == 2.0);
    }

    // Mutate everything, then load the file back.
    CHECK(viewer.setOutputs({outputMap("V1", 500, 500, 1000, 1000, 1.0)}));
    viewer.setSpeed(1.25);
    viewer.setSeed(9999);
    CHECK(viewer.loadLayout(saved).isEmpty());
    CHECK(viewer.seed() == 4242);
    CHECK(viewer.speed() == 3.0);
    CHECK(viewer.outputs().size() == 2);
    {
        const QVariantMap v1 = findOutput(viewer.outputs(), QStringLiteral("V1"));
        const QVariantMap v2 = findOutput(viewer.outputs(), QStringLiteral("V2"));
        CHECK(v1.value(QStringLiteral("x")).toDouble() == -1920.0);
        CHECK(v1.value(QStringLiteral("y")).toDouble() == -1080.0);
        CHECK(v2.value(QStringLiteral("x")).toDouble() == 0.0);
        CHECK(v2.value(QStringLiteral("dpr")).toDouble() == 2.0);
    }

    // --- Failed loads preserve outputs, seed and speed ----------------------
    {
        const QVariantList beforeOutputs = viewer.outputs();
        const quint64 beforeSeed = viewer.seed();
        const double beforeSpeed = viewer.speed();

        const QString badJson = stateDir.filePath(QStringLiteral("bad-json.json"));
        CHECK(writeFile(badJson, "{"));
        const QString badVersion = stateDir.filePath(QStringLiteral("bad-version.json"));
        CHECK(writeFile(badVersion,
            "{\"version\":2,\"seed\":7,\"speed\":9,\"outputs\":["
            "{\"id\":\"V1\",\"x\":0,\"y\":0,\"width\":1000,\"height\":1000,\"dpr\":1}]}"));
        const QString noOutputs = stateDir.filePath(QStringLiteral("no-outputs.json"));
        CHECK(writeFile(noOutputs,
            "{\"version\":1,\"seed\":7,\"speed\":9,\"outputs\":[]}"));
        const QString noUsable = stateDir.filePath(QStringLiteral("no-usable.json"));
        CHECK(writeFile(noUsable,
            "{\"version\":1,\"seed\":7,\"speed\":9,\"outputs\":["
            "{\"id\":\"V1\",\"x\":0,\"y\":0,\"width\":0,\"height\":0,\"dpr\":1}]}"));
        for (const QString &path : {badJson, badVersion, noOutputs, noUsable}) {
            CHECK(!viewer.loadLayout(path).isEmpty());
            CHECK(viewer.outputs() == beforeOutputs);
            CHECK(viewer.seed() == beforeSeed);
            CHECK(viewer.speed() == beforeSpeed);
        }

        const QString invalidSeedPath = stateDir.filePath(QStringLiteral("invalid-seed.json"));
        for (const char *seed : {"\"fast\"", "4.5", "-1", "\"18446744073709551616\"",
                                 "18446744073709551616", "null"}) {
            CHECK(writeFile(invalidSeedPath, QByteArray("{\"version\":1,\"seed\":")
                + seed + ",\"speed\":9,\"outputs\":["
                "{\"id\":\"V9\",\"x\":4000,\"y\":0,\"width\":1000,\"height\":1000,\"dpr\":1}]}"));
            CHECK(!viewer.loadLayout(invalidSeedPath).isEmpty());
            CHECK(viewer.outputs() == beforeOutputs);
            CHECK(viewer.seed() == beforeSeed);
            CHECK(viewer.speed() == beforeSpeed);
        }
        CHECK(!viewer.loadLayout(stateDir.filePath(QStringLiteral("missing.json"))).isEmpty());
        CHECK(viewer.outputs() == beforeOutputs);
        CHECK(viewer.seed() == beforeSeed);
        CHECK(viewer.speed() == beforeSpeed);
    }

    // --- Imports repair ids and overlaps in author order --------------------
    {
        const QString repairPath = stateDir.filePath(QStringLiteral("repair.json"));
        CHECK(writeFile(repairPath,
            "{\"version\":1,\"seed\":77,\"speed\":2,\"outputs\":["
            "{\"id\":\"V1\",\"x\":0,\"y\":0,\"width\":1000,\"height\":1000,\"dpr\":1},"
            "{\"id\":\"V1\",\"x\":0,\"y\":0,\"width\":1000,\"height\":1000,\"dpr\":1},"
            "{\"id\":\"V9\",\"x\":2400,\"y\":0,\"width\":1000,\"height\":1000,\"dpr\":1}]}"));
        CHECK(viewer.loadLayout(repairPath).isEmpty());
        CHECK(viewer.seed() == 77);
        CHECK(viewer.speed() == 2.0);
        const QVariantList outs = viewer.outputs();
        CHECK(outs.size() == 3);
        CHECK(outs.at(0).toMap().value(QStringLiteral("id")).toString() == QStringLiteral("V1"));
        CHECK(outs.at(1).toMap().value(QStringLiteral("id")).toString() == QStringLiteral("V2"));
        CHECK(outs.at(0).toMap().value(QStringLiteral("x")).toDouble() == 0.0);
        CHECK(outs.at(1).toMap().value(QStringLiteral("x")).toDouble() == -1000.0);
        CHECK(outs.at(1).toMap().value(QStringLiteral("y")).toDouble() == 0.0);
        CHECK(outs.at(2).toMap().value(QStringLiteral("id")).toString() == QStringLiteral("V9"));
    }

    // --- Provisional drags, no save/no regen, cancel, debounced drop --------
    viewer.setSpeed(1.0);
    viewer.setSeed(24301);
    CHECK(viewer.setOutputs({
        outputMap("V1", 0, 0, 1000, 1000, 1.0),
        outputMap("V2", 1200, 0, 1000, 1000, 1.0),
    }));
    // Immediate regeneration into the Survey baseline for this test.
    viewer.setVisualScene(galactic::VisualScene::Survey, 0);

    int generations = 0;
    quint64 generatedTick = 0;
    QElapsedTimer editClock;
    qint64 generatedAt = 0;
    QObject::connect(&viewer, &ViewerWorld::statusChanged, &app, [&] {
        ++generations;
        generatedTick = viewer.tick();
        if (editClock.isValid())
            generatedAt = editClock.elapsed();
    });

    CHECK(waitUntil([&]() { return viewer.tick() >= 60; }, 4000));
    CHECK(viewer.tick() >= 60);

    // Drag V1 over V2: provisional moves live, committed does not.
    const QVariantMap dragged = viewer.dragOutput(QStringLiteral("V1"), 600, 0);
    CHECK(dragged.value(QStringLiteral("x")).toDouble() == 600.0);
    CHECK(findOutput(viewer.outputs(), QStringLiteral("V1"))
              .value(QStringLiteral("x")).toDouble() == 600.0);
    CHECK(findOutput(viewer.outputs(), QStringLiteral("V2"))
              .value(QStringLiteral("x")).toDouble() == 1200.0);

    // Saving mid-drag stores committed geometry only (V1 still at 0).
    const QString duringPath = viewer.saveLayout(QStringLiteral("during-drag"));
    CHECK(!duringPath.isEmpty());
    {
        const QJsonArray outs =
            readJson(duringPath).value(QStringLiteral("outputs")).toArray();
        CHECK(outs.size() == 2);
        CHECK(outs.at(0).toObject().value(QStringLiteral("id")).toString()
              == QStringLiteral("V1"));
        CHECK(outs.at(0).toObject().value(QStringLiteral("x")).toDouble() == 0.0);
    }

    // Well past the 250 ms debounce: still no regeneration while dragging.
    const quint64 dragTick = viewer.tick();
    processFor(450);
    CHECK(viewer.tick() > dragTick && generations == 0);

    // Cancel restores committed geometry and never regenerates.
    const QVariantMap canceled = viewer.cancelDrag(QStringLiteral("V1"));
    CHECK(canceled.value(QStringLiteral("x")).toDouble() == 0.0);
    CHECK(findOutput(viewer.outputs(), QStringLiteral("V1"))
              .value(QStringLiteral("x")).toDouble() == 0.0);
    const quint64 cancelTick = viewer.tick();
    processFor(400);
    CHECK(viewer.tick() > cancelTick && generations == 0);

    // A drop commits the resolved placement and regenerates after the timer.
    CHECK(viewer.dragOutput(QStringLiteral("V1"), 600, 0)
              .value(QStringLiteral("x")).toDouble() == 600.0);
    const quint64 beforeDropTick = viewer.tick();
    CHECK(beforeDropTick >= 60);
    const QVariantMap dropped = viewer.dropOutput(QStringLiteral("V1"));
    CHECK(dropped.value(QStringLiteral("x")).toDouble() == 200.0);
    CHECK(dropped.value(QStringLiteral("y")).toDouble() == 0.0);
    CHECK(findOutput(viewer.outputs(), QStringLiteral("V1"))
              .value(QStringLiteral("x")).toDouble() == 200.0);
    CHECK(findOutput(viewer.outputs(), QStringLiteral("V2"))
              .value(QStringLiteral("x")).toDouble() == 1200.0);

    // Committed geometry is what the drop saved, not provisional.
    const QString afterPath = viewer.saveLayout(QStringLiteral("after-drop"));
    CHECK(!afterPath.isEmpty());
    {
        const QJsonArray outs =
            readJson(afterPath).value(QStringLiteral("outputs")).toArray();
        CHECK(outs.at(0).toObject().value(QStringLiteral("x")).toDouble() == 200.0);
    }

    // The World is rebuilt from the new committed union after the debounce:
    // the fresh World's tick is much lower than the pre-drop World's.
    CHECK(waitUntil([&]() { return viewer.tick() < beforeDropTick; }, 2500));
    CHECK(viewer.tick() < beforeDropTick);
    CHECK(generations == 1 && generatedTick == 0);

    // A drop can change only the settled Arrangement. The displayed tile is
    // already where it belongs, but the World must still regenerate once.
    CHECK(viewer.dragOutput(QStringLiteral("V1"), -150, 0)
              .value(QStringLiteral("x")).toDouble() == -150.0);
    const auto displayed = viewer.outputs();
    editClock.start();
    CHECK(viewer.dropOutput(QStringLiteral("V1"))
              .value(QStringLiteral("x")).toDouble() == -150.0);
    CHECK(viewer.outputs() == displayed);
    CHECK(generations == 1);
    CHECK(waitUntil([&] { return generations == 2; }, 2500));
    CHECK(generatedAt >= 250 && generatedTick == 0);
    processFor(300);
    CHECK(generations == 2);

    // The second commit restarts the debounce. Later no-ops, rejections and
    // provisional geometry leave that deadline and the settled layout intact.
    CHECK(!viewer.resizeOutput(QStringLiteral("V2"), 1300, 1000, 1).isEmpty());
    processFor(150);
    CHECK(generations == 2);
    editClock.restart();
    CHECK(!viewer.resizeOutput(QStringLiteral("V1"), 800, 1000, 1).isEmpty());
    processFor(150);
    CHECK(generations == 2);
    const qint64 previewAt = editClock.elapsed();
    CHECK(!viewer.dropOutput(QStringLiteral("V1")).isEmpty()); // idle
    CHECK(!viewer.resizeOutput(QStringLiteral("V1"), 800, 1000, 1).isEmpty()); // equivalent
    CHECK(viewer.dragOutput(QStringLiteral("V1"), 4200, 0)
              .value(QStringLiteral("x")).toDouble() == 4200.0);
    CHECK(viewer.dropOutput(QStringLiteral("V2")).isEmpty()); // wrong drag ID
    const QString finalPath = viewer.saveLayout(QStringLiteral("final-committed"));
    CHECK(!finalPath.isEmpty());
    const QJsonArray finalOutputs = readJson(finalPath).value(QStringLiteral("outputs")).toArray();
    CHECK(finalOutputs.size() == 2);
    CHECK(finalOutputs.at(0).toObject().value(QStringLiteral("x")).toDouble() == -150.0);
    CHECK(finalOutputs.at(0).toObject().value(QStringLiteral("width")).toDouble() == 800.0);
    CHECK(finalOutputs.at(1).toObject().value(QStringLiteral("width")).toDouble() == 1300.0);
    CHECK(waitUntil([&] { return generations == 3; }, 2500));
    CHECK(generatedAt >= 250 && generatedAt < previewAt + 250 && generatedTick == 0);
    CHECK(viewer.runToTick(120));

    ViewerWorld fresh;
    CHECK(fresh.loadLayout(finalPath).isEmpty());
    fresh.setVisualScene(galactic::VisualScene::Survey, 0);
    CHECK(fresh.runToTick(120));
    CHECK(waitUntil([&] { return viewer.tick() == 120 && fresh.tick() == 120; }, 4000));
    CHECK(!viewer.objects().isEmpty() && viewer.frame() == fresh.frame());
    CHECK(generations == 3);
    CHECK(findOutput(viewer.outputs(), QStringLiteral("V1"))
              .value(QStringLiteral("x")).toDouble() == 4200.0);

    // DPR-only, reorder-only and seed-only commits each schedule a new World.
    const auto v1 = outputMap("V1", -150, 0, 800, 1000, 2.0);
    const auto v2 = outputMap("V2", 1200, 0, 1300, 1000);
    CHECK(!viewer.cancelDrag(QStringLiteral("V1")).isEmpty());
    CHECK(!viewer.resizeOutput(QStringLiteral("V1"), 800, 1000, 2).isEmpty());
    CHECK(waitUntil([&] { return generations == 4; }, 2500));
    CHECK(generatedTick == 0);
    CHECK(viewer.setOutputs({v2, v1}));
    CHECK(viewer.outputs() == QVariantList({v2, v1}));
    CHECK(waitUntil([&] { return generations == 5; }, 2500));
    CHECK(generatedTick == 0);
    viewer.setSeed(24302);
    CHECK(waitUntil([&] { return generations == 6; }, 2500));
    CHECK(generatedTick == 0);
    processFor(300);
    CHECK(generations == 6);

    // --- Existing version-1 numeric-seed layout round trip ----------------
    {
        const QString legacyPath = stateDir.filePath(QStringLiteral("legacy-v1.json"));
        CHECK(writeFile(legacyPath,
            "\xef\xbb\xbf"
            "{\"version\":1,\"seed\":24301e0,\"speed\":3.0,\"outputs\":["
            "{\"id\":\"V1\",\"x\":-1920,\"y\":-1080,\"width\":1920,\"height\":1080,\"dpr\":1},"
            "{\"id\":\"V2\",\"x\":0,\"y\":-1080,\"width\":1920,\"height\":1080,\"dpr\":2}]}"));

        ViewerWorld legacy;
        CHECK(legacy.loadLayout(legacyPath).isEmpty());
        CHECK(legacy.seed() == 24301);
        CHECK(legacy.speed() == 3.0);
        const QVariantList loadedOutputs = legacy.outputs();
        CHECK(loadedOutputs.size() == 2);
        CHECK(findOutput(loadedOutputs, QStringLiteral("V1"))
                  .value(QStringLiteral("x")).toDouble() == -1920.0);
        CHECK(findOutput(loadedOutputs, QStringLiteral("V1"))
                  .value(QStringLiteral("y")).toDouble() == -1080.0);
        CHECK(findOutput(loadedOutputs, QStringLiteral("V2"))
                  .value(QStringLiteral("dpr")).toDouble() == 2.0);

        const QString resaved = legacy.saveLayout(QStringLiteral("legacy-resaved"));
        CHECK(!resaved.isEmpty());
        const QJsonObject resavedRoot = readJson(resaved);
        CHECK(resavedRoot.value(QStringLiteral("seed")).toInteger() == 24301);
        CHECK(resavedRoot.value(QStringLiteral("speed")).toDouble() == 3.0);

        ViewerWorld reread;
        CHECK(reread.loadLayout(resaved).isEmpty());
        CHECK(reread.seed() == 24301);
        CHECK(reread.speed() == 3.0);
        CHECK(reread.outputs() == loadedOutputs);
    }

    // --- Large seeds survive save/load exactly and rebuild the same World -
    for (const quint64 seed : {quint64(9007199254740993ULL),
                               quint64(18446744073709551615ULL)}) {
        ViewerWorld original;
        CHECK(original.setOutputs({
            outputMap("V1", 0, 0, 1000, 1000, 1.0),
            outputMap("V2", 1200, 0, 1000, 1000, 1.0),
        }));
        original.setSpeed(3.0);
        original.setSeed(seed);
        CHECK(original.seed() == seed);

        const QString saved = original.saveLayout(QStringLiteral("large-seed-%1").arg(seed));
        CHECK(!saved.isEmpty());
        const QJsonObject savedRoot = readJson(saved);
        CHECK(savedRoot.value(QStringLiteral("seed")).toString() == QString::number(seed));
        CHECK(savedRoot.value(QStringLiteral("speed")).toDouble() == 3.0);

        original.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(original.runToTick(120));
        CHECK(waitUntil([&]() { return original.tick() >= 120; }, 4000));
        const QVariantList originalObjects = original.objects();

        ViewerWorld reopened;
        CHECK(reopened.loadLayout(saved).isEmpty());
        CHECK(reopened.seed() == seed);
        CHECK(reopened.speed() == 3.0);
        CHECK(reopened.outputs() == original.outputs());
        reopened.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(reopened.runToTick(120));
        CHECK(waitUntil([&]() { return reopened.tick() >= 120; }, 4000));
        CHECK(reopened.objects() == originalObjects);
    }

    if (previousStateHome.isEmpty())
        qunsetenv("XDG_STATE_HOME");
    else
        qputenv("XDG_STATE_HOME", previousStateHome);

    return gctest::report("viewer-arrangement-integration");
}
