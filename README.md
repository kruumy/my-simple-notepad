<img src="docs/demo.webp" align="right" width="58%" alt="Opening a 100 MB JSON file, scrolling through all 6.6 million lines, searching, jumping to line 5,000,000, editing and zooming">

<img src="res/icon.svg" width="96" alt="">

# my simple notepad

my personal, fast, and opinionated notepad app.

<br clear="right">

| Platform | Supported | Window | Graphics |
| --- | :---: | --- | --- |
| Windows | ✅ | Win32 | Direct3D 11 |
| Linux | ✅ | SDL3 | Vulkan |
| macOS | ✅ | SDL3 | Metal |

## Download

Each CI run on [GitHub Actions](https://github.com/kruumy/my-simple-notepad/actions) has a build for every platform. To build it yourself, you need CMake 3.24+ and a C++23 compiler:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

<details>
<summary>Install and build notes</summary>

- **Windows** (`simple_notepad-windows`): run `install_win.bat` to install for your user, with a Start Menu shortcut and an "Open with" entry for text files. `uninstall_win.bat` removes it.
- **macOS** (`simple_notepad-macos`): move `Simple Notepad.app` to Applications. It isn't notarized, so allow it once under System Settings > Privacy & Security > Open Anyway, or run `xattr -dr com.apple.quarantine "/Applications/Simple Notepad.app"`.
- **Linux** (`simple_notepad-linux`): `tar -xzf simple_notepad-linux-x86_64.tar.gz --strip-components=1 -C ~/.local` installs it for your user, with a menu entry and "Open with". It needs a Vulkan driver.
- **Building on Linux** needs SDL3's X11 and Wayland headers and fontconfig, for example on Debian or Ubuntu:

  ```sh
  sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev \
    libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libdbus-1-dev libfontconfig-dev
  ```
- `-DBUILD_TESTS=ON` adds the unit tests (`ctest --test-dir build -C Release`) and `-DBUILD_BENCHMARKS=ON` the file benchmark.

</details>
