find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

qt_add_executable(mdaq_gui
    src/main.cpp
    src/DaqListModel.hpp
    src/DaqListModel.cpp
    src/PacketFeedModel.cpp
    src/PacketFeedModel.hpp
    src/DashboardController.hpp
    src/DashboardController.cpp
    src/ScientificPlotItem.cpp
    src/ScientificPlotItem.hpp
)

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

# Flatten qml/ into the module root so Theme and sibling types resolve
set(MDAQ_QML Theme Txt Panel Btn MaterialIcon Main MatrixTab TelemetryTab CommandCenterTab RawFeedTab OverviewTab SettingsTab)
set(MDAQ_QML_FILES "")
foreach(name IN LISTS MDAQ_QML)
    set_source_files_properties(qml/${name}.qml PROPERTIES QT_RESOURCE_ALIAS ${name}.qml)
    list(APPEND MDAQ_QML_FILES qml/${name}.qml)
endforeach()

qt_add_qml_module(mdaq_gui
    URI MdaqUi
    VERSION 1.0
    RESOURCE_PREFIX "/qt/qml"
    QML_FILES ${MDAQ_QML_FILES}
)

target_link_libraries(mdaq_gui PRIVATE
    mdaq_core
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mdaq_gui PRIVATE -fPIC)
endif()

if(WIN32)
    set_target_properties(mdaq_gui PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
