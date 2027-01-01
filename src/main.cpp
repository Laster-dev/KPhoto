#include "kernetile.hpp"

int main() {
    ktui::Application app;
    app.set_theme(ktui::Theme::dark());

    ktui::WindowDesc desc;
    desc.title = "KPhoto";
    desc.size = {960.0f, 640.0f};
    desc.min_size = {520.0f, 360.0f};

    auto win = app.create_window(desc);
    if (!win) return 1;

    win->set_backdrop(ktui::WindowBackdrop::Mica);
    win->titlebar().set_icon_text("❖");

    win->set_content(
        ktui::Center {
            ktui::VStack {
                ktui::Text("KPhoto")
                    .font_size(28.0f)
                    .font_weight(ktui::FontWeight::SemiBold),
                ktui::Text("轻量、快速的 KerneTile 照片查看器")
                    .font_size(14.0f)
                    .color(ktui::ThemeContext::current().colors.text_secondary)
            }
            .align_items(ktui::AlignItems::Center)
            .spacing(8.0f)
        }
    );

    win->show();
    return app.run();
}
