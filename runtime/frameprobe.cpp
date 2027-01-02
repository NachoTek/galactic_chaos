// runtime/frameprobe.cpp — composed-renderer frame-pacing probe (#16).
//
// Measures the SHIPPED composition (package/contents/ui/components/
// ComposedRenderer.qml) at a real output size on the nested Wayland
// compositor. The timing source is QQuickWindow::frameSwapped — the signal
// emitted after a frame is presented — not a QML animation callback:
//
//   interval[n] = t(frameSwapped n) - t(frameSwapped n-1)
//
// One QQuickView per output, each with its own ComposedRenderer sized to that
// output and positioned in the same World coordinate space. `driveFrames`
// makes the composition repaint every rendered frame, so the measured workload
// is a continuously painting wallpaper (the honest worst case); the shipping
// wallpaper repaints on the ~30 Hz publish tick instead.
//
// Warm-up is discarded (default 3 s), then intervals are collected for the
// duration (default 30 s) and reported as p50/p95/p99/max plus the count above
// 20 ms. Monotonic QElapsedTimer, nanosecond resolution — the Date.now()
// limitation documented for FrameMeter does not apply here.
//
// Modes:
//   --capture <file>   Run a WorldServiceClient, wait for a representative
//                      tick, write its published object list as a JSON fixture.
//   --animate          Measure an ANIMATED workload: an in-process
//                      galactic::World is generated from the outputs' real
//                      topology and advanced on the shipped ~30 Hz publish
//                      cadence, rebuilding the render object list from the
//                      core's own view model (buildViewModel) each publish.
//                      No bus and no service are involved. The RESULT reports
//                      per-view displacement (objects_moved,
//                      mean_displacement_px, max_displacement_px), the number
//                      of scene updates and a determinism self-check that
//                      re-runs the same seed/schedule and compares the final
//                      World state digest.
//   (default)          Measure the composition against --fixture.
//
// Build target: galactic-chaos-frame-probe (not installed, not a ctest).
// The Qt-free core headers come FIRST: Qt's `emit` keyword macro would
// otherwise rewrite Cycle::emit() and break the parse.
#include "core/topology.h"
#include "core/viewmodel.h"
#include "core/visualscene.h"

#include "render/nebulatexture.h"
#include "worldserviceclient.h"
#include "worldservice/simhost.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickView>
#include <QRectF>
#include <QScreen>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr double kTooLongMs = 2000.0; // a stall longer than this is not a frame

struct Options
{
    QString qmlPath;
    QString fixturePath;
    QString capturePath;
    bool captureSpecified = false;
    QString label = "run";
    QString rawDir;
    int captureWidth = 0;    // World width of the captured fixture, for scaling
    int captureHeight = 0;
    int outputs = 1;
    QString screenName;
    bool screenSpecified = false;
    int quality = 0;         // 0..2, or -1 with --auto
    bool autoQuality = false;
    int multiply = 1;
    double warmupSeconds = 3.0;
    double durationSeconds = 30.0;
    bool animate = false;
    bool publishOnly = false;
    int visualDensity = 0;
    galactic::VisualScene scene = galactic::VisualScene::Survey;
    unsigned long long animateSeed = 24301;
    double animateSpeed = 1.0;
    int animateHz = 30;      // the shipped publish cadence (WorldService default)
    qulonglong atTick = 850; // capture: representative published tick
    int captureTimeoutMs = 60000;
};

struct FrameSample
{
    qint64 ns = 0;
    double dtMs = 0.0;
};

struct Recorder
{
    QVector<FrameSample> samples;
    qint64 lastNs = 0;

    void onFrame(qint64 nowNs)
    {
        if (lastNs > 0) {
            const double dt = double(nowNs - lastNs) / 1.0e6;
            if (dt > 0.0 && dt < kTooLongMs)
                samples.push_back({nowNs, dt});
        }
        lastNs = nowNs;
    }

    QVector<double> between(qint64 fromNs, qint64 toNs) const
    {
        QVector<double> values;
        for (const FrameSample &s : samples)
            if (s.ns > fromNs && s.ns <= toNs)
                values.push_back(s.dtMs);
        return values;
    }
};

double nearestRank(const QVector<double> &sorted, double p)
{
    if (sorted.isEmpty())
        return 0.0;
    const int rank = std::max(1, int(std::ceil(p * sorted.size())));
    return sorted[std::min(rank, int(sorted.size())) - 1];
}

struct Stats
{
    int frames = 0;
    double p50 = 0.0, p95 = 0.0, p99 = 0.0, max = 0.0, mean = 0.0;
    int over20 = 0;

    static Stats from(QVector<double> values)
    {
        Stats s;
        s.frames = values.size();
        if (values.isEmpty())
            return s;
        double sum = 0.0;
        for (double v : values)
            sum += v;
        s.mean = sum / values.size();
        std::sort(values.begin(), values.end());
        s.p50 = nearestRank(values, 0.50);
        s.p95 = nearestRank(values, 0.95);
        s.p99 = nearestRank(values, 0.99);
        s.max = values.last();
        for (double v : values)
            if (v > 20.0)
                ++s.over20;
        return s;
    }

