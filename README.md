<p align="center">
  <img src="res/icon.svg" width="128" alt="">
</p>

<h1 align="center">my simple notepad</h1>

<p align="center">my personal, fast, and opinionated notepad app.</p>

<p align="center">
  <img src="docs/demo.gif" alt="Opening a C++ file, searching for a word, jumping to a line, zooming and typing">
</p>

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
