// runtime/viewer/main.cpp — entry point for galactic-chaos-viewer.
//
// The production application lives in viewer_main.cpp so startup behavior
// (including QML type registration and the mode chooser) can be exercised
// directly by the Viewer's startup regression test.
#include "viewer_main.h"

int main(int argc, char *argv[])
{
    return runViewerApplication(argc, argv);
}
