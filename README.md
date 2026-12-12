<table border="0">
  <tr>
    <td valign="middle">
      <img src="res/icon.svg" width="96" alt=""><br>
      <h1>my simple notepad</h1>
      <p>my personal, fast, and opinionated notepad app.</p>
      <table>
        <thead>
          <tr>
            <th>Platform</th>
            <th>Supported</th>
            <th>Window</th>
            <th>Graphics</th>
          </tr>
        </thead>
        <tbody>
          <tr>
            <td>Windows</td>
            <td align="center">✅</td>
            <td>Win32</td>
            <td>Direct3D 11</td>
          </tr>
          <tr>
            <td>Linux</td>
            <td align="center">✅</td>
            <td>SDL3</td>
            <td>Vulkan</td>
          </tr>
          <tr>
            <td>macOS</td>
            <td align="center">✅</td>
            <td>SDL3</td>
            <td>Metal</td>
          </tr>
        </tbody>
      </table>
    </td>
    <td align="right" valign="middle">
      <img src="docs/demo.webp" width="560" alt="Demo of opening and editing a large JSON file">
    </td>
  </tr>
</table>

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
