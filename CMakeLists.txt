cmake_minimum_required(VERSION 3.16)

project(simple_notepad LANGUAGES C CXX) # c for SDL3, which is linked in statically
if(APPLE)
    enable_language(OBJC) # SDL3's cocoa and metal code
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(MSVC)
    add_compile_options(/utf-8) # sources hold UTF-8 literals such as the replacement character in text_file.cpp
endif()

include(FetchContent)

# the window layer is win32 + direct3d 11 on windows, and SDL3 + SDL_GPU (vulkan on linux, metal on macos) elsewhere
set(APP_SOURCES
    "src/main.cpp"
    "src/app.cpp"
    "src/editor.cpp"
    "src/ini.cpp"
    "src/syntax.cpp"
    "src/text_file.cpp"
)
if(WIN32)
    add_executable(${PROJECT_NAME} WIN32 ${APP_SOURCES} "src/app_win32.cpp" "res/app.rc")
    target_compile_definitions(${PROJECT_NAME} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(${PROJECT_NAME} PRIVATE d3d11 dxgi d3dcompiler dwmapi comdlg32 shell32)
elseif(APPLE)
    add_executable(${PROJECT_NAME} MACOSX_BUNDLE ${APP_SOURCES} "src/app_sdl.cpp")
    set_target_properties(${PROJECT_NAME} PROPERTIES
        OUTPUT_NAME "Simple Notepad"
        MACOSX_BUNDLE_BUNDLE_NAME "Simple Notepad"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.kruumy.simple_notepad"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/res/Info.plist.in" # cmake's own, plus retina rendering
    )
else()
    add_executable(${PROJECT_NAME} ${APP_SOURCES} "src/app_sdl.cpp")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
    target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::FONTCONFIG)
endif()
target_include_directories(${PROJECT_NAME} PRIVATE src)
set_target_properties(${PROJECT_NAME} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")

if(NOT WIN32)
    # SDL3, built in as a static library so the app stays one file
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.22
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(SDL3)
    target_link_libraries(${PROJECT_NAME} PRIVATE SDL3::SDL3-static)
endif()

# imgui
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.9b
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)
set(IMGUI_DIR "${imgui_SOURCE_DIR}")
add_library(imgui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/misc/cpp/imgui_stdlib.cpp"
)
if(WIN32)
    target_sources(imgui PRIVATE "${IMGUI_DIR}/backends/imgui_impl_win32.cpp" "${IMGUI_DIR}/backends/imgui_impl_dx11.cpp")
    target_compile_definitions(imgui PUBLIC UNICODE _UNICODE)
else()
    target_sources(imgui PRIVATE "${IMGUI_DIR}/backends/imgui_impl_sdl3.cpp" "${IMGUI_DIR}/backends/imgui_impl_sdlgpu3.cpp")
    target_link_libraries(imgui PUBLIC SDL3::SDL3-static)
endif()
target_include_directories(imgui PUBLIC "${IMGUI_DIR}" "${IMGUI_DIR}/backends")
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS IMGUI_USE_WCHAR32)
target_link_libraries(${PROJECT_NAME} PRIVATE imgui)

# simdutf: fast utf-8 validation and utf-8/utf-16 conversion
set(SIMDUTF_TESTS OFF CACHE BOOL "" FORCE)
set(SIMDUTF_TOOLS OFF CACHE BOOL "" FORCE)
set(SIMDUTF_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(SIMDUTF_ICONV OFF CACHE BOOL "" FORCE)
FetchContent_Declare(simdutf
    GIT_REPOSITORY https://github.com/simdutf/simdutf.git
    GIT_TAG v9.5.1
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(simdutf)
target_link_libraries(${PROJECT_NAME} PRIVATE simdutf::simdutf)

# unit tests (off by default): `cmake -B build -DBUILD_TESTS=ON && cmake --build build --config Release && ctest --test-dir build -C Release`
option(BUILD_TESTS "Build the unit tests" OFF)
if(BUILD_TESTS)
    enable_testing()
    add_executable(simple_notepad_tests
        "tests/test_main.cpp"
        "tests/test_gap_buffer.cpp"
        "tests/test_text_file.cpp"
        "tests/test_syntax.cpp"
        "src/text_file.cpp"
        "src/syntax.cpp"
    )
    target_include_directories(simple_notepad_tests PRIVATE src tests)
    target_link_libraries(simple_notepad_tests PRIVATE simdutf::simdutf)
    if(WIN32)
        target_compile_definitions(simple_notepad_tests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    set_target_properties(simple_notepad_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")
    add_test(NAME unit_tests COMMAND simple_notepad_tests)
endif()

# text_file timings on big files (off by default): `cmake -B build -DBUILD_BENCHMARKS=ON`, then run simple_notepad_bench
option(BUILD_BENCHMARKS "Build the benchmarks" OFF)
if(BUILD_BENCHMARKS)
    add_executable(simple_notepad_bench "bench/bench_text_file.cpp" "src/text_file.cpp")
    target_include_directories(simple_notepad_bench PRIVATE src)
    target_link_libraries(simple_notepad_bench PRIVATE simdutf::simdutf)
    if(WIN32)
        target_compile_definitions(simple_notepad_bench PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    set_target_properties(simple_notepad_bench PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")
endif()
