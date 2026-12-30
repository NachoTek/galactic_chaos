// Production Viewer startup regression: the real application opens the mode
// chooser, accepts Single-window with the default dense (1200x) run, and
// renders through the registered DenseStarField QML type. This catches a type
// registration that only happens on the direct-mode branch, leaving the
// chooser-backed Single-window path unable to draw dense Stars.
#include "viewer_main.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariant>
#include <QWindow>

#include <cstdio>
#include <string>

namespace {

QObject *findByObjectName(QObject *root, const QString &name)
{
    if (!root)
        return nullptr;
    if (root->objectName() == name)
        return root;
    const QObjectList children = root->children();
    for (QObject *child : children) {
        if (QObject *found = findByObjectName(child, name))
            return found;
    }
    return nullptr;
}

void fail(const char *message)
{
    std::fprintf(stderr, "viewer-startup-production: %s\n", message);
}

} // namespace

int main(int argc, char **argv)
{
    bool expectRecordRoutineStarEvents = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--record-routine-star-events")
            expectRecordRoutineStarEvents = true;
    }

    QTemporaryDir stateDir;
    if (!stateDir.isValid()) {
        fail("cannot create temporary state directory");
        return 2;
    }
    qputenv("XDG_STATE_HOME", stateDir.path().toUtf8());
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    auto *poll = new QTimer;
    bool launched = false;
    int checkAttempts = 0;

    const std::function<void()> drive = [&]() {
        QTimer::singleShot(0, [&]() {
            QWindow *chooser = nullptr;
            const QWindowList windows = QGuiApplication::allWindows();
            for (QWindow *window : windows) {
                if (window->isVisible()
                    && window->title() == QStringLiteral("Galactic Chaos Viewer")) {
                    chooser = window;
                    break;
                }
            }
            if (!chooser) {
                fail("startup chooser window did not open");
                QCoreApplication::exit(3);
                return;
            }
            if (!chooser->setProperty("selectedMode", QStringLiteral("single-window"))) {
                fail("chooser selectedMode property is not writable");
                QCoreApplication::exit(3);
                return;
            }
            if (!QMetaObject::invokeMethod(chooser, "start", Qt::DirectConnection)) {
                fail("chooser start() could not be invoked");
                QCoreApplication::exit(3);
                return;
            }
            launched = true;

            QObject::connect(poll, &QTimer::timeout, poll, [&]() {
                if (!launched)
                    return;
                ++checkAttempts;
                if (checkAttempts > 400) {
                    fail("chooser-launched Single-window dense view did not appear");
                    poll->stop();
                    QCoreApplication::exit(4);
                    return;
                }
                QObject *root = nullptr;
                for (QWindow *window : QGuiApplication::allWindows()) {
                    if (!window->isVisible())
                        continue;
                    const QVariant worldValue = window->property("world");
                    if (worldValue.canConvert<QObject *>()
                        && worldValue.value<QObject *>() != nullptr) {
                        root = window;
                        break;
                    }
                }
                if (!root)
                    return;
                QObject *world = root->property("world").value<QObject *>();
                if (!world || !world->property("ready").toBool())
                    return;
                if (world->property("recordRoutineStarEvents").toBool()
                    != expectRecordRoutineStarEvents) {
                    fail("chooser launch did not apply --record-routine-star-events");
                    poll->stop();
                    QCoreApplication::exit(5);
                    return;
                }
                const QVariantMap frame = world->property("frame").toMap();
                if (frame.value(QStringLiteral("starPoints")).toByteArray().isEmpty()
                    || frame.value(QStringLiteral("canvasObjects")).toList().isEmpty()
                    || frame.value(QStringLiteral("tick")) != world->property("tick")) {
                    fail("chooser-launched dense run published an incomplete Frame");
                    poll->stop();
                    QCoreApplication::exit(5);
                    return;
                }
                QObject *dense = findByObjectName(root, QStringLiteral("denseStarField"));
                if (!dense)
                    return;
                QObject *canvas = findByObjectName(root, QStringLiteral("composedRenderer"));
                if (!canvas || canvas->property("objectPaintCount").toInt() == 0)
                    return;
                if (canvas->property("sceneTick").toDouble() != frame.value(QStringLiteral("tick")).toDouble()) {
                    fail("chooser-launched canvas did not paint the published tick");
                    poll->stop();
                    QCoreApplication::exit(5);
                    return;
                }
                const QByteArray denseClass(dense->metaObject()->className());
                if (!denseClass.contains("DenseStarField") && !dense->inherits("DenseStarField")) {
                    std::fprintf(stderr, "viewer-startup-production: dense item class is %s\n",
                                 denseClass.constData());
                    fail("dense Star item is not the registered DenseStarField type");
                    poll->stop();
                    QCoreApplication::exit(5);
                    return;
                }
                std::printf("viewer-startup-production: chooser launched dense Single-window rendering\n");
                poll->stop();
                QCoreApplication::exit(0);
            });
            poll->setInterval(25);
            poll->start();
        });
    };

    const int result = runViewerApplication(argc, argv, drive);
    delete poll;
    return result;
}
