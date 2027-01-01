#pragma once

#include <string>

namespace kphoto {

struct FileAssocStatus {
    bool registered{false};
    std::string detail;
};

struct FileAssocResult {
    bool ok{false};
    std::string message;
};

// Queries whether KPhoto is currently registered as an image handler for the current user.
[[nodiscard]] FileAssocStatus query_file_association_status();

// Registers KPhoto for supported image formats in the current user's profile (no admin/root needed).
// - Windows: HKCU RegisteredApplications + Capabilities + ProgID + OpenWithProgids + SHChangeNotify
// - Linux:   ~/.local/share/applications/kphoto.desktop + xdg-mime default + update-desktop-database
// - macOS:   Reports bundle/LaunchServices status
[[nodiscard]] FileAssocResult register_file_associations();

// Removes KPhoto's user-level file association entries cleanly.
[[nodiscard]] FileAssocResult unregister_file_associations();

// Opens the OS Default Apps settings page (Windows ms-settings:defaultapps?registeredAppUser=KPhoto, etc.).
[[nodiscard]] bool open_system_default_apps_settings();

} // namespace kphoto
