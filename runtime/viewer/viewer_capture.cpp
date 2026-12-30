// runtime/viewer/viewer_capture.cpp — annotated/clean PNG capture compositor.
#include "viewer_capture.h"
#include "viewerworld.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QRect>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <cstdio>

#ifndef GC_VIEWER_BUILD_REVISION
#define GC_VIEWER_BUILD_REVISION "unknown"
#endif

namespace {

constexpr quint64 kMaxSafeJsonInteger = (quint64{1} << 53) - 1;

QString defaultCaptureDirectory()
{
    const QString stateHome = qEnvironmentVariable("XDG_STATE_HOME");
    const QString base = !stateHome.isEmpty()
        ? stateHome
        : QDir::homePath() + QStringLiteral("/.local/state");
    return base + QStringLiteral("/galactic-chaos-viewer/captures");
}

QJsonValue exactInteger(quint64 value, const QString &text)
{
    if (value <= kMaxSafeJsonInteger)
        return QJsonValue(static_cast<qint64>(value));
    return QJsonValue(text);
}

void embedMetadata(QImage &image, const QByteArray &metadata, const QString &seedText,
                   const QString &tickText)
{
    image.setText(QStringLiteral("GalacticChaosMetadata"), QString::fromUtf8(metadata));
    image.setText(QStringLiteral("GC Seed"), seedText);
    image.setText(QStringLiteral("GC Tick"), tickText);
}

void drawAnnotation(QImage &image, const QStringList &lines)
{
    if (lines.isEmpty() || image.width() < 8 || image.height() < 8)
        return;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    QFont font(QStringLiteral("Sans Serif"));
    font.setPixelSize(13);
    painter.setFont(font);
    const QFontMetrics metrics(font);

    const int padding = 10;
    const int gap = 4;
    int textWidth = 0;
    for (const QString &line : lines)
        textWidth = std::max(textWidth, metrics.horizontalAdvance(line));
    const int panelWidth = std::min(image.width() - 24, textWidth + padding * 2);
    const int panelHeight = padding * 2 + int(lines.size()) * metrics.height()
        + (int(lines.size()) - 1) * gap;
    const QRect panel(12, 12, std::max(0, panelWidth), panelHeight);

    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(4, 7, 13, 215));
    painter.drawRoundedRect(panel, 4, 4);

    painter.setPen(QColor(220, 235, 255));
    painter.setClipRect(panel.adjusted(1, 1, -1, -1));
    int baseline = panel.top() + padding + metrics.ascent();
    for (const QString &line : lines) {
        painter.drawText(panel.left() + padding, baseline, line);
        baseline += metrics.height() + gap;
    }
    painter.end();
}

} // namespace

ViewerCapture::ViewerCapture(QObject *parent)
    : QObject(parent)
    , directory_(defaultCaptureDirectory())
{
}

void ViewerCapture::setDirectory(const QString &directory)
{
    if (directory == directory_ || directory.isEmpty())
        return;
    directory_ = directory;
    emit directoryChanged();
}

QString ViewerCapture::buildRevision() const
{
    return QStringLiteral(GC_VIEWER_BUILD_REVISION);
}

void ViewerCapture::setLastError(const QString &error)
{
    if (error == last_error_)
        return;
    last_error_ = error;
    emit lastErrorChanged();
}

QVariantMap ViewerCapture::beginCapture(QObject *worldObject, double centerX, double centerY,
                                        double zoom, double width, double height,
                                        int quality)
{
    const QString stamp = QDateTime::currentDateTimeUtc()
        .toString(QStringLiteral("yyyyMMdd'T'HHmmsszzz'Z'"));
    return beginCaptureAt(worldObject, centerX, centerY, zoom, width, height,
                          quality, stamp);
}

