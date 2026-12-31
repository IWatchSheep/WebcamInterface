cmake_minimum_required(VERSION 3.20)

project(webcam_interface VERSION 1.0.0 LANGUAGES C CXX)

include(CTest)

option(WEBCAM_BUILD_WINDOWS_BACKEND "Build the Windows Media Foundation backend" ${WIN32})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(on_linux ON)
else()
    set(on_linux OFF)
endif()
option(WEBCAM_BUILD_LINUX_BACKEND "Build the Linux V4L2 backend" ${on_linux})
option(WEBCAM_LINUX_MJPEG "Read MJPEG cameras on Linux. Needs libjpeg-turbo" OFF)
option(WEBCAM_BUILD_VIEWER "Build the graphical viewer. Needs Qt 6" OFF)

# One C++ runtime for every target: /MD, or /MDd in Debug.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

if(WEBCAM_BUILD_WINDOWS_BACKEND)
    if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "WEBCAM_BUILD_WINDOWS_BACKEND requires 64-bit Windows.")
    endif()
endif()

if(WEBCAM_BUILD_LINUX_BACKEND)
    if(NOT on_linux)
        message(FATAL_ERROR "WEBCAM_BUILD_LINUX_BACKEND requires Linux.")
    endif()
    # The static parts end up in one shared library, which shows only its C interface.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
endif()

# Always static: these are internal C++ types, so BUILD_SHARED_LIBS must not export them.
add_library(webcam_core STATIC
    src/device_identity.cpp
    src/frame.cpp
    src/freshness.cpp
    src/latest_frame_mailbox.cpp
    src/synthetic_frame_source.cpp
)

