#pragma once

#include <string>

namespace kphoto {

// Installs platform-native automatic crash dump & diagnostics handler:
// - Windows: MiniDump (.dmp via dynamically loaded dbghelp.dll) + .crash.txt summary
// - Linux/macOS: raises RLIMIT_CORE for native core dumps + async-signal-safe .crash.log backtrace
void install_crash_handler();

// Returns the directory where crash dumps / logs are written (UTF-8)
[[nodiscard]] std::string crash_dump_directory();

} // namespace kphoto
