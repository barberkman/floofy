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

# Gives a program its icon and version for Windows. description: its name in Task Manager.
function(floofy_describe target description)
    set(RC_DESCRIPTION "${description}")
    set(RC_FILE "${target}.exe")
    if(FLOOFY_VERSION)
        set(RC_VERSION "${FLOOFY_VERSION}")
        string(REPLACE "." "," RC_NUMBERS "${FLOOFY_VERSION}.0")
    else()
        set(RC_VERSION "development")
        set(RC_NUMBERS "0,0,0,0")
    endif()
    configure_file(src/app/floofy.rc.in "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc" @ONLY)
    target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc")
endfunction()

# ---------------------------------------------------------------------------
# Core: protocol, encryption, switching logic, networking, transfers.
# No Win32 and no windows, so the tests link it.
# ---------------------------------------------------------------------------
qt_add_library(floofy_core STATIC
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
# What a slave does with Windows on the master's behalf. In Floofy itself, or in the service.
# ---------------------------------------------------------------------------
qt_add_library(floofy_slave STATIC
    src/platform/win/InjectorThread.h src/platform/win/InjectorThread.cpp
    src/platform/win/InputDesktop.h src/platform/win/InputDesktop.cpp
    src/platform/win/InputInjector.h src/platform/win/InputInjector.cpp
    src/platform/win/ScreenCapture.h src/platform/win/ScreenCapture.cpp
    src/platform/win/ScreenShare.h src/platform/win/ScreenShare.cpp
    src/platform/win/ScreenStreamer.h src/platform/win/ScreenStreamer.cpp
    src/platform/win/Screens.h src/platform/win/Screens.cpp
    src/platform/win/VideoConverter.h src/platform/win/VideoConverter.cpp
    src/platform/win/VideoEncoder.h src/platform/win/VideoEncoder.cpp
    src/platform/win/VirtualDisplay.h src/platform/win/VirtualDisplay.cpp
    driver/FloofyDisplay.h
)
target_link_libraries(floofy_slave PUBLIC floofy_core user32 cfgmgr32 d3d11 dxgi dxguid mfplat mfuuid wmcodecdspuuid ole32)

# ---------------------------------------------------------------------------
# The service: gives the master control over programs that run as administrator on a slave.
# Floofy installs it when the user turns that on.
# ---------------------------------------------------------------------------
qt_add_executable(FloofyService WIN32
    src/service/main.cpp
    src/service/DisplayInstall.h src/service/DisplayInstall.cpp
    src/service/Helper.h src/service/Helper.cpp
    src/service/Install.h src/service/Install.cpp
    src/service/Service.h src/service/Service.cpp
    src/service/ServiceConfig.h src/service/ServiceConfig.cpp
    src/platform/win/ServiceNames.h
)
target_link_libraries(FloofyService PRIVATE floofy_slave advapi32 cfgmgr32 crypt32 newdev setupapi shell32 ole32 wtsapi32)
floofy_describe(FloofyService "Floofy service")

# The virtual display's driver, signed, where --install-display looks for it. See driver/README.md.
set(FLOOFY_DISPLAY_DRIVER "${CMAKE_SOURCE_DIR}/third_party/floofydisplay")
add_custom_command(TARGET FloofyService POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${FLOOFY_DISPLAY_DRIVER}" "$<TARGET_FILE_DIR:FloofyService>/display"
    VERBATIM)

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
qt_add_executable(Floofy WIN32
    src/main.cpp
)
floofy_describe(Floofy "Floofy")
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

# Windows-specific code only the application uses; what a slave needs is in floofy_slave.
target_sources(Floofy PRIVATE
    src/platform/win/Activation.h src/platform/win/Activation.cpp
    src/platform/win/Autostart.h src/platform/win/Autostart.cpp
    src/platform/win/FolderWatcher.h src/platform/win/FolderWatcher.cpp
    src/platform/win/InputCapture.h src/platform/win/InputCapture.cpp
    src/platform/win/InstallerRun.h src/platform/win/InstallerRun.cpp
    src/platform/win/MonitorInput.h src/platform/win/MonitorInput.cpp
    src/platform/win/ServiceControl.h src/platform/win/ServiceControl.cpp
    src/platform/win/ServiceNames.h
    src/platform/win/VideoDecoder.h src/platform/win/VideoDecoder.cpp
)

target_include_directories(Floofy PRIVATE src src/app)

target_link_libraries(Floofy PRIVATE
    floofy_slave
    Qt6::Quick
    Qt6::Widgets
    qmldesignsystemplugin
    user32
    advapi32
    shell32
    dxva2
)

# Qt DLLs for F5 in Visual Studio.
if(DEFINED QT6_INSTALL_PREFIX AND DEFINED QT6_INSTALL_BINS)
    set_target_properties(Floofy PROPERTIES
        VS_DEBUGGER_ENVIRONMENT "PATH=${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS};%PATH%"
    )
endif()

# QML test agent: lets Claude Code inspect and drive the running Debug build. Not in Release.
set(QML_TEST_AGENT_DIR "${CMAKE_SOURCE_DIR}/../qt_test_agent/qml_test_agent" CACHE PATH "QML test agent sources")
if(EXISTS "${QML_TEST_AGENT_DIR}/QmlTestAgent.cpp")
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
# Deploy: a folder with Floofy.exe, Qt and the MSVC runtime that runs on a PC with nothing
# installed. Copy it to the other PCs.
#   cmake --build --preset deploy   ->  build/deploy/Floofy
# ---------------------------------------------------------------------------
find_program(FLOOFY_WINDEPLOYQT windeployqt HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}" NO_DEFAULT_PATH)
find_program(FLOOFY_QMLIMPORTSCANNER qmlimportscanner
    HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}" "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_LIBEXECS}" NO_DEFAULT_PATH)

