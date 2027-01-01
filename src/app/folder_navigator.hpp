#pragma once

#include "codec/codec_registry.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <Windows.h>
#else
#include <dirent.h>
#endif

namespace kphoto {

// Cross-platform directory image list with natural filename sorting (zero <filesystem> bloat)
class FolderNavigator {
public:
    void scan_for_file(const std::string& utf8_file_path) {
        m_files.clear();
        m_index = -1;
        if (utf8_file_path.empty()) return;

        const size_t sep = utf8_file_path.find_last_of("\\/");
        if (sep == std::string::npos) {
            m_files.push_back(utf8_file_path);
            m_index = 0;
            return;
        }
        const std::string dir = utf8_file_path.substr(0, sep);
        const char slash = utf8_file_path[sep];

#if defined(_WIN32)
        const std::string pattern_utf8 = dir + "\\*";
        int wlen = MultiByteToWideChar(CP_UTF8, 0, pattern_utf8.c_str(), -1, nullptr, 0);
        if (wlen > 0) {
            std::wstring wpat(static_cast<size_t>(wlen - 1), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, pattern_utf8.c_str(), -1, wpat.data(), wlen);

            WIN32_FIND_DATAW ffd{};
            HANDLE h = FindFirstFileW(wpat.c_str(), &ffd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                    int ulen = WideCharToMultiByte(CP_UTF8, 0, ffd.cFileName, -1, nullptr, 0, nullptr, nullptr);
                    if (ulen <= 1) continue;
                    std::string name(static_cast<size_t>(ulen - 1), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, ffd.cFileName, -1, name.data(), ulen, nullptr, nullptr);
                    if (has_supported_ext(name)) {
                        m_files.push_back(dir + slash + name);
                    }
                } while (FindNextFileW(h, &ffd));
                FindClose(h);
            }
        }
#else
        if (DIR* d = opendir(dir.c_str())) {
            while (struct dirent* ent = readdir(d)) {
                if (ent->d_type == DT_DIR) continue;
                std::string name(ent->d_name);
                if (has_supported_ext(name)) {
                    m_files.push_back(dir + slash + name);
                }
            }
            closedir(d);
        }
#endif

        if (m_files.empty()) {
            m_files.push_back(utf8_file_path);
            m_index = 0;
            return;
        }

        std::sort(m_files.begin(), m_files.end(), [](const std::string& a, const std::string& b) {
            return natural_less(a, b);
        });

        const std::string norm_target = normalize_path_key(utf8_file_path);
        for (size_t i = 0; i < m_files.size(); ++i) {
            if (normalize_path_key(m_files[i]) == norm_target) {
                m_index = static_cast<int>(i);
                break;
            }
        }
        if (m_index < 0) {
            m_files.insert(m_files.begin(), utf8_file_path);
            m_index = 0;
        }
    }

    void set_loop_navigation(bool loop) noexcept { m_loop = loop; }
    [[nodiscard]] bool loop_navigation() const noexcept { return m_loop; }

    [[nodiscard]] bool has_prev() const noexcept {
        if (m_files.size() <= 1) return false;
        return m_loop || m_index > 0;
    }
    [[nodiscard]] bool has_next() const noexcept {
        if (m_files.size() <= 1) return false;
        return m_loop || m_index + 1 < static_cast<int>(m_files.size());
    }
    [[nodiscard]] size_t count() const noexcept { return m_files.size(); }
    [[nodiscard]] int current_index() const noexcept { return m_index; }
    [[nodiscard]] const std::vector<std::string>& files() const noexcept { return m_files; }

    std::string jump_to(int index) {
        if (m_files.empty()) return {};
        m_index = std::clamp(index, 0, static_cast<int>(m_files.size()) - 1);
        return m_files[static_cast<size_t>(m_index)];
    }

    [[nodiscard]] std::string peek(int delta) const {
        if (m_files.size() <= 1 || m_index < 0) return {};
        const int n = static_cast<int>(m_files.size());
        int target = m_index + delta;
        if (m_loop) {
            target = ((target % n) + n) % n;
        } else if (target < 0 || target >= n) {
            return {};
        }
        if (target == m_index) return {};
        return m_files[static_cast<size_t>(target)];
    }

    std::string jump_first() {
        if (m_files.empty()) return {};
        m_index = 0;
        return m_files.front();
    }

    std::string jump_last() {
        if (m_files.empty()) return {};
        m_index = static_cast<int>(m_files.size()) - 1;
        return m_files.back();
    }

    std::string step(int delta) {
        if (m_files.empty()) return {};
        const int n = static_cast<int>(m_files.size());
        if (m_loop) {
            m_index = ((m_index + delta) % n + n) % n;
        } else {
            m_index = std::clamp(m_index + delta, 0, n - 1);
        }
        return m_files[static_cast<size_t>(m_index)];
    }

    std::string remove_current() {
        if (m_files.empty() || m_index < 0 || m_index >= static_cast<int>(m_files.size())) {
            return {};
        }
        m_files.erase(m_files.begin() + m_index);
        if (m_files.empty()) {
            m_index = -1;
            return {};
        }
        if (m_index >= static_cast<int>(m_files.size())) {
            m_index = static_cast<int>(m_files.size()) - 1;
        }
        return m_files[static_cast<size_t>(m_index)];
    }

private:
    static bool has_supported_ext(std::string_view name) {
        const size_t dot = name.find_last_of('.');
        if (dot == std::string_view::npos) return false;
        std::string ext;
        for (size_t i = dot + 1; i < name.size(); ++i) {
            char c = name[i];
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            ext.push_back(c);
        }
        return CodecRegistry::is_supported_extension(ext);
    }

    static std::string normalize_path_key(std::string_view p) {
        std::string out;
        out.reserve(p.size());
        for (char c : p) {
            if (c == '\\') c = '/';
#if defined(_WIN32)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
#endif
            out.push_back(c);
        }
        return out;
    }

    static bool natural_less(std::string_view a, std::string_view b) noexcept {
        size_t ia = 0, ib = 0;
        while (ia < a.size() && ib < b.size()) {
            const unsigned char ca = static_cast<unsigned char>(a[ia]);
            const unsigned char cb = static_cast<unsigned char>(b[ib]);
            if (std::isdigit(ca) && std::isdigit(cb)) {
                uint64_t va = 0, vb = 0;
                while (ia < a.size() && std::isdigit(static_cast<unsigned char>(a[ia]))) {
                    va = va * 10 + static_cast<uint64_t>(a[ia++] - '0');
                }
                while (ib < b.size() && std::isdigit(static_cast<unsigned char>(b[ib]))) {
                    vb = vb * 10 + static_cast<uint64_t>(b[ib++] - '0');
                }
                if (va != vb) return va < vb;
            } else {
                const int la = std::tolower(ca);
                const int lb = std::tolower(cb);
                if (la != lb) return la < lb;
                ++ia;
                ++ib;
            }
        }
        return a.size() < b.size();
    }

    std::vector<std::string> m_files;
    int m_index{-1};
    bool m_loop{true};
};

} // namespace kphoto
