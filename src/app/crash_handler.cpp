#include "app/crash_handler.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <vector>

#if defined(_WIN32)
#include <Windows.h>
#include <DbgHelp.h>
#include <ShlObj.h>
#else
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__GLIBC__) || defined(__APPLE__)
#include <execinfo.h>
#define KPHOTO_HAS_EXECINFO 1
#endif
#endif

#ifndef KPHOTO_APP_VERSION
#define KPHOTO_APP_VERSION "0.0.1"
#endif

namespace kphoto {

namespace {

std::atomic<bool> g_in_crash{false};

#if defined(_WIN32)

wchar_t g_crash_dir_w[MAX_PATH] = {};

std::string wide_to_utf8(const wchar_t* ws) {
    if (!ws || !*ws) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), n, nullptr, nullptr);
    return out;
}

void prune_old_crash_files_win32(size_t max_keep) {
    if (g_crash_dir_w[0] == L'\0') return;
    wchar_t pat[MAX_PATH + 8] = {};
    std::swprintf(pat, MAX_PATH + 8, L"%ls\\KPhoto_*", g_crash_dir_w);
    WIN32_FIND_DATAW ffd{};
    HANDLE h = ::FindFirstFileW(pat, &ffd);
    if (h == INVALID_HANDLE_VALUE) return;

    struct Entry {
        std::wstring path;
        uint64_t mtime{0};
    };
    std::vector<Entry> items;
    do {
        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const uint64_t mt = (static_cast<uint64_t>(ffd.ftLastWriteTime.dwHighDateTime) << 32) |
                            static_cast<uint64_t>(ffd.ftLastWriteTime.dwLowDateTime);
        items.push_back(Entry{std::wstring(g_crash_dir_w) + L"\\" + ffd.cFileName, mt});
    } while (::FindNextFileW(h, &ffd));
    ::FindClose(h);

    if (items.size() <= max_keep) return;
    std::sort(items.begin(), items.end(), [](const Entry& a, const Entry& b) {
        return a.mtime > b.mtime;
    });
    for (size_t i = max_keep; i < items.size(); ++i) {
        ::DeleteFileW(items[i].path.c_str());
    }
}

void init_crash_dir_win32() {
    PWSTR appdata = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata)) && appdata) {
        std::swprintf(g_crash_dir_w, MAX_PATH, L"%ls\\KPhoto", appdata);
        ::CreateDirectoryW(g_crash_dir_w, nullptr);
        std::swprintf(g_crash_dir_w, MAX_PATH, L"%ls\\KPhoto\\crashes", appdata);
        ::CreateDirectoryW(g_crash_dir_w, nullptr);
        ::CoTaskMemFree(appdata);
    } else {
        ::GetTempPathW(MAX_PATH - 16, g_crash_dir_w);
        std::wcsncat(g_crash_dir_w, L"KPhoto_crashes", MAX_PATH - 1 - std::wcslen(g_crash_dir_w));
        ::CreateDirectoryW(g_crash_dir_w, nullptr);
    }
}

