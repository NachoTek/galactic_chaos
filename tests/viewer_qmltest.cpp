#include "core/visualscene.h"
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
        auto *world = new ViewerWorld(ViewerWorld::Mode::SingleWindow, engine);
        world->setVisualScene(galactic::VisualScene::Survey, 0);
        engine->rootContext()->setContextProperty(QStringLiteral("viewerWorld"), world);
    }
};

QUICK_TEST_MAIN_WITH_SETUP(viewer, ViewerSetup)
#include "viewer_qmltest.moc"