    QJsonObject toJson() const
    {
        auto r2 = [](double v) { return std::round(v * 100.0) / 100.0; };
        QJsonObject o;
        o["frames"] = frames;
        o["p50_ms"] = r2(p50);
        o["p95_ms"] = r2(p95);
        o["p99_ms"] = r2(p99);
        o["max_ms"] = r2(max);
        o["mean_ms"] = r2(mean);
        o["over20ms"] = over20;
        o["fps_from_p95"] = p95 > 0.0 ? r2(1000.0 / p95) : 0.0;
        return o;
    }
};

void usage(const char *argv0)
{
    std::printf(
        "usage: %s [--qml FILE] [--fixture FILE] [--capture FILE]\n"
        "          [--capture-width N] [--capture-height N] [--at-tick T]\n"
        "          [--outputs N] [--screen NAME] [--quality 0|1|2] [--auto] [--multiply N]\n"
        "          [--warmup S] [--duration S] [--label NAME] [--raw-dir DIR]\n"
        "          [--animate [--animate-seed N] [--animate-speed F] [--animate-hz N]]\n"
        "          [--publish-only] [--visual-density N] [--scene survey]\n",
        argv0);
}

bool parseArgs(int argc, char **argv, Options *opt, QString *error)
{
    auto value = [&](int &i, const QString &arg) -> QString {
        if (i + 1 >= argc) {
            *error = arg + " needs a value";
            return QString();
        }
        return QString::fromLocal8Bit(argv[++i]);
    };
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == "--qml") opt->qmlPath = value(i, arg);
        else if (arg == "--fixture") opt->fixturePath = value(i, arg);
        else if (arg == "--capture") {
            opt->captureSpecified = true;
            opt->capturePath = value(i, arg);
        }
        else if (arg == "-platform" || arg == "--platform") {
            if (i + 1 >= argc) {
                *error = arg + " needs a value";
                return false;
            }
            ++i; // Leave Qt's platform option and value for QGuiApplication.
        }
        else if (arg.startsWith("-platform=") || arg.startsWith("--platform=")) {
            // Qt platform option; QGuiApplication consumes it from argv.
        }
        else if (arg == "--label") opt->label = value(i, arg);
        else if (arg == "--raw-dir") opt->rawDir = value(i, arg);
        else if (arg == "--capture-width") opt->captureWidth = value(i, arg).toInt();
        else if (arg == "--capture-height") opt->captureHeight = value(i, arg).toInt();
        else if (arg == "--outputs") opt->outputs = value(i, arg).toInt();
        else if (arg == "--screen") {
            if (opt->screenSpecified) {
                *error = "--screen may only be specified once";
                return false;
            }
            opt->screenSpecified = true;
            opt->screenName = value(i, arg);
        }
        else if (arg == "--quality") opt->quality = value(i, arg).toInt();
        else if (arg == "--multiply") opt->multiply = value(i, arg).toInt();
        else if (arg == "--warmup") opt->warmupSeconds = value(i, arg).toDouble();
        else if (arg == "--duration") opt->durationSeconds = value(i, arg).toDouble();
        else if (arg == "--at-tick") opt->atTick = value(i, arg).toULongLong();
        else if (arg == "--capture-timeout") opt->captureTimeoutMs = value(i, arg).toInt();
        else if (arg == "--animate") opt->animate = true;
        else if (arg == "--animate-seed") opt->animateSeed = value(i, arg).toULongLong();
        else if (arg == "--animate-speed") opt->animateSpeed = value(i, arg).toDouble();
        else if (arg == "--animate-hz") opt->animateHz = value(i, arg).toInt();
        else if (arg == "--publish-only") opt->publishOnly = true;
        else if (arg == "--visual-density") {
            bool ok = false;
            opt->visualDensity = value(i, arg).toInt(&ok);
            if (!ok || opt->visualDensity < 1 || opt->visualDensity > galactic::kMaxVisualDensity)
                *error = "--visual-density must be an integer from 1 to 1200";
        } else if (arg == "--scene") {
            if (!galactic::parseVisualScene(value(i, arg).toStdString(), opt->scene))
                *error = "unknown prototype scene";
        } else if (arg == "--auto") opt->autoQuality = true;
        else if (arg == "-h" || arg == "--help") { usage(argv[0]); std::exit(0); }
        else { *error = "unknown option: " + arg; return false; }
        if (!error->isEmpty())
            return false;
    }
    if (opt->captureSpecified && opt->screenSpecified) {
        *error = "--screen cannot be combined with --capture";
        return false;
    }
    if (opt->captureSpecified && opt->capturePath.isEmpty()) {
        *error = "--capture needs a non-empty output path";
        return false;
    }
    if (!opt->captureSpecified && opt->qmlPath.isEmpty()) {
        *error = "measurement mode needs --qml (ComposedRenderer.qml)";
        return false;
    }
    if (!opt->captureSpecified && !opt->animate && opt->fixturePath.isEmpty()) {
        *error = "measurement mode needs --fixture or --animate";
        return false;
    }
    if (opt->outputs < 1) {
        *error = "--outputs must be >= 1";
        return false;
    }
    if (opt->screenSpecified && opt->screenName.isEmpty()) {
        *error = "--screen needs a non-empty output name";
        return false;
    }
    if (opt->screenSpecified && opt->outputs != 1) {
        *error = QStringLiteral("--screen selects a single output and cannot be combined with --outputs %1")
                     .arg(opt->outputs);
        return false;
    }
    if (!opt->animate && (opt->visualDensity > 0 || opt->publishOnly)) {
        *error = "prototype measurement requires --animate";
        return false;
    }
    if (opt->animate && (opt->animateHz < 1 || opt->animateHz > 240)) {
        *error = "--animate-hz must be between 1 and 240";
        return false;
    }
    if (opt->animate && !(opt->animateSpeed > 0.0)) {
        *error = "--animate-speed must be > 0";
        return false;
    }
    return true;
}