QVariantMap ViewerCapture::beginCaptureAt(QObject *worldObject, double centerX, double centerY,
                                          double zoom, double width, double height,
                                          int quality, const QString &timestamp)
{
    auto result = [](bool ok, const QString &error) {
        QVariantMap map;
        map.insert(QStringLiteral("ok"), ok);
        map.insert(QStringLiteral("error"), error);
        return map;
    };

    if (pending_.active) {
        const QString error = QStringLiteral("A capture is already in progress");
        setLastError(error);
        return result(false, error);
    }
    auto *world = qobject_cast<ViewerWorld *>(worldObject);
    if (!world || !world->ready()) {
        const QString error = QStringLiteral("World is not ready");
        setLastError(error);
        return result(false, error);
    }
    if (!world->paused()) {
        const QString error = QStringLiteral("Pause the run before capturing");
        setLastError(error);
        return result(false, error);
    }
    if (!(zoom > 0.0) || !std::isfinite(zoom) || !(width > 0.0) || !(height > 0.0)
        || !std::isfinite(width) || !std::isfinite(height)
        || !std::isfinite(centerX) || !std::isfinite(centerY)) {
        const QString error = QStringLiteral("Invalid capture View geometry");
        setLastError(error);
        return result(false, error);
    }

    const quint64 seed = world->seed();
    const QString seedText = world->seedText();
    // Unchanged render data can serve several ticks. The paused World clock
    // records the exact debugger position that reproduces this scene.
    const quint64 tick = world->tick();
    const QString tickText = QString::number(tick);

    QDir root(directory_);
    if (!root.mkpath(QStringLiteral("."))) {
        const QString error = QStringLiteral("Cannot create capture directory %1").arg(directory_);
        setLastError(error);
        return result(false, error);
    }

    const QString stamp = timestamp.isEmpty()
        ? QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmsszzz'Z'"))
        : timestamp;
    const QString base = QStringLiteral("capture-%1-tick-%2").arg(stamp, tickText);
    QString folderPath;
    for (int suffix = 1; ; ++suffix) {
        const QString folderName = suffix == 1
            ? base : QStringLiteral("%1-%2").arg(base).arg(suffix);
        const QString candidate = root.filePath(folderName);
        if (root.mkdir(folderName)) {
            folderPath = candidate;
            break;
        }
        if (!QFileInfo::exists(candidate)) {
            const QString error = QStringLiteral("Cannot create capture folder %1").arg(candidate);
            setLastError(error);
            return result(false, error);
        }
    }

    QJsonObject metadata;
    metadata.insert(QStringLiteral("version"), 1);
    metadata.insert(QStringLiteral("buildRevision"), buildRevision());
    metadata.insert(QStringLiteral("physicsVersion"), world->physicsVersion());
    metadata.insert(QStringLiteral("seed"), exactInteger(seed, seedText));
    metadata.insert(QStringLiteral("seedText"), seedText);
    metadata.insert(QStringLiteral("scene"), world->sceneName());
    metadata.insert(QStringLiteral("density"), world->density());
    metadata.insert(QStringLiteral("quality"), quality);
    metadata.insert(QStringLiteral("speed"), world->speed());
    metadata.insert(QStringLiteral("tick"), exactInteger(tick, tickText));
    metadata.insert(QStringLiteral("tickText"), tickText);
    metadata.insert(QStringLiteral("elapsedSeconds"), world->elapsedSeconds());
    metadata.insert(QStringLiteral("paused"), world->paused());

    QJsonObject view;
    view.insert(QStringLiteral("centerX"), centerX);
    view.insert(QStringLiteral("centerY"), centerY);
    view.insert(QStringLiteral("zoom"), zoom);
    view.insert(QStringLiteral("width"), width);
    view.insert(QStringLiteral("height"), height);
    view.insert(QStringLiteral("originX"), centerX - width / (2.0 * zoom));
    view.insert(QStringLiteral("originY"), centerY - height / (2.0 * zoom));
    metadata.insert(QStringLiteral("view"), view);

    QJsonObject dimensions;
    dimensions.insert(QStringLiteral("width"), int(std::lround(width)));
    dimensions.insert(QStringLiteral("height"), int(std::lround(height)));
    metadata.insert(QStringLiteral("dimensions"), dimensions);

    QJsonObject images;
    images.insert(QStringLiteral("clean"), QStringLiteral("clean.png"));
    images.insert(QStringLiteral("annotated"), QStringLiteral("annotated.png"));
    metadata.insert(QStringLiteral("images"), images);

    QStringList annotationLines;
    annotationLines << QStringLiteral("Seed: %1").arg(seedText);
    annotationLines << QStringLiteral("Scene: %1  Density: %2")
                           .arg(world->sceneName())
                           .arg(world->density());
    annotationLines << QStringLiteral("Elapsed: %1 s")
                           .arg(QString::number(world->elapsedSeconds(), 'f', 3));
    annotationLines << QStringLiteral("Tick: %1").arg(tickText);
    metadata.insert(QStringLiteral("annotation"),
                    QJsonArray::fromStringList(annotationLines));

    pending_ = Pending{};
    pending_.active = true;
    pending_.directory = folderPath;
    pending_.cleanPath = folderPath + QStringLiteral("/clean.png");
    pending_.annotatedPath = folderPath + QStringLiteral("/annotated.png");
    pending_.metadataPath = folderPath + QStringLiteral("/metadata.json");
    pending_.metadata = metadata;
    pending_.annotationLines = annotationLines;
    setLastError(QString());

    QVariantMap plan = result(true, QString());
    plan.insert(QStringLiteral("directory"), pending_.directory);
    plan.insert(QStringLiteral("cleanPath"), pending_.cleanPath);
    plan.insert(QStringLiteral("annotatedPath"), pending_.annotatedPath);
    plan.insert(QStringLiteral("metadataPath"), pending_.metadataPath);
    return plan;
}

