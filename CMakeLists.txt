cmake_minimum_required(VERSION 3.21)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

project(anachronaut_player VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(FetchContent)
include(CTest)

set(CLAP_SDK_ROOT "" CACHE PATH "Optional existing CLAP SDK source directory")
set(CLAP_BUILD_TESTS OFF CACHE BOOL "" FORCE)

if(CLAP_SDK_ROOT)
    add_subdirectory("${CLAP_SDK_ROOT}" "${CMAKE_BINARY_DIR}/clap-sdk" EXCLUDE_FROM_ALL)
else()
    FetchContent_Declare(
        clap-sdk
        URL "https://github.com/free-audio/clap/archive/refs/tags/1.2.2.tar.gz"
        URL_HASH "SHA256=1472bfe3b9f4eac3d7aca57d4a528f0c39709a2af82900253ce6a5b86e0b60e1"
    )
    FetchContent_MakeAvailable(clap-sdk)
endif()

add_library(anachronaut_lib STATIC
    src/plugin.cpp
    src/wav.cpp
    src/sfz.cpp
    src/sampler_engine.cpp
)

target_include_directories(anachronaut_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(anachronaut_lib PUBLIC clap)

if(WIN32)
    target_sources(anachronaut_lib PRIVATE src/gui_win32.cpp)
    target_link_libraries(anachronaut_lib PRIVATE user32 gdi32 comdlg32)
    target_compile_definitions(anachronaut_lib PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
else()
    target_sources(anachronaut_lib PRIVATE src/gui_stub.cpp)
endif()

if(MSVC)
    target_compile_options(anachronaut_lib PRIVATE /W4 /permissive- /utf-8)
    set_property(TARGET anachronaut_lib PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(anachronaut_lib PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(anachronaut MODULE src/entry.cpp)
target_link_libraries(anachronaut PRIVATE anachronaut_lib)
set_target_properties(anachronaut PROPERTIES
    PREFIX ""
    SUFFIX ".clap"
    OUTPUT_NAME "Anachronaut"
)

if(MSVC)
    target_compile_options(anachronaut PRIVATE /W4 /permissive- /utf-8)
    set_property(TARGET anachronaut PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(anachronaut PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
    add_executable(anachronaut_tests tests/test_main.cpp)
    target_link_libraries(anachronaut_tests PRIVATE anachronaut_lib)
    if(MSVC)
        target_compile_options(anachronaut_tests PRIVATE /W4 /permissive- /utf-8)
        set_property(TARGET anachronaut_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    else()
        target_compile_options(anachronaut_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME anachronaut_tests COMMAND anachronaut_tests)

    add_executable(anachronaut_plugin_tests
        tests/plugin_test_main.cpp
        src/entry.cpp
    )
    target_link_libraries(anachronaut_plugin_tests PRIVATE anachronaut_lib)
    if(MSVC)
        target_compile_options(anachronaut_plugin_tests PRIVATE /W4 /permissive- /utf-8)
        set_property(TARGET anachronaut_plugin_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    else()
        target_compile_options(anachronaut_plugin_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME anachronaut_plugin_tests COMMAND anachronaut_plugin_tests)

    add_executable(anachronaut_wav_tests tests/wav_test_main.cpp src/wav.cpp)
    target_include_directories(anachronaut_wav_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(anachronaut_wav_tests PRIVATE /W4 /permissive- /utf-8)
        set_property(TARGET anachronaut_wav_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    else()
        target_compile_options(anachronaut_wav_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME anachronaut_wav_tests COMMAND anachronaut_wav_tests)
endif()

install(TARGETS anachronaut
    LIBRARY DESTINATION .
    RUNTIME DESTINATION .
)
install(FILES README.md LICENSE.txt THIRD_PARTY_NOTICES.md CLAP-LICENSE.txt DESTINATION .)
