# Some Qt installs keep a plugin's CMake files after the plugin's DLL is gone (a
# component removed with the Maintenance Tool), and find_package(Qt6 ...) then fails
# on the missing file. Each plugin config starts with include_guard(DIRECTORY), so
# loading the broken ones here first, with target creation off, turns Qt's own
# include of them into a no-op. Plugins that are intact are left alone.
foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
    file(TO_CMAKE_PATH "${_prefix}" _prefix)
    file(GLOB_RECURSE _targets_files "${_prefix}/lib/cmake/*[Pp]luginTargets-release.cmake")
    foreach(_targets IN LISTS _targets_files)
        file(STRINGS "${_targets}" _locations REGEX "IMPORTED_LOCATION_RELEASE")
        string(REGEX MATCHALL "\\\${_IMPORT_PREFIX}/[^\"]+" _files "${_locations}")
        foreach(_file IN LISTS _files)
            string(REPLACE "\${_IMPORT_PREFIX}" "${_prefix}" _file "${_file}")
            if(NOT EXISTS "${_file}")
                string(REPLACE "Targets-release.cmake" "Config.cmake" _config "${_targets}")
                set(QT_NO_CREATE_TARGETS TRUE)
                include("${_config}")
                unset(QT_NO_CREATE_TARGETS)
                message(STATUS "Skipping Qt plugin with missing files: ${_config}")
                break()
            endif()
        endforeach()
    endforeach()
endforeach()