bool ViewerCapture::finishCapture(const QString &directory)
{
    if (!pending_.active || pending_.directory != directory) {
        setLastError(QStringLiteral("No capture is waiting in %1").arg(directory));
        return false;
    }
    auto fail = [&](const QString &message) {
        setLastError(message);
        const QString folder = pending_.directory;
        pending_ = Pending{};
        QDir(folder).removeRecursively();
        return false;
    };

    const QImage cleanInput(pending_.cleanPath);
    if (cleanInput.isNull())
        return fail(QStringLiteral("Cannot read the captured scene %1")
                        .arg(pending_.cleanPath));

    QJsonObject metadata = pending_.metadata;
    QJsonObject dimensions;
    dimensions.insert(QStringLiteral("width"), cleanInput.width());
    dimensions.insert(QStringLiteral("height"), cleanInput.height());
    metadata.insert(QStringLiteral("dimensions"), dimensions);

    const QByteArray compact = QJsonDocument(metadata).toJson(QJsonDocument::Compact);
    const QString seedText = metadata.value(QStringLiteral("seedText")).toString();
    const QString tickText = metadata.value(QStringLiteral("tickText")).toString();

    // Rewrite clean.png with shared metadata text chunks; pixels are unchanged.
    QImage clean = cleanInput;
    embedMetadata(clean, compact, seedText, tickText);
    if (!clean.save(pending_.cleanPath, "PNG"))
        return fail(QStringLiteral("Cannot write %1").arg(pending_.cleanPath));

    // annotated.png is the exact same clean Frame plus the legend panel.
    QImage annotated = clean;
    annotated.setText(QStringLiteral("GalacticChaosAnnotation"),
                      pending_.annotationLines.join(QLatin1Char('\n')));
    drawAnnotation(annotated, pending_.annotationLines);
    if (!annotated.save(pending_.annotatedPath, "PNG"))
        return fail(QStringLiteral("Cannot write %1").arg(pending_.annotatedPath));

    QSaveFile metadataFile(pending_.metadataPath);
    const QByteArray pretty = QJsonDocument(metadata).toJson(QJsonDocument::Indented);
    if (!metadataFile.open(QIODevice::WriteOnly) || metadataFile.write(pretty) != pretty.size()
        || !metadataFile.commit())
        return fail(QStringLiteral("Cannot write %1").arg(pending_.metadataPath));

    last_capture_directory_ = pending_.directory;
    pending_ = Pending{};
    setLastError(QString());
    emit captureChanged();
    return true;
}

void ViewerCapture::cancelCapture(const QString &directory)
{
    if (!pending_.active || pending_.directory != directory)
        return;
    const QString folder = pending_.directory;
    pending_ = Pending{};
    QDir(folder).removeRecursively();
}