void write_win32_crash_files(EXCEPTION_POINTERS* ep) noexcept {
    if (g_in_crash.exchange(true)) return;
    if (g_crash_dir_w[0] == L'\0') return;
    ::CreateDirectoryW(g_crash_dir_w, nullptr);

    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    const DWORD pid = ::GetCurrentProcessId();
    const DWORD tid = ::GetCurrentThreadId();

    wchar_t base_path[MAX_PATH * 2] = {};
    std::swprintf(base_path, MAX_PATH * 2, L"%ls\\KPhoto_%04u%02u%02u_%02u%02u%02u_%lu",
                  g_crash_dir_w,
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute),
                  static_cast<unsigned>(st.wSecond),
                  static_cast<unsigned long>(pid));

    // 1. Write Windows MiniDump (.dmp) via dynamically loaded dbghelp.dll
    wchar_t dmp_path[MAX_PATH * 2] = {};
    std::swprintf(dmp_path, MAX_PATH * 2, L"%ls.dmp", base_path);

    if (HMODULE dbghelp = ::LoadLibraryW(L"dbghelp.dll")) {
        using MiniDumpWriteDumpFn = BOOL(WINAPI*)(
            HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
            PMINIDUMP_EXCEPTION_INFORMATION,
            PMINIDUMP_USER_STREAM_INFORMATION,
            PMINIDUMP_CALLBACK_INFORMATION);
        if (auto write_dump = reinterpret_cast<MiniDumpWriteDumpFn>(::GetProcAddress(dbghelp, "MiniDumpWriteDump"))) {
            HANDLE hfile = ::CreateFileW(dmp_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hfile != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION mei{};
                mei.ThreadId = tid;
                mei.ExceptionPointers = ep;
                mei.ClientPointers = FALSE;

                const MINIDUMP_TYPE dump_type = static_cast<MINIDUMP_TYPE>(
                    MiniDumpWithIndirectlyReferencedMemory |
                    MiniDumpScanMemory |
                    MiniDumpWithThreadInfo);
                write_dump(::GetCurrentProcess(), pid, hfile, dump_type, ep ? &mei : nullptr, nullptr, nullptr);
                ::CloseHandle(hfile);
            }
        }
        ::FreeLibrary(dbghelp);
    }

    // 2. Write lightweight plain-text crash summary (.crash.txt)
    wchar_t txt_path[MAX_PATH * 2] = {};
    std::swprintf(txt_path, MAX_PATH * 2, L"%ls.crash.txt", base_path);
    HANDLE htxt = ::CreateFileW(txt_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (htxt != INVALID_HANDLE_VALUE) {
        char buf[1024];
        const DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0u;
        const void* addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
        const int len = std::snprintf(
            buf, sizeof(buf),
            "KPhoto Crash Report\r\n"
            "Version: %s\r\n"
            "Time: %04u-%02u-%02u %02u:%02u:%02u\r\n"
            "PID: %lu  TID: %lu\r\n"
            "ExceptionCode: 0x%08lX\r\n"
            "ExceptionAddress: %p\r\n",
            KPHOTO_APP_VERSION,
            static_cast<unsigned>(st.wYear),
            static_cast<unsigned>(st.wMonth),
            static_cast<unsigned>(st.wDay),
            static_cast<unsigned>(st.wHour),
            static_cast<unsigned>(st.wMinute),
            static_cast<unsigned>(st.wSecond),
            static_cast<unsigned long>(pid),
            static_cast<unsigned long>(tid),
            static_cast<unsigned long>(code),
            addr);
        if (len > 0) {
            DWORD written = 0;
            ::WriteFile(htxt, buf, static_cast<DWORD>(len), &written, nullptr);
        }
        ::CloseHandle(htxt);
    }
}

LONG WINAPI unhandled_exception_filter(EXCEPTION_POINTERS* ep) {
    write_win32_crash_files(ep);
    return EXCEPTION_EXECUTE_HANDLER;
}

void trigger_synthetic_crash_dump(DWORD code) {
#if defined(_MSC_VER)
    __try {
        ::RaiseException(code, 0, 0, nullptr);
    } __except (write_win32_crash_files(GetExceptionInformation()), EXCEPTION_EXECUTE_HANDLER) {
    }
#else
    write_win32_crash_files(nullptr);
#endif
    ::TerminateProcess(::GetCurrentProcess(), code);
}

