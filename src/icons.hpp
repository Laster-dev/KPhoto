#pragma once

namespace kphoto::icons {

// ==================== KPhoto Brand Icon (24x24 Multi-Color SVG) ====================
inline constexpr const char* kSvgAppBrand =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\">"
    "<defs>"
    "<linearGradient id=\"bg\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\">"
    "<stop offset=\"0%\" stop-color=\"#0EA5E9\"/>"
    "<stop offset=\"52%\" stop-color=\"#2563EB\"/>"
    "<stop offset=\"100%\" stop-color=\"#4338CA\"/>"
    "</linearGradient>"
    "</defs>"
    "<rect x=\"1.5\" y=\"1.5\" width=\"21\" height=\"21\" rx=\"5.2\" fill=\"url(#bg)\"/>"
    "<circle cx=\"16.2\" cy=\"8.0\" r=\"2.0\" fill=\"#FEF08A\"/>"
    "<path d=\"M9.8 22.5 L15.6 12.6 L22.5 22.5 Z\" fill=\"#BAE6FD\" fill-opacity=\"0.86\"/>"
    "<path d=\"M1.5 22.5 L9.8 10.1 L18.0 22.5 Z\" fill=\"#FFFFFF\" fill-opacity=\"0.96\"/>"
    "<rect x=\"1.5\" y=\"1.5\" width=\"21\" height=\"21\" rx=\"5.2\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.22\" stroke-width=\"0.75\"/>"
    "</svg>";

// ==================== Redesigned 24x24 Segoe Fluent 2 Stroke SVG Icons ====================
// Uniform 1.75px optical stroke, round caps & joins, crisp at 16px across 100%-200% DPI

// Open image / folder (clean photo frame with plus / landscape)
inline constexpr const char* kSvgOpen =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M3 7.5A2.5 2.5 0 0 1 5.5 5h3.6a2 2 0 0 1 1.4.6l1.3 1.3a1.5 1.5 0 0 0 1.06.44H18.5A2.5 2.5 0 0 1 21 9.84V17.5a2.5 2.5 0 0 1-2.5 2.5h-13A2.5 2.5 0 0 1 3 17.5v-10Z\"/>"
    "</svg>";

// Rotate clockwise 90 deg (clean circular arc + arrowhead)
inline constexpr const char* kSvgRotateRight =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M20 5v5h-5\"/>"
    "<path d=\"M20 10a8 8 0 1 0 1.4 5.5\"/>"
    "</svg>";

// Rotate counter-clockwise 90 deg (clean mirrored circular arc + arrowhead)
inline constexpr const char* kSvgRotateLeft =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M4 5v5h5\"/>"
    "<path d=\"M4 10a8 8 0 1 1-1.4 5.5\"/>"
    "</svg>";

// More horizontal ellipsis (...)
inline constexpr const char* kSvgMore =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" fill=\"#ffffff\">"
    "<circle cx=\"5.5\" cy=\"12\" r=\"1.4\"/>"
    "<circle cx=\"12\" cy=\"12\" r=\"1.4\"/>"
    "<circle cx=\"18.5\" cy=\"12\" r=\"1.4\"/>"
    "</svg>";

// Previous image (clean chevron left)
inline constexpr const char* kSvgPrev =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.85\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M15 5l-7 7 7 7\"/>"
    "</svg>";

// Next image (clean chevron right)
inline constexpr const char* kSvgNext =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.85\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M9 5l7 7-7 7\"/>"
    "</svg>";

// Dimensions / photo size indicator
inline constexpr const char* kSvgDimensions =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<rect x=\"3.5\" y=\"4.5\" width=\"17\" height=\"15\" rx=\"2.5\"/>"
    "<path d=\"M7.5 15.5l3.2-3.5 2.5 2.5 2.3-2.5 2 3.5\"/>"
    "<circle cx=\"9\" cy=\"9\" r=\"1.1\" fill=\"#ffffff\" stroke=\"none\"/>"
    "</svg>";

// Info panel (circle i)
inline constexpr const char* kSvgInfo =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<circle cx=\"12\" cy=\"12\" r=\"8.5\"/>"
    "<line x1=\"12\" y1=\"11\" x2=\"12\" y2=\"16.2\"/>"
    "<circle cx=\"12\" cy=\"7.8\" r=\"1.0\" fill=\"#ffffff\" stroke=\"none\"/>"
    "</svg>";

// Fit to window (4 clean corner brackets)
inline constexpr const char* kSvgZoomFit =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M4 9V6a2 2 0 0 1 2-2h3\"/>"
    "<path d=\"M15 4h3a2 2 0 0 1 2 2v3\"/>"
    "<path d=\"M20 15v3a2 2 0 0 1-2 2h-3\"/>"
    "<path d=\"M9 20H6a2 2 0 0 1-2-2v-3\"/>"
    "</svg>";

// 1:1 actual pixel size (rounded frame with crisp 1:1 bars)
inline constexpr const char* kSvgActualSize =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<rect x=\"3.5\" y=\"4.5\" width=\"17\" height=\"15\" rx=\"2.5\"/>"
    "<path d=\"M8 9.2v5.6\"/>"
    "<path d=\"M16 9.2v5.6\"/>"
    "<circle cx=\"12\" cy=\"10.4\" r=\"0.9\" fill=\"#ffffff\" stroke=\"none\"/>"
    "<circle cx=\"12\" cy=\"13.8\" r=\"0.9\" fill=\"#ffffff\" stroke=\"none\"/>"
    "</svg>";

// Fullscreen expand (diagonal opposing arrows, matching Win11 Photos bottom-right)
inline constexpr const char* kSvgFullscreen =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M14.5 4.5h5v5\"/>"
    "<path d=\"M9.5 19.5h-5v-5\"/>"
    "<line x1=\"19.5\" y1=\"4.5\" x2=\"14\" y2=\"10\"/>"
    "<line x1=\"4.5\" y1=\"19.5\" x2=\"10\" y2=\"14\"/>"
    "</svg>";

// Exit fullscreen (inward diagonal arrows)
inline constexpr const char* kSvgExitFullscreen =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M14 10V5\"/>"
    "<path d=\"M14 10h5\"/>"
    "<line x1=\"19.5\" y1=\"4.5\" x2=\"14\" y2=\"10\"/>"
    "<path d=\"M10 14v5\"/>"
    "<path d=\"M10 14H5\"/>"
    "<line x1=\"4.5\" y1=\"19.5\" x2=\"10\" y2=\"14\"/>"
    "</svg>";

// Back arrow for Settings page header
inline constexpr const char* kSvgBack =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.85\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<line x1=\"19\" y1=\"12\" x2=\"5\" y2=\"12\"/>"
    "<polyline points=\"11 6 5 12 11 18\"/>"
    "</svg>";

// Thumbnail filmstrip toggle icon
inline constexpr const char* kSvgFilmstrip =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.75\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<rect x=\"3\" y=\"5\" width=\"18\" height=\"14\" rx=\"2.5\"/>"
    "<line x1=\"3\" y1=\"14.5\" x2=\"21\" y2=\"14.5\"/>"
    "<line x1=\"9\" y1=\"14.5\" x2=\"9\" y2=\"19\"/>"
    "<line x1=\"15\" y1=\"14.5\" x2=\"15\" y2=\"19\"/>"
    "</svg>";

// Small chevron down for zoom dropdown pill
inline constexpr const char* kSvgChevronDown =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" "
    "fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.0\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M6 9l6 6 6-6\"/>"
    "</svg>";

// ==================== MenuFlyout Filled Path Icons (24x24) ====================
inline constexpr const char* kPathCopy =
    "M8.75 3A1.75 1.75 0 0 0 7 4.75v10.5c0 .966.784 1.75 1.75 1.75h8.5A1.75 1.75 0 0 0 19 15.25V4.75A1.75 1.75 0 0 0 17.25 3h-8.5Zm-.25 1.75a.25.25 0 0 1 .25-.25h8.5a.25.25 0 0 1 .25.25v10.5a.25.25 0 0 1-.25.25h-8.5a.25.25 0 0 1-.25-.25V4.75ZM4.5 7.75a.75.75 0 0 1 1.5 0v10c0 .966.784 1.75 1.75 1.75h6.5a.75.75 0 0 1 0 1.5h-6.5A3.25 3.25 0 0 1 4.5 17.75v-10Z";

inline constexpr const char* kPathExplorer =
    "M6.25 4.5A1.75 1.75 0 0 0 4.5 6.25v11.5c0 .966.784 1.75 1.75 1.75h11.5a1.75 1.75 0 0 0 1.75-1.75v-4.5a.75.75 0 0 0-1.5 0v4.5a.25.25 0 0 1-.25.25H6.25a.25.25 0 0 1-.25-.25V6.25a.25.25 0 0 1 .25-.25h4.5a.75.75 0 0 0 0-1.5h-4.5Zm7.5 0a.75.75 0 0 0 0 1.5h3.19l-6.72 6.72a.75.75 0 1 0 1.06 1.06L18 7.06v3.19a.75.75 0 0 0 1.5 0v-5a.75.75 0 0 0-.75-.75h-5Z";

inline constexpr const char* kPathSettings =
    "M12 8.75a3.25 3.25 0 1 0 0 6.5 3.25 3.25 0 0 0 0-6.5ZM10.25 12a1.75 1.75 0 1 1 3.5 0 1.75 1.75 0 0 1-3.5 0Zm9.17-1.69-1.28-.23a6.55 6.55 0 0 0-.62-1.49l.74-1.06a1.25 1.25 0 0 0-.14-1.6l-.98-.98a1.25 1.25 0 0 0-1.6-.14l-1.06.74a6.55 6.55 0 0 0-1.49-.62l-.23-1.28A1.25 1.25 0 0 0 12.53 3h-1.06a1.25 1.25 0 0 0-1.23 1.03l-.23 1.28c-.52.14-1.02.35-1.49.62l-1.06-.74a1.25 1.25 0 0 0-1.6.14l-.98.98a1.25 1.25 0 0 0-.14 1.6l.74 1.06c-.27.47-.48.97-.62 1.49l-1.28.23A1.25 1.25 0 0 0 3 11.47v1.06c0 .6.43 1.12 1.03 1.23l1.28.23c.14.52.35 1.02.62 1.49l-.74 1.06a1.25 1.25 0 0 0 .14 1.6l.98.98c.44.44 1.12.5 1.6.14l1.06-.74c.47.27.97.48 1.49.62l.23 1.28c.11.6.63 1.03 1.23 1.03h1.06c.6 0 1.12-.43 1.23-1.03l.23-1.28c.52-.14 1.02-.35 1.49-.62l1.06.74c.48.36 1.16.3 1.6-.14l.98-.98a1.25 1.25 0 0 0 .14-1.6l-.74-1.06c.27-.47.48-.97.62-1.49l1.28-.23A1.25 1.25 0 0 0 21 12.53v-1.06c0-.6-.43-1.12-1.03-1.23l-.55.07Zm.08 2.22-1.57.28a.75.75 0 0 0-.59.56 5.1 5.1 0 0 1-.71 1.72.75.75 0 0 0 .02.83l.91 1.3-.71.71-1.3-.91a.75.75 0 0 0-.83-.02 5.1 5.1 0 0 1-1.72.71.75.75 0 0 0-.56.59l-.28 1.57h-1.02l-.28-1.57a.75.75 0 0 0-.56-.59 5.1 5.1 0 0 1-1.72-.71.75.75 0 0 0-.83.02l-1.3.91-.71-.71.91-1.3a.75.75 0 0 0 .02-.83 5.1 5.1 0 0 1-.71-1.72.75.75 0 0 0-.59-.56l-1.57-.28v-1.02l1.57-.28a.75.75 0 0 0 .59-.56 5.1 5.1 0 0 1 .71-1.72.75.75 0 0 0-.02-.83l-.91-1.3.71-.71 1.3.91a.75.75 0 0 0 .83.02 5.1 5.1 0 0 1 1.72-.71.75.75 0 0 0 .56-.59l.28-1.57h1.02l.28 1.57a.75.75 0 0 0 .56.59 5.1 5.1 0 0 1 1.72.71.75.75 0 0 0 .83-.02l1.3-.91.71.71-.91 1.3a.75.75 0 0 0-.02.83 5.1 5.1 0 0 1 .71 1.72.75.75 0 0 0 .59.56l1.57.28v1.02Z";

} // namespace kphoto::icons
