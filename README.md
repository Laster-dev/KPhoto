# KPhoto

一个使用 C++20 与 [KerneTile](https://github.com/Laster-dev/KerneTile) 编写的轻量、快速照片查看器。

A lightweight, fast photo viewer built with C++20 and [KerneTile](https://github.com/Laster-dev/KerneTile).

## 特性目标 / Goals

- **极致轻量与秒开**：单文件原生 Windows 可执行程序，极低内存占用与零冗余运行时依赖
- **流畅看图体验**：基于 KerneTile Fluent 2 / WinUI 3 界面与高性能渲染管线，支持 D3D12 硬件加速与 Pure-GDI 极简模式
- **专注浏览本身**：干净克制的界面，快速切换、平滑缩放与拖拽浏览

## 支持格式 / Supported Formats

格式识别优先基于文件头魔数（Magic Bytes），单文件读取上限为 256 MB，默认最大边长限制为 4096 px（SVG 除外）；内嵌 ICC 色彩配置文件（Display P3 / AdobeRGB 等）由轻量跨平台 `skcms` 自动统一还原至 sRGB（默认开启 `KPHOTO_ENABLE_SKCMS=ON`）：

| 类别 | 格式 | 扩展名 | 说明 |
| :--- | :--- | :--- | :--- |
| **常见位图** | JPEG | `.jpg`, `.jpeg`, `.jpe` | 内置跨平台解码（可选开启 `-DKPHOTO_ENABLE_LIBJPEG_TURBO=ON` 启用 `libjpeg-turbo` SIMD）；支持 EXIF 自动方向矫正与 APP2 ICC 色彩管理 |
| | PNG | `.png` | 静态图（含 Alpha 透明通道）；支持 `iCCP` / `sRGB` 色彩配置 |
| | APNG | `.apng`, `.png` | 纯 C++20 多帧透明动图完整合成播放（完整支持 `NONE` / `BACKGROUND` / `PREVIOUS` 与 `SOURCE` / `OVER` 混合，96 MB 内存保护） |
| | BMP | `.bmp`, `.dib` | 静态图 |
| | GIF | `.gif` | 静态图与多帧动图（内置 180 帧 / 48 MB 内存保护） |
| **现代次世代格式** | WebP | `.webp` | 静态图与多帧动图（内嵌 `libwebp`，默认开启 `KPHOTO_ENABLE_WEBP=ON`，动图 96 MB 内存上限；支持 EXIF 自动方向矫正与 `ICCP` 色彩管理） |
| | HEIC / HEIF | `.heic`, `.heif`, `.hif` | 基于 `libheif` + `libde265`（默认开启 `KPHOTO_ENABLE_HEIF_AVIF=ON`）；支持 iPhone/相机照片、Alpha 透明通道、EXIF 信息与 ICC 色彩管理 |
| | AVIF | `.avif` | 基于 `libheif` + `dav1d`（纯 CMake 8-bit 轻量解码器，零 Meson/Perl 依赖）；支持 AV1 静图、Alpha 透明通道、EXIF 信息与 ICC 色彩管理 |
| | QOI | `.qoi` | 纯 C++20 零依赖原生解码 |
| **专业 / 设计 / 3D** | TIFF | `.tif`, `.tiff` | 基于 `libtiff`（支持 LZW / Deflate / JPEG / PackBits / 无压缩及 BigTIFF），支持多页 TIFF 翻页（底部翻页按钮或 `PageUp` / `PageDown`）与逐页 ICC 色彩管理 |
| | PSD | `.psd` | 纯 C++20 解析 Photoshop 合成预览（支持 Raw / PackBits RLE、Grayscale / RGB / CMYK、8/16-bit 及 `0x040F` 内嵌 ICC） |
| | HDR (Radiance) | `.hdr` | 纯 C++20 解析非压缩与 RLE Radiance RGBE，内置 ACES Filmic 色调映射与 sRGB Gamma 还原 |
| | TGA | `.tga` | 纯 C++20 解析非压缩与 RLE（8/15/16/24/32-bit 灰度、索引色与真彩色） |
| | DDS | `.dds` | 纯 C++20 解析 DirectDraw Surface（支持未压缩 RGB/BGRA/RGBA 及 BC1/DXT1、BC2/DXT3、BC3/DXT5 含 DX10 头） |
| | PNM / PAM | `.ppm`, `.pgm`, `.pbm`, `.pnm`, `.pam` | 纯 C++20 解析 Netpbm P1–P7（ASCII & 二进制，8/16-bit，含 PAM Alpha） |
| **矢量与图标** | SVG | `.svg` | 基于 KerneTile `SvgEngine` 实时矢量渲染，支持无级清晰缩放 |
| | ICO / CUR | `.ico`, `.cur` | 自动挑选最高分辨率/色深帧，支持内嵌 PNG 与 24/32-bit DIB |
| **相机 RAW（快速预览）** | Canon / Nikon / Sony / Adobe / Olympus / Panasonic / Pentax / Samsung / Fujifilm | `.cr2`, `.cr3`, `.nef`, `.arw`, `.dng`, `.orf`, `.rw2`, `.pef`, `.srw`, `.raf` | 提取内嵌最大 JPEG 预览流并经 `libjpeg-turbo` 毫秒级秒开（非全量去马赛克）；支持 EXIF 读取与自动方向矫正 |

> **说明**：
> - **暂不支持**：JPEG XL（`.jxl`）、OpenEXR（`.exr`）、PSB 大文档。

## 目录结构 / Layout

```text
KPhoto/
├── CMakeLists.txt
├── CMakePresets.json
├── cmake/
│   ├── FindAOM.cmake
│   ├── FindJPEG.cmake
│   ├── FindLIBDE265.cmake
│   └── FindZLIB.cmake
├── LICENSE
├── README.md
├── src/
│   ├── main.cpp
│   ├── app/
│   ├── codec/
│   │   ├── apng_codec.cpp / .hpp
│   │   ├── classic_codecs.cpp / .hpp
│   │   ├── codec_registry.cpp / .hpp
│   │   ├── decoded_image.hpp
│   │   ├── exif_parser.cpp / .hpp
│   │   ├── heif_avif_codec.cpp / .hpp
│   │   ├── icc_profile.cpp / .hpp
│   │   ├── jpeg_turbo_codec.cpp / .hpp
│   │   └── tiff_codec.cpp / .hpp
│   └── viewer/
├── tests/
│   └── codec_tests.cpp
└── third_party/
    └── kernetile/
        ├── kernetile.hpp
        └── kernetile.cpp
```

## 构建方法 / Build

需要支持 C++20 的编译器（Windows 推荐 Visual Studio 2022/2026 + CMake + Ninja），默认采用 **Pure-GDI 纯 CPU 光栅绘制**（零 D3D12 依赖，极低内存与秒开）：

```powershell
# MSVC 发布版
cmake --preset win-msvc-release
cmake --build --preset win-msvc-release

# Clang-CL 极致体积发布版（-Oz -flto + lld-link，单文件约 2.3 MB）
cmake --preset win-clang-release
cmake --build --preset win-clang-release
```

## 开源协议 / License

[MIT](LICENSE)