set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE)
include(InstallRequiredSystemLibraries)

set(FLOOFY_DEPLOY_DIR "${CMAKE_BINARY_DIR}/deploy/Floofy")
set(floofy_copy_msvc_runtime "")
if(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
    set(floofy_copy_msvc_runtime
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} "${FLOOFY_DEPLOY_DIR}")
endif()

if(FLOOFY_WINDEPLOYQT AND FLOOFY_QMLIMPORTSCANNER)
    add_custom_target(deploy
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FLOOFY_DEPLOY_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${FLOOFY_DEPLOY_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:Floofy>" "$<TARGET_FILE:FloofyService>" "${FLOOFY_DEPLOY_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${FLOOFY_DISPLAY_DRIVER}" "${FLOOFY_DEPLOY_DIR}/display"
        # The licence of the icons asks to be passed on with them.
        COMMAND "${CMAKE_COMMAND}" -E copy "${QMLDESIGNSYSTEM_DIR}/src/icons/LICENSE" "${FLOOFY_DEPLOY_DIR}/LICENSE-icons.txt"
        COMMAND "${CMAKE_COMMAND}"
                "-DSCANNER=${FLOOFY_QMLIMPORTSCANNER}"
                "-DWINDEPLOYQT=${FLOOFY_WINDEPLOYQT}"
                "-DQT_QML_DIR=${QT6_INSTALL_PREFIX}/${QT6_INSTALL_QML}"
                "-DQML_ROOTS=${CMAKE_SOURCE_DIR}/qml|${QMLDESIGNSYSTEM_DIR}/src"
                "-DDEPLOY_DIR=${FLOOFY_DEPLOY_DIR}"
                "-DEXE=${FLOOFY_DEPLOY_DIR}/$<TARGET_FILE_NAME:Floofy>"
                -P "${CMAKE_SOURCE_DIR}/cmake/DeployQt.cmake"
        ${floofy_copy_msvc_runtime}
        DEPENDS Floofy FloofyService
        COMMENT "Deploying Floofy into ${FLOOFY_DEPLOY_DIR}"
        VERBATIM
        COMMAND_EXPAND_LISTS
    )
else()
    message(WARNING "windeployqt or qmlimportscanner was not found in the Qt installation; the deploy target is disabled.")
endif()

# ---------------------------------------------------------------------------
# Tests:  cmake --build --preset debug  &&  ctest --preset debug
# ---------------------------------------------------------------------------
enable_testing()
foreach(test_name
        tst_protocol
        tst_securechannel
        tst_mousechannel
        tst_outqueue
        tst_layout
        tst_viewsize
        tst_release
        tst_updater
        tst_shortcut
        tst_switchlogic
        tst_syncplan
        tst_session
        tst_service)
    qt_add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE floofy_core Qt6::Test)
    add_test(NAME ${test_name} COMMAND ${test_name})
    # The Qt DLLs are not next to the test executables. Without the second variable Qt Test
    # writes its report to the debugger instead of the output ctest captures.
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS};QT_FORCE_STDERR_LOGGING=set:1")
endforeach()

# It runs the helper, which needs no installation for that.
add_dependencies(tst_service FloofyService)

# Manual check that moves the real cursor for a moment, so it is built and run on request only.
qt_add_executable(check_injector EXCLUDE_FROM_ALL
    tests/check_injector.cpp
)
target_link_libraries(check_injector PRIVATE floofy_slave Qt6::Gui)

# Manual check: a slave that shows this PC's screen and prints the input it gets.
qt_add_executable(check_remote EXCLUDE_FROM_ALL
    tests/check_remote.cpp
)
target_link_libraries(check_remote PRIVATE floofy_slave)

# Manual check that changes this PC's displays for a while; needs the virtual display's driver.
qt_add_executable(check_display EXCLUDE_FROM_ALL
    tests/check_display.cpp
)
target_link_libraries(check_display PRIVATE floofy_slave shcore)

# Manual check that draws on the real screen and measures capture, encoding and decoding.
qt_add_executable(check_video EXCLUDE_FROM_ALL
    tests/check_video.cpp
    src/platform/win/VideoDecoder.h src/platform/win/VideoDecoder.cpp
)
target_link_libraries(check_video PRIVATE floofy_slave Qt6::Gui dwmapi gdi32)
