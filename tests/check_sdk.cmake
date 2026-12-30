# Installs the SDK, checks its contents, and builds a separate project with it. Then it moves the
# SDK to another folder and does the same again.
# Needs BUILD, CONFIG, WORK, SOURCE, GENERATOR, PLATFORM and MODE (Contents, Consumer or ConsumerAfterMove).

function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE code OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT code EQUAL 0)
        message(FATAL_ERROR "Failed: ${ARGN}\n${output}")
    endif()
    message(STATUS "${output}")
endfunction()

file(REMOVE_RECURSE "${WORK}")
set(sdk "${WORK}/first/sdk")
run("${CMAKE_COMMAND}" --install "${BUILD}" --config "${CONFIG}" --prefix "${sdk}" --component sdk)

if(MODE STREQUAL "Contents")
    file(GLOB_RECURSE found RELATIVE "${sdk}" "${sdk}/*")
    string(TOLOWER "${CONFIG}" config)
    set(expected
        LICENSE
        README.md
        bin/capture_probe.exe
        bin/webcam_interface.dll
        cmake/WebcamInterfaceConfig.cmake
        cmake/WebcamInterfaceConfigVersion.cmake
        cmake/WebcamInterfaceTargets-${config}.cmake
        cmake/WebcamInterfaceTargets.cmake
        include/webcam_interface/capture_api.h
        include/webcam_interface/export.h
        lib/webcam_interface.lib
    )
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        list(TRANSFORM expected REPLACE "^cmake/" "lib/cmake/WebcamInterface/")
        list(REMOVE_ITEM expected bin/webcam_interface.dll lib/webcam_interface.lib bin/capture_probe.exe)
        list(APPEND expected bin/capture_probe lib/libwebcam_interface.so lib/libwebcam_interface.so.1
            lib/libwebcam_interface.so.1.0.0)
    endif()
    list(SORT found)
    list(SORT expected)
    if(NOT found STREQUAL expected)
        message(FATAL_ERROR "The SDK differs.\nExpected: ${expected}\nFound: ${found}")
    endif()
    if(NOT CONFIG STREQUAL "Release")
        return() # Other builds name their debug files. Only Release is ever published.
    endif()
    # Nobody's private folder may be in it, in plain text or in UTF-16.
    cmake_path(GET SOURCE PARENT_PATH parent)
    string(REPLACE "/" "\\" native "${parent}")
    foreach(path IN LISTS found)
        file(READ "${sdk}/${path}" content HEX)
        foreach(secret IN ITEMS "${parent}" "${native}")
            string(HEX "${secret}" plain)
            string(REGEX REPLACE "(..)" "\\100" wide "${plain}")
            foreach(form IN ITEMS "${plain}" "${wide}")
                string(FIND "${content}" "${form}" position)
                if(NOT position EQUAL -1)
                    message(FATAL_ERROR "${path} contains a private path.")
                endif()
            endforeach()
        endforeach()
    endforeach()
    return()
endif()

if(MODE STREQUAL "ConsumerAfterMove")
    file(RENAME "${WORK}/first" "${WORK}/moved to another folder")
    set(sdk "${WORK}/moved to another folder/sdk")
endif()
file(COPY "${SOURCE}/tests/sdk_consumer" DESTINATION "${WORK}")
set(platform)
if(PLATFORM)
    set(platform -A "${PLATFORM}")
endif()
run("${CMAKE_COMMAND}" -S "${WORK}/sdk_consumer" -B "${WORK}/build" -G "${GENERATOR}" ${platform}
    "-DCMAKE_PREFIX_PATH=${sdk}" "-DCMAKE_BUILD_TYPE=${CONFIG}")
run("${CMAKE_COMMAND}" --build "${WORK}/build" --config "${CONFIG}")
run("${WORK}/build/consumer_c")
run("${WORK}/build/consumer_cpp")
