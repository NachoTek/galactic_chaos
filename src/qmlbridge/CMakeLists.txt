add_library(galacticchaos-qmlbridge STATIC
    dbusdecode.cpp
    topology.cpp
    worldserviceclient.cpp
)
set_target_properties(galacticchaos-qmlbridge PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(galacticchaos-qmlbridge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(galacticchaos-qmlbridge PUBLIC Qt6::Core Qt6::DBus Qt6::Qml Qt6::Gui)

# QML plugin: one module directory in the build tree so tests can import it via
# QML_IMPORT_PATH, plus the same layout at install time under KDE_INSTALL_QMLDIR
# (package data stays separate, per the Ticket 1 verdict).
set(GC_QML_MODULE_DIR ${CMAKE_BINARY_DIR}/qml/org/nachotek/galacticchaos)
file(MAKE_DIRECTORY ${GC_QML_MODULE_DIR})
configure_file(qmldir ${GC_QML_MODULE_DIR}/qmldir COPYONLY)

add_library(galacticchaosplugin MODULE plugin.cpp)
target_link_libraries(galacticchaosplugin PRIVATE galacticchaos-qmlbridge Qt6::Qml)
set_target_properties(galacticchaosplugin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY ${GC_QML_MODULE_DIR}
    OUTPUT_NAME galacticchaosplugin
    PREFIX "lib"
)

install(TARGETS galacticchaosplugin
    LIBRARY DESTINATION ${KDE_INSTALL_QMLDIR}/org/nachotek/galacticchaos
)
install(FILES qmldir DESTINATION ${KDE_INSTALL_QMLDIR}/org/nachotek/galacticchaos)
