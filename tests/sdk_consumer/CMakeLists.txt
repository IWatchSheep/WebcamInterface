# Knows only the installed SDK. Give its folder with -DCMAKE_PREFIX_PATH=...
cmake_minimum_required(VERSION 3.21)
project(sdk_consumer LANGUAGES C CXX)

find_package(WebcamInterface 1.0 CONFIG REQUIRED)

add_executable(consumer_c main.c)
add_executable(consumer_cpp main.cpp)
target_compile_features(consumer_cpp PRIVATE cxx_std_17)
foreach(target IN ITEMS consumer_c consumer_cpp)
    target_link_libraries(${target} PRIVATE WebcamInterface::webcam_interface)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<0:>")
    if(WIN32)
        add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:${target}> $<TARGET_FILE_DIR:${target}> COMMAND_EXPAND_LISTS)
    endif()
endforeach()
