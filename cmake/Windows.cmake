# Floofy for Windows: its half of the targets in CMakeLists.txt, the service, the folder to deploy, and
# the tests that need Windows. Paths are relative to the root, as that includes this file.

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
    configure_file(windows/floofy.rc.in "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc" @ONLY)
    target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc")
endfunction()

# ---------------------------------------------------------------------------
# What a slave does with Windows on the master's behalf
# ---------------------------------------------------------------------------
target_sources(floofy_slave PRIVATE
    src/platform/win/InjectorThread.h src/platform/win/InjectorThread.cpp
    src/platform/win/InputDesktop.h src/platform/win/InputDesktop.cpp
    src/platform/win/InputInjector.cpp
    src/platform/win/ScreenCapture.h src/platform/win/ScreenCapture.cpp
    src/platform/win/Screens.cpp
    src/platform/win/StreamerSupport.h src/platform/win/StreamerSupport.cpp
    src/platform/win/VideoConverter.h src/platform/win/VideoConverter.cpp
    src/platform/win/VideoEncoder.h src/platform/win/VideoEncoder.cpp
    src/platform/win/VirtualDisplay.cpp
    windows/driver/FloofyDisplay.h
)
target_include_directories(floofy_slave PRIVATE src/platform/win)
target_link_libraries(floofy_slave PUBLIC user32 cfgmgr32 d3d11 dxgi dxguid mfplat mfuuid wmcodecdspuuid ole32)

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

# The virtual display's driver, signed, where --install-display looks for it. See windows/driver/README.md.
set(FLOOFY_DISPLAY_DRIVER "${CMAKE_SOURCE_DIR}/windows/third_party/floofydisplay")
add_custom_command(TARGET FloofyService POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${FLOOFY_DISPLAY_DRIVER}" "$<TARGET_FILE_DIR:FloofyService>/display"
    VERBATIM)

# ---------------------------------------------------------------------------
# Application: what only it uses; what a slave needs is in floofy_slave.
# ---------------------------------------------------------------------------
floofy_describe(Floofy "Floofy")
target_sources(Floofy PRIVATE
    src/platform/win/Activation.cpp
    src/platform/win/Autostart.cpp
    src/platform/win/ClipboardWatcher.cpp
    src/platform/win/FolderWatcher.cpp
    src/platform/win/InputHooks.cpp
    src/platform/win/InstallerRun.cpp
    src/platform/win/MonitorInput.cpp
    src/platform/win/Permissions.cpp
    src/platform/win/RemotePicture.cpp
    src/platform/win/ServiceControl.cpp
    src/platform/win/ServiceNames.h
    src/platform/win/VideoDecoder.h src/platform/win/VideoDecoder.cpp
)
target_link_libraries(Floofy PRIVATE user32 advapi32 shell32 dxva2)

# Qt DLLs for F5 in Visual Studio.
if(DEFINED QT6_INSTALL_PREFIX AND DEFINED QT6_INSTALL_BINS)
    set_target_properties(Floofy PROPERTIES
        VS_DEBUGGER_ENVIRONMENT "PATH=${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS};%PATH%"
    )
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
# Tests
# ---------------------------------------------------------------------------
floofy_add_test(tst_service)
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
