#include "core/visualscene.h"
#include "render/nebulatexture.h"
#include "render/densestarfield.h"
#include "viewer_capture.h"
#include "viewerworld.h"

#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QVector>
#include <QtQuickTest>

#include <cmath>

// Observe every QML submission while exercising the production scene graph item.
class ObservedDenseStarField : public DenseStarField
{
    Q_OBJECT

public:
    using DenseStarField::DenseStarField;

    Q_INVOKABLE void setFrame(const QByteArray &points, qreal x, qreal y,
                              qreal zoom, qreal width, qreal height)
    {
        DenseStarField::setFrame(points, x, y, zoom, width, height);
        submittedPoints_ = points;
        submittedHistory_.push_back(points);
        emit frameSubmitted(x, y, zoom, width, height);
    }

    Q_INVOKABLE bool hasStarPointsFrom(ViewerWorld *world) const
    {
        return submittedPoints_ == world->starPoints();
    }

    Q_INVOKABLE void clearSubmittedHistory()
    {
        submittedHistory_.clear();
    }

    Q_INVOKABLE void rememberStarPointsFrom(ViewerWorld *world)
    {
        rememberedPoints_ = world->starPoints();
    }

    Q_INVOKABLE bool submittedStarPointsMatchRemembered(int index) const
    {
        return index >= 0 && index < submittedHistory_.size()
            && submittedHistory_.at(index) == rememberedPoints_;
    }

Q_SIGNALS:
    void frameSubmitted(qreal x, qreal y, qreal zoom, qreal width, qreal height);

private:
    QByteArray submittedPoints_;
    QByteArray rememberedPoints_;
    QVector<QByteArray> submittedHistory_;
};

// Test-only file/image inspection seam for the QML Single-window capture test.
// The production Viewer never exposes file reading or pixel comparison to QML.
class ViewerTestSupport : public QObject
{
    Q_OBJECT

public:
    explicit ViewerTestSupport(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    Q_INVOKABLE QByteArray starPoint(double x, double y, double radius, double red,
                                     double green, double blue) const
    {
        QByteArray points;
        gc::appendStarPoint(points, x, y, radius, 1.0, red, green, blue);
        return points;
    }

    Q_INVOKABLE bool fileExists(const QString &path) const
    {
        return QFile::exists(path);
    }

    Q_INVOKABLE QVariantMap readJson(const QString &path) const
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        return doc.isObject() ? doc.object().toVariantMap() : QVariantMap{};
    }

    Q_INVOKABLE QString fileText(const QString &path) const
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }

    Q_INVOKABLE int imageWidth(const QString &path) const
    {
        return QImage(path).width();
    }

    Q_INVOKABLE int imageHeight(const QString &path) const
    {
        return QImage(path).height();
    }

    Q_INVOKABLE QString imageText(const QString &path, const QString &key) const
    {
        const QImage image(path);
        return image.isNull() ? QString() : image.text(key);
    }

    Q_INVOKABLE int differingPixels(const QString &aPath, const QString &bPath,
                                    int x, int y, int width, int height) const
    {
        const QImage a = QImage(aPath).convertToFormat(QImage::Format_ARGB32);
        const QImage b = QImage(bPath).convertToFormat(QImage::Format_ARGB32);
        if (a.isNull() || b.isNull() || a.size() != b.size())
            return -1;
        const QRect region = QRect(x, y, width, height).intersected(a.rect());
        int count = 0;
        for (int row = region.top(); row <= region.bottom(); ++row) {
            for (int col = region.left(); col <= region.right(); ++col) {
                if (a.pixel(col, row) != b.pixel(col, row))
                    ++count;
            }
        }
        return count;
    }

    Q_INVOKABLE int colorPixelCount(const QString &path, int red, int green, int blue,
                                    int tolerance) const
    {
        const QImage image = QImage(path).convertToFormat(QImage::Format_RGBA8888);
        if (image.isNull())
            return -1;
        int count = 0;
        for (int row = 0; row < image.height(); ++row) {
            const uchar *line = image.constScanLine(row);
            for (int col = 0; col < image.width(); ++col) {
                const int r = line[col * 4];
                const int g = line[col * 4 + 1];
                const int b = line[col * 4 + 2];
                if (std::abs(r - red) <= tolerance
                    && std::abs(g - green) <= tolerance
                    && std::abs(b - blue) <= tolerance)
                    ++count;
            }
        }
        return count;
    }
};

class ViewerSetup : public QObject
{
    Q_OBJECT

public:
    ViewerSetup()
    {
        if (!capture_directory_.isValid())
            qFatal("viewer-qmltest: cannot create temporary capture directory");
        if (!state_directory_.isValid())
            qFatal("viewer-qmltest: cannot create temporary state directory");
        qputenv("XDG_STATE_HOME", state_directory_.path().toUtf8());
    }

public Q_SLOTS:
    void qmlEngineAvailable(QQmlEngine *engine)
    {
        qmlRegisterType<ObservedDenseStarField>("GalacticChaos.Viewer", 1, 0, "DenseStarField");
        engine->addImageProvider(QStringLiteral("galacticchaos-nebula"),
                                 new gc::NebulaTextureProvider);
        const auto mode = qEnvironmentVariableIsSet("GC_TEST_VIEWER_ARRANGEMENT")
            ? ViewerWorld::Mode::Arrangement : ViewerWorld::Mode::SingleWindow;
        auto *world = new ViewerWorld(mode, engine);
        const int density = qEnvironmentVariableIsSet("GC_TEST_VIEWER_DENSE_ARRANGEMENT")
            ? galactic::kNativeStarDensity : 0;
        world->setVisualScene(galactic::VisualScene::Survey, density);
        engine->rootContext()->setContextProperty(QStringLiteral("viewerWorld"), world);
        // One Star in an orbit whose per-tick displacement is below the
        // coordinate precision, and no changing Nebula or Galaxy visuals.
        galactic::WorldConfig stillConfig;
        stillConfig.density.maxStars = 1;
        stillConfig.minCentralMass = stillConfig.maxCentralMass = 1e-36;
        stillConfig.dust.dustPerLogicalPixelSquared = 0;
        auto *stillWorld = new ViewerWorld(ViewerWorld::Mode::SingleWindow, stillConfig, engine);
        stillWorld->setVisualScene(galactic::VisualScene::Survey, 0);
        engine->rootContext()->setContextProperty(QStringLiteral("stillViewerWorld"), stillWorld);
        auto *capture = new ViewerCapture(engine);
        capture->setDirectory(capture_directory_.path());
        engine->rootContext()->setContextProperty(QStringLiteral("viewerCapture"), capture);
        engine->rootContext()->setContextProperty(QStringLiteral("viewerTest"),
                                                  new ViewerTestSupport(engine));
    }

private:
    QTemporaryDir capture_directory_;
    QTemporaryDir state_directory_;
};

QUICK_TEST_MAIN_WITH_SETUP(viewer, ViewerSetup)
#include "viewer_qmltest.moc"
