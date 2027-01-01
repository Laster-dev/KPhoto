# KPhoto

一个使用 C++20 与 [KerneTile](https://github.com/Laster-dev/KerneTile) 编写的轻量、快速照片查看器。

A lightweight, fast photo viewer built with C++20 and [KerneTile](https://github.com/Laster-dev/KerneTile).

## 特性目标 / Goals

- **极致轻量与秒开**：单文件原生 Windows 可执行程序，极低内存占用与零冗余运行时依赖
- **流畅看图体验**：基于 KerneTile Fluent 2 / WinUI 3 界面与高性能渲染管线，支持 D3D12 硬件加速与 Pure-GDI 极简模式
- **专注浏览本身**：干净克制的界面，快速切换、平滑缩放与拖拽浏览

## 目录结构 / Layout

```text
KPhoto/
├── CMakeLists.txt
├── LICENSE
├── README.md
├── src/
│   └── main.cpp
└── third_party/
    └── kernetile/
        ├── kernetile.hpp
        └── kernetile.cpp
```

## 构建方法 / Build

需要支持 C++20 的编译器（Windows 推荐 Visual Studio 2022/2026 + CMake + Ninja）。

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

如需构建零 D3D12 依赖的 Pure-GDI 极低内存版本：

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DKPHOTO_PURE_GDI=ON
cmake --build build
```

## 开源协议 / License

[MIT](LICENSE)