target_include_directories(webcam_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_features(webcam_core PUBLIC cxx_std_20)
set_target_properties(webcam_core PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
    target_compile_options(webcam_core PRIVATE /W4 /WX)
else()
    target_compile_options(webcam_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_library(webcam_color STATIC
    src/capture_mode.cpp
    src/color_format.cpp
    src/yuv_convert.cpp
)
target_link_libraries(webcam_color PUBLIC webcam_core)
set_target_properties(webcam_color PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
    target_compile_options(webcam_color PRIVATE /W4 /WX /permissive- /EHsc)
else()
    target_compile_options(webcam_color PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

if(WEBCAM_BUILD_WINDOWS_BACKEND OR WEBCAM_BUILD_LINUX_BACKEND)
    # Sessions and the test pattern are the same everywhere. Only the camera calls differ.
    add_library(webcam_camera_backend STATIC
        src/capture_service.cpp
        src/preview_platform.cpp
    )
    target_include_directories(webcam_camera_backend
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    )
    target_link_libraries(webcam_camera_backend PUBLIC webcam_core webcam_color)
    if(WEBCAM_BUILD_WINDOWS_BACKEND)
        target_sources(webcam_camera_backend PRIVATE
            src/media_foundation_format.cpp src/windows_media_foundation.cpp)
        target_link_libraries(webcam_camera_backend PRIVATE Mf Mfplat Mfreadwrite Mfuuid Ole32)
    else()
        find_package(Threads REQUIRED)
        target_sources(webcam_camera_backend PRIVATE src/linux_v4l2_backend.cpp src/v4l2_format.cpp)
        target_link_libraries(webcam_camera_backend PUBLIC Threads::Threads)
        if(WEBCAM_LINUX_MJPEG)
            find_package(PkgConfig REQUIRED)
            pkg_check_modules(TURBOJPEG REQUIRED IMPORTED_TARGET libturbojpeg)
            target_compile_definitions(webcam_camera_backend PRIVATE WEBCAM_WITH_JPEG)
            target_link_libraries(webcam_camera_backend PRIVATE PkgConfig::TURBOJPEG)
        endif()
    endif()
    target_compile_features(webcam_camera_backend PUBLIC cxx_std_20)
    set_target_properties(webcam_camera_backend PROPERTIES CXX_EXTENSIONS OFF)

    if(MSVC)
        target_compile_options(webcam_camera_backend PRIVATE /W4 /WX /permissive- /EHsc)
    else()
        target_compile_options(webcam_camera_backend PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()

    # Everything behind the C interface, kept static so tests can use fake cameras.
    add_library(webcam_capture_runtime STATIC
        src/capture_runtime.cpp
        src/webcam_capture_source.cpp
    )
    target_include_directories(webcam_capture_runtime PUBLIC src)
    target_link_libraries(webcam_capture_runtime PUBLIC webcam_camera_backend)
    set_target_properties(webcam_capture_runtime PROPERTIES CXX_EXTENSIONS OFF)

    add_library(webcam_interface SHARED
        src/capture_api.cpp
        $<IF:$<BOOL:${WIN32}>,src/module_lifetime.cpp,src/module_lifetime_linux.cpp>
    )
    target_compile_definitions(webcam_interface PRIVATE WEBCAM_INTERFACE_EXPORTS)
    target_include_directories(webcam_interface PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    )
    target_link_libraries(webcam_interface PRIVATE webcam_capture_runtime)
    set_target_properties(webcam_interface PROPERTIES CXX_EXTENSIONS OFF)
    if(WEBCAM_BUILD_LINUX_BACKEND)
        set_target_properties(webcam_interface PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR}
            LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/webcam_interface.map")
        target_link_libraries(webcam_interface PRIVATE ${CMAKE_DL_LIBS})
        target_link_options(webcam_interface PRIVATE
            "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/webcam_interface.map" LINKER:--no-undefined-version)
    endif()

    # Uses the library only through the C interface, like any other program would. webcam_core is there only to
    # recognise the selected camera in the notices of Windows (test H5).
    add_executable(capture_probe tools/capture_probe.cpp tools/probe.cpp tools/process_use.cpp tools/device_watch.cpp)
    if(MINGW)
        target_link_options(capture_probe PRIVATE -municode)
    endif()
    target_link_libraries(capture_probe PRIVATE webcam_interface $<$<BOOL:${WIN32}>:webcam_core> $<$<BOOL:${WIN32}>:Cfgmgr32>)
    target_compile_features(capture_probe PRIVATE cxx_std_20)
    set_target_properties(capture_probe PROPERTIES CXX_EXTENSIONS OFF)

    if(WEBCAM_BUILD_WINDOWS_BACKEND)
        # Finds out why a camera is slow, without this library. Not part of the SDK.
        add_executable(camera_rate_check tools/camera_rate_check.cpp)
        if(MINGW)
            target_link_options(camera_rate_check PRIVATE -municode)
        endif()
        target_link_libraries(camera_rate_check PRIVATE Mf Mfplat Mfreadwrite Mfuuid Ole32 Strmiids)
        target_compile_features(camera_rate_check PRIVATE cxx_std_20)
        if(MSVC)
            target_compile_options(camera_rate_check PRIVATE /W4 /WX /permissive- /EHsc)
        endif()

        # Repeats parts of a capture's life and counts handles by type, with and without this library
        # (test H2). Not part of the SDK.
        add_executable(lifecycle_check tools/lifecycle_check.cpp tools/handle_census.cpp)
        if(MINGW)
            target_link_options(lifecycle_check PRIVATE -municode)
        endif()
        target_link_libraries(lifecycle_check PRIVATE webcam_interface Mf Mfplat Mfreadwrite Mfuuid Ole32 ntdll)
        target_compile_features(lifecycle_check PRIVATE cxx_std_20)
        set_target_properties(lifecycle_check PROPERTIES CXX_EXTENSIONS OFF)
        if(MSVC)
            target_compile_options(lifecycle_check PRIVATE /W4 /WX /permissive- /EHsc)
        endif()
    endif()

    foreach(target IN ITEMS webcam_capture_runtime webcam_interface capture_probe)
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /WX /permissive- /EHsc)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
    endforeach()

    # The SDK: cmake --install build --config Release --prefix out/sdk --component sdk
    add_library(WebcamInterface::webcam_interface ALIAS webcam_interface)
    if(WIN32)
        set(cmake_folder cmake)
    else()
        set(cmake_folder lib/cmake/WebcamInterface)
    endif()
    include(CMakePackageConfigHelpers)
    configure_package_config_file(cmake/WebcamInterfaceConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/WebcamInterfaceConfig.cmake" INSTALL_DESTINATION ${cmake_folder})
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/WebcamInterfaceConfigVersion.cmake"
        COMPATIBILITY SameMajorVersion)
    install(TARGETS webcam_interface EXPORT WebcamInterfaceTargets
        RUNTIME DESTINATION bin COMPONENT sdk
        ARCHIVE DESTINATION lib COMPONENT sdk
        LIBRARY DESTINATION lib COMPONENT sdk
    )
    install(EXPORT WebcamInterfaceTargets NAMESPACE WebcamInterface::
        DESTINATION ${cmake_folder} COMPONENT sdk)
    if(WEBCAM_BUILD_LINUX_BACKEND)
        set_target_properties(capture_probe PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    install(TARGETS capture_probe RUNTIME DESTINATION bin COMPONENT sdk)
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/WebcamInterfaceConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/WebcamInterfaceConfigVersion.cmake"
        DESTINATION ${cmake_folder} COMPONENT sdk)
    install(FILES
        include/webcam_interface/capture_api.h
        include/webcam_interface/export.h
        DESTINATION include/webcam_interface COMPONENT sdk)
    install(FILES LICENSE DESTINATION . COMPONENT sdk)
    install(FILES docs/SDK.md DESTINATION . RENAME README.md COMPONENT sdk)

    if(BUILD_TESTING)
        find_package(Threads REQUIRED)

        # Each case runs in its own process, so CTest reports a hang by name.
        function(webcam_add_backend_tests target source)
            add_executable(${target} ${source})
            target_include_directories(${target} PRIVATE src)
            target_link_libraries(${target} PRIVATE
                webcam_camera_backend Threads::Threads $<$<BOOL:${WIN32}>:Mfplat;Mfuuid;Ole32>)
            target_compile_features(${target} PRIVATE cxx_std_20)
            set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
            if(MSVC)
                target_compile_options(${target} PRIVATE /W4 /WX /permissive- /EHsc)
            else()
                target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
            endif()
            foreach(case IN LISTS ARGN)
                add_test(NAME ${case} COMMAND ${target} ${case})
                set_tests_properties(${case} PROPERTIES TIMEOUT 20)
            endforeach()
            add_test(NAME ${target}.registration
                COMMAND ${target} --check-registered ${ARGN})
        endfunction()

        webcam_add_backend_tests(webcam_windows_backend_tests
            tests/windows_backend_tests.cpp
            TC64.CatalogSyntheticWorker
            TC74.StartupFailureCleanup
            TC67.CallbackAndSynchronousFailures
            TC68.GapsAndFreshness
            TC70.AggregateBufferPreflight
            TC71.LockedFrameBoundsAndUnlock
            TC72.StopWithPendingRead
            TC74.PartialInitializationShutdown
            TC75.ReadLeaseAndFinalRelease
            TC77.StopDuringStarting
            TC78.AdmittedReadStopRace
            TC80.FlagsAndMediaChanges
            TC81.StaleSessionIsolation
            TC82.EarlyCallbackAndFailure
            TC85.DuplicateReadCallback
            TC86.EarlyOnFlush
            TC79.DestructionBarrier
            TC76.ThreadOwnership
            TC67.ErrorFlagBlocksFlush
            TC88.FlushAdmittedBeforeError
            TC73.MissingOnFlush
            TC87.FailedAndDuplicateFlush
            TC85.UnsolicitedCallbacks
            TC80.WrongStreamAndUnknownFlag
            TC75.FlushAndEventLeases
            TC75.FailedEvent
            TC74.CleanupFailures
            TC77.ExceptionsAndRetry
            TC64.AsynchronousEnumeration
            TC64.EnumerationFailureAndDestruction
            TC64.OldTokenAfterFailedListing
            PATTERN.PreviewPlatform
            PATTERN.WithoutCameras
            PATTERN.StopRace
            TC68.SnapshotClock
            LASTING.Sessions
            LASTING.Failures
            LASTING.StopWhilePreparing
            LASTING.Close
            LASTING.Pattern
        )
        # It makes 6000 stops, which takes long on a busy computer. Each stop has its own 3 s limit.
        set_tests_properties(PATTERN.StopRace PROPERTIES TIMEOUT 180)

        if(WEBCAM_BUILD_WINDOWS_BACKEND)
            webcam_add_backend_tests(webcam_media_foundation_adapter_tests
                tests/media_foundation_adapter_tests.cpp
                MF.TC64.EnumerationOwnership
                MF.TC65.StreamSelectionAndIndex
                MF.TC66.UnsupportedOutput
                MF.TC69.BorrowedAndOwnedReferences
                MF.TC71.BufferLayouts
                MF.TC92.MultipleBuffers
                MF.TC93.UnlockFailure
                MF.TC74.ReaderCreationFailure
                MF.TC74.SourceShutdownFailure
                MF.TC74.UnpluggedCamera
                MF.TC76.MfShutdownFailure
                MF.TC76.OwnerThread
                MF.RepeatedSessionsKeepHandles
                MF.LastingCom.Sessions
                MF.LastingCom.Failures
                MF.LastingCom.StopDuringStart
                MF.LastingCom.SeveralServices
                MF.LastingCom.RealCom
                MF.LastingCom.Exit
                MF.TC76.WaitsForEarlierCapture
                MF.TC109.YuvFrames
                MF.TC100.DeclaredStride
                MF.TC104.ModeOrder
                MF.TC105.MjpegOutputs
                MF.TC106.TypeChange
                MF.TC107.InterlacePolicy
                MF.TC103.MetadataMapping
                MF.LinkIdentity
            )
            # Real Media Foundation reader and MJPEG decoder on generated files. No camera calls.
            webcam_add_backend_tests(webcam_media_file_tests
                tests/media_file_tests.cpp
                FILE.Yuy2
                FILE.Nv12
                FILE.Mjpeg
                FILE.AmbiguousScan
            )
            target_link_libraries(webcam_media_file_tests PRIVATE Mf Mfreadwrite Windowscodecs)
        else()
            # The real V4L2 backend over fake system calls.
            webcam_add_backend_tests(webcam_v4l2_adapter_tests
                tests/v4l2_adapter_tests.cpp
                V4L2.Listing
                V4L2.Identity
                V4L2.Replaced
                V4L2.ModeChoice
                V4L2.Frames
                V4L2.Colour
                V4L2.Interlaced
                V4L2.DamagedFrames
                V4L2.Unplugged
                V4L2.StartFailures
                V4L2.StopWhileWaiting
                V4L2.FastReads
                V4L2.Mjpeg
            )
            if(WEBCAM_LINUX_MJPEG)
                target_compile_definitions(webcam_v4l2_adapter_tests PRIVATE WEBCAM_WITH_JPEG)
                target_link_libraries(webcam_v4l2_adapter_tests PRIVATE PkgConfig::TURBOJPEG)
            endif()
        endif()

        webcam_add_backend_tests(webcam_capture_source_tests
            tests/capture_source_tests.cpp
            SOURCE.PatternSessions
            SOURCE.JoinedList
            SOURCE.Selections
            SOURCE.Errors
            RUNTIME.CameraPermit
            RUNTIME.PermitRace
            RUNTIME.PermanentFailureRace
            RUNTIME.PatternRefusal
            RUNTIME.HeldFrames
            RUNTIME.FrameCounts
            RUNTIME.GivingUp
            RUNTIME.StuckGivingBack
            RUNTIME.LimitsAndStartup
            RUNTIME.ParallelCalls
            EXIT.Listing
            EXIT.Preparing
            EXIT.Opening
            EXIT.Flushing
            EXIT.Releasing
            EXIT.Closing
            EXIT.GivingBack
        )
        target_link_libraries(webcam_capture_source_tests PRIVATE webcam_capture_runtime)

        # Links the C interface in statically, with a fake camera behind it.
        webcam_add_backend_tests(webcam_capture_api_tests
            tests/capture_api_tests.cpp
            API.Session
            API.InvalidInputs
            API.Options
            API.Text
            API.OldStructSizes
            API.DeviceIdentity
            API.BusyAndRetire
            API.AllocationFailures
            API.CleanupQueryWithoutMemory
        )
        set_tests_properties(API.AllocationFailures API.CleanupQueryWithoutMemory PROPERTIES SKIP_REGULAR_EXPRESSION "\\[SKIP\\]")
        target_sources(webcam_capture_api_tests PRIVATE src/capture_api.cpp)
        target_compile_definitions(webcam_capture_api_tests PRIVATE WEBCAM_INTERFACE_STATIC)
        target_link_libraries(webcam_capture_api_tests PRIVATE webcam_capture_runtime)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU") # It replaces new and delete on purpose.
            target_compile_options(webcam_capture_api_tests PRIVATE -Wno-mismatched-new-delete)
        endif()

        # The real probe, linked with fake cameras.
        webcam_add_backend_tests(webcam_capture_probe_tests
            tests/capture_probe_tests.cpp
            PROBE.WorkingCamera
            PROBE.FrozenCamera
            PROBE.LostCamera
            PROBE.Selection
            PROBE.ShortenedName
            PROBE.Repeat
            PROBE.Return
            PROBE.LateReturn
            PROBE.UnnoticedReturn
            PROBE.ReturnWithoutWatch
            PROBE.FindReturn
            PROBE.UnrelatedDevices
            PROBE.UnrelatedDevicesLate
            PROBE.OnlyUnrelatedDevices
            PROBE.UnclearCamera
            PROBE.Stranger
            PROBE.LongRun
            PROBE.Closing
            PROBE.FreedLater
            PROBE.NeverFreed
        )
        target_sources(webcam_capture_probe_tests PRIVATE tools/probe.cpp tools/process_use.cpp src/capture_api.cpp)
        target_compile_definitions(webcam_capture_probe_tests PRIVATE WEBCAM_INTERFACE_STATIC)
        target_link_libraries(webcam_capture_probe_tests PRIVATE webcam_capture_runtime)

        # A real C program with the real DLL.
        add_executable(webcam_capture_dll_tests tests/capture_dll_tests.c)
        target_compile_features(webcam_capture_dll_tests PRIVATE c_std_11)
        target_link_libraries(webcam_capture_dll_tests PRIVATE webcam_interface)
        if(MSVC)
            target_compile_options(webcam_capture_dll_tests PRIVATE /W4 /WX)
        else()
            target_compile_options(webcam_capture_dll_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
        # Knows only the frozen 1.0 header, never the current one.
        add_executable(webcam_old_client tests/abi_1_0/old_client.c)
        target_link_libraries(webcam_old_client PRIVATE $<TARGET_LINKER_FILE:webcam_interface>)
        add_dependencies(webcam_old_client webcam_interface)
        set_target_properties(webcam_old_client PROPERTIES RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:webcam_interface>)
        # Loads the library by hand and is not linked with it.
        add_executable(webcam_module_tests tests/module_lifetime_tests.cpp)
        add_dependencies(webcam_module_tests webcam_interface)
        target_include_directories(webcam_module_tests PRIVATE include)
        target_compile_features(webcam_module_tests PRIVATE cxx_std_20)
        set_target_properties(webcam_module_tests PROPERTIES CXX_EXTENSIONS OFF ENABLE_EXPORTS ON)
        if(MSVC)
            target_compile_options(webcam_module_tests PRIVATE /W4 /WX /permissive- /EHsc)
        else()
            target_compile_options(webcam_module_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
            target_link_libraries(webcam_module_tests PRIVATE ${CMAKE_DL_LIBS})
        endif()
        if(WEBCAM_BUILD_WINDOWS_BACKEND)
            # The real device notifications behind test H5, without a camera.
            add_executable(webcam_device_watch_tests tests/device_watch_tests.cpp tools/device_watch.cpp tools/process_use.cpp)
            target_include_directories(webcam_device_watch_tests PRIVATE include)
            target_link_libraries(webcam_device_watch_tests PRIVATE webcam_core Cfgmgr32)
            target_compile_features(webcam_device_watch_tests PRIVATE cxx_std_20)
            set_target_properties(webcam_device_watch_tests PROPERTIES CXX_EXTENSIONS OFF)
            if(MSVC)
                target_compile_options(webcam_device_watch_tests PRIVATE /W4 /WX /permissive- /EHsc)
            endif()
            add_test(NAME TOOL.DeviceWatch COMMAND webcam_device_watch_tests)
            set_tests_properties(TOOL.DeviceWatch PROPERTIES TIMEOUT 40)
            # Without a camera's name it must only explain itself.
            add_test(NAME TOOL.RateCheckNeedsName COMMAND ${CMAKE_COMMAND}
                "-DPROBE=$<TARGET_FILE:camera_rate_check>" "-DARGUMENTS=--seconds;5"
                -DEXPECTED_CODE=1 "-DEXPECTED_TEXT=Without a name, no camera is used"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_probe.cmake")
            # A camera mode without a camera's name must only explain itself.
            add_test(NAME TOOL.LifecycleNeedsName COMMAND ${CMAKE_COMMAND}
                "-DPROBE=$<TARGET_FILE:lifecycle_check>" "-DARGUMENTS=--mode;async"
                -DEXPECTED_CODE=2 "-DEXPECTED_TEXT=With the camera called exactly NAME"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_probe.cmake")
            # A plain camera mode needs the exact camera mode, and is refused before anything starts.
            add_test(NAME TOOL.LifecycleNeedsMode COMMAND ${CMAKE_COMMAND}
                "-DPROBE=$<TARGET_FILE:lifecycle_check>" "-DARGUMENTS=--mode;open;--camera;No such camera"
                -DEXPECTED_CODE=2 "-DEXPECTED_TEXT=also need the mode"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_probe.cmake")
            # Keeping only COM and keeping both are different experiments, so asking for both is refused.
            add_test(NAME TOOL.LifecycleOnePersistence COMMAND ${CMAKE_COMMAND}
                "-DPROBE=$<TARGET_FILE:lifecycle_check>" "-DARGUMENTS=--mode;com-mf;--persistent-mf;--persistent-com"
                -DEXPECTED_CODE=2 "-DEXPECTED_TEXT=keep only COM started"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_probe.cmake")
            # Starting and stopping the test pattern again and again must not cost handles (H2).
            add_test(NAME TOOL.LifecyclePattern COMMAND lifecycle_check
                --mode pattern --cycles 40 --frames 5 --settle 100 --from 10 --max-growth 4)
            set_tests_properties(TOOL.LifecycleNeedsName TOOL.LifecycleNeedsMode TOOL.LifecycleOnePersistence TOOL.LifecyclePattern
                PROPERTIES TIMEOUT 120)
        endif()
        add_test(NAME DLL.LoadAndUnload COMMAND webcam_module_tests $<TARGET_FILE:webcam_interface>)
        set_tests_properties(DLL.LoadAndUnload PROPERTIES TIMEOUT 40)
        add_test(NAME DLL.OldClient COMMAND webcam_old_client)
        add_test(NAME DLL.CProgram COMMAND webcam_capture_dll_tests)
        add_test(NAME DLL.Probe COMMAND capture_probe --seconds 1)
        add_test(NAME DLL.ProbeUnknownOption COMMAND ${CMAKE_COMMAND}
            "-DPROBE=$<TARGET_FILE:capture_probe>" "-DARGUMENTS=--device;99"
            -DEXPECTED_CODE=1 "-DEXPECTED_TEXT=Without options it shows the test pattern"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_probe.cmake")
        set_tests_properties(DLL.CProgram DLL.OldClient DLL.Probe DLL.ProbeUnknownOption PROPERTIES TIMEOUT 40)
        # Each builds a separate project in its own folder, so they may run at the same time.
        foreach(mode IN ITEMS Contents Consumer ConsumerAfterMove)
            add_test(NAME SDK.${mode} COMMAND ${CMAKE_COMMAND}
                "-DBUILD=${CMAKE_BINARY_DIR}" -DCONFIG=$<CONFIG> "-DWORK=${CMAKE_BINARY_DIR}/sdk-test/${mode}"
                "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DGENERATOR=${CMAKE_GENERATOR}"
                "-DPLATFORM=${CMAKE_GENERATOR_PLATFORM}" -DMODE=${mode}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_sdk.cmake")
            set_tests_properties(SDK.${mode} PROPERTIES TIMEOUT 240)
        endforeach()
        if(MSVC)
            cmake_path(GET CMAKE_LINKER PARENT_PATH linker_folder)
            add_test(NAME DLL.ExportsAndDependencies COMMAND ${CMAKE_COMMAND}
                "-DDUMPBIN=${linker_folder}/dumpbin.exe"
                "-DDLL=$<TARGET_FILE:webcam_interface>"
                "-DHEADER=${CMAKE_CURRENT_SOURCE_DIR}/include/webcam_interface/capture_api.h"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_dll.cmake")
        elseif(WEBCAM_BUILD_LINUX_BACKEND)
            add_test(NAME DLL.ExportsAndDependencies COMMAND ${CMAKE_COMMAND}
                "-DNM=${CMAKE_NM}" "-DOBJDUMP=${CMAKE_OBJDUMP}"
                "-DLIBRARY=$<TARGET_FILE:webcam_interface>"
                "-DHEADER=${CMAKE_CURRENT_SOURCE_DIR}/include/webcam_interface/capture_api.h"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_so.cmake")
        endif()
    endif()
endif()

if(BUILD_TESTING)
    find_package(Threads REQUIRED)

    add_executable(webcam_core_tests tests/test_main.cpp)
    target_link_libraries(webcam_core_tests PRIVATE webcam_core Threads::Threads)
    target_compile_features(webcam_core_tests PRIVATE cxx_std_20)
    set_target_properties(webcam_core_tests PROPERTIES CXX_EXTENSIONS OFF)

    if(MSVC)
        target_compile_options(webcam_core_tests PRIVATE /W4 /WX)
    else()
        target_compile_options(webcam_core_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()

    add_test(NAME webcam_core_tests COMMAND webcam_core_tests)

    set(WEBCAM_YUV_TEST_CASES
        YUV.TC94.GreyLevels
        YUV.TC95.ExhaustiveMatrix
        YUV.TC96.Yuy2Vectors
        YUV.TC97.Nv12Vectors
        YUV.TC98.SwappedOrder
        YUV.TC99.Padding
        YUV.TC100.InvalidLayouts
        YUV.TC101.Nv12Geometry
        YUV.TC102.GuardedEdges
        YUV.TC103.MetadataPolicy
        YUV.TC112.Interpolation
        YUV.TC113.IndependentSiting
        YUV.TC114.TotalInputLimit
        YUV.TC115.PlaneOverlap
        YUV.TC104.ModeOrder
        YUV.TC107.ScanClasses
    )
    add_executable(webcam_yuv_tests tests/yuv_convert_tests.cpp)
    target_include_directories(webcam_yuv_tests PRIVATE src)
    target_link_libraries(webcam_yuv_tests PRIVATE webcam_color)
    set_target_properties(webcam_yuv_tests PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(webcam_yuv_tests PRIVATE /W4 /WX /permissive- /EHsc)
    else()
        target_compile_options(webcam_yuv_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU") # It replaces new and delete on purpose.
        target_compile_options(webcam_yuv_tests PRIVATE -Wno-mismatched-new-delete)
    endif()
    foreach(case IN LISTS WEBCAM_YUV_TEST_CASES)
        add_test(NAME ${case} COMMAND webcam_yuv_tests ${case})
        set_tests_properties(${case} PROPERTIES TIMEOUT 60)
    endforeach()
    add_test(NAME webcam_yuv_tests.registration
        COMMAND webcam_yuv_tests --check-registered ${WEBCAM_YUV_TEST_CASES})
endif()

if(WEBCAM_BUILD_VIEWER)
    if(NOT TARGET webcam_interface)
        message(FATAL_ERROR "WEBCAM_BUILD_VIEWER needs a camera backend.")
    endif()
    add_subdirectory(viewer)
endif()
