// runtime/viewer/viewer_main.h — production Viewer application entry point.
#pragma once

#include <functional>

// Runs the Viewer event loop with production argument parsing, QML type
// registration and startup chooser wiring. `afterLoad` is an optional test
// hook invoked once the initial QML root is loaded, before exec().
int runViewerApplication(int argc, char *argv[],
                         const std::function<void()> &afterLoad = {});
