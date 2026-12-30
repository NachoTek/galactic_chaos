import QtQuick
import "../../package/contents/ui/components"

WorldView {
    id: view

    // Resolve the Viewer-only native type when a Frame needs it. Ordinary
    // Views also run in QML-only probes that do not register this type.
    nativeStarComponent: usesNativeStars
        ? Qt.createComponent("DenseStars.qml", Component.PreferSynchronous, view) : null
}
