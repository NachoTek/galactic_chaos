cmake_minimum_required(VERSION 3.22)
project(GalacticChaosWallpaper VERSION 0.2.0 LANGUAGES CXX)

find_package(ECM REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH} ${CMAKE_MODULE_PATH})
set(QT_MAJOR_VERSION 6)
include(KDEInstallDirs6)
include(KDECMakeSettings)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core DBus Qml Quick QuickTest)
add_executable(galactic-chaos-worldservice src/worldservice/main.cpp src/worldservice/service.cpp)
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

enable_testing()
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
    galacticchaos-qmlbridge galacticchaos-simhost Qt6::Core Qt6::DBus Qt6::Gui Qt6::Qml Qt6::Quick)
# Virtual-desktop viewer (dev tool, not installed, not a ctest): one normal
# window hosting the SHIPPED composition per Virtual output of a user-arranged
# topology, against an in-process World on the shipped ~30 Hz publish cadence.
# No bus, no service, no Plasma session — see runtime/viewer/README.md.
add_executable(galactic-chaos-viewer
    runtime/viewer/main.cpp
    src/render/densestarfield.h
    runtime/viewer/viewerworld.cpp
    runtime/viewer/viewerworld.h)
target_link_libraries(galactic-chaos-viewer PRIVATE
    galacticchaos-simhost Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
# Default viewer QML location, resolved at build time so the binary runs from
# any working directory (--qml overrides).
target_compile_definitions(galactic-chaos-viewer PRIVATE
    GC_VIEWER_QML="${CMAKE_CURRENT_SOURCE_DIR}/runtime/viewer/viewer.qml")
add_executable(viewer-qmltest tests/viewer_qmltest.cpp
    runtime/viewer/viewerworld.cpp runtime/viewer/viewerworld.h)
target_include_directories(viewer-qmltest PRIVATE runtime/viewer)
target_link_libraries(viewer-qmltest PRIVATE galacticchaos-simhost Qt6::Gui Qt6::Qml Qt6::QuickTest)
add_test(NAME render-backgroundlayer COMMAND viewer-qmltest
    -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/qml-components/tst_backgroundlayer.qml
    -platform offscreen)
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

# --- Headless simulation core (tickets #2-#4) ------------------------------
# 'galactic-core' deliberately links only the C++ standard library: no Qt, no
# Plasma. The Qt adapter consumes its plain view model through the seam in
# src/core/viewmodel.h. The service-side adapter (src/worldservice/simhost.cpp)
# is packaged separately as 'galacticchaos-simhost' below, since it links Qt.
add_library(galactic-core STATIC
    src/core/topology.cpp
    src/core/world_sizing.cpp
    src/core/galaxy_catalog.cpp
    src/core/cycle.cpp
    src/core/world.cpp
    src/core/viewmodel.cpp
    src/core/speed.cpp
)
target_include_directories(galactic-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(galactic-core PUBLIC cxx_std_17)

# Service-side adapter as a static library: links the Qt-free core and Qt6::Core.
# Consumed by the WorldService executable, its tests, the frame probe and the
# viewer, so the render mapping lives in exactly one place.
add_library(galacticchaos-simhost STATIC src/worldservice/simhost.cpp)
target_link_libraries(galacticchaos-simhost PUBLIC galactic-core Qt6::Core)
target_include_directories(galacticchaos-simhost PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(galacticchaos-simhost PUBLIC cxx_std_17)

# Ticket #20: the WorldService hosts the real core simulation. The
# service-side adapter comes from the galacticchaos-simhost static library.
target_link_libraries(galactic-chaos-worldservice PRIVATE galacticchaos-simhost)

# Performance / payload sanity: step 1200 fixed ticks (10 simulated seconds),
# publish at ~30 Hz and print objects, ticks/s, CPU time and payload estimate.
add_test(NAME worldservice-benchmark COMMAND galactic-chaos-worldservice --default-topology --benchmark 1200)
set_tests_properties(worldservice-benchmark PROPERTIES TIMEOUT 120)

# The spec's documented size (#20 / S-20): 3600 fixed ticks = 30 simulated
# seconds. Registered separately as well as the fast 1200-tick smoke run, so
# docs can cite a number produced by a test that actually runs in CI.
add_test(NAME worldservice-benchmark-3600 COMMAND galactic-chaos-worldservice --default-topology --benchmark 3600)
set_tests_properties(worldservice-benchmark-3600 PROPERTIES TIMEOUT 120)

add_executable(core-walking-skeleton tests/core/test_walking_skeleton.cpp)
target_link_libraries(core-walking-skeleton PRIVATE galactic-core)
target_compile_features(core-walking-skeleton PRIVATE cxx_std_17)
add_test(NAME core-walking-skeleton COMMAND core-walking-skeleton)

add_executable(core-world-sizing tests/core/test_world_sizing.cpp)
target_link_libraries(core-world-sizing PRIVATE galactic-core)
target_compile_features(core-world-sizing PRIVATE cxx_std_17)
add_test(NAME core-world-sizing COMMAND core-world-sizing)

add_executable(core-galaxy-swarm tests/core/test_galaxy_swarm.cpp)
target_link_libraries(core-galaxy-swarm PRIVATE galactic-core)
target_compile_features(core-galaxy-swarm PRIVATE cxx_std_17)
add_test(NAME core-galaxy-swarm COMMAND core-galaxy-swarm)

# --- Ticket #5: real anchors and procedural fillers ------------------------
add_executable(core-galaxy-anchors tests/core/test_galaxy_anchors.cpp)
target_link_libraries(core-galaxy-anchors PRIVATE galactic-core)
target_compile_features(core-galaxy-anchors PRIVATE cxx_std_17)
add_test(NAME core-galaxy-anchors COMMAND core-galaxy-anchors)

# --- Ticket #6: finite dust, nebulae and dust-gated star formation ---------
add_executable(core-dust-cycle tests/core/test_dust_cycle.cpp)
target_link_libraries(core-dust-cycle PRIVATE galactic-core)
target_compile_features(core-dust-cycle PRIVATE cxx_std_17)
add_test(NAME core-dust-cycle COMMAND core-dust-cycle)

# #26/#27: dust-triggered endgame distribution (five seeds), run-time galaxy
# formation and massive-star mergers. The five-seed probe steps ~an hour of
# simulation per seed, so give it a generous timeout.
add_executable(core-dust-endgame tests/core/test_dust_endgame.cpp)
target_link_libraries(core-dust-endgame PRIVATE galactic-core)
target_compile_features(core-dust-endgame PRIVATE cxx_std_17)
add_test(NAME core-dust-endgame COMMAND core-dust-endgame)
set_tests_properties(core-dust-endgame PROPERTIES TIMEOUT 300)

# #28: the arc length must be density-invariant. Four topologies x five seeds
# on shipped defaults; asserts the mean end time stays within 20% of the
# two-output mean, the dust trigger owns every ending, and the arc reproduces.
add_executable(core-dust-pacing tests/core/test_dust_pacing.cpp)
target_link_libraries(core-dust-pacing PRIVATE galactic-core)
target_compile_features(core-dust-pacing PRIVATE cxx_std_17)
add_test(NAME core-dust-pacing COMMAND core-dust-pacing)
set_tests_properties(core-dust-pacing PROPERTIES TIMEOUT 900)

# --- Ticket #7: supernovae and stellar evolution ---------------------------
add_executable(core-supernovae tests/core/test_supernovae.cpp)
target_link_libraries(core-supernovae PRIVATE galactic-core)
target_compile_features(core-supernovae PRIVATE cxx_std_17)
add_test(NAME core-supernovae COMMAND core-supernovae)

# --- Ticket #8: black hole formation and star consumption ------------------
add_executable(core-black-holes tests/core/test_black_holes.cpp)
target_link_libraries(core-black-holes PRIVATE galactic-core)
target_compile_features(core-black-holes PRIVATE cxx_std_17)
add_test(NAME core-black-holes COMMAND core-black-holes)

# --- Ticket #9: growth, shrinkage, drift and galaxy consumption ------------
add_executable(core-black-hole-growth tests/core/test_black_hole_growth.cpp)
target_link_libraries(core-black-hole-growth PRIVATE galactic-core)
target_compile_features(core-black-hole-growth PRIVATE cxx_std_17)
add_test(NAME core-black-hole-growth COMMAND core-black-hole-growth)

# --- Ticket #10: galaxy collisions and interactions ------------------------
add_executable(core-galaxy-collisions tests/core/test_galaxy_collisions.cpp)
target_link_libraries(core-galaxy-collisions PRIVATE galactic-core)
target_compile_features(core-galaxy-collisions PRIVATE cxx_std_17)
add_test(NAME core-galaxy-collisions COMMAND core-galaxy-collisions)
# --- Ticket #11: runtime debug speed control -------------------------------
add_executable(core-speed-control tests/core/test_speed.cpp)
target_link_libraries(core-speed-control PRIVATE galactic-core)
target_compile_features(core-speed-control PRIVATE cxx_std_17)
add_test(NAME core-speed-control COMMAND core-speed-control)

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

# --- Tickets #12: cycle timing and endgame detection -----------------------
add_executable(core-cycle-phases tests/core/test_cycle_phases.cpp)
target_link_libraries(core-cycle-phases PRIVATE galactic-core)
target_compile_features(core-cycle-phases PRIVATE cxx_std_17)
add_test(NAME core-cycle-phases COMMAND core-cycle-phases)

# --- Ticket #13: collapse, big-bang restart and fresh universe -------------
add_executable(core-cycle-restart tests/core/test_cycle.cpp)
target_link_libraries(core-cycle-restart PRIVATE galactic-core)
target_compile_features(core-cycle-restart PRIVATE cxx_std_17)
add_test(NAME core-cycle-restart COMMAND core-cycle-restart)

# --- Ticket #24: object lifecycle over the publish seam ---------------------
# Deterministic adapter-level proof: supernova/black-hole tombstones, clouds
# published with kind/rgb, and change-log replay equal to a fresh snapshot.
add_executable(worldservice-lifecycle tests/test_lifecycle.cpp)
target_include_directories(worldservice-lifecycle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-lifecycle PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-lifecycle PRIVATE cxx_std_17)
add_test(NAME worldservice-lifecycle COMMAND worldservice-lifecycle)

# One mapping from the World to what is drawn: for one World and tick, the
# object list the Viewer builds equals the publisher's.
add_executable(worldservice-viewer-parity tests/test_viewer_publisher_parity.cpp)
target_include_directories(worldservice-viewer-parity PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-viewer-parity PRIVATE galacticchaos-simhost)
target_compile_features(worldservice-viewer-parity PRIVATE cxx_std_17)
add_test(NAME worldservice-viewer-parity COMMAND worldservice-viewer-parity)

# --- v1.1 topology activation ------------------------------------------------
# Adapter level: a service with no configured topology defers and then generates
# exactly from the first client's SetTopology() union (no session bus needed).
add_executable(worldservice-topology-defer
    tests/worldservice_topology_defer.cpp
    src/worldservice/service.cpp)
target_include_directories(worldservice-topology-defer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
target_link_libraries(worldservice-topology-defer PRIVATE galacticchaos-simhost Qt6::DBus)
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
