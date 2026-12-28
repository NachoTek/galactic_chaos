add_library(galacticchaos-qmlbridge STATIC
    dbusdecode.cpp
    topology.cpp
    worldserviceclient.cpp
)
set_target_properties(galacticchaos-qmlbridge PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(galacticchaos-qmlbridge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(galacticchaos-qmlbridge PUBLIC Qt6::Core Qt6::DBus Qt6::Qml Qt6::Gui)

# QML plugin: the module lives *inside the wallpaper KPackage* so the package
# is self-contained — a user-prefix (or system) install needs no QML import
# path and no root. The package entry points use a package-relative directory
# import (contents/ui/main.qml -> "imports/galacticchaos"), so Qt loads the
# plugin from the package directory itself.
#
# The build tree also keeps the classic URI-module layout for the C++/QML
# integration tests, and the module is still installed under KDE_INSTALL_QMLDIR
# for external consumers. Nothing imports both the directory and the URI in one
# engine, so there is no double registration (see README "Install").
set(GC_QML_MODULE_DIR ${CMAKE_BINARY_DIR}/qml/org/nachotek/galacticchaos)
file(MAKE_DIRECTORY ${GC_QML_MODULE_DIR})
configure_file(qmldir ${GC_QML_MODULE_DIR}/qmldir COPYONLY)
configure_file(qmldir.package
    ${CMAKE_BINARY_DIR}/package/contents/ui/imports/galacticchaos/qmldir COPYONLY)

set(GC_PACKAGE_IMPORTS_DIR
    ${KDE_INSTALL_DATADIR}/plasma/wallpapers/org.nachotek.galactic-chaos/contents/ui/imports/galacticchaos)

add_library(galacticchaosplugin MODULE plugin.cpp ../render/densestarfield.h)
target_include_directories(galacticchaosplugin PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(galacticchaosplugin PRIVATE galacticchaos-qmlbridge galacticchaos-nebula Qt6::Quick)
set_target_properties(galacticchaosplugin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY ${GC_QML_MODULE_DIR}
    OUTPUT_NAME galacticchaosplugin
    PREFIX "lib"
)

# Build-tree mirror of the installed package, so the offscreen package-root
# test loads exactly the bundled layout the install produces (main.qml's
# relative "imports/galacticchaos" resolves inside it).
add_custom_command(TARGET galacticchaosplugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${PROJECT_SOURCE_DIR}/package ${CMAKE_BINARY_DIR}/package
    COMMAND ${CMAKE_COMMAND} -E make_directory
            ${CMAKE_BINARY_DIR}/package/contents/ui/imports/galacticchaos
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:galacticchaosplugin>
            ${CMAKE_BINARY_DIR}/package/contents/ui/imports/galacticchaos/libgalacticchaosplugin.so
    COMMAND ${CMAKE_COMMAND} -E copy
            ${PROJECT_SOURCE_DIR}/tests/qml-components/tst_mainload.qml
            ${CMAKE_BINARY_DIR}/tests/qml-components/tst_mainload.qml
    COMMENT "Mirroring the wallpaper package with the bundled QML module"
)

# Package-embedded module: this is what makes a rootless install work.
install(TARGETS galacticchaosplugin
    LIBRARY DESTINATION ${GC_PACKAGE_IMPORTS_DIR}
)
# Older Qt versions derive the URI for a directory import from its URL.
# Leave the namespace undeclared here so that URI can differ from the named module.
install(FILES qmldir.package DESTINATION ${GC_PACKAGE_IMPORTS_DIR} RENAME qmldir)

# Classic URI module, kept for external consumers and the build-tree tests.
install(TARGETS galacticchaosplugin
    LIBRARY DESTINATION ${KDE_INSTALL_QMLDIR}/org/nachotek/galacticchaos
)
install(FILES qmldir DESTINATION ${KDE_INSTALL_QMLDIR}/org/nachotek/galacticchaos)
