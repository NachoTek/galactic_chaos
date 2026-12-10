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
//   (default)          Measure the composition against --fixture.
//
// Build target: galactic-chaos-frame-probe (not installed, not a ctest).
#include "worldserviceclient.h"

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
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr double kTooLongMs = 2000.0; // a stall longer than this is not a frame

struct Options
{
    QString qmlPath;
    QString fixturePath;
    QString capturePath;
    QString label = "run";
    QString rawDir;
    int captureWidth = 0;    // World width of the captured fixture, for scaling
    int captureHeight = 0;
    int outputs = 1;
    int quality = 0;         // 0..2, or -1 with --auto
    bool autoQuality = false;
    int multiply = 1;
    double warmupSeconds = 3.0;
    double durationSeconds = 30.0;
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
        "          [--outputs N] [--quality 0|1|2] [--auto] [--multiply N]\n"
        "          [--warmup S] [--duration S] [--label NAME] [--raw-dir DIR]\n",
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
        else if (arg == "--capture") opt->capturePath = value(i, arg);
        else if (arg == "--label") opt->label = value(i, arg);
        else if (arg == "--raw-dir") opt->rawDir = value(i, arg);
        else if (arg == "--capture-width") opt->captureWidth = value(i, arg).toInt();
        else if (arg == "--capture-height") opt->captureHeight = value(i, arg).toInt();
        else if (arg == "--outputs") opt->outputs = value(i, arg).toInt();
        else if (arg == "--quality") opt->quality = value(i, arg).toInt();
        else if (arg == "--multiply") opt->multiply = value(i, arg).toInt();
        else if (arg == "--warmup") opt->warmupSeconds = value(i, arg).toDouble();
        else if (arg == "--duration") opt->durationSeconds = value(i, arg).toDouble();
        else if (arg == "--at-tick") opt->atTick = value(i, arg).toULongLong();
        else if (arg == "--capture-timeout") opt->captureTimeoutMs = value(i, arg).toInt();
        else if (arg == "--auto") opt->autoQuality = true;
        else if (arg == "-h" || arg == "--help") { usage(argv[0]); std::exit(0); }
        else { *error = "unknown option: " + arg; return false; }
        if (!error->isEmpty())
            return false;
    }
    if (opt->capturePath.isEmpty() && opt->qmlPath.isEmpty()) {
        *error = "measurement mode needs --qml (ComposedRenderer.qml)";
        return false;
    }
    if (opt->outputs < 1) {
        *error = "--outputs must be >= 1";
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

int runCapture(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Q_UNUSED(app);

    Options opt;
    QString error;
    if (!parseArgs(argc, argv, &opt, &error)) {
        std::fprintf(stderr, "frameprobe: %s\n", qPrintable(error));
        return 2;
    }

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

int runMeasure(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    Options opt;
    QString error;
    if (!parseArgs(argc, argv, &opt, &error)) {
        std::fprintf(stderr, "frameprobe: %s\n", qPrintable(error));
        return 2;
    }

    QVariantList objects;
    if (!readFixture(opt.fixturePath, &objects, &error)) {
        std::fprintf(stderr, "frameprobe: %s\n", qPrintable(error));
        return 2;
    }

    QList<QScreen *> screens = QGuiApplication::screens();
    std::sort(screens.begin(), screens.end(), [](QScreen *a, QScreen *b) {
        if (a->geometry().x() != b->geometry().x())
            return a->geometry().x() < b->geometry().x();
        return a->name() < b->name();
    });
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

    std::fprintf(stderr, "frameprobe: screens=%lld choosing outputs=%d\n",
                 static_cast<long long>(screens.size()), opt.outputs);
    std::fflush(stderr);

    QQmlEngine engine;
    QList<QQuickView *> views;
    QList<Recorder *> recorders;
    QElapsedTimer clock;
    clock.start();

    const int cols = 2;
    for (int i = 0; i < opt.outputs; ++i) {
        QScreen *screen = screens[i];
        const QRect geo = screen->geometry();

        QVariantList scaled;
        scaled.reserve(objects.size() * opt.multiply);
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
                scaled.push_back(obj);
            }
        }

        QQuickView *view = new QQuickView(&engine, nullptr);
        view->setColor(Qt::black);
        view->setScreen(screen);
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
        rootItem->setProperty("objects", scaled);
        rootItem->setProperty("viewX", double(geo.x()));
        rootItem->setProperty("viewY", double(geo.y()));
        rootItem->setProperty("qualityPin", opt.autoQuality ? -1 : opt.quality);
        rootItem->setProperty("autoQuality", opt.autoQuality);
        rootItem->setProperty("meterRunning", opt.autoQuality);
        rootItem->setProperty("driveFrames", true);

        view->setGeometry(geo);
        view->showFullScreen();
        std::fprintf(stderr, "frameprobe: view %d shown on %s %dx%d\n", i,
                     qPrintable(screen->name()), geo.width(), geo.height());
        std::fflush(stderr);

        Recorder *rec = new Recorder;
        recorders.push_back(rec);
        views.push_back(view);
        QObject::connect(view, &QQuickWindow::frameSwapped, view,
                         [rec, &clock]() { rec->onFrame(clock.nsecsElapsed()); });
    }

    qint64 filterStartNs = 0;
    qint64 filterEndNs = 0;
    QVector<int> qualityTrace;
    QTimer qualityTimer;
    qualityTimer.setInterval(250);
    QObject::connect(&qualityTimer, &QTimer::timeout, [&]() {
        if (views.isEmpty())
            return;
        const int q = views.first()->rootObject()->property("activeQuality").toInt();
        if (qualityTrace.isEmpty() || qualityTrace.last() != q)
            qualityTrace.push_back(q);
    });
    qualityTimer.start();
    QTimer::singleShot(int(opt.warmupSeconds * 1000.0), &app, [&]() {
        filterStartNs = clock.nsecsElapsed();
        filterEndNs = filterStartNs + qint64(opt.durationSeconds * 1.0e9);
    });

    QEventLoop loop;
    QTimer::singleShot(int((opt.warmupSeconds + opt.durationSeconds) * 1000.0) + 250,
                       &loop, &QEventLoop::quit);
    QTimer::singleShot(int((opt.warmupSeconds + opt.durationSeconds) * 1000.0) + 1500,
                       &loop, &QEventLoop::quit); // hard fail-safe
    std::fprintf(stderr, "frameprobe: entering event loop\n");
    std::fflush(stderr);
    loop.exec();
    std::fprintf(stderr, "frameprobe: event loop exited\n");
    std::fflush(stderr);

    // If the event loop ended without the end filter (e.g. SIGTERM), still
    // report whatever was collected up to now.
    if (filterEndNs == 0)
        filterStartNs = 0;

    QVector<double> all;
    QJsonArray viewJson;
    for (int i = 0; i < recorders.size(); ++i) {
        QVector<double> values = recorders[i]->between(filterStartNs, filterEndNs);
        Stats s = Stats::from(values);
        QJsonObject vj = s.toJson();
        vj["view"] = i;
        vj["screen"] = views[i]->screen()->name();
        vj["logical_width"] = views[i]->screen()->geometry().width();
        vj["logical_height"] = views[i]->screen()->geometry().height();
        vj["dpr"] = views[i]->screen()->devicePixelRatio();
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

    const Stats total = Stats::from(all);
    QQuickItem *first = views.isEmpty() ? nullptr : views.first()->rootObject();
    const int activeQuality = first ? first->property("activeQuality").toInt() : -1;
    const int stars = first ? first->property("starCount").toInt() : 0;
    const int clouds = first ? first->property("cloudCount").toInt() : 0;
    const int masses = first ? first->property("massCount").toInt() : 0;

    QJsonObject result = total.toJson();
    result["label"] = opt.label;
    result["outputs"] = opt.outputs;
    result["scene"] = QStringLiteral("%1x%2").arg(int(worldX1 - worldX0)).arg(int(worldY1 - worldY0));
    result["fixture"] = opt.fixturePath;
    result["multiply"] = opt.multiply;
    result["objects"] = int(objects.size()) * opt.multiply;
    result["quality_pin"] = opt.autoQuality ? -1 : opt.quality;
    result["active_quality"] = activeQuality;
    QJsonArray trace;
    for (int q : qualityTrace)
        trace.append(q);
    result["quality_trace"] = trace;
    result["auto_quality"] = opt.autoQuality;
    result["stars"] = stars;
    result["clouds"] = clouds;
    result["masses"] = masses;
    result["warmup_s"] = opt.warmupSeconds;
    result["duration_s"] = opt.durationSeconds;
    result["views"] = viewJson;
    std::printf("RESULT %s\n",
                QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
    std::fflush(stdout);

    for (QQuickView *v : views)
        v->close();
    qDeleteAll(views);
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == "--capture")
            return runCapture(argc, argv);
    }
    return runMeasure(argc, argv);
}
