// runtime/viewer/viewer_capture.h — saves one paused Single-window Frame (#63).
//
// A capture is a folder containing two PNGs and shared metadata:
//   annotated.png  the Frame with seed/scene/density/elapsed/tick drawn on it
//   clean.png      the identical rendered Frame with no interface overlays
//   metadata.json  effective run settings, build revision and physics
//                  version, exact seed/tick, View center/zoom/origin/
//                  dimensions and image names
//
// The same metadata is also embedded as a PNG text chunk in both PNGs. The
// Viewer grabs only the shared scene surface (WorldView inside
// SingleWindowView.captureScene), so legend, inspector, counters, seed entry
// and cursor are structurally excluded from the clean image; annotated.png is
// composed from that same clean grab, so scene and framing match exactly.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

class ViewerCapture : public QObject
{
    Q_OBJECT

    // Root directory for capture folders. Defaults to
    // ~/.local/state/galactic-chaos-viewer/captures (XDG_STATE_HOME aware).
    Q_PROPERTY(QString directory READ directory WRITE setDirectory NOTIFY directoryChanged)
    // Source revision recorded in metadata (configure-time git HEAD).
    Q_PROPERTY(QString buildRevision READ buildRevision CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString lastCaptureDirectory READ lastCaptureDirectory NOTIFY captureChanged)

public:
    explicit ViewerCapture(QObject *parent = nullptr);

    QString directory() const { return directory_; }
    void setDirectory(const QString &directory);
    QString buildRevision() const;
    QString lastError() const { return last_error_; }
    QString lastCaptureDirectory() const { return last_capture_directory_; }

    // Create a fresh capture folder and snapshot the paused Frame's metadata
    // from ViewerWorld plus the Single-window View framing. Returns
    // {ok, directory, cleanPath, annotatedPath, metadataPath, error}.
    Q_INVOKABLE QVariantMap beginCapture(QObject *world, double centerX, double centerY,
                                         double zoom, double width, double height,
                                         int quality);
    // Same reservation path with an explicit UTC timestamp, for collision
    // tests and callers that already hold a run timestamp.
    QVariantMap beginCaptureAt(QObject *world, double centerX, double centerY,
                               double zoom, double width, double height,
                               int quality, const QString &timestamp);

    // Compose annotated.png from the saved clean.png, embed the shared
    // metadata in both PNGs and write metadata.json in the capture folder.
    Q_INVOKABLE bool finishCapture(const QString &directory);

    // Abandon an unfinished capture and remove its empty folder.
    Q_INVOKABLE void cancelCapture(const QString &directory);

signals:
    void directoryChanged();
    void lastErrorChanged();
    void captureChanged();

private:
    struct Pending
    {
        bool active = false;
        QString directory;
        QString cleanPath;
        QString annotatedPath;
        QString metadataPath;
        QJsonObject metadata;
        QStringList annotationLines;
    };

    void setLastError(const QString &error);

    QString directory_;
    QString last_error_;
    QString last_capture_directory_;
    Pending pending_;
};
