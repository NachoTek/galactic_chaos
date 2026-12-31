cmake_minimum_required(VERSION 3.22)
project(GalacticChaosWallpaper VERSION 0.2.0 LANGUAGES CXX)

option(GALACTIC_CORE_ONLY "Build the engine and its headless tests without KDE or Qt" OFF)
enable_testing()
add_subdirectory(src/core)
add_subdirectory(tests/core)
if(GALACTIC_CORE_ONLY)
    return()
endif()

find_package(ECM REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH} ${CMAKE_MODULE_PATH})
set(QT_MAJOR_VERSION 6)
include(KDEInstallDirs6)
include(KDECMakeSettings)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core DBus Qml Quick QuickTest)
# Procedural Nebula texture generator and QML image provider, shared by the
# wallpaper plugin and the Viewer so both render the same seeded appearances.
add_library(galacticchaos-nebula STATIC
    src/render/nebulatexture.cpp
    src/render/nebulatexture.h)
set_target_properties(galacticchaos-nebula PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(galacticchaos-nebula PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(galacticchaos-nebula PUBLIC galactic-core Qt6::Gui Qt6::Quick)
# The WorldService QObject as a static library, linked by the service binary
# and adapter-level tests that drive it directly.
add_library(galacticchaos-service STATIC
    src/worldservice/service.cpp
    src/worldservice/service.h)
target_link_libraries(galacticchaos-service PUBLIC galacticchaos-simhost Qt6::DBus)
add_executable(galactic-chaos-worldservice src/worldservice/main.cpp)
target_link_libraries(galactic-chaos-worldservice PRIVATE Qt6::Core Qt6::DBus)
# Service-side simulation adapter (consumes the Qt-free core as-is), wired
# below once the galactic-core target exists.
install(TARGETS galactic-chaos-worldservice RUNTIME DESTINATION ${KDE_INSTALL_BINDIR})
# Session-bus activation file. Installed to <prefix>/share/dbus-1/services with
# the default prefix (/usr from KDEInstallDirs6), or ~/.local/share/dbus-1/services
# with -DCMAKE_INSTALL_PREFIX=$HOME/.local; the Exec= template follows the prefix.
configure_file(dbus/org.nachotek.GalacticChaos.WorldService.service.in ${CMAKE_CURRENT_BINARY_DIR}/org.nachotek.GalacticChaos.WorldService.service @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/org.nachotek.GalacticChaos.WorldService.service DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
# Project-owned QML extension module (WorldService D-Bus bridge + topology).
add_subdirectory(src/qmlbridge)
find_package(Qt6 REQUIRED COMPONENTS Test)

add_test(NAME world-coordinate COMMAND /usr/lib/qt6/bin/qmltestrunner -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/world-coordinate-harness.qml -platform offscreen)

# --- Tickets #15/#16: stylized render components and frame meter (QML) -----
# Each component is instantiated in isolation with fixture object lists; the
# tests assert load, per-layer item counts, view clipping and the quality knob.
foreach(_render_test starlayer nebulalayer centralmasslayer framemeter composition composedrenderer worldview)
    add_test(NAME render-${_render_test}
             COMMAND /usr/lib/qt6/bin/qmltestrunner
                     -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_${_render_test}.qml
                     -platform offscreen)
endforeach()
# Procedural Nebula texture generator + provider cache reuse.
add_executable(nebula-texture-test tests/test_nebula_texture.cpp)
target_include_directories(nebula-texture-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_compile_definitions(nebula-texture-test PRIVATE
    GC_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nebula-texture-test PRIVATE galacticchaos-nebula Qt6::Core Qt6::Gui Qt6::Quick)
target_compile_features(nebula-texture-test PRIVATE cxx_std_17)
add_test(NAME render-nebula-texture COMMAND nebula-texture-test)

# Package-root composition smoke test: main.qml (WallpaperItem) loads offscreen
# with the four-layer ComposedRenderer. It loads the build-tree mirror of the
# installed package ($BUILD/package), which carries the bundled
# contents/ui/imports/galacticchaos module, so the relative directory import in
# main.qml resolves exactly as it does after `cmake --install` — no
# QML_IMPORT_PATH.
# main.qml imports org.kde.plasma.plasmoid; that QML module ships with a Plasma
# session, not with Qt. Register this package-root smoke test only where Plasma
# is installed — the CI image is Plasma-free by design (same rule as
# appstreamtest: a host-only test, never silently "grown" into the CI list).
find_path(PLASMA_QML_DIR org/kde/plasma/plasmoid/qmldir
          PATHS /usr/lib/x86_64-linux-gnu/qt6/qml /usr/lib64/qt6/qml /usr/lib/qt6/qml)
if(PLASMA_QML_DIR)
add_test(NAME render-mainload
         COMMAND /usr/lib/qt6/bin/qmltestrunner
                 -input ${CMAKE_BINARY_DIR}/tests/qml-components/tst_mainload.qml
                 -platform offscreen)
endif()
# Dev viewer smoke test: runtime/viewer/viewer.qml is pure QML over the
# shipped components' directory import, resolved from the SOURCE tree — no
# Plasma, no build-tree package mirror, no C++ engine needed. With
# world:null the viewer stays on its placeholder path; VirtualOutput must
# still compose (renderer present, invisible — the no-fallback rule).
add_test(NAME render-viewerload
         COMMAND /usr/lib/qt6/bin/qmltestrunner
                 -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_viewerload.qml
                 -platform offscreen)
# Ticket #20: cross-display seam continuity. A QML test of the shipped clip
# rule (package/contents/ui/components/ViewClip.js): a body is stepped across
# the shared edge of two adjacent views and must be drawn on both sides while
# its extent straddles it. The three object layers are asserted to count, and
# to paint, by that one rule. The core publishes one unclipped frame; nothing
# in it is left to test here.
add_test(NAME worldservice-seam
         COMMAND /usr/lib/qt6/bin/qmltestrunner
                 -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_seam_continuity.qml
                 -platform offscreen)
# Documentation only: QtDBus QML module is unavailable on supported host.
# add_test(NAME worldservice-client-qml COMMAND ...)
# #16 measurement probe: presented-frame pacing of the shipped composition on
# a nested compositor. Built for the measurement lane, not installed, not a
# ctest (it needs a display and a fixture; see runtime/measure-paced-frames.sh).
add_executable(galactic-chaos-frame-probe runtime/frameprobe.cpp)
target_link_libraries(galactic-chaos-frame-probe PRIVATE
    galacticchaos-qmlbridge galacticchaos-simhost galacticchaos-nebula
    Qt6::Core Qt6::DBus Qt6::Gui Qt6::Qml Qt6::Quick)
# Virtual-desktop viewer (dev tool, not installed, not a ctest): one normal
# window hosting the SHIPPED composition per Virtual output of a user-arranged
# topology, against an in-process World on the shipped ~30 Hz publish cadence.
# No bus, no service, no Plasma session — see runtime/viewer/README.md.
# Build revision recorded in Single-window capture metadata (#63).
set(GC_VIEWER_BUILD_REVISION "unknown")
execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --verify HEAD
    RESULT_VARIABLE _gc_revision_result
    OUTPUT_VARIABLE _gc_revision_output
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(_gc_revision_result EQUAL 0 AND NOT _gc_revision_output STREQUAL "")
    set(GC_VIEWER_BUILD_REVISION "${_gc_revision_output}")
endif()

add_executable(galactic-chaos-viewer
    runtime/viewer/main.cpp
    runtime/viewer/viewer_main.cpp
    runtime/viewer/viewer_main.h
    src/render/densestarfield.h
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h
    runtime/viewer/viewer_capture.cpp
    runtime/viewer/viewer_capture.h)
target_link_libraries(galactic-chaos-viewer PRIVATE
    galacticchaos-simhost galacticchaos-nebula Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
# Default viewer QML location, resolved at build time so the binary runs from
# any working directory (--qml overrides).
target_compile_definitions(galactic-chaos-viewer PRIVATE
    GC_VIEWER_QML="${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer/viewer.qml"
    GC_VIEWER_SINGLEWINDOW_QML="${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer/singlewindow.qml"
    GC_VIEWER_CHOOSER_QML="${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer/chooser.qml"
    GC_VIEWER_BUILD_REVISION="${GC_VIEWER_BUILD_REVISION}")
add_executable(viewer-startup-production
    tests/test_viewer_startup.cpp
    runtime/viewer/viewer_main.cpp
    runtime/viewer/viewer_main.h
    src/render/densestarfield.h
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h
    runtime/viewer/viewer_capture.cpp
    runtime/viewer/viewer_capture.h)
target_include_directories(viewer-startup-production PRIVATE runtime/viewer)
target_link_libraries(viewer-startup-production PRIVATE
    galacticchaos-simhost galacticchaos-nebula Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
target_compile_definitions(viewer-startup-production PRIVATE
    GC_VIEWER_QML="${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer/viewer.qml"
    GC_VIEWER_SINGLEWINDOW_QML="${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer/singlewindow.qml"
    GC_VIEWER_CHOOSER_QML="${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer/chooser.qml"
    GC_VIEWER_BUILD_REVISION="${GC_VIEWER_BUILD_REVISION}")
add_executable(viewer-qmltest tests/viewer_qmltest.cpp src/render/densestarfield.h
    runtime/viewer/arrangement.cpp runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp runtime/viewer/viewerworld.h
    runtime/viewer/viewer_capture.cpp runtime/viewer/viewer_capture.h)
target_include_directories(viewer-qmltest PRIVATE runtime/viewer)
target_link_libraries(viewer-qmltest PRIVATE galacticchaos-simhost galacticchaos-nebula Qt6::Gui Qt6::Qml Qt6::QuickTest)
target_compile_definitions(viewer-qmltest PRIVATE
    GC_VIEWER_BUILD_REVISION="${GC_VIEWER_BUILD_REVISION}")
add_test(NAME render-backgroundlayer COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_backgroundlayer.qml
    -platform offscreen)
add_test(NAME render-nebula-procedural COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_nebulalayerprocedural.qml
    -platform offscreen)
find_program(GC_XVFB_RUN xvfb-run)
if(GC_XVFB_RUN)
    add_test(NAME render-worldview-pixels COMMAND ${GC_XVFB_RUN} -a
        ${CMAKE_COMMAND} -E env --unset=QT_QUICK_BACKEND QT_QPA_PLATFORM=xcb
        QSG_RHI_BACKEND=opengl LIBGL_ALWAYS_SOFTWARE=1 QT_SCALE_FACTOR=1
        $<TARGET_FILE:viewer-qmltest>
        -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_worldview_pixels.qml)
endif()
# Single-window mode (ADR-0007): projection, controls and World continuity
# over the real ViewerWorld engine.
add_test(NAME viewer-single-window COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_singlewindow.qml
    -platform offscreen)
add_test(NAME viewer-single-window-seek-ui COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_singlewindow_seek.qml
    -platform offscreen)
add_test(NAME viewer-single-window-inspector COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_singlewindow_inspector.qml
    -platform offscreen)
add_test(NAME viewer-single-window-counters-overlay COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_singlewindow_counters.qml
    -platform offscreen)
add_test(NAME viewer-single-window-timeline-ui COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_singlewindow_timeline.qml
    -platform offscreen)
add_test(NAME viewer-startup-chooser COMMAND bash
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/run-viewer-startup-chooser.sh
    $<TARGET_FILE:viewer-qmltest>
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_startupchooser.qml
    $<TARGET_FILE:viewer-startup-production>)
add_test(NAME viewer-single-window-capture COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_singlewindow_capture.qml
    -platform offscreen)
add_test(NAME viewer-arrangement-ui COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_viewer_arrangement.qml
    -platform offscreen)
set_tests_properties(viewer-arrangement-ui PROPERTIES
    ENVIRONMENT "GC_TEST_VIEWER_ARRANGEMENT=1")
if(GC_XVFB_RUN)
    add_test(NAME viewer-arrangement-drag-render COMMAND ${GC_XVFB_RUN} -a
        -s "-screen 0 1600x1000x24"
        ${CMAKE_COMMAND} -E env --unset=QT_QUICK_BACKEND QT_QPA_PLATFORM=xcb
        QSG_RHI_BACKEND=opengl LIBGL_ALWAYS_SOFTWARE=1 QT_SCALE_FACTOR=1
        GC_TEST_VIEWER_ARRANGEMENT=1 GC_TEST_VIEWER_DENSE_ARRANGEMENT=1
        $<TARGET_FILE:viewer-qmltest>
        -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_viewer_arrangement.qml
        ViewerArrangement::test_drag_holds_rendered_output_until_geometry_settles)
endif()

# Qt-free Arrangement behavior tests and ViewerWorld integration tests:
# placement/tie/snap/resize/cancel rules, persistence, failure atomicity and
# the committed-only 250 ms regeneration debounce.
add_executable(viewer-arrangement-behavior
    tests/test_arrangement.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h)
target_include_directories(viewer-arrangement-behavior PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-arrangement-behavior PRIVATE galactic-core)
target_compile_features(viewer-arrangement-behavior PRIVATE cxx_std_17)
add_test(NAME viewer-arrangement-behavior COMMAND viewer-arrangement-behavior)

add_executable(viewer-arrangement-integration
    tests/test_viewer_arrangement.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_include_directories(viewer-arrangement-integration PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-arrangement-integration PRIVATE
    galacticchaos-simhost Qt6::Gui)
target_compile_features(viewer-arrangement-integration PRIVATE cxx_std_17)
add_test(NAME viewer-arrangement-integration COMMAND viewer-arrangement-integration)
set_tests_properties(viewer-arrangement-integration PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

# Single-window playback: paused tick-zero launch, single-step, pause/resume,
# speed, and reseeding a fresh paused run with the current scene and density.
add_executable(viewer-single-window-playback
    tests/test_viewer_playback.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_include_directories(viewer-single-window-playback PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-single-window-playback PRIVATE
    galacticchaos-simhost Qt6::Gui)
target_compile_features(viewer-single-window-playback PRIVATE cxx_std_17)
add_test(NAME viewer-single-window-playback COMMAND viewer-single-window-playback)
set_tests_properties(viewer-single-window-playback PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

# Single-window exact seeking and repeatable Bookmark recall (#58): forward
# and backward seeks, cancellation/progress, Big Bang parity and Bookmarks.
add_executable(viewer-single-window-seek
    tests/test_viewer_seek.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_include_directories(viewer-single-window-seek PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-single-window-seek PRIVATE
    galacticchaos-simhost Qt6::Gui)
target_compile_features(viewer-single-window-seek PRIVATE cxx_std_17)
add_test(NAME viewer-single-window-seek COMMAND viewer-single-window-seek)
set_tests_properties(viewer-single-window-seek PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

# Single-window per-run event log (#59): automatic file, ordered event records,
# replay dedupe, cancellation, gaps and reseeding.
add_executable(viewer-single-window-events
    tests/test_viewer_events.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewer_capture.cpp
    runtime/viewer/viewer_capture.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_include_directories(viewer-single-window-events PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-single-window-events PRIVATE
    galacticchaos-simhost Qt6::Gui)
target_compile_features(viewer-single-window-events PRIVATE cxx_std_17)
add_test(NAME viewer-single-window-events COMMAND viewer-single-window-events)
set_tests_properties(viewer-single-window-events PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

# Single-window object inspector: selection, available physical details,
# tracking/follow, disappearance, last known details and Cycle identity.
add_executable(viewer-object-inspector
    tests/test_viewer_inspector.cpp
    runtime/viewer/objectinspector.h)
target_include_directories(viewer-object-inspector PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-object-inspector PRIVATE
    galactic-core Qt6::Core)
target_compile_features(viewer-object-inspector PRIVATE cxx_std_17)
add_test(NAME viewer-object-inspector COMMAND viewer-object-inspector)
set_tests_properties(viewer-object-inspector PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

# Single-window simulation counters: the overlay's engine values follow the
# published Frame.
add_executable(viewer-single-window-counters
    tests/test_viewer_counters.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_include_directories(viewer-single-window-counters PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-single-window-counters PRIVATE
    galacticchaos-simhost Qt6::Gui)
target_compile_features(viewer-single-window-counters PRIVATE cxx_std_17)
add_test(NAME viewer-single-window-counters COMMAND viewer-single-window-counters)
set_tests_properties(viewer-single-window-counters PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")
add_executable(worldservice-client-cpp tests/worldservice-client-cpp.cpp)
target_link_libraries(worldservice-client-cpp PRIVATE Qt6::Core Qt6::DBus)
add_test(NAME worldservice-clients-cpp COMMAND dbus-run-session -- ${CMAKE_COMMAND} -E env WORLDSERVICE=$<TARGET_FILE:galactic-chaos-worldservice> CLIENT=$<TARGET_FILE:worldservice-client-cpp> bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/run-worldservice-clients.sh)

# Ticket #19 slice 2: topology math unit test (C++ Qt Test).
add_executable(galacticchaos-topology-test tests/tst_topology.cpp)
target_link_libraries(galacticchaos-topology-test PRIVATE galacticchaos-qmlbridge Qt6::Test)
add_test(NAME qmlbridge-topology COMMAND galacticchaos-topology-test)

# Ticket #14/#19: the in-process QScreen topology provider. Offscreen gives a
# real screen list, so the provider's rects/DPR/lifecycle are compared against
# QGuiApplication::screens() rather than a hard-coded output name.
add_executable(galacticchaos-screentopology-test tests/tst_screentopology.cpp)
target_link_libraries(galacticchaos-screentopology-test PRIVATE galacticchaos-qmlbridge Qt6::Gui Qt6::Test)
add_test(NAME qmlbridge-screentopology COMMAND galacticchaos-screentopology-test -platform offscreen)

# Ticket #19 slice 2: live D-Bus integration test importing the built QML
# module from the build tree and driving the real WorldService binary.
add_test(NAME worldservice-qml-bridge COMMAND dbus-run-session -- ${CMAKE_COMMAND} -E env
    WORLDSERVICE=$<TARGET_FILE:galactic-chaos-worldservice>
    QMLTESTRUNNER=/usr/lib/qt6/bin/qmltestrunner
    TESTFILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-bridge-integration.qml
    "QML_IMPORT_PATH=${CMAKE_BINARY_DIR}/qml"
    "QML2_IMPORT_PATH=${CMAKE_BINARY_DIR}/qml"
    bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/run-qml-bridge.sh)

install(DIRECTORY package/ DESTINATION ${KDE_INSTALL_DATADIR}/plasma/wallpapers/org.nachotek.galactic-chaos)

# Service-side adapter as a static library: links the Qt-free core and Qt6::Core.
# Consumed by the WorldService executable, its tests, the frame probe and the
# viewer, so the render mapping lives in exactly one place.
add_library(galacticchaos-simhost STATIC
    src/worldservice/simhost.cpp
    src/render/denseframe.cpp)
target_link_libraries(galacticchaos-simhost PUBLIC galactic-core Qt6::Core)
target_include_directories(galacticchaos-simhost PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(galacticchaos-simhost PUBLIC cxx_std_17)

# Ticket #20: the WorldService hosts the real core simulation. The
# service-side adapter comes from the galacticchaos-simhost static library.
target_link_libraries(galactic-chaos-worldservice PRIVATE galacticchaos-service)

# Performance / payload sanity: step 1200 fixed ticks (10 simulated seconds),
# publish at ~30 Hz and print objects, ticks/s, CPU time and payload estimate.
add_test(NAME worldservice-benchmark COMMAND galactic-chaos-worldservice --default-topology --benchmark 1200)
set_tests_properties(worldservice-benchmark PROPERTIES TIMEOUT 120)

# The spec's documented size (#20 / S-20): 3600 fixed ticks = 30 simulated
# seconds. Registered separately as well as the fast 1200-tick smoke run, so
# docs can cite a number produced by a test that actually runs in CI.
add_test(NAME worldservice-benchmark-3600 COMMAND galactic-chaos-worldservice --default-topology --benchmark 3600)
set_tests_properties(worldservice-benchmark-3600 PROPERTIES TIMEOUT 120)

# Ticket #11: the service adapter honours the same invariant (Qt Core only).
add_executable(worldservice-speed tests/test_simhost_speed.cpp)
target_include_directories(worldservice-speed PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-speed PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-speed PRIVATE cxx_std_17)
add_test(NAME worldservice-speed COMMAND worldservice-speed)

# Ticket #22: a system suspend/resume clock gap must not flood the World with
# catch-up ticks or leap the one-hour cycle; the backlog clamp bounds it.
add_executable(worldservice-resume tests/simhost_resume.cpp)
target_include_directories(worldservice-resume PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-resume PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-resume PRIVATE cxx_std_17)
add_test(NAME worldservice-resume COMMAND worldservice-resume)

# --- Ticket #24: object lifecycle over the publish seam ---------------------
# Deterministic adapter-level proof: supernova/black-hole tombstones, clouds
# published with kind/rgb, and change-log replay equal to a fresh snapshot.
add_executable(worldservice-lifecycle tests/test_lifecycle.cpp)
target_include_directories(worldservice-lifecycle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-lifecycle PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-lifecycle PRIVATE cxx_std_17)
add_test(NAME worldservice-lifecycle COMMAND worldservice-lifecycle)

# Ticket #81: tidally stripped debris uses the ordinary object stream and
# lifecycle tombstones through the shared publisher encoder.
add_executable(worldservice-debris-transport tests/test_debris_transport.cpp)
target_include_directories(worldservice-debris-transport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-debris-transport PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-debris-transport PRIVATE cxx_std_17)
add_test(NAME worldservice-debris-transport COMMAND worldservice-debris-transport)

# One mapping from the World to what is drawn: for one World and tick, the
# object list the Viewer builds equals the publisher's.
# Ticket #82: visible tidal deformation through the shared wire map and dense
# Frame split, including explicit resets when a body returns to round.
add_executable(worldservice-deformation-transport tests/test_deformation_transport.cpp)
target_include_directories(worldservice-deformation-transport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-deformation-transport PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-deformation-transport PRIVATE cxx_std_17)
add_test(NAME worldservice-deformation-transport COMMAND worldservice-deformation-transport)
set_tests_properties(worldservice-deformation-transport PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

# Ticket #82: exact Single-window Viewer replay of the seeded Survey
# deformation ticks (seed 24301, 1920x1080, density 1200).
add_executable(viewer-deformation-replay
    tests/test_deformation_replay.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_include_directories(viewer-deformation-replay PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(viewer-deformation-replay PRIVATE
    galacticchaos-simhost Qt6::Gui)
target_compile_features(viewer-deformation-replay PRIVATE cxx_std_17)
add_test(NAME viewer-deformation-replay COMMAND viewer-deformation-replay)
set_tests_properties(viewer-deformation-replay PROPERTIES
    TIMEOUT 150
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

add_executable(worldservice-viewer-parity tests/test_viewer_publisher_parity.cpp)
target_include_directories(worldservice-viewer-parity PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-viewer-parity PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-viewer-parity PRIVATE cxx_std_17)
add_test(NAME worldservice-viewer-parity COMMAND worldservice-viewer-parity)

# Dense Frame preparation: the shared module pins the Star/Canvas split, and
# the real ViewerWorld and WorldService publishers agree on Star point bytes
# and the ordered Canvas object list at the same dense World and capture tick.
add_executable(worldservice-dense-frame-parity
    tests/test_dense_frame.cpp
    runtime/viewer/arrangement.cpp
    runtime/viewer/arrangement.h
    runtime/viewer/eventlog.cpp
    runtime/viewer/eventlog.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_include_directories(worldservice-dense-frame-parity PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/core
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer)
target_link_libraries(worldservice-dense-frame-parity PRIVATE
    galacticchaos-service Qt6::Gui)
target_compile_features(worldservice-dense-frame-parity PRIVATE cxx_std_17)
add_test(NAME worldservice-dense-frame-parity COMMAND worldservice-dense-frame-parity)
# The test reads SnapshotRender in process. A disabled address prevents
# session bus autolaunch and keeps the test off any inherited session bus.
set_tests_properties(worldservice-dense-frame-parity PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=disabled:")

# --- v1.1 topology activation ------------------------------------------------
# Adapter level: a service with no configured topology defers and then generates
# exactly from the first client's SetTopology() union (no session bus needed).
add_executable(worldservice-topology-defer tests/worldservice_topology_defer.cpp)
target_include_directories(worldservice-topology-defer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-topology-defer PRIVATE galacticchaos-service)
target_compile_features(worldservice-topology-defer PRIVATE cxx_std_17)
add_test(NAME worldservice-topology-defer COMMAND worldservice-topology-defer)

# Live bus activation: no --topology, no topology env, service started by its
# installed .service file. The client publishes topology, the World must match
# it, and after the owner is killed a new owner must receive topology again and
# get the persisted pace re-applied.
add_executable(worldservice-activation tests/worldservice_activation.cpp)
target_link_libraries(worldservice-activation PRIVATE galacticchaos-qmlbridge galacticchaos-simhost Qt6::Core Qt6::DBus)
target_compile_features(worldservice-activation PRIVATE cxx_std_17)
add_test(NAME worldservice-activation COMMAND ${CMAKE_COMMAND} -E env
    WORLDSERVICE=$<TARGET_FILE:galactic-chaos-worldservice>
    ACTIVATION_CLIENT=$<TARGET_FILE:worldservice-activation>
    bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/run-worldservice-activation.sh)
set_tests_properties(worldservice-activation PROPERTIES TIMEOUT 120)

# Exercise the package's native renderer and textures and activate the staged
# service binary on a disposable bus. No Plasma session is needed for this seam.
add_test(NAME installed-visual-smoke COMMAND bash
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/run-installed-smoke.sh
    ${CMAKE_BINARY_DIR}
    ${KDE_INSTALL_DATADIR}/plasma/wallpapers/org.nachotek.galactic-chaos
    /usr/lib/qt6/bin/qmltestrunner
    $<TARGET_FILE:worldservice-activation>
    ${KDE_INSTALL_BINDIR}
    "${PLASMA_QML_DIR}")
set_tests_properties(installed-visual-smoke PROPERTIES TIMEOUT 120)

# Real service binary + real bridge client on a disposable session bus: removal
# propagation (ghost), Big Bang replacement with cursor convergence, and
# owner-loss/re-acquisition.
add_executable(worldservice-live-lifecycle tests/worldservice_live_lifecycle.cpp)
target_link_libraries(worldservice-live-lifecycle PRIVATE galacticchaos-qmlbridge galactic-core Qt6::DBus)
target_compile_features(worldservice-live-lifecycle PRIVATE cxx_std_17)
target_compile_features(worldservice-live-lifecycle PRIVATE cxx_std_17)
add_test(NAME worldservice-lifecycle-live COMMAND dbus-run-session -- ${CMAKE_COMMAND} -E env
    WORLDSERVICE=$<TARGET_FILE:galactic-chaos-worldservice>
    LIFECYCLE_CLIENT=$<TARGET_FILE:worldservice-live-lifecycle>
    bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/run-worldservice-lifecycle.sh)
set_tests_properties(worldservice-lifecycle-live PROPERTIES TIMEOUT 180)

# Single-owner rejection (S-08 residual): on a disposable bus, a second service
# must exit non-zero with a clear message while the first owner keeps serving.
# The bus is started per test by dbus-run-session, so nothing touches the live
# session.
add_executable(worldservice-owner-rejection tests/worldservice_owner_rejection.cpp)
target_link_libraries(worldservice-owner-rejection PRIVATE Qt6::Core Qt6::DBus)
target_compile_features(worldservice-owner-rejection PRIVATE cxx_std_17)
add_test(NAME worldservice-owner-rejection COMMAND dbus-run-session -- ${CMAKE_COMMAND} -E env
    WORLDSERVICE=$<TARGET_FILE:galactic-chaos-worldservice>
    $<TARGET_FILE:worldservice-owner-rejection>)
set_tests_properties(worldservice-owner-rejection PROPERTIES TIMEOUT 120)

# Negative test for the harness's durable-verdict contract: a deliberately
# failing check must make the harness exit non-zero and write
# `RESULT: FAIL` into summary.txt. Runs without Plasma (--self-test stops before
# the compositor), so the Plasma-free CI lane can enforce it.
add_test(NAME runtime-harness-selftest COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/runtime/self-test.sh)
set_tests_properties(runtime-harness-selftest PROPERTIES TIMEOUT 180)
