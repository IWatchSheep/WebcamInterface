# Makes the release files from a finished Release build, each with a SHA-256 file:
#   cmake -DBUILD=build -DOUTPUT=out/release -P tools/make_sdk.cmake
# On Linux, the SDK is a .tar.gz, and the viewer is not packed: it uses the Qt of the system.
# On Windows, the viewer gets its own ZIP, if it was built. Existing files with the same name are replaced.
cmake_minimum_required(VERSION 3.21)

if(NOT BUILD OR NOT OUTPUT)
    message(FATAL_ERROR "Give -DBUILD=<build folder> and -DOUTPUT=<folder for the files> before -P.")
endif()
cmake_path(ABSOLUTE_PATH BUILD NORMALIZE)
cmake_path(ABSOLUTE_PATH OUTPUT NORMALIZE)
load_cache("${BUILD}" READ_WITH_PREFIX cache_ CMAKE_PROJECT_VERSION WEBCAM_BUILD_VIEWER)
set(staging "${OUTPUT}/staging")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(system linux-x64)
    set(ending tar.gz)
    set(format --format=gnutar)
    set(pack_mode czf)
    set(cache_WEBCAM_BUILD_VIEWER OFF)
else()
    set(system win64)
    set(ending zip)
    set(format --format=zip)
    set(pack_mode cf)
endif()

function(pack component name)
    file(REMOVE_RECURSE "${staging}/${name}")
    execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD}" --config Release
        --prefix "${staging}/${name}" --component ${component} COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar ${pack_mode} "${OUTPUT}/${name}.${ending}" ${format} "${name}"
        WORKING_DIRECTORY "${staging}" COMMAND_ERROR_IS_FATAL ANY)
    file(SHA256 "${OUTPUT}/${name}.${ending}" hash)
    file(WRITE "${OUTPUT}/${name}.${ending}.sha256" "${hash}  ${name}.${ending}\n")
    message(STATUS "${name}.${ending}  ${hash}")
endfunction()

file(MAKE_DIRECTORY "${OUTPUT}")
pack(sdk "WebcamInterface-SDK-${cache_CMAKE_PROJECT_VERSION}-${system}")
if(cache_WEBCAM_BUILD_VIEWER)
    pack(viewer "WebcamViewer-${cache_CMAKE_PROJECT_VERSION}-${system}")
endif()
file(REMOVE_RECURSE "${staging}")
