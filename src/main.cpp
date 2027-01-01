#include "command_bar.hpp"
#include "icons.hpp"
#include "kernetile.hpp"

int main() {
    ktui::Application app;
    app.set_theme(ktui::Theme::dark());

    ktui::WindowDesc desc;
    desc.title = "KPhoto";
    desc.size = {1040.0f, 680.0f};
    desc.min_size = {600.0f, 400.0f};

    auto win = app.create_window(desc);
    if (!win) return 1;

    win->set_backdrop(ktui::WindowBackdrop::Mica);
    win->titlebar().set_height(42.0f);
    win->titlebar().set_icon_painter([](ktui::PaintContext& ctx, ktui::Rect r) {
        ktui::SvgEngine::draw_svg_xml_color(ctx, kphoto::icons::kSvgAppBrand, r, 1.0f);
    });

    kphoto::CommandBarState cmd_state;
    ktui::State<std::string> hint_text{"点击上方“打开”按钮，或拖入图片开始浏览"};

    kphoto::CommandBarActions cmd_actions;
    cmd_actions.on_open = [&]() {
        hint_text.set("打开图片功能将在下一步接入文件选择器与快速解码器");
    };
    cmd_actions.on_toggle_info = [&](bool on) {
        cmd_state.info_panel_open.set(on);
    };
    cmd_actions.on_toggle_fullscreen = [&](bool on) {
        cmd_state.is_fullscreen.set(on);
        if (on) {
            win->maximize();
        } else {
            win->restore();
        }
    };
    cmd_actions.on_toggle_theme = [&]() {
        const bool next_dark = !cmd_state.is_dark.get();
        cmd_state.is_dark.set(next_dark);
        app.set_theme(next_dark ? ktui::Theme::dark() : ktui::Theme::light());
    };
    cmd_actions.on_toggle_always_on_top = [&](bool on) {
        cmd_state.always_on_top.set(on);
        win->set_always_on_top(on);
    };

    auto info_panel = ktui::Visibility {
        ktui::Box {
            ktui::VStack {
                ktui::Text("图片信息")
                    .font_size(15.0f)
                    .font_weight(ktui::FontWeight::SemiBold),
                ktui::Text("打开图片后，此处将显示分辨率、文件大小、色彩空间及 EXIF 拍摄参数。")
                    .font_size(12.5f)
                    .color(ktui::ThemeContext::current().colors.text_secondary)
            }
            .align_items(ktui::AlignItems::Stretch)
            .spacing(10.0f)
        }
        .theme_card(true)
        .corner_radius(8.0f)
        .padding(16.0f)
        .width(260.0f)
    }
    .visible(false)
    .bind(&ktui::RenderVisibility::set_visible, cmd_state.info_panel_open);

    auto canvas_area = ktui::Expanded {
        ktui::Box {
            ktui::Center {
                ktui::VStack {
                    ktui::Text("KPhoto")
                        .font_size(28.0f)
                        .font_weight(ktui::FontWeight::SemiBold),
                    ktui::Text(hint_text.get())
                        .font_size(13.5f)
                        .color(ktui::ThemeContext::current().colors.text_secondary)
                        .bind(&ktui::RenderText::set_text, hint_text)
                }
                .align_items(ktui::AlignItems::Center)
                .spacing(8.0f)
            }
        }
    };

    win->set_content(
        ktui::VStack {
            ktui::Box {
                kphoto::build_command_bar(cmd_state, cmd_actions)
            }
            .padding(4.0f, 12.0f, 4.0f, 12.0f),
            ktui::Expanded {
                ktui::Box {
                    ktui::HStack {
                        std::move(canvas_area),
                        std::move(info_panel)
                    }
                    .align_items(ktui::AlignItems::Stretch)
                    .spacing(12.0f)
                }
                .padding(8.0f, 12.0f, 12.0f, 12.0f)
            }
        }
        .align_items(ktui::AlignItems::Stretch)
        .spacing(0.0f)
    );

    win->show();
    return app.run();
}