bool readFixture(const QString &path, QVariantList *objects, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = "cannot open fixture " + path;
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isArray()) {
        *error = "invalid fixture JSON: " + parseError.errorString();
        return false;
    }
    *objects = doc.array().toVariantList();
    return !objects->isEmpty();
}

// ---------------------------------------------------------------------------
// --animate support.
//
// The animated workload is the SHIPPED simulation, not a fixture translation:
// galactic::World is generated from the outputs' real topology and advanced on
// the shipped 30 Hz publish cadence, and the object list handed to the renderer
// is the core's own view model (reusing src/core/viewmodel.cpp). The Wallpaper
// client receives exactly this shape from the service (see src/worldservice/
// simhost.cpp objectToMap), so the composition renders the same dictionaries.
// ---------------------------------------------------------------------------
QVariantList frameObjects(const galactic::RenderFrame &frame)
{
    QVariantList list;
    list.reserve(int(frame.objects.size() + frame.clouds.size()));
    for (const galactic::RenderObject &object : frame.objects)
        list.push_back(gc::objectToMap(object));
    for (const galactic::RenderObject &cloud : frame.clouds)
        list.push_back(gc::objectToMap(cloud));
    return list;
}

// Advance a World to the simulated time of publish index `n` (1-based) at the
// shipped publish cadence and speed. Shared by the measured World and the
// determinism reference so both take exactly the same fixed steps.
void stepWorldTo(galactic::World &world, int n, int hz, double speed)
{
    const double target = double(n) / double(hz) * speed;
    // The fixed 1/120 s timestep means a 30 Hz publish is 4 steps; the epsilon
    // only absorbs floating-point representation, never a whole step.
    while (world.elapsedSeconds() + 1.0e-9 < target)
        world.step();
}

struct MotionStats
{
    int matched = 0;  // bodies present in both the first and last publish
    int moved = 0;    // of those, bodies displaced by more than 0.01 logical px
    double mean = 0.0;
    double max = 0.0;
};

MotionStats displacementStats(const std::map<unsigned long long, QPointF> &first,
                              const std::map<unsigned long long, QPointF> &last,
                              const QRectF *viewRect)
{
    MotionStats stats;
    double sum = 0.0;
    for (const auto &entry : first) {
        const auto it = last.find(entry.first);
        if (it == last.end())
            continue;
        if (viewRect && !viewRect->contains(entry.second))
            continue;
        ++stats.matched;
        const double dx = it->second.x() - entry.second.x();
        const double dy = it->second.y() - entry.second.y();
        const double distance = std::hypot(dx, dy);
        sum += distance;
        stats.max = std::max(stats.max, distance);
        if (distance > 0.01)
            ++stats.moved;
    }
    if (stats.matched > 0)
        stats.mean = sum / stats.matched;
    return stats;
}

struct Animator
{
    galactic::Topology topology;
    unsigned long long seed = 0;
    int hz = 30;
    double speed = 1.0;
    std::unique_ptr<galactic::World> world;
    int updates = 0;
    std::map<unsigned long long, QPointF> first;
    std::map<unsigned long long, QPointF> last;

    void start(const galactic::Topology &topo, unsigned long long worldSeed, int publishHz,
               double worldSpeed, int density, galactic::VisualScene scene)
    {
        topology = topo;
        seed = worldSeed;
        hz = publishHz;
        speed = worldSpeed;
        world = std::make_unique<galactic::World>(density > 0
            ? galactic::makeVisualWorld(topo, seed, density, scene)
            : galactic::World::generate(topo, seed));
        capture(first);
        capture(last);
    }

    void capture(std::map<unsigned long long, QPointF> &into) const
    {
        const galactic::RenderFrame frame = galactic::buildViewModel(*world);
        for (const galactic::RenderObject &object : frame.objects)
            into[object.id] = QPointF(object.x, object.y);
        for (const galactic::RenderObject &cloud : frame.clouds)
            into[cloud.id] = QPointF(cloud.x, cloud.y);
    }

