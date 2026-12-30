# The only part of the project that uses Qt. Set CMAKE_PREFIX_PATH to the Qt folder, see docs/VIEWER.md.
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)

set(viewer_sources
    src/capture_session.cpp
    src/device_list.cpp
    src/main_window.cpp
    src/options_panel.cpp
    src/problem_text.cpp
    src/video_widget.cpp
)
list(TRANSFORM viewer_sources PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

function(viewer_settings target)
    target_link_libraries(${target} PRIVATE Qt6::Widgets)
    target_include_directories(${target} PRIVATE src)
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(${target} PRIVATE /W4 /WX /permissive- /EHsc /external:W0 /external:anglebrackets)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endfunction()

add_executable(webcam_viewer WIN32 src/main.cpp ${viewer_sources})
viewer_settings(webcam_viewer)
target_link_libraries(webcam_viewer PRIVATE webcam_interface)

# Puts everything the program needs beside it, so it starts from CLion and from Explorer.
if(WIN32)
    set(plugins "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
    set(debug_suffix "$<$<CONFIG:Debug>:d>")
    function(viewer_copy_qt target platform)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:${target}> $<TARGET_FILE_DIR:${target}>
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>/platforms $<TARGET_FILE_DIR:${target}>/styles
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${plugins}/platforms/${platform}${debug_suffix}.dll" $<TARGET_FILE_DIR:${target}>/platforms
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${plugins}/styles/qmodernwindowsstyle${debug_suffix}.dll" $<TARGET_FILE_DIR:${target}>/styles
            COMMAND_EXPAND_LISTS VERBATIM)
    endfunction()
    viewer_copy_qt(webcam_viewer qwindows)
endif()

# The viewer's own folder: cmake --install build --config Release --prefix out/viewer --component viewer
if(WIN32)
    install(TARGETS webcam_viewer RUNTIME DESTINATION . COMPONENT viewer)
    install(FILES $<TARGET_RUNTIME_DLLS:webcam_viewer> DESTINATION . COMPONENT viewer)
    install(FILES "${plugins}/platforms/qwindows${debug_suffix}.dll" DESTINATION platforms COMPONENT viewer)
    install(FILES "${plugins}/styles/qmodernwindowsstyle${debug_suffix}.dll" DESTINATION styles COMPONENT viewer)
    # So that it runs on a PC without Visual Studio.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT viewer)
    include(InstallRequiredSystemLibraries)

    configure_file(NOTICE.txt "${CMAKE_CURRENT_BINARY_DIR}/NOTICE.txt" @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/NOTICE.txt" DESTINATION . COMPONENT viewer)
    install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION . RENAME LICENSE.txt COMPONENT viewer)
    install(DIRECTORY licenses/ DESTINATION licenses COMPONENT viewer)
    install(FILES "${QT6_INSTALL_PREFIX}/sbom/qtbase-${Qt6_VERSION}.spdx" DESTINATION licenses COMPONENT viewer)
endif()

if(BUILD_TESTING)
    # The real window over the real library, with fake cameras behind it.
    set(cases
        VIEWER.PatternFrames
        VIEWER.StopClearsPicture
        VIEWER.WorkerException
        VIEWER.AspectRatio
        VIEWER.Colours
        VIEWER.FramesAreReleased
        VIEWER.StaysResponsive
        VIEWER.CloseWhileStuck
        VIEWER.NoCameraWithoutStart
        VIEWER.KeepsChoice
        VIEWER.DuplicateNames
        VIEWER.LostCamera
        VIEWER.FrozenCamera
        VIEWER.BusyCamera
        VIEWER.Options
        VIEWER.PartialList
        VIEWER.About
    )
    add_executable(webcam_viewer_tests tests/viewer_tests.cpp ${viewer_sources} ${PROJECT_SOURCE_DIR}/src/capture_api.cpp)
    viewer_settings(webcam_viewer_tests)
    target_include_directories(webcam_viewer_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
    target_compile_definitions(webcam_viewer_tests PRIVATE WEBCAM_INTERFACE_STATIC)
    target_link_libraries(webcam_viewer_tests PRIVATE webcam_capture_runtime)
    set_target_properties(webcam_viewer_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/tests)
    if(WIN32)
        viewer_copy_qt(webcam_viewer_tests qoffscreen)
    endif()
    foreach(case IN LISTS cases)
        add_test(NAME ${case} COMMAND webcam_viewer_tests ${case})
        set_tests_properties(${case} PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endforeach()
    set_tests_properties(VIEWER.PatternFrames PROPERTIES RUN_SERIAL ON) # It measures the speed.
    add_test(NAME webcam_viewer_tests.registration COMMAND webcam_viewer_tests --check-registered ${cases})
    set_tests_properties(webcam_viewer_tests.registration PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
