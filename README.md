<p align="center">
  <img src="res/icon.svg" width="128" alt="">
</p>

<h1 align="center">my simple notepad</h1>

Runs on Windows (Win32 and Direct3D 11), Linux (SDL3 and Vulkan) and macOS (SDL3 and Metal).

## Building

You need CMake 3.16+ and a C++23 compiler (Visual Studio 2022+, GCC 13+ or Xcode 16+). Dear ImGui, simdutf and, off Windows, SDL3 are downloaded by CMake.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

On Linux, install SDL3's X11 and Wayland headers and fontconfig first, for example on Debian or Ubuntu:

```sh
sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev \
  libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libdbus-1-dev libfontconfig-dev
```

Add `-DBUILD_TESTS=ON` for the unit tests (`ctest --test-dir build -C Release`) and `-DBUILD_BENCHMARKS=ON` for the file benchmark.