    void advance()
    {
        stepWorldTo(*world, updates + 1, hz, speed);
        ++updates;
        capture(last);
    }

    QVariantList objects() const { return frameObjects(galactic::buildViewModel(*world)); }
};

int runCapture(int argc, char **argv, const Options &opt)
{
    if (opt.capturePath.isEmpty()) {
        std::fprintf(stderr, "frameprobe: --capture needs a non-empty output path\n");
        return 2;
    }
    QCoreApplication app(argc, argv);
    Q_UNUSED(app);

    WorldServiceClient client;
    client.start();

    QEventLoop loop;
    QTimer poll;
    poll.setInterval(100);
    QObject::connect(&poll, &QTimer::timeout, [&]() {
        if (client.status() == WorldServiceClient::Ready && client.tick() >= opt.atTick)
            loop.quit();
    });
    QTimer::singleShot(opt.captureTimeoutMs, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();

    if (client.status() != WorldServiceClient::Ready) {
        std::fprintf(stderr, "frameprobe: service never became Ready: %s\n",
                     qPrintable(client.lastError()));
        return 1;
    }

    // One more publish interval so the list is a complete published frame.
    QEventLoop settle;
    QTimer::singleShot(120, &settle, &QEventLoop::quit);
    settle.exec();

    QVariantList objects = client.objects();
    std::sort(objects.begin(), objects.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("id").toString() < b.toMap().value("id").toString();
    });

    QJsonArray array;
    for (const QVariant &v : objects)
        array.append(QJsonObject::fromVariantMap(v.toMap()));

    QFile out(opt.capturePath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        std::fprintf(stderr, "frameprobe: cannot write %s\n", qPrintable(opt.capturePath));
        return 1;
    }
    out.write(QJsonDocument(array).toJson(QJsonDocument::Indented));
    out.close();

    int stars = 0, clouds = 0, masses = 0, holes = 0, other = 0;
    for (const QVariant &v : objects) {
        const QString kind = v.toMap().value("kind").toString();
        if (kind == "star") ++stars;
        else if (kind == "nebula" || kind == "supernova-remnant") ++clouds;
        else if (kind == "central" || kind == "central-mass") ++masses;
        else if (kind == "blackhole" || kind == "black-hole") ++holes;
        else ++other;
    }
    std::printf("CAPTURE tick=%llu objects=%d stars=%d clouds=%d central=%d "
                "blackholes=%d other=%d file=%s\n",
                static_cast<unsigned long long>(client.tick()), int(objects.size()),
                stars, clouds, masses, holes, other, qPrintable(opt.capturePath));
    return 0;
}

