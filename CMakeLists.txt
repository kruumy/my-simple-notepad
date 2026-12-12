cmake_minimum_required(VERSION 3.16)

project(simple_notepad LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(MSVC)
    add_compile_options(/utf-8) # sources hold UTF-8 literals such as the replacement character in text_file.cpp
endif()

include(FetchContent)

# the app itself is windows-only for now; the file and encoding code it shares with the tests is portable
if(WIN32)
    add_executable(${PROJECT_NAME} WIN32
        "src/main.cpp"
        "src/app.cpp"
        "src/editor.cpp"
        "src/ini.cpp"
        "src/syntax.cpp"
        "src/text_file.cpp"
        "res/app.rc"
    )
    target_include_directories(${PROJECT_NAME} PRIVATE src)
    target_compile_definitions(${PROJECT_NAME} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(${PROJECT_NAME} PRIVATE d3d11 dxgi d3dcompiler dwmapi comdlg32 shell32)
    set_target_properties(${PROJECT_NAME} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")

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
        "${IMGUI_DIR}/backends/imgui_impl_win32.cpp"
        "${IMGUI_DIR}/backends/imgui_impl_dx11.cpp"
        "${IMGUI_DIR}/misc/cpp/imgui_stdlib.cpp"
    )
    target_include_directories(imgui PUBLIC "${IMGUI_DIR}" "${IMGUI_DIR}/backends")
    target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS IMGUI_USE_WCHAR32 UNICODE _UNICODE)
    target_link_libraries(${PROJECT_NAME} PRIVATE imgui)
else()
    message(STATUS "Simple Notepad's window layer is still Windows-only; building the unit tests alone")
endif()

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
if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE simdutf::simdutf)
endif()

# unit tests (off by default): `cmake -B build -DBUILD_TESTS=ON && cmake --build build --config Release && ctest --test-dir build -C Release`
option(BUILD_TESTS "Build the unit tests" OFF)
if(BUILD_TESTS)
    enable_testing()
    add_executable(simple_notepad_tests
        "tests/test_main.cpp"
        "tests/test_gap_buffer.cpp"
        "tests/test_text_file.cpp"
        "src/text_file.cpp"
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
