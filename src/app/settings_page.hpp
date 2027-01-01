#pragma once

#include "app/settings_state.hpp"
#include "kernetile.hpp"

namespace kphoto {

[[nodiscard]] ktui::WidgetPtr build_settings_page(SettingsState& state);

} // namespace kphoto