int runMeasure(int argc, char **argv, Options opt)
{
    QGuiApplication app(argc, argv);
    if (opt.animate && opt.multiply != 1) {
        // Animation owns the object list; stress tiling would not be a scene.
        std::fprintf(stderr, "frameprobe: --multiply ignored with --animate\n");
        opt.multiply = 1;
    }

    QVariantList objects;
    QString error;
    if (!opt.animate) {
        if (!readFixture(opt.fixturePath, &objects, &error)) {
            std::fprintf(stderr, "frameprobe: %s\n", qPrintable(error));
            return 2;
        }
    }

    QList<QScreen *> screens = QGuiApplication::screens();
    std::sort(screens.begin(), screens.end(), [](QScreen *a, QScreen *b) {
        if (a->geometry().x() != b->geometry().x())
            return a->geometry().x() < b->geometry().x();
        return a->name() < b->name();
    });
    QScreen *selectedScreen = nullptr;
    if (opt.screenSpecified) {
        QList<QScreen *> matches;
        for (QScreen *screen : screens) {
            if (screen->name() == opt.screenName)
                matches.push_back(screen);
        }
        if (matches.isEmpty()) {
            QStringList names;
            for (QScreen *screen : screens) {
                const QString name = screen->name();
                names.push_back(name.isEmpty() ? QStringLiteral("<unnamed>")
                                               : QStringLiteral("'%1'").arg(name));
            }
            std::fprintf(stderr,
                         "frameprobe: screen '%s' not found; Qt sees %s\n",
                         qPrintable(opt.screenName),
                         names.isEmpty() ? "(no screens)"
                                         : qPrintable(names.join(QStringLiteral(", "))));
            return 1;
        }
        if (matches.size() > 1) {
            std::fprintf(stderr,
                         "frameprobe: screen '%s' is ambiguous: %lld Qt screens share that name\n",
                         qPrintable(opt.screenName),
                         static_cast<long long>(matches.size()));
            return 1;
        }
        selectedScreen = matches.first();
        screens = QList<QScreen *>{selectedScreen};
    }
    if (screens.size() < opt.outputs) {
        std::fprintf(stderr, "frameprobe: wanted %d output(s), Qt sees %lld\n",
                     opt.outputs, static_cast<long long>(screens.size()));
        return 1;
    }

    // Total World span of the chosen views, so a fixture captured at another
    // resolution is scaled to cover exactly this run's World.
    double worldX0 = 0.0, worldY0 = 0.0, worldX1 = 0.0, worldY1 = 0.0;
    for (int i = 0; i < opt.outputs; ++i) {
        const QRect g = screens[i]->geometry();
        if (i == 0) {
            worldX0 = g.x(); worldY0 = g.y();
            worldX1 = g.x() + g.width(); worldY1 = g.y() + g.height();
        } else {
            worldX0 = std::min<double>(worldX0, g.x());
            worldY0 = std::min<double>(worldY0, g.y());
            worldX1 = std::max<double>(worldX1, g.x() + g.width());
            worldY1 = std::max<double>(worldY1, g.y() + g.height());
        }
    }
    const double captureW = opt.captureWidth > 0 ? opt.captureWidth : (worldX1 - worldX0);
    const double captureH = opt.captureHeight > 0 ? opt.captureHeight : (worldY1 - worldY0);
    const double sx = captureW > 0.0 ? (worldX1 - worldX0) / captureW : 1.0;
    const double sy = captureH > 0.0 ? (worldY1 - worldY0) / captureH : 1.0;

    // Animated mode owns its workload: one real World generated from exactly
    // these outputs' topology, advanced on the shipped publish cadence.
    std::unique_ptr<Animator> animator;
    if (opt.animate) {
        std::vector<galactic::DisplayRect> displays;
        displays.reserve(std::size_t(opt.outputs));
        for (int i = 0; i < opt.outputs; ++i) {
            const QScreen *screen = screens[i];
            const QRect g = screen->geometry();
            galactic::DisplayRect display;
            display.id = screen->name().toStdString();
            display.x = double(g.x());
            display.y = double(g.y());
            display.width = double(g.width());
            display.height = double(g.height());
            display.devicePixelRatio = screen->devicePixelRatio();
            displays.push_back(display);
        }
        animator = std::make_unique<Animator>();
        animator->start(galactic::Topology(std::move(displays)),
                        static_cast<unsigned long long>(opt.animateSeed), opt.animateHz,
                        opt.animateSpeed, opt.visualDensity, opt.scene);
        std::fprintf(stderr,
                     "frameprobe: animate seed=%llu speed=%.3f hz=%d objects=%d\n",
                     opt.animateSeed, opt.animateSpeed, opt.animateHz,
                     int(animator->objects().size()));
        std::fflush(stderr);
    }

    std::fprintf(stderr, "frameprobe: screens=%lld choosing outputs=%d\n",
                 static_cast<long long>(screens.size()), opt.outputs);
    std::fflush(stderr);

    QQmlEngine engine;
    engine.addImageProvider(QStringLiteral("galacticchaos-nebula"),
                            new gc::NebulaTextureProvider);
    QList<QQuickView *> views;
    QList<Recorder *> recorders;
    QPointer<QScreen> selectedScreenGuard;
    bool selectedScreenLost = false;
    QEventLoop loop;
    const bool hasSelectedScreen = selectedScreen != nullptr;
    const auto markSelectedScreenLost = [&]() {
        if (selectedScreenLost)
            return;
        selectedScreenLost = true;
        for (QQuickView *view : views)
            view->hide();
        loop.quit();
    };
    auto selectedScreenWasLost = [&]() -> bool {
        if (hasSelectedScreen && !selectedScreenLost
            && (!selectedScreenGuard
                || !QGuiApplication::screens().contains(selectedScreenGuard.data())))
            markSelectedScreenLost();
        return selectedScreenLost;
    };
    if (hasSelectedScreen) {
        selectedScreenGuard = selectedScreen;
        QObject::connect(&app, &QGuiApplication::screenRemoved, &loop,
                         [&](QScreen *removed) {
                             if (removed == selectedScreenGuard.data())
                                 markSelectedScreenLost();
                         });
        QObject::connect(selectedScreen, &QObject::destroyed, &loop,
                         [&]() { markSelectedScreenLost(); });
    }
    const auto closeViews = [&]() {
        for (QQuickView *view : views)
            view->close();
        qDeleteAll(views);
        views.clear();
    };
    const auto abortSelectedScreenLost = [&](const char *when) -> int {
        std::fprintf(stderr,
                     "frameprobe: selected screen '%s' was lost (%s); aborting\n",
                     qPrintable(opt.screenName), when);
        closeViews();
        return 1;
    };
    QElapsedTimer clock;
    clock.start();

    // The object list every view renders. Identical for all views: the layers
    // clip to their own World rectangle, exactly as with the service's
    // published list. Animated mode rebuilds it on every publish instead.
    QVariantList baseObjects;
    if (animator) {
        objects = animator->objects();
        baseObjects = objects;
    } else {
        const int cols = 2;
        baseObjects.reserve(objects.size() * opt.multiply);
        // Stress copies are tiled across quadrants of the World and the base
        // scene is shrunk into each tile, so all copies cover distinct pixels
        // rather than overdrawing the same ones.
        const double shrink = opt.multiply > 1 ? 2.0 : 1.0;
        for (int k = 0; k < opt.multiply; ++k) {
            for (const QVariant &value : objects) {
                QVariantMap obj = value.toMap();
                obj["id"] = QStringLiteral("%1-m%2").arg(obj.value("id").toString()).arg(k);
                const double tileX = (k % cols) * (worldX1 - worldX0) / cols;
                const double tileY = ((k / cols) % cols) * (worldY1 - worldY0) / cols;
                obj["x"] = obj.value("x").toDouble() * sx / shrink + worldX0 + tileX;
                obj["y"] = obj.value("y").toDouble() * sy / shrink + worldY0 + tileY;
                baseObjects.push_back(obj);
            }
        }
    }

    for (int i = 0; i < opt.outputs; ++i) {
        if (selectedScreenWasLost())
            return abortSelectedScreenLost("before showing a window");
        QScreen *screen = screens[i];
        const QString screenName = screen->name();
        const QRect geo = screen->geometry();

        QQuickView *view = new QQuickView(&engine, nullptr);
        views.push_back(view);
        view->setColor(Qt::black);
        view->setScreen(screen);
        QObject::connect(view, &QQuickWindow::screenChanged, &loop,
                         [&](QScreen *newScreen) {
                             if (hasSelectedScreen
                                 && (!newScreen || newScreen != selectedScreenGuard.data()))
                                 markSelectedScreenLost();
                         });
        view->setResizeMode(QQuickView::SizeRootObjectToView);
        view->setSource(QUrl::fromLocalFile(opt.qmlPath));
        if (view->status() != QQuickView::Ready) {
            for (const QQmlError &e : view->errors())
                std::fprintf(stderr, "frameprobe: QML error: %s\n",
                             qPrintable(e.toString()));
            return 1;
        }
        QQuickItem *rootItem = view->rootObject();
        if (!rootItem) {
            std::fprintf(stderr, "frameprobe: no QML root object\n");
            return 1;
        }
        rootItem->setProperty("objects", baseObjects);
        rootItem->setProperty("viewX", double(geo.x()));
        rootItem->setProperty("viewY", double(geo.y()));
        rootItem->setProperty("qualityPin", opt.autoQuality ? -1 : opt.quality);
        rootItem->setProperty("autoQuality", opt.autoQuality);
        rootItem->setProperty("meterRunning", opt.autoQuality);
        rootItem->setProperty("driveFrames", !opt.publishOnly);

        view->setGeometry(geo);
        if (selectedScreenWasLost())
            return abortSelectedScreenLost("during QML setup before show");
        view->showFullScreen();
        std::fprintf(stderr, "frameprobe: view %d shown on %s %dx%d\n", i,
                     qPrintable(screenName), geo.width(), geo.height());
        std::fflush(stderr);

        Recorder *rec = new Recorder;
        recorders.push_back(rec);
        QObject::connect(view, &QQuickWindow::frameSwapped, view,
                         [rec, &clock]() { rec->onFrame(clock.nsecsElapsed()); });
        if (selectedScreenWasLost())
            return abortSelectedScreenLost("while showing the probe");
    }

    qint64 filterStartNs = 0;
    qint64 filterEndNs = 0;
    QVector<int> qualityTrace;
    // Per-view drawn counts sampled DURING the measured window. Reading them
    // only after the event loop is what produced the misleading `stars:4`
    // header: the layers recompute on every size/publish change, and a final
    // resize/close can recompute against a zero-sized item. These samples are
    // the per-view numbers; the workload totals come from the fed object list.
    struct DrawnSnapshot
    {
        int stars = 0;
        int clouds = 0;
        int masses = 0;
        int holes = 0;
        int width = 0;
        int height = 0;
    };
    QVector<DrawnSnapshot> drawnLast(views.size());
    QTimer qualityTimer;
    qualityTimer.setInterval(250);
    QObject::connect(&qualityTimer, &QTimer::timeout, [&]() {
        if (views.isEmpty())
            return;
        const int q = views.first()->rootObject()->property("activeQuality").toInt();
        if (qualityTrace.isEmpty() || qualityTrace.last() != q)
            qualityTrace.push_back(q);
        for (int i = 0; i < views.size(); ++i) {
            QQuickItem *root = views[i]->rootObject();
            DrawnSnapshot snapshot;
            snapshot.stars = root->property("starCount").toInt();
            snapshot.clouds = root->property("cloudCount").toInt();
            snapshot.masses = root->property("massCount").toInt();
            snapshot.holes = root->property("blackHoleCount").toInt();
            snapshot.width = int(root->width());
            snapshot.height = int(root->height());
            drawnLast[i] = snapshot;
        }
    });
    qualityTimer.start();

    // Animated workload: publish a new object list on the shipped 30 Hz
    // cadence. The schedule is index-based (simulated time = index / hz *
    // speed), so timer jitter cannot change any published state.
    const int totalUpdates = animator
        ? int(std::ceil((opt.warmupSeconds + opt.durationSeconds) * double(opt.animateHz)))
        : 0;
    QVector<int> paintsAtStart(views.size());
    QVector<int> paintsAtEnd(views.size());
    int updatesAtStart = 0;
    int updatesAtEnd = 0;
    QTimer animateTimer;
    animateTimer.setTimerType(Qt::PreciseTimer);
    if (animator) {
        animateTimer.setInterval(std::max(1, 1000 / opt.animateHz));
        QObject::connect(&animateTimer, &QTimer::timeout, [&]() {
            if (!animator || animator->updates >= totalUpdates)
                return;
            animator->advance();
            const QVariantList list = animator->objects();
            for (QQuickView *view : views) {
                QQuickItem *root = view->rootObject();
                root->setProperty("objects", list);
                if (opt.publishOnly)
                    QMetaObject::invokeMethod(root, "refresh");
            }
        });
        animateTimer.start();
    }
    QTimer::singleShot(int(opt.warmupSeconds * 1000.0), &app, [&]() {
        filterStartNs = clock.nsecsElapsed();
        filterEndNs = filterStartNs + qint64(opt.durationSeconds * 1.0e9);
        if (opt.publishOnly && animator) {
            updatesAtStart = animator->updates;
            for (int i = 0; i < views.size(); ++i)
                paintsAtStart[i] = views[i]->rootObject()->property("objectPaintCount").toInt();
            QTimer::singleShot(int(opt.durationSeconds * 1000.0), Qt::PreciseTimer, &app, [&]() {
                updatesAtEnd = animator->updates;
                for (int i = 0; i < views.size(); ++i)
                    paintsAtEnd[i] = views[i]->rootObject()->property("objectPaintCount").toInt();
            });
        }
    });

    QTimer::singleShot(int((opt.warmupSeconds + opt.durationSeconds) * 1000.0) + 250,
                       &loop, &QEventLoop::quit);
    QTimer::singleShot(int((opt.warmupSeconds + opt.durationSeconds) * 1000.0) + 1500,
                       &loop, &QEventLoop::quit); // hard fail-safe
    std::fprintf(stderr, "frameprobe: entering event loop\n");
    std::fflush(stderr);
    loop.exec();
    std::fprintf(stderr, "frameprobe: event loop exited\n");
    std::fflush(stderr);
    if (selectedScreenWasLost())
        return abortSelectedScreenLost("before reporting a result");

    // If the event loop ended without the end filter (e.g. SIGTERM), still
    // report whatever was collected up to now.
    if (filterEndNs == 0)
        filterStartNs = 0;

    QVector<double> all;
    QJsonArray viewJson;
    auto r2 = [](double v) { return std::round(v * 100.0) / 100.0; };
    for (int i = 0; i < recorders.size(); ++i) {
        QVector<double> values = recorders[i]->between(filterStartNs, filterEndNs);
        Stats s = Stats::from(values);
        QJsonObject vj = s.toJson();
        vj["view"] = i;
        if (opt.publishOnly) {
            vj["scene_paints"] = paintsAtEnd[i] - paintsAtStart[i];
            vj["scene_paint_hz"] = r2((paintsAtEnd[i] - paintsAtStart[i]) / opt.durationSeconds);
        }
        vj["screen"] = views[i]->screen()->name();
        vj["logical_width"] = views[i]->screen()->geometry().width();
        vj["logical_height"] = views[i]->screen()->geometry().height();
        vj["dpr"] = views[i]->screen()->devicePixelRatio();
        // Per-view drawn counts sampled while the measured window was running.
        const DrawnSnapshot &ds = drawnLast[i];
        vj["drawn_stars"] = ds.stars;
        vj["drawn_clouds"] = ds.clouds;
        vj["drawn_masses"] = ds.masses;
        vj["drawn_holes"] = ds.holes;
        vj["drawn_item_width"] = ds.width;
        vj["drawn_item_height"] = ds.height;
        vj["animated"] = bool(animator);
        if (animator) {
            const QRect g = screens[i]->geometry();
            const QRectF rect(double(g.x()), double(g.y()), double(g.width()),
                              double(g.height()));
            MotionStats ms = displacementStats(animator->first, animator->last, &rect);
            QString basis = QStringLiteral("view_rect");
            if (ms.matched == 0) {
                // A view that contains none of the moving bodies still gets an
                // honest number: report the whole-World displacement and say so.
                ms = displacementStats(animator->first, animator->last, nullptr);
                basis = QStringLiteral("world_fallback");
            }
            vj["scene_updates"] = animator->updates;
            vj["objects_matched"] = ms.matched;
            vj["objects_moved"] = ms.moved;
            vj["mean_displacement_px"] = r2(ms.mean);
            vj["max_displacement_px"] = r2(ms.max);
            vj["displacement_basis"] = basis;
        }
        viewJson.append(vj);
        all += values;
        if (!opt.rawDir.isEmpty() && !values.isEmpty()) {
            QDir().mkpath(opt.rawDir);
            QFile f(QStringLiteral("%1/%2-view%3.txt").arg(opt.rawDir, opt.label).arg(i));
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                for (double v : values)
                    f.write(QByteArray::number(v, 'f', 3) + '\n');
            }
        }
    }

    // Workload totals come from the object list actually handed to the views,
    // never from one view's post-clip layer counters. That counter mix-up is
    // what made a two-output run print `stars:4, masses:1` next to
    // `objects:81`: it was view 0's clipped drawnCount, not the workload.
    const QVariantList workload = animator ? animator->objects() : baseObjects;
    const Stats total = Stats::from(all);
    QQuickItem *first = views.isEmpty() ? nullptr : views.first()->rootObject();
    const int activeQuality = first ? first->property("activeQuality").toInt() : -1;
    int stars = 0, clouds = 0, masses = 0, holes = 0, other = 0;
    for (const QVariant &v : workload) {
        const QString kind = v.toMap().value("kind").toString();
        if (kind == "star") ++stars;
        else if (kind == "nebula" || kind == "supernova-remnant") ++clouds;
        else if (kind == "central" || kind == "central-mass") ++masses;
        else if (kind == "blackhole" || kind == "black-hole") ++holes;
        else ++other;
    }

    // Determinism self-check: regenerate the same World from the same seed and
    // topology and replay exactly the published schedule. Identical final state
    // digest means identical displacement for identical timestamps.
    bool deterministic = true;
    QString stateDigest;
    if (animator) {
        galactic::World reference = opt.visualDensity > 0
            ? galactic::makeVisualWorld(animator->topology, animator->seed, opt.visualDensity, opt.scene)
            : galactic::World::generate(animator->topology, animator->seed);
        for (int n = 1; n <= animator->updates; ++n)
            stepWorldTo(reference, n, animator->hz, animator->speed);
        deterministic = reference.stateDigest() == animator->world->stateDigest()
            && reference.tick() == animator->world->tick();
        stateDigest = QString::number(animator->world->stateDigest());
        std::fprintf(stderr,
                     "frameprobe: animate self-check updates=%d tick=%llu digest=%s %s\n",
                     animator->updates,
                     static_cast<unsigned long long>(animator->world->tick()),
                     qPrintable(stateDigest),
                     deterministic ? "IDENTICAL" : "MISMATCH");
        std::fflush(stderr);
    }

    QJsonObject result = total.toJson();
    result["label"] = opt.label;
    result["outputs"] = opt.outputs;
    result["scene"] = QStringLiteral("%1x%2").arg(int(worldX1 - worldX0)).arg(int(worldY1 - worldY0));
    result["fixture"] = animator ? QString() : opt.fixturePath;
    result["multiply"] = opt.multiply;
    result["objects"] = int(workload.size());
    result["stars"] = stars;
    result["clouds"] = clouds;
    result["masses"] = masses;
    result["blackholes"] = holes;
    result["other"] = other;
    result["animated"] = bool(animator);
    if (animator) {
        result["animate_seed"] = QString::number(animator->seed);
        result["animate_speed"] = r2(animator->speed);
        result["animate_hz"] = animator->hz;
        result["scene_updates"] = animator->updates;
        if (opt.publishOnly)
            result["scene_publish_hz"] = r2((updatesAtEnd - updatesAtStart) / opt.durationSeconds);
        if (opt.visualDensity > 0) {
            result["visual_density"] = opt.visualDensity;
            int captures = 0;
            int flung = 0;
            for (const galactic::Event &event : animator->world->events()) {
                captures += event.kind == galactic::EventKind::StarCaptured;
                flung += event.kind == galactic::EventKind::StarFlung;
            }
            result["stars_captured"] = captures;
            result["stars_flung"] = flung;
            result["galaxy_mergers"] = int(animator->world->galaxyMerges());
        }
        result["deterministic"] = deterministic;
        result["state_digest"] = stateDigest;
        const MotionStats world = displacementStats(animator->first, animator->last, nullptr);
        result["objects_moved"] = world.moved;
        result["mean_displacement_px"] = r2(world.mean);
        result["max_displacement_px"] = r2(world.max);
    }
    result["quality_pin"] = opt.autoQuality ? -1 : opt.quality;
    result["active_quality"] = activeQuality;
    QJsonArray trace;
    for (int q : qualityTrace)
        trace.append(q);
    result["quality_trace"] = trace;
    result["auto_quality"] = opt.autoQuality;
    result["warmup_s"] = opt.warmupSeconds;
    result["duration_s"] = opt.durationSeconds;
    result["views"] = viewJson;
    std::printf("RESULT %s\n",
                QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
    std::fflush(stdout);

    closeViews();
    return deterministic ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    Options opt;
    QString error;
    // Parse once before Qt sees argv: platform plugins may consume options
    // such as --screen, and the probe must never silently drop its guard.
    if (!parseArgs(argc, argv, &opt, &error)) {
        std::fprintf(stderr, "frameprobe: %s\n", qPrintable(error));
        return 2;
    }
    if (opt.captureSpecified)
        return runCapture(argc, argv, opt);
    return runMeasure(argc, argv, opt);
}
