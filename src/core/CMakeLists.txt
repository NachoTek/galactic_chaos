add_library(galactic-core STATIC
    topology.cpp
    world_sizing.cpp
    galaxy_catalog.cpp
    cycle.cpp
    stellar.cpp
    starprojection.cpp
    world.cpp
    viewmodel.cpp
    speed.cpp
)
target_include_directories(galactic-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_features(galactic-core PUBLIC cxx_std_17)
