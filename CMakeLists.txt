cmake_minimum_required(VERSION 3.21)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
project(cornering_light_plugin VERSION 1.1.1 LANGUAGES C CXX)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Build with Visual Studio targeting Windows x64 (-A x64).")
endif()
enable_language(RC)

include(FetchContent)

set(SCS_SDK_ROOT "" CACHE PATH "Extracted SCS Telemetry SDK directory (download if empty)")
if(SCS_SDK_ROOT STREQUAL "")
    FetchContent_Declare(scs_sdk
        URL https://download.eurotrucksimulator2.com/scs_sdk_1_17.zip
        URL_HASH SHA256=9bf8e893b669ddc153fa9ca71aec465eed2efce933dff4e106ecac28ce8a35c0
        TLS_VERIFY TRUE
    )
    FetchContent_MakeAvailable(scs_sdk)
    set(SCS_SDK_ROOT "${scs_sdk_SOURCE_DIR}")
endif()
if(NOT EXISTS "${SCS_SDK_ROOT}/include/scssdk_telemetry.h")
    message(FATAL_ERROR "SCS Telemetry SDK header not found: ${SCS_SDK_ROOT}/include/scssdk_telemetry.h")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

FetchContent_Declare(minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG c3fcafdc10146beb5919319d0683e44e3c30d537
    GIT_SHALLOW FALSE
)
FetchContent_MakeAvailable(minhook)
get_target_property(minhook_type minhook TYPE)
if(NOT minhook_type STREQUAL "STATIC_LIBRARY")
    message(FATAL_ERROR "Set BUILD_SHARED_LIBS=OFF to link MinHook into cornering_light_plugin.dll.")
endif()

configure_file(src/version.rc.in version.rc @ONLY)
add_library(cornering_light_plugin SHARED
    src/cornering_light_plugin.cpp
    src/config.cpp
    src/telemetry.cpp
    src/exports.def
    "${CMAKE_CURRENT_BINARY_DIR}/version.rc"
)
target_compile_features(cornering_light_plugin PRIVATE cxx_std_20)
target_include_directories(cornering_light_plugin SYSTEM PRIVATE "${SCS_SDK_ROOT}/include")
target_compile_options(cornering_light_plugin PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/utf-8>")
target_link_libraries(cornering_light_plugin PRIVATE minhook bcrypt)

add_custom_target(cornering_light_ini
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:cornering_light_plugin>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/cornering_light_plugin.ini"
        "$<TARGET_FILE_DIR:cornering_light_plugin>/cornering_light_plugin.ini"
    VERBATIM
)
add_dependencies(cornering_light_plugin cornering_light_ini)

include(CTest)
if(BUILD_TESTING)
    add_executable(telemetry_checks tests/telemetry_checks.cpp src/telemetry.cpp)
    target_compile_features(telemetry_checks PRIVATE cxx_std_20)
    target_include_directories(telemetry_checks SYSTEM PRIVATE "${SCS_SDK_ROOT}/include")
    target_compile_options(telemetry_checks PRIVATE /W4 /utf-8)
    add_test(NAME telemetry_diagnostics COMMAND telemetry_checks)
    add_executable(plugin_checks tests/plugin_checks.cpp)
    target_compile_features(plugin_checks PRIVATE cxx_std_20)
    target_link_libraries(plugin_checks PRIVATE cornering_light_plugin)
    target_include_directories(plugin_checks SYSTEM PRIVATE "${SCS_SDK_ROOT}/include")
    target_compile_options(plugin_checks PRIVATE /W4 /utf-8)
    add_test(NAME unsupported_executable COMMAND plugin_checks)
    add_executable(config_checks tests/config_checks.cpp src/config.cpp)
    target_compile_features(config_checks PRIVATE cxx_std_20)
    target_include_directories(config_checks SYSTEM PRIVATE "${SCS_SDK_ROOT}/include")
    target_compile_options(config_checks PRIVATE /W4 /utf-8)
    add_test(NAME config_startup COMMAND config_checks "$<TARGET_FILE_DIR:cornering_light_plugin>/cornering_light_plugin.ini")
endif()
