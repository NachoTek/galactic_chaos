import QtQuick
import "../../package/contents/ui/components"

WorldView {
    id: view

    // Resolve the Viewer-only native type when a Frame needs it. Ordinary
    // Views also run in QML-only probes that do not register this type.
    property Component _denseStars

    function resolveNativeStarComponent() {
        if (!_denseStars)
            _denseStars = Qt.createComponent("DenseStars.qml", Component.PreferSynchronous, view)
        return _denseStars
    }
}
