<p align="center">
  <img src="res/icon.svg" width="128" alt="">
</p>

<h1 align="center">my simple notepad</h1>

Runs on Windows (Win32 and Direct3D 11), Linux (SDL3 and Vulkan) and macOS (SDL3 and Metal).

## Installing

Every CI run on GitHub Actions has a download for each system.

- **Windows** (`simple_notepad-windows`): run `install_win.bat`. It installs for your user only, adds a Start Menu shortcut and puts Simple Notepad under "Open with" for text files. `uninstall_win.bat` removes it.
- **macOS** (`simple_notepad-macos`): unzip and move `Simple Notepad.app` to Applications. It runs on Apple silicon and Intel Macs with macOS 13.3 or later. The app isn't notarized, so macOS blocks the first launch: after trying to open it, go to System Settings > Privacy & Security and click Open Anyway (or run `xattr -dr com.apple.quarantine "/Applications/Simple Notepad.app"`). It then shows up under "Open With" for text files.
- **Linux** (`simple_notepad-linux`): unpack it for your user with `tar -xzf simple_notepad-linux-x86_64.tar.gz --strip-components=1 -C ~/.local`, or for everyone with `sudo tar -xzf simple_notepad-linux-x86_64.tar.gz -C /`. This adds the app to your menu with its icon and as an "Open with" choice for text files. For the per-user install, `~/.local/bin` must be on your `PATH`; on most distributions it is once the folder exists and you log in again. It needs a GPU driver with Vulkan. Building from source and running `cmake --install build` does the same.

## Building

You need CMake 3.24+ and a C++23 compiler (Visual Studio 2022+, GCC 13+ or Xcode 16+). Dear ImGui, simdutf and, off Windows, SDL3 are downloaded by CMake.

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
