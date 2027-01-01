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

inline constexpr const char* kPathZoomFit =
    "M4.75 4A1.75 1.75 0 0 0 3 5.75v2.5a.75.75 0 0 0 1.5 0v-2.5a.25.25 0 0 1 .25-.25h2.5a.75.75 0 0 0 0-1.5h-2.5Zm12 0a.75.75 0 0 0 0 1.5h2.5a.25.25 0 0 1 .25.25v2.5a.75.75 0 0 0 1.5 0v-2.5A1.75 1.75 0 0 0 19.25 4h-2.5ZM4.5 15.75a.75.75 0 0 0-1.5 0v2.5c0 .966.784 1.75 1.75 1.75h2.5a.75.75 0 0 0 0-1.5h-2.5a.25.25 0 0 1-.25-.25v-2.5Zm16.5 0a.75.75 0 0 0-1.5 0v2.5a.25.25 0 0 1-.25.25h-2.5a.75.75 0 0 0 0 1.5h2.5A1.75 1.75 0 0 0 21 18.25v-2.5Z";

inline constexpr const char* kPathActualSize =
    "M4.75 5A1.75 1.75 0 0 0 3 6.75v10.5C3 18.216 3.784 19 4.75 19h14.5A1.75 1.75 0 0 0 21 17.25V6.75A1.75 1.75 0 0 0 19.25 5H4.75Zm-.25 1.75a.25.25 0 0 1 .25-.25h14.5a.25.25 0 0 1 .25.25v10.5a.25.25 0 0 1-.25.25H4.75a.25.25 0 0 1-.25-.25V6.75ZM8.5 9.25a.75.75 0 0 0-1.5 0v5.5a.75.75 0 0 0 1.5 0v-5.5Zm4.25 1a1 1 0 1 1-2 0 1 1 0 0 1 2 0Zm0 3.5a1 1 0 1 1-2 0 1 1 0 0 1 2 0Zm3.75-4.5a.75.75 0 0 0-1.5 0v5.5a.75.75 0 0 0 1.5 0v-5.5Z";

inline constexpr const char* kPathTheme =
    "M12 2.5a9.5 9.5 0 1 0 0 19 9.5 9.5 0 0 0 0-19ZM4 12a8 8 0 0 1 8-8v16a8 8 0 0 1-8-8Z";

inline constexpr const char* kPathPin =
    "M14.64 3.22a.75.75 0 0 1 1.06 0l5.08 5.08a.75.75 0 0 1-.27 1.24l-3.82 1.27-2.66 2.66.44 3.09a.75.75 0 0 1-1.27.64l-3.17-3.17-4.5 4.5a.75.75 0 1 1-1.06-1.06l4.5-4.5-3.17-3.17a.75.75 0 0 1 .64-1.27l3.09.44 2.66-2.66 1.27-3.82a.75.75 0 0 1 .18-.27Z";

} // namespace kphoto::icons
