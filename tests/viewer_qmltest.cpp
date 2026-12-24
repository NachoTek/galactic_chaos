#include "viewerworld.h"

#include <QQmlContext>
#include <QQmlEngine>
#include <QtQuickTest>

class ViewerSetup : public QObject
{
    Q_OBJECT

public Q_SLOTS:
    void qmlEngineAvailable(QQmlEngine *engine)
    {
        auto *world = new ViewerWorld(engine);
        engine->rootContext()->setContextProperty(QStringLiteral("viewerWorld"), world);
    }
};

QUICK_TEST_MAIN_WITH_SETUP(viewer, ViewerSetup)
#include "viewer_qmltest.moc"
