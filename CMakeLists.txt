cmake_minimum_required(VERSION 3.21)

project(Floofy VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The version of a release, "0.1.9". The release workflow gives it; the one above is only where its
# count started. Empty: a development build, which does not look for updates.
set(FLOOFY_VERSION "" CACHE STRING "Version of the release being built")

include(cmake/SkipBrokenQtPlugins.cmake)

# Widgets: QSystemTrayIcon and the native file picker.
find_package(Qt6 6.5 COMPONENTS Quick Network Widgets Test REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)

qt_standard_project_setup(REQUIRES 6.5)

# All QML modules of the build land in one import directory so qmllint resolves them.
set(QT_QML_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/qml")

# https://github.com/barberkman/qmldesignsystem
set(QMLDESIGNSYSTEM_DIR "${CMAKE_SOURCE_DIR}/../qmldesignsystem" CACHE PATH "QML design system checkout")
add_subdirectory("${QMLDESIGNSYSTEM_DIR}" "${CMAKE_BINARY_DIR}/qmldesignsystem")

if(MSVC)
    add_compile_options(/utf-8 /permissive- /W3)
endif()

# ---------------------------------------------------------------------------
# Core: protocol, encryption, switching logic, networking, transfers.
# Nothing of Windows or macOS and no windows, so the tests link it.
# ---------------------------------------------------------------------------
qt_add_library(floofy_core STATIC
    src/core/AnnexB.h src/core/AnnexB.cpp
    src/core/Protocol.h src/core/Protocol.cpp
    src/core/SecureChannel.h src/core/SecureChannel.cpp
    src/core/MouseChannel.h src/core/MouseChannel.cpp
    src/core/OutQueue.h
    src/core/Layout.h src/core/Layout.cpp
    src/core/Shortcut.h src/core/Shortcut.cpp
    src/core/SwitchLogic.h src/core/SwitchLogic.cpp
    src/core/Clock.h
    src/core/Release.h src/core/Release.cpp
    src/core/ViewSize.h
    src/net/Types.h
    src/net/Link.h src/net/Link.cpp
    src/net/MasterSession.h src/net/MasterSession.cpp
    src/net/MasterHub.h src/net/MasterHub.cpp
    src/net/SlaveSession.h src/net/SlaveSession.cpp
    src/net/BulkListener.h src/net/BulkListener.cpp
    src/net/Updater.h src/net/Updater.cpp
    src/net/ViewClient.h src/net/ViewClient.cpp
    src/net/ViewServer.h src/net/ViewServer.cpp
    src/sync/SyncPlan.h src/sync/SyncPlan.cpp
    src/sync/FolderSync.h src/sync/FolderSync.cpp
    src/transfer/BulkPeer.h src/transfer/BulkPeer.cpp
    src/transfer/BulkHub.h src/transfer/BulkHub.cpp
)
target_include_directories(floofy_core PUBLIC src)
target_link_libraries(floofy_core
    PUBLIC Qt6::Core Qt6::Gui Qt6::Network
    PRIVATE unofficial-sodium::sodium
)

# ---------------------------------------------------------------------------
# What a slave does with the system on the master's behalf. In Floofy itself, or in the service.
# Its other half, like that of Floofy, is this system's own: see cmake/Windows.cmake and cmake/Mac.cmake.
# ---------------------------------------------------------------------------
qt_add_library(floofy_slave STATIC
    src/platform/InputInjector.h
    src/platform/ScreenShare.h src/platform/ScreenShare.cpp
    src/platform/ScreenStreamer.h src/platform/ScreenStreamer.cpp
    src/platform/Screens.h
    src/platform/VirtualDisplay.h src/platform/VirtualDisplay.cpp
)
target_link_libraries(floofy_slave PUBLIC floofy_core)

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
qt_add_executable(Floofy WIN32
    src/main.cpp
)
set_property(SOURCE src/main.cpp APPEND PROPERTY COMPILE_DEFINITIONS "FLOOFY_VERSION=\"${FLOOFY_VERSION}\"")

set(app_qml_files
    qml/Main.qml
    qml/SettingsPage.qml
    qml/FilesPage.qml
    qml/SyncPage.qml
    qml/SyncDialog.qml
    qml/RoleDialog.qml
    qml/SlaveDialog.qml
    qml/MonitorLayout.qml
    qml/RemotePage.qml
)
# At the module root rather than under qml/, so each file sees the module's C++ types.
foreach(qml_file IN LISTS app_qml_files)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()

qt_add_qml_module(Floofy
    URI Floofy
    VERSION 1.0
    DEPENDENCIES QtQuick
    QML_FILES ${app_qml_files}
    SOURCES
        src/app/AppController.h src/app/AppController.cpp
        src/app/ClipboardSync.h src/app/ClipboardSync.cpp
        src/app/RemoteScreen.h src/app/RemoteScreen.cpp
        src/app/SlaveListModel.h src/app/SlaveListModel.cpp
        src/app/SyncListModel.h src/app/SyncListModel.cpp
        src/app/TransferModel.h src/app/TransferModel.cpp
        src/app/Tray.h src/app/Tray.cpp
)

target_sources(Floofy PRIVATE
    src/platform/Activation.h
    src/platform/Autostart.h
    src/platform/ClipboardWatcher.h
    src/platform/FolderWatcher.h
    src/platform/InputCapture.h src/platform/InputCapture.cpp
    src/platform/InputHooks.h
    src/platform/InstallerRun.h
    src/platform/MonitorInput.h
    src/platform/Permissions.h
    src/platform/RemotePicture.h
    src/platform/ServiceControl.h
)

target_include_directories(Floofy PRIVATE src src/app)

target_link_libraries(Floofy PRIVATE
    floofy_slave
    Qt6::Quick
    Qt6::Widgets
    qmldesignsystemplugin
)

# QML test agent: lets Claude Code inspect and drive the running Debug build. Not in Release.
set(QML_TEST_AGENT_DIR "${CMAKE_SOURCE_DIR}/../qt_test_agent/qml_test_agent" CACHE PATH "QML test agent sources")
if(EXISTS "${QML_TEST_AGENT_DIR}/QmlTestAgent.cpp")
    if(NOT TARGET Qt6::GuiPrivate) # a package of its own since Qt 6.10
        find_package(Qt6 COMPONENTS GuiPrivate REQUIRED)
    endif()
    add_library(qml_test_agent STATIC
        "${QML_TEST_AGENT_DIR}/QmlTestAgent.cpp"
        "${QML_TEST_AGENT_DIR}/Inspector.cpp"
        "${QML_TEST_AGENT_DIR}/Input.cpp"
    )
    target_link_libraries(qml_test_agent PRIVATE Qt6::Quick Qt6::Network Qt6::GuiPrivate)
    target_include_directories(Floofy PRIVATE "${QML_TEST_AGENT_DIR}")
    target_link_libraries(Floofy PRIVATE $<$<CONFIG:Debug>:qml_test_agent>)
    target_compile_definitions(Floofy PRIVATE FLOOFY_HAS_TEST_AGENT)
endif()

# ---------------------------------------------------------------------------
# Tests:  cmake --build --preset debug  &&  ctest --preset debug
# ---------------------------------------------------------------------------
enable_testing()
function(floofy_add_test test_name)
    set(source tests/${test_name}.cpp)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
        set(source tests/${test_name}.mm)
    endif()
    qt_add_executable(${test_name} ${source})
    target_link_libraries(${test_name} PRIVATE floofy_core Qt6::Test)
    add_test(NAME ${test_name} COMMAND ${test_name})
    # The Qt DLLs are not next to the test executables. Without the second variable Qt Test
    # writes its report to the debugger instead of the output ctest captures.
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS};QT_FORCE_STDERR_LOGGING=set:1")
endfunction()

foreach(test_name
        tst_protocol
        tst_securechannel
        tst_mousechannel
        tst_outqueue
        tst_layout
        tst_viewsize
        tst_annexb
        tst_release
        tst_updater
        tst_shortcut
        tst_switchlogic
        tst_syncplan
        tst_session)
    floofy_add_test(${test_name})
endforeach()

if(WIN32)
    include(cmake/Windows.cmake)
elseif(APPLE)
    include(cmake/Mac.cmake)
endif()
