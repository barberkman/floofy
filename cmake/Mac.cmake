# Floofy for macOS: its half of the targets in CMakeLists.txt, and the tests that need a Mac. Paths are
# relative to the root, as that includes this file.

enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

function(floofy_use_arc target)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
endfunction()

# ---------------------------------------------------------------------------
# What a slave does with macOS on the master's behalf
# ---------------------------------------------------------------------------
target_sources(floofy_slave PRIVATE
    src/platform/mac/CfPtr.h
    src/platform/mac/Displays.h src/platform/mac/Displays.cpp
    src/platform/mac/InputInjector.mm
    src/platform/mac/KeyCodes.h src/platform/mac/KeyCodes.cpp
    src/platform/mac/LockScreen.h src/platform/mac/LockScreen.mm
    src/platform/mac/ScreenCapture.h src/platform/mac/ScreenCapture.mm
    src/platform/mac/Screens.cpp
    src/platform/mac/StreamerSupport.h src/platform/mac/StreamerSupport.cpp
    src/platform/mac/VideoEncoder.h src/platform/mac/VideoEncoder.mm
    src/platform/mac/VirtualDisplay.mm
)
target_include_directories(floofy_slave PRIVATE src/platform/mac)
floofy_use_arc(floofy_slave)
target_link_libraries(floofy_slave PUBLIC
    "-framework AppKit"
    "-framework Carbon"
    "-framework CoreGraphics"
    "-framework CoreMedia"
    "-framework CoreVideo"
    "-framework IOKit"
    "-framework ScreenCaptureKit"
    "-framework VideoToolbox"
)

# ---------------------------------------------------------------------------
# Application: what only it uses; what a slave needs is in floofy_slave.
# ---------------------------------------------------------------------------
target_sources(Floofy PRIVATE
    src/platform/mac/Activation.mm
    src/platform/mac/Autostart.cpp
    src/platform/mac/ClipboardWatcher.mm
    src/platform/mac/FolderWatcher.cpp
    src/platform/mac/InputHooks.mm
    src/platform/mac/Permissions.mm
    src/platform/mac/RemotePicture.mm
    src/platform/mac/Unsupported.cpp
    src/platform/mac/VideoDecoder.h src/platform/mac/VideoDecoder.mm
    macos/floofy.icns
)
floofy_use_arc(Floofy)
target_link_libraries(Floofy PRIVATE "-framework CoreServices" "-framework Metal")

