add_executable(core-walking-skeleton test_walking_skeleton.cpp)
target_link_libraries(core-walking-skeleton PRIVATE galactic-core)
target_compile_features(core-walking-skeleton PRIVATE cxx_std_17)
add_test(NAME core-walking-skeleton COMMAND core-walking-skeleton)

add_executable(core-world-sizing test_world_sizing.cpp)
target_link_libraries(core-world-sizing PRIVATE galactic-core)
target_compile_features(core-world-sizing PRIVATE cxx_std_17)
add_test(NAME core-world-sizing COMMAND core-world-sizing)

add_executable(core-galaxy-swarm test_galaxy_swarm.cpp)
target_link_libraries(core-galaxy-swarm PRIVATE galactic-core)
target_compile_features(core-galaxy-swarm PRIVATE cxx_std_17)
add_test(NAME core-galaxy-swarm COMMAND core-galaxy-swarm)

# --- Ticket #5: real anchors and procedural fillers ------------------------
add_executable(core-galaxy-anchors test_galaxy_anchors.cpp)
target_link_libraries(core-galaxy-anchors PRIVATE galactic-core)
target_compile_features(core-galaxy-anchors PRIVATE cxx_std_17)
add_test(NAME core-galaxy-anchors COMMAND core-galaxy-anchors)

# --- Ticket #6: finite dust, nebulae and dust-gated star formation ---------
add_executable(core-dust-cycle test_dust_cycle.cpp)
target_link_libraries(core-dust-cycle PRIVATE galactic-core)
target_compile_features(core-dust-cycle PRIVATE cxx_std_17)
add_test(NAME core-dust-cycle COMMAND core-dust-cycle)

# #26/#27: dust-triggered endgame distribution (five seeds), run-time galaxy
# formation and massive-star mergers. The five-seed probe steps ~an hour of
# simulation per seed, so give it a generous timeout.
add_executable(core-dust-endgame test_dust_endgame.cpp)
target_link_libraries(core-dust-endgame PRIVATE galactic-core)
target_compile_features(core-dust-endgame PRIVATE cxx_std_17)
add_test(NAME core-dust-endgame COMMAND core-dust-endgame)
set_tests_properties(core-dust-endgame PROPERTIES TIMEOUT 300)

# #28: the arc length must be density-invariant. Four topologies x five seeds
# on shipped defaults; asserts the mean end time stays within 20% of the
# two-output mean, the dust trigger owns every ending, and the arc reproduces.
add_executable(core-dust-pacing test_dust_pacing.cpp)
target_link_libraries(core-dust-pacing PRIVATE galactic-core)
target_compile_features(core-dust-pacing PRIVATE cxx_std_17)
add_test(NAME core-dust-pacing COMMAND core-dust-pacing)
set_tests_properties(core-dust-pacing PROPERTIES TIMEOUT 900)

# --- Ticket #7: supernovae and stellar evolution ---------------------------
add_executable(core-supernovae test_supernovae.cpp)
target_link_libraries(core-supernovae PRIVATE galactic-core)
target_compile_features(core-supernovae PRIVATE cxx_std_17)
add_test(NAME core-supernovae COMMAND core-supernovae)

# --- Ticket #8: black hole formation and star consumption ------------------
add_executable(core-black-holes test_black_holes.cpp)
target_link_libraries(core-black-holes PRIVATE galactic-core)
target_compile_features(core-black-holes PRIVATE cxx_std_17)
add_test(NAME core-black-holes COMMAND core-black-holes)

# --- Ticket #9: growth, shrinkage, drift and galaxy consumption ------------
add_executable(core-black-hole-growth test_black_hole_growth.cpp)
target_link_libraries(core-black-hole-growth PRIVATE galactic-core)
target_compile_features(core-black-hole-growth PRIVATE cxx_std_17)
add_test(NAME core-black-hole-growth COMMAND core-black-hole-growth)

# --- Ticket #10: galaxy collisions and interactions ------------------------
add_executable(core-galaxy-collisions test_galaxy_collisions.cpp)
target_link_libraries(core-galaxy-collisions PRIVATE galactic-core)
target_compile_features(core-galaxy-collisions PRIVATE cxx_std_17)
add_test(NAME core-galaxy-collisions COMMAND core-galaxy-collisions)
# --- Ticket #11: runtime debug speed control -------------------------------
add_executable(core-speed-control test_speed.cpp)
target_link_libraries(core-speed-control PRIVATE galactic-core)
target_compile_features(core-speed-control PRIVATE cxx_std_17)
add_test(NAME core-speed-control COMMAND core-speed-control)

# --- Tickets #12: cycle timing and endgame detection -----------------------
add_executable(core-cycle-phases test_cycle_phases.cpp)
target_link_libraries(core-cycle-phases PRIVATE galactic-core)
target_compile_features(core-cycle-phases PRIVATE cxx_std_17)
add_test(NAME core-cycle-phases COMMAND core-cycle-phases)

# --- Ticket #13: collapse, big-bang restart and fresh universe -------------
add_executable(core-cycle-restart test_cycle.cpp)
target_link_libraries(core-cycle-restart PRIVATE galactic-core)
target_compile_features(core-cycle-restart PRIVATE cxx_std_17)
add_test(NAME core-cycle-restart COMMAND core-cycle-restart)
