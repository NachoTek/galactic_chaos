# Blocked on QtDBus QML module

This Qt Quick Test documents the prospective QML client only. The host does not provide the `QtDBus` QML import, so this test is intentionally excluded from CTest. Slice 2 must use a project-owned C++ bridge module; do not add `import QtDBus` as an assumed capability.