set_source_files_properties(macos/floofy.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
if(FLOOFY_VERSION)
    set(floofy_bundle_version "${FLOOFY_VERSION}")
else()
    set(floofy_bundle_version "${PROJECT_VERSION}")
endif()
set_target_properties(Floofy PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/macos/Info.plist.in"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${floofy_bundle_version}"
)

# macOS ties what the user has allowed Floofy to the signature. With a certificate that stays, it is
# still allowed after the next build. The name need not be complete.
set(FLOOFY_SIGN_IDENTITY "Apple Development" CACHE STRING "Certificate that Floofy.app is signed with; \"-\" for none")
add_custom_command(TARGET Floofy POST_BUILD
    COMMAND codesign --force --sign "${FLOOFY_SIGN_IDENTITY}" --timestamp=none "$<TARGET_BUNDLE_DIR:Floofy>"
    COMMENT "Signing Floofy.app"
    VERBATIM)

# ---------------------------------------------------------------------------
# Deploy: a Floofy.app with Qt in it, which runs on a Mac with nothing installed, and a zip of it.
#   cmake --build --preset mac-deploy   ->  build/deploy/Floofy.app
# ---------------------------------------------------------------------------
find_program(FLOOFY_MACDEPLOYQT macdeployqt HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}" NO_DEFAULT_PATH)
set(FLOOFY_DEPLOY_DIR "${CMAKE_BINARY_DIR}/deploy")

if(FLOOFY_MACDEPLOYQT)
    add_custom_target(deploy
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FLOOFY_DEPLOY_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${FLOOFY_DEPLOY_DIR}"
        COMMAND ditto "$<TARGET_BUNDLE_DIR:Floofy>" "${FLOOFY_DEPLOY_DIR}/Floofy.app"
        # The licence of the icons asks to be passed on with them.
        COMMAND "${CMAKE_COMMAND}" -E copy "${QMLDESIGNSYSTEM_DIR}/src/icons/LICENSE" "${FLOOFY_DEPLOY_DIR}/Floofy.app/Contents/Resources/LICENSE-icons.txt"
        COMMAND "${FLOOFY_MACDEPLOYQT}" "${FLOOFY_DEPLOY_DIR}/Floofy.app" "-qmldir=${CMAKE_SOURCE_DIR}/qml" "-qmldir=${QMLDESIGNSYSTEM_DIR}/src"
                "-codesign=${FLOOFY_SIGN_IDENTITY}"
        # It takes all of QtQuick along, and with that the drivers of databases. It complains that the
        # libraries they need are not there, which does not matter. The bundle is signed again without them.
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FLOOFY_DEPLOY_DIR}/Floofy.app/Contents/PlugIns/sqldrivers"
        COMMAND codesign --force --sign "${FLOOFY_SIGN_IDENTITY}" --timestamp=none "${FLOOFY_DEPLOY_DIR}/Floofy.app"
        COMMAND codesign --verify --deep --strict "${FLOOFY_DEPLOY_DIR}/Floofy.app"
        COMMAND ditto -c -k --keepParent "${FLOOFY_DEPLOY_DIR}/Floofy.app" "${FLOOFY_DEPLOY_DIR}/Floofy-macos-arm64.zip"
        DEPENDS Floofy
        COMMENT "Deploying Floofy into ${FLOOFY_DEPLOY_DIR}"
        VERBATIM
    )
else()
    message(WARNING "macdeployqt was not found in the Qt installation; the deploy target is disabled.")
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
# They have displays and events of their own, so they take the files that they test and not floofy_slave.
foreach(test_name tst_keycodes tst_machooks tst_macinjector)
    floofy_add_test(${test_name})
    target_sources(${test_name} PRIVATE src/platform/mac/KeyCodes.h src/platform/mac/KeyCodes.cpp)
    target_link_libraries(${test_name} PRIVATE "-framework AppKit" "-framework Carbon" "-framework IOKit")
    floofy_use_arc(${test_name})
endforeach()
target_sources(tst_machooks PRIVATE src/platform/InputCapture.h src/platform/InputCapture.cpp)
target_sources(tst_macinjector PRIVATE src/platform/InputInjector.h)

# Manual check: a slave that shows this Mac's screen, or a picture, and prints the input it gets.
qt_add_executable(check_remote EXCLUDE_FROM_ALL
    tests/check_remote.cpp
)
target_link_libraries(check_remote PRIVATE floofy_slave)

# Manual check that changes this Mac's displays for a while.
qt_add_executable(check_macdisplay EXCLUDE_FROM_ALL
    tests/check_macdisplay.mm
)
target_link_libraries(check_macdisplay PRIVATE floofy_slave Qt6::Gui)
floofy_use_arc(check_macdisplay)

# Manual check that locks this Mac.
qt_add_executable(check_maclock EXCLUDE_FROM_ALL
    tests/check_maclock.mm
)
target_link_libraries(check_maclock PRIVATE floofy_slave Qt6::Gui "-framework Vision")
floofy_use_arc(check_maclock)

# Manual check that measures encoding and decoding, and capturing the screen.
qt_add_executable(check_macvideo EXCLUDE_FROM_ALL
    tests/check_macvideo.mm
    src/platform/mac/VideoDecoder.h src/platform/mac/VideoDecoder.mm
)
target_link_libraries(check_macvideo PRIVATE floofy_slave Qt6::Gui)
floofy_use_arc(check_macvideo)
