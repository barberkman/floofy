# Fills DEPLOY_DIR with what Floofy.exe needs from Qt. Run by the `deploy` target:
#   cmake -DSCANNER=<qmlimportscanner> -DWINDEPLOYQT=<windeployqt> -DQT_QML_DIR=<Qt>/qml
#         -DQML_ROOTS=<dir>|<dir> -DDEPLOY_DIR=<dir> -DEXE=<deployed exe> -P DeployQt.cmake
#
# windeployqt's own QML deployment copies the whole QtQuick import folder, sub-modules included,
# and stops when one of them (here the on-screen keyboard) has a missing library. So the QML
# modules the app really imports are copied here, and windeployqt only adds the libraries and
# plugins they and the exe depend on.

get_filename_component(qt_qml_dir "${QT_QML_DIR}" ABSOLUTE) # also drops a "./" in the middle
string(REPLACE "|" ";" qml_roots "${QML_ROOTS}")

set(scan "${SCANNER}" -importPath "${qt_qml_dir}")
foreach(root IN LISTS qml_roots)
    list(APPEND scan -rootPath "${root}")
endforeach()
execute_process(COMMAND ${scan} OUTPUT_VARIABLE imports COMMAND_ERROR_IS_FATAL ANY)

set(qml_plugins "")
string(JSON count LENGTH "${imports}")
math(EXPR last "${count} - 1")
foreach(i RANGE ${last})
    string(JSON path ERROR_VARIABLE no_path GET "${imports}" ${i} path)
    string(JSON relative ERROR_VARIABLE no_relative GET "${imports}" ${i} relativePath)
    if(no_path OR no_relative)
        continue() # a module without files of its own
    endif()
    file(TO_CMAKE_PATH "${path}" path)
    string(FIND "${path}" "${qt_qml_dir}/" position)
    if(NOT position EQUAL 0)
        continue() # the app's own module and the design system are compiled into the exe
    endif()

    # The module's own files only: its sub-folders are other modules.
    file(GLOB entries "${path}/*")
    foreach(entry IN LISTS entries)
        get_filename_component(name "${entry}" NAME)
        string(REGEX REPLACE "d\\.dll$" ".dll" release_name "${name}")
        if(IS_DIRECTORY "${entry}" OR name MATCHES "\\.(pdb|qmltypes)$"
           OR (NOT name STREQUAL release_name AND EXISTS "${path}/${release_name}"))
            continue() # folders, debug information and the debug build of a plugin
        endif()
        file(COPY "${entry}" DESTINATION "${DEPLOY_DIR}/qml/${relative}")
        if(name MATCHES "\\.dll$")
            list(APPEND qml_plugins "${DEPLOY_DIR}/qml/${relative}/${name}")
        endif()
    endforeach()
endforeach()

# windeployqt only knows the options of the Qt modules that are installed.
set(skip_modules "")
execute_process(COMMAND "${WINDEPLOYQT}" --help OUTPUT_VARIABLE help COMMAND_ERROR_IS_FATAL ANY)
if(help MATCHES "no-virtualkeyboard")
    list(APPEND skip_modules --no-virtualkeyboard)
endif()

execute_process(
    COMMAND "${WINDEPLOYQT}" --release --no-quick-import --no-translations --no-opengl-sw ${skip_modules}
            --skip-plugin-types qmltooling --dir "${DEPLOY_DIR}" "${EXE}" ${qml_plugins}
    COMMAND_ERROR_IS_FATAL ANY)
