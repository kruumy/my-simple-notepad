<table>
  <tr>
    <td align="center" width="40%">
      <img src="res/icon.svg" width="112" alt="">
      <h1>my simple notepad</h1>
      <p>my personal, fast, and opinionated notepad app.</p>
    </td>
    <td align="center" width="60%">
      <img src="docs/demo.webp" width="480" alt="Opening a 100 MB JSON file, scrolling through all 6.6 million lines, searching, jumping to line 5,000,000, editing and zooming">
    </td>
  </tr>
</table>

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
