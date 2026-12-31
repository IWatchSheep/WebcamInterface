# Collects the kit for the second PC from the finished release files:
#   cmake -DBUILD=build -DOUTPUT=out/release -P tools/make_testkit.cmake
cmake_minimum_required(VERSION 3.25)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(output "${OUTPUT}" ABSOLUTE)
get_filename_component(build "${BUILD}" ABSOLUTE)
set(name WebcamInterface-TestKit-1.0.0-win64)
set(sdk WebcamInterface-SDK-1.0.0-win64)
set(viewer WebcamViewer-1.0.0-win64)
set(work "${build}/testkit")
set(kit "${work}/${name}")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${kit}/packages" "${kit}/diagnostics" "${kit}/.claude")

foreach(package IN ITEMS ${sdk} ${viewer})
    file(STRINGS "${output}/${package}.zip.sha256" expected LIMIT_COUNT 1)
    file(SHA256 "${output}/${package}.zip" actual)
    if(NOT expected MATCHES "^${actual} ")
        message(FATAL_ERROR "${package}.zip does not fit its checksum.")
    endif()
    file(COPY "${output}/${package}.zip" "${output}/${package}.zip.sha256" DESTINATION "${kit}/packages")
    file(ARCHIVE_EXTRACT INPUT "${output}/${package}.zip" DESTINATION "${work}/x")
endforeach()

# The same probe and DLL as in the SDK, with the runtime files of the viewer
file(GLOB runtime "${work}/x/${viewer}/msvcp140*.dll" "${work}/x/${viewer}/vcruntime140*.dll" "${work}/x/${viewer}/concrt140.dll")
file(COPY "${work}/x/${sdk}/bin/capture_probe.exe" "${work}/x/${sdk}/bin/webcam_interface.dll"
    "${build}/Release/camera_rate_check.exe" ${runtime} "${root}/LICENSE" DESTINATION "${kit}/diagnostics")
foreach(file IN ITEMS TESTING_GUIDE.md HARDWARE_CHECKLIST.md CLAUDE_CODE_SETUP.md check_pc.ps1 check_viewer.ps1 camera_test.ps1 judge_result.ps1
        final_tests.ps1 FINAL_TESTS.cmd)
    file(COPY "${root}/testkit/${file}" DESTINATION "${kit}")
endforeach()
configure_file("${root}/testkit/agent_CLAUDE.md" "${kit}/CLAUDE.md" COPYONLY)
configure_file("${root}/testkit/agent_settings.json" "${kit}/.claude/settings.json" COPYONLY)

file(GLOB_RECURSE files RELATIVE "${kit}" "${kit}/*")
list(SORT files)
set(sums "")
foreach(file IN LISTS files)
    file(SHA256 "${kit}/${file}" hash)
    string(APPEND sums "${hash}  ${file}\n")
endforeach()
file(WRITE "${kit}/SHA256SUMS.txt" "${sums}")

file(REMOVE "${output}/${name}.zip")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${output}/${name}.zip" --format=zip "${name}"
    WORKING_DIRECTORY "${work}" COMMAND_ERROR_IS_FATAL ANY)
file(SHA256 "${output}/${name}.zip" hash)
file(WRITE "${output}/${name}.zip.sha256" "${hash}  ${name}.zip\n")
message(STATUS "${name}.zip  ${hash}")