void invalid_param_handler(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {
    trigger_synthetic_crash_dump(0xC000000Du); // STATUS_INVALID_PARAMETER
}

void purecall_handler() {
    trigger_synthetic_crash_dump(0xC0000025u); // STATUS_NONCONTINUABLE_EXCEPTION
}

void terminate_handler_win32() {
    trigger_synthetic_crash_dump(0xE0000001u);
}

#else

char g_crash_dir_posix[512] = {};
alignas(16) uint8_t g_alt_stack_mem[64 * 1024];

void ensure_dir_posix(const char* path) {
    if (!path || !*path) return;
    char tmp[512];
    std::snprintf(tmp, sizeof(tmp), "%s", path);
    for (char* p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            ::mkdir(tmp, 0755);
            *p = '/';
        }
    }
    ::mkdir(tmp, 0755);
}

void prune_old_crash_files_posix(size_t max_keep) {
    if (g_crash_dir_posix[0] == '\0') return;
    DIR* d = ::opendir(g_crash_dir_posix);
    if (!d) return;

    struct Entry {
        std::string path;
        uint64_t mtime{0};
    };
    std::vector<Entry> items;
    while (struct dirent* ent = ::readdir(d)) {
        if (std::strncmp(ent->d_name, "KPhoto_", 7) != 0) continue;
        std::string full = std::string(g_crash_dir_posix) + "/" + ent->d_name;
        struct stat st{};
        if (::stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            items.push_back(Entry{std::move(full), static_cast<uint64_t>(st.st_mtime)});
        }
    }
    ::closedir(d);

    if (items.size() <= max_keep) return;
    std::sort(items.begin(), items.end(), [](const Entry& a, const Entry& b) {
        return a.mtime > b.mtime;
    });
    for (size_t i = max_keep; i < items.size(); ++i) {
        ::unlink(items[i].path.c_str());
    }
}

void init_crash_dir_posix() {
#if defined(__APPLE__)
    const char* home = std::getenv("HOME");
    if (home && *home) {
        std::snprintf(g_crash_dir_posix, sizeof(g_crash_dir_posix),
                      "%s/Library/Application Support/KPhoto/crashes", home);
    } else {
        std::snprintf(g_crash_dir_posix, sizeof(g_crash_dir_posix), "/tmp/kphoto_crashes");
    }
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    if (xdg && *xdg) {
        std::snprintf(g_crash_dir_posix, sizeof(g_crash_dir_posix), "%s/KPhoto/crashes", xdg);
    } else if (home && *home) {
        std::snprintf(g_crash_dir_posix, sizeof(g_crash_dir_posix), "%s/.local/share/KPhoto/crashes", home);
    } else {
        std::snprintf(g_crash_dir_posix, sizeof(g_crash_dir_posix), "/tmp/kphoto_crashes");
    }
#endif
    ensure_dir_posix(g_crash_dir_posix);
}

void write_all_fd(int fd, const char* data, size_t len) noexcept {
    while (len > 0) {
        const ssize_t n = ::write(fd, data, len);
        if (n <= 0) break;
        data += n;
        len -= static_cast<size_t>(n);
    }
}

void append_str(char* dst, size_t cap, size_t& pos, const char* s) noexcept {
    while (*s && pos + 1 < cap) dst[pos++] = *s++;
    dst[pos] = '\0';
}

void append_uint(char* dst, size_t cap, size_t& pos, uint64_t v) noexcept {
    char tmp[24];
    size_t n = 0;
    do {
        tmp[n++] = static_cast<char>('0' + (v % 10u));
        v /= 10u;
    } while (v > 0 && n < sizeof(tmp));
    while (n > 0 && pos + 1 < cap) dst[pos++] = tmp[--n];
    dst[pos] = '\0';
}

void append_hex(char* dst, size_t cap, size_t& pos, uintptr_t v) noexcept {
    static constexpr char kHex[] = "0123456789ABCDEF";
    append_str(dst, cap, pos, "0x");
    char tmp[20];
    size_t n = 0;
    do {
        tmp[n++] = kHex[v & 0xFu];
        v >>= 4u;
    } while (v > 0 && n < sizeof(tmp));
    while (n > 0 && pos + 1 < cap) dst[pos++] = tmp[--n];
    dst[pos] = '\0';
}

