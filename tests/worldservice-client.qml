# Superseded by the project bridge

This file documented the prospective QML client while the host lacked a QtDBus
QML module. Slice 2 implements the project-owned C++ bridge instead:
`src/qmlbridge/` (`org.nachotek.galacticchaos 1.0`), exercised by
`tests/qml-bridge-integration.qml` under CTest (`worldservice-qml-bridge`).
There is still no `import QtDBus` in this project and this file is not a test.
