#pragma once

namespace kphoto::icons {

// ==================== KPhoto Brand Icon (Titlebar Vector SVG) ====================
// Matches resources/kphoto.ico: Fluent 2 sky-to-indigo squircle, glowing sun, layered mountain peaks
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

// ==================== 24x24 Filled SVG Path Icons for CommandBar ====================

// Open folder / image
inline constexpr const char* kPathOpen =
    "M3 5.75C3 4.784 3.784 4 4.75 4h4.172c.464 0 .909.184 1.237.513l1.328 1.328c.094.094.221.147.354.147h7.409c.966 0 1.75.784 1.75 1.75v10.512A1.75 1.75 0 0 1 19.25 20H4.75A1.75 1.75 0 0 1 3 18.25V5.75Zm1.75-.25a.25.25 0 0 0-.25.25v12.5c0 .138.112.25.25.25h14.5a.25.25 0 0 0 .25-.25V7.738a.25.25 0 0 0-.25-.25h-7.409a1.75 1.75 0 0 1-1.237-.512L9.275 5.647a.25.25 0 0 0-.177-.073L4.75 5.5Z";

// Previous image (chevron left)
inline constexpr const char* kPathPrev =
    "M15.53 4.47a.75.75 0 0 1 0 1.06L9.06 12l6.47 6.47a.75.75 0 1 1-1.06 1.06l-7-7a.75.75 0 0 1 0-1.06l7-7a.75.75 0 0 1 1.06 0Z";

// Next image (chevron right)
inline constexpr const char* kPathNext =
    "M8.47 4.47a.75.75 0 0 1 1.06 0l7 7a.75.75 0 0 1 0 1.06l-7 7a.75.75 0 1 1-1.06-1.06L14.94 12 8.47 5.53a.75.75 0 0 1 0-1.06Z";

// Zoom out
inline constexpr const char* kPathZoomOut =
    "M10.5 3a7.5 7.5 0 1 0 4.737 13.318l4.472 4.473a.75.75 0 1 0 1.06-1.06l-4.472-4.474A7.5 7.5 0 0 0 10.5 3Zm-6 7.5a6 6 0 1 1 12 0 6 6 0 0 1-12 0Zm3-.75a.75.75 0 0 0 0 1.5h6a.75.75 0 0 0 0-1.5h-6Z";

// Zoom in
inline constexpr const char* kPathZoomIn =
    "M10.5 3a7.5 7.5 0 1 0 4.737 13.318l4.472 4.473a.75.75 0 1 0 1.06-1.06l-4.472-4.474A7.5 7.5 0 0 0 10.5 3Zm-6 7.5a6 6 0 1 1 12 0 6 6 0 0 1-12 0Zm6.75-3a.75.75 0 0 0-1.5 0v2.25H7.5a.75.75 0 0 0 0 1.5h2.25v2.25a.75.75 0 0 0 1.5 0v-2.25h2.25a.75.75 0 0 0 0-1.5h-2.25V7.5Z";

// Fit to window / 1:1
inline constexpr const char* kPathZoomFit =
    "M4.75 4A1.75 1.75 0 0 0 3 5.75v2.5a.75.75 0 0 0 1.5 0v-2.5a.25.25 0 0 1 .25-.25h2.5a.75.75 0 0 0 0-1.5h-2.5Zm12 0a.75.75 0 0 0 0 1.5h2.5a.25.25 0 0 1 .25.25v2.5a.75.75 0 0 0 1.5 0v-2.5A1.75 1.75 0 0 0 19.25 4h-2.5ZM4.5 15.75a.75.75 0 0 0-1.5 0v2.5c0 .966.784 1.75 1.75 1.75h2.5a.75.75 0 0 0 0-1.5h-2.5a.25.25 0 0 1-.25-.25v-2.5Zm16.5 0a.75.75 0 0 0-1.5 0v2.5a.25.25 0 0 1-.25.25h-2.5a.75.75 0 0 0 0 1.5h2.5A1.75 1.75 0 0 0 21 18.25v-2.5Z";

// Rotate counter-clockwise 90 deg
inline constexpr const char* kPathRotateLeft =
    "M7.47 4.47a.75.75 0 0 1 1.06 1.06L6.81 7.25H12a7 7 0 1 1-6.928 8.015.75.75 0 1 1 1.484-.217A5.5 5.5 0 1 0 12 8.75H6.81l1.72 1.72a.75.75 0 1 1-1.06 1.06l-3-3a.75.75 0 0 1 0-1.06l3-3Z";

// Rotate clockwise 90 deg
inline constexpr const char* kPathRotateRight =
    "M16.53 4.47a.75.75 0 0 0-1.06 1.06l1.72 1.72H12a7 7 0 1 0 6.928 8.015.75.75 0 1 0-1.484-.217A5.5 5.5 0 1 1 12 8.75h5.19l-1.72 1.72a.75.75 0 1 0 1.06 1.06l3-3a.75.75 0 0 0 0-1.06l-3-3Z";

// Info panel (circle i)
inline constexpr const char* kPathInfo =
    "M12 2.5a9.5 9.5 0 1 0 0 19 9.5 9.5 0 0 0 0-19ZM4 12a8 8 0 1 1 16 0 8 8 0 0 1-16 0Zm8-4.75a1 1 0 1 0 0 2 1 1 0 0 0 0-2Zm-.75 4a.75.75 0 0 1 1.5 0v5a.75.75 0 0 1-1.5 0v-5Z";

// Fullscreen expand
inline constexpr const char* kPathFullscreen =
    "M4 4.75A.75.75 0 0 1 4.75 4h4.5a.75.75 0 0 1 0 1.5H6.56l3.72 3.72a.75.75 0 1 1-1.06 1.06L5.5 6.56v2.69a.75.75 0 0 1-1.5 0v-4.5Zm10.75-.75a.75.75 0 0 0 0 1.5h2.69l-3.72 3.72a.75.75 0 1 0 1.06 1.06l3.72-3.72v2.69a.75.75 0 0 0 1.5 0v-4.5a.75.75 0 0 0-.75-.75h-4.5Zm-4.47 9.72a.75.75 0 0 0-1.06 0L5.5 17.44v-2.69a.75.75 0 0 0-1.5 0v4.5c0 .414.336.75.75.75h4.5a.75.75 0 0 0 0-1.5H6.56l3.72-3.72a.75.75 0 0 0 0-1.06Zm4.5 0a.75.75 0 0 0-1.06 1.06l3.72 3.72h-2.69a.75.75 0 0 0 0 1.5h4.5a.75.75 0 0 0 .75-.75v-4.5a.75.75 0 0 0-1.5 0v2.69l-3.72-3.72Z";

// Copy
inline constexpr const char* kPathCopy =
    "M8.75 3A1.75 1.75 0 0 0 7 4.75v10.5c0 .966.784 1.75 1.75 1.75h8.5A1.75 1.75 0 0 0 19 15.25V4.75A1.75 1.75 0 0 0 17.25 3h-8.5Zm-.25 1.75a.25.25 0 0 1 .25-.25h8.5a.25.25 0 0 1 .25.25v10.5a.25.25 0 0 1-.25.25h-8.5a.25.25 0 0 1-.25-.25V4.75ZM4.5 7.75a.75.75 0 0 1 1.5 0v10c0 .966.784 1.75 1.75 1.75h6.5a.75.75 0 0 1 0 1.5h-6.5A3.25 3.25 0 0 1 4.5 17.75v-10Z";

// Reveal in explorer (external link)
inline constexpr const char* kPathExplorer =
    "M6.25 4.5A1.75 1.75 0 0 0 4.5 6.25v11.5c0 .966.784 1.75 1.75 1.75h11.5a1.75 1.75 0 0 0 1.75-1.75v-4.5a.75.75 0 0 0-1.5 0v4.5a.25.25 0 0 1-.25.25H6.25a.25.25 0 0 1-.25-.25V6.25a.25.25 0 0 1 .25-.25h4.5a.75.75 0 0 0 0-1.5h-4.5Zm7.5 0a.75.75 0 0 0 0 1.5h3.19l-6.72 6.72a.75.75 0 1 0 1.06 1.06L18 7.06v3.19a.75.75 0 0 0 1.5 0v-5a.75.75 0 0 0-.75-.75h-5Z";

// Delete / Trash
inline constexpr const char* kPathDelete =
    "M10 3.25A1.75 1.75 0 0 0 8.25 5H4.75a.75.75 0 0 0 0 1.5h.58l.92 12.14A2.25 2.25 0 0 0 8.494 20.75h7.012a2.25 2.25 0 0 0 2.244-2.11l.92-12.14h.58a.75.75 0 0 0 0-1.5h-3.5A1.75 1.75 0 0 0 14 3.25h-4Zm4.25 1.75h-4.5a.25.25 0 0 1 .25-.25h4a.25.25 0 0 1 .25.25Zm-7.41 1.5h10.32l-.91 12.025a.75.75 0 0 1-.744.725H8.494a.75.75 0 0 1-.744-.725L6.84 6.5Z";

// Theme (half circle contrast)
inline constexpr const char* kPathTheme =
    "M12 2.5a9.5 9.5 0 1 0 0 19 9.5 9.5 0 0 0 0-19ZM4 12a8 8 0 0 1 8-8v16a8 8 0 0 1-8-8Z";

// Pin / Always on top
inline constexpr const char* kPathPin =
    "M14.64 3.22a.75.75 0 0 1 1.06 0l5.08 5.08a.75.75 0 0 1-.27 1.24l-3.82 1.27-2.66 2.66.44 3.09a.75.75 0 0 1-1.27.64l-3.17-3.17-4.5 4.5a.75.75 0 1 1-1.06-1.06l4.5-4.5-3.17-3.17a.75.75 0 0 1 .64-1.27l3.09.44 2.66-2.66 1.27-3.82a.75.75 0 0 1 .18-.27Z";

} // namespace kphoto::icons