void posix_crash_signal_handler(int sig, siginfo_t* info, void*) {
    if (!g_in_crash.exchange(true)) {
        char path[640];
        size_t p = 0;
        append_str(path, sizeof(path), p, g_crash_dir_posix);
        append_str(path, sizeof(path), p, "/KPhoto_");
        append_uint(path, sizeof(path), p, static_cast<uint64_t>(::time(nullptr)));
        append_str(path, sizeof(path), p, "_");
        append_uint(path, sizeof(path), p, static_cast<uint64_t>(::getpid()));
        append_str(path, sizeof(path), p, ".crash.log");

        const int fd = ::open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (fd >= 0) {
            char hdr[512];
            size_t h = 0;
            append_str(hdr, sizeof(hdr), h, "KPhoto Crash Report\nVersion: " KPHOTO_APP_VERSION "\nSignal: ");
            append_uint(hdr, sizeof(hdr), h, static_cast<uint64_t>(sig));
            append_str(hdr, sizeof(hdr), h, "\nPID: ");
            append_uint(hdr, sizeof(hdr), h, static_cast<uint64_t>(::getpid()));
            if (info) {
                append_str(hdr, sizeof(hdr), h, "\nFaultAddress: ");
                append_hex(hdr, sizeof(hdr), h, reinterpret_cast<uintptr_t>(info->si_addr));
            }
            append_str(hdr, sizeof(hdr), h, "\nBacktrace:\n");
            write_all_fd(fd, hdr, h);

#if defined(KPHOTO_HAS_EXECINFO)
            void* frames[64];
            const int nframes = ::backtrace(frames, 64);
            if (nframes > 0) {
                ::backtrace_symbols_fd(frames, nframes, fd);
            }
#endif
            ::close(fd);
        }
    }

    // Re-raise with default disposition so OS core dump (systemd-coredump / core file) is also generated
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}

#endif

} // namespace

void install_crash_handler() {
    constexpr size_t kMaxCrashFiles = 10u;
#if defined(_WIN32)
    init_crash_dir_win32();
    prune_old_crash_files_win32(kMaxCrashFiles);
    ::SetUnhandledExceptionFilter(unhandled_exception_filter);
    ::_set_invalid_parameter_handler(invalid_param_handler);
    ::_set_purecall_handler(purecall_handler);
    std::set_terminate(terminate_handler_win32);
#else
    init_crash_dir_posix();
    prune_old_crash_files_posix(kMaxCrashFiles);

    // Allow native OS core dumps up to hard limit (so gdb / coredumpctl can inspect full core)
    struct rlimit rl{};
    if (::getrlimit(RLIMIT_CORE, &rl) == 0) {
        if (rl.rlim_max == RLIM_INFINITY) {
            rl.rlim_cur = 256ULL * 1024ULL * 1024ULL;
        } else if (rl.rlim_cur < rl.rlim_max) {
            rl.rlim_cur = rl.rlim_max;
        }
        ::setrlimit(RLIMIT_CORE, &rl);
    }

    stack_t ss{};
    ss.ss_sp = g_alt_stack_mem;
    ss.ss_size = sizeof(g_alt_stack_mem);
    ss.ss_flags = 0;
    ::sigaltstack(&ss, nullptr);

    struct sigaction sa{};
    sa.sa_sigaction = posix_crash_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    const int sigs[] = {SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS};
    for (int s : sigs) {
        ::sigaction(s, &sa, nullptr);
    }
#endif
}

std::string crash_dump_directory() {
#if defined(_WIN32)
    if (g_crash_dir_w[0] == L'\0') init_crash_dir_win32();
    return wide_to_utf8(g_crash_dir_w);
#else
    if (g_crash_dir_posix[0] == '\0') init_crash_dir_posix();
    return std::string(g_crash_dir_posix);
#endif
}

} // namespace kphoto
