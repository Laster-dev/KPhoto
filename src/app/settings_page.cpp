#include "app/settings_page.hpp"
#include "app/file_assoc.hpp"
#include "icons.hpp"

#include <algorithm>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace kphoto {

ktui::WidgetPtr build_settings_page(SettingsState& state) {
    ensure_system_fonts(state);

    auto wrap_tab = [](std::vector<ktui::WidgetPtr> cards) -> ktui::WidgetPtr {
        return ktui::ScrollView {
            ktui::Box {
                ktui::VStack(std::move(cards))
                    .align_items(ktui::AlignItems::Stretch)
                    .spacing(10.0f)
            }
            .padding(14.0f, 24.0f)
        }.reserve_scrollbar_space(true).feather(true, 12.0f);
    };

    static constexpr float kSettingsControlWidth = 240.0f;

    auto make_combo_card = [&state](const char* title, const char* desc,
                                    std::vector<ktui::ComboBoxItem> items,
                                    ktui::State<int>& bound,
                                    auto&& on_changed) -> ktui::WidgetPtr {
        SettingsState* st = &state;
        return ktui::SettingsCard(title)
            .description(desc)
            .child(
                ktui::ComboBox(std::move(items))
                    .selected_index(bound.get())
                    .width(kSettingsControlWidth)
                    .on_change([st, on_changed = std::forward<decltype(on_changed)>(on_changed)](int idx, const std::string&) {
                        if constexpr (!std::is_same_v<std::decay_t<decltype(on_changed)>, std::nullptr_t>) {
                            on_changed(idx);
                        }
                        save_settings_config(*st);
                    })
                    .bind_two_way(bound)
            );
    };

    auto make_toggle_card = [&state](const char* title, const char* desc,
                                     ktui::State<bool>& bound,
                                     auto&& on_changed) -> ktui::WidgetPtr {
        SettingsState* st = &state;
        return ktui::SettingsCard(title)
            .description(desc)
            .child(
                ktui::ToggleSwitch()
                    .checked(bound.get())
                    .on_change([st, on_changed = std::forward<decltype(on_changed)>(on_changed)](bool on) {
                        if constexpr (!std::is_same_v<std::decay_t<decltype(on_changed)>, std::nullptr_t>) {
                            on_changed(on);
                        }
                        save_settings_config(*st);
                    })
                    .bind_two_way(bound)
            );
    };

    auto build_appearance_tab = [&state, wrap_tab, make_combo_card]() -> ktui::WidgetPtr {
        const bool hw_active = state.window && state.window->is_hardware_accelerated();

        std::vector<ktui::ComboBoxItem> font_family_items;
        font_family_items.reserve(state.system_fonts.size() + 1);
        font_family_items.emplace_back(kSystemDefaultFontLabel);
        for (const auto& family : state.system_fonts) {
            font_family_items.emplace_back(family);
        }

        std::vector<ktui::ComboBoxItem> font_weight_items;
        font_weight_items.reserve(kFontWeightOptionCount);
        for (int i = 0; i < kFontWeightOptionCount; ++i) {
            font_weight_items.emplace_back(kFontWeightOptions[i].label);
        }

        ktui::WidgetPtr backdrop_card;
        if (hw_active) {
            backdrop_card = make_combo_card(
                "窗口背景材质", "调整 Windows 11 原生云母、亚克力或纯色背景效果",
                {
                    ktui::ComboBoxItem("Mica 云母"),
                    ktui::ComboBoxItem("MicaAlt 深层云母"),
                    ktui::ComboBoxItem("Acrylic 亚克力"),
                    ktui::ComboBoxItem("纯色背景")
                },
                state.backdrop_idx,
                [&state](int idx) {
                    apply_backdrop(state, idx);
                });
        } else {
            // Pure-GDI CPU mode: omit Acrylic (0=Mica, 1=MicaAlt, 2=Solid -> backdrop_idx 3)
            const auto to_cpu_idx = [](int bd) -> int {
                if (bd == 1) return 1;
                if (bd == 3) return 2;
                return 0;
            };
            const auto from_cpu_idx = [](int idx) -> int {
                if (idx == 1) return 1;
                if (idx == 2) return 3;
                return 0;
            };
            backdrop_card = ktui::SettingsCard("窗口背景材质")
                .description("调整 Windows 11 原生云母或纯色背景效果")
                .child(
                    ktui::ComboBox({
                        ktui::ComboBoxItem("Mica 云母"),
                        ktui::ComboBoxItem("MicaAlt 深层云母"),
                        ktui::ComboBoxItem("纯色背景")
                    })
                    .selected_index(to_cpu_idx(state.backdrop_idx.get()))
                    .width(kSettingsControlWidth)
                    .on_change([&state, from_cpu_idx](int idx, const std::string&) {
                        apply_backdrop(state, from_cpu_idx(idx));
                        save_settings_config(state);
                    })
                    .bind(state.backdrop_idx, [to_cpu_idx](ktui::RenderComboBox& cb, int bd) {
                        cb.set_selected_index(to_cpu_idx(bd));
                    })
                );
        }

        std::vector<ktui::WidgetPtr> cards;
        cards.push_back(
            ktui::SettingsExpander("主题与背景材质")
                .description("自定义应用配色主题与 Windows 11 窗口背景材质")
                .expanded(true)
                .items({
                    ktui::SettingsCard("应用主题")
                        .description("选择跟随系统、浅色或深色 Fluent 2 主题")
                        .child(
                            ktui::SegmentedControl({
                                ktui::SegmentedItem("跟随系统"),
                                ktui::SegmentedItem("浅色"),
                                ktui::SegmentedItem("深色")
                            })
                            .selected_index(std::clamp(state.theme_mode.get(), 0, 2))
                            .width(kSettingsControlWidth)
                            .on_change([&state](int idx) {
                                apply_theme_mode(state, idx);
                                save_settings_config(state);
                            })
                            .bind(state.theme_mode, [](ktui::RenderSegmentedControl& sc, int mode) {
                                sc.set_selected_index(std::clamp(mode, 0, 2));
                            })
                        ),
                    std::move(backdrop_card)
                })
        );

        cards.push_back(make_combo_card(
            "界面与菜单密度", "统一缩放控件尺寸、布局间距与右键/下拉菜单比例",
            {
                ktui::ComboBoxItem("紧凑"),
                ktui::ComboBoxItem("标准"),
                ktui::ComboBoxItem("宽松")
            },
            state.ui_density,
            [&state](int idx) {
                const int clamped = std::clamp(idx, 0, 2);
                state.ui_density.set(clamped);
                apply_ui_density(state, clamped);
            }));

        cards.push_back(
            ktui::SettingsExpander("字体")
                .description("自定义界面字体族、基础字号与字重")
                .items({
                    ktui::SettingsCard("界面字体")
                        .description("选择已安装的系统字体，未显式指定字体的文本将使用该字体")
                        .child(
                            ktui::ComboBox(std::move(font_family_items))
                                .selected_index(state.font_family_idx.get())
                                .width(kSettingsControlWidth)
                                .on_change([&state](int idx, const std::string&) {
                                    const int clamped = std::clamp(idx, 0, static_cast<int>(state.system_fonts.size()));
                                    state.font_family_idx.set(clamped);
                                    apply_font_family(state, clamped);
                                    save_settings_config(state);
                                })
                                .bind_two_way(state.font_family_idx)
                        ),
                    ktui::SettingsCard("字体大小")
                        .description("基础正文字号（9–28），标题与辅助文本按比例缩放")
                        .child(
                            ktui::NumberBox(state.font_size.get())
                                .minimum(static_cast<double>(kMinFontSize))
                                .maximum(static_cast<double>(kMaxFontSize))
                                .small_change(1.0)
                                .precision(0)
                                .width(kSettingsControlWidth)
                                .on_change([&state](double value) {
                                    const double clamped = std::clamp(
                                        value,
                                        static_cast<double>(kMinFontSize),
                                        static_cast<double>(kMaxFontSize));
                                    state.font_size.set(clamped);
                                    apply_font_size(state, clamped);
                                    save_settings_config(state);
                                })
                                .bind_two_way(state.font_size)
                        ),
                    ktui::SettingsCard("字体粗细")
                        .description("设置常规正文字重，标题与强调文本保持层级对比")
                        .child(
                            ktui::ComboBox(std::move(font_weight_items))
                                .selected_index(state.font_weight_idx.get())
                                .width(kSettingsControlWidth)
                                .on_change([&state](int idx, const std::string&) {
                                    const int clamped = std::clamp(idx, 0, kFontWeightOptionCount - 1);
                                    state.font_weight_idx.set(clamped);
                                    apply_font_weight(state, clamped);
                                    save_settings_config(state);
                                })
                                .bind_two_way(state.font_weight_idx)
                        )
                })
        );

        cards.push_back(
            ktui::SettingsExpander("性能与动画")
                .description("配置全局界面动效与指针跟随高光效果")
                .items({
                    ktui::SettingsCard("界面动画")
                        .description("控制全局过渡与控件动效；关闭动画可降低低配设备 CPU 占用并同时禁用指针高光")
                        .child(
                            ktui::ComboBox {
                                ktui::ComboBoxItem("跟随系统"),
                                ktui::ComboBoxItem("开启"),
                                ktui::ComboBoxItem("关闭")
                            }
                            .selected_index(state.animation_mode.get())
                            .width(kSettingsControlWidth)
                            .on_change([&state](int idx, const std::string&) {
                                apply_motion_settings(idx, state.pointer_reveal_enabled.get());
                                save_settings_config(state);
                            })
                            .bind_two_way(state.animation_mode)
                        ),
                    ktui::SettingsCard("指针跟随高光")
                        .description("按钮与卡片悬停时跟随指针的光照反馈（开启动画时可独立开关，关闭动画时强制禁用）")
                        .child(
                            ktui::ToggleSwitch()
                                .checked(ktui::MotionSettings::effective_pointer_reveal_enabled())
                                .disabled(ktui::MotionSettings::is_pointer_reveal_forced_off())
                                .on_change([&state](bool on) {
                                    if (ktui::MotionSettings::is_pointer_reveal_forced_off()) {
                                        return;
                                    }
                                    state.pointer_reveal_enabled.set(on);
                                    ktui::Theme::set_global_pointer_reveal(on);
                                    save_settings_config(state);
                                })
                                .bind(state.animation_mode, [&state](ktui::RenderToggleSwitch& sw, int mode) {
                                    apply_motion_settings(mode, state.pointer_reveal_enabled.get());
                                    const bool forced_off = ktui::MotionSettings::is_pointer_reveal_forced_off();
                                    sw.set_disabled(forced_off);
                                    sw.set_checked(forced_off ? false : state.pointer_reveal_enabled.get(), false);
                                })
                        )
                })
        );

        return wrap_tab(std::move(cards));
    };

    auto build_viewer_tab = [&state, wrap_tab, make_combo_card, make_toggle_card]() -> ktui::WidgetPtr {
        std::vector<ktui::WidgetPtr> cards;

        cards.push_back(make_combo_card(
            "透明背景样式", "预览 PNG / WebP / SVG 等带透明通道图像时的底层背景",
            {
                ktui::ComboBoxItem("棋盘格"),
                ktui::ComboBoxItem("纯深色"),
                ktui::ComboBoxItem("纯浅色"),
                ktui::ComboBoxItem("跟随窗口透明")
            },
            state.transparent_bg_idx,
            [&state](int) {
                if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
            }));

        cards.push_back(make_combo_card(
            "滚轮默认行为", "滚动鼠标滚轮时的默认操作（按住 Ctrl 滚动可临时切换为另一种行为）",
            {
                ktui::ComboBoxItem("缩放图片"),
                ktui::ComboBoxItem("切换上一张 / 下一张")
            },
            state.wheel_behavior_idx,
            [&state](int) {
                if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
            }));

        cards.push_back(make_combo_card(
            "幻灯片播放间隔", "按 F5 启动幻灯片播放时，自动切换到下一张图片的间隔时间",
            {
                ktui::ComboBoxItem("2 秒"),
                ktui::ComboBoxItem("3 秒"),
                ktui::ComboBoxItem("5 秒"),
                ktui::ComboBoxItem("10 秒")
            },
            state.slideshow_interval_idx,
            [&state](int) {
                if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
            }));

        cards.push_back(make_toggle_card(
            "小图适应窗口放大", "在窗口模式下使用「适应窗口」时，允许将小于视口的位图放大铺满",
            state.upscale_small_images,
            [&state](bool) {
                if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
            }));

        cards.push_back(make_toggle_card(
            "目录循环浏览", "浏览到当前文件夹的首张或末张图片时，自动循环跳转至另一端",
            state.loop_navigation,
            [&state](bool) {
                if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
            }));

        cards.push_back(make_combo_card(
            "目录排序方式", "控制同一文件夹内图片与缩略图胶片条的排列依据",
            {
                ktui::ComboBoxItem("文件名（自然排序）"),
                ktui::ComboBoxItem("修改时间"),
                ktui::ComboBoxItem("文件大小")
            },
            state.folder_sort_by,
            [&state](int) {
                if (state.on_folder_sort_changed) state.on_folder_sort_changed();
            }));

        cards.push_back(make_combo_card(
            "目录排序方向", "选择升序（A→Z / 旧→新 / 小→大）或降序排列",
            {
                ktui::ComboBoxItem("降序"),
                ktui::ComboBoxItem("升序")
            },
            state.folder_sort_asc,
            [&state](int) {
                if (state.on_folder_sort_changed) state.on_folder_sort_changed();
            }));

        cards.push_back(make_combo_card(
            "缩略图胶片条模式", "自动隐藏：鼠标靠近边缘延迟滑入，离开缓冲收起且不占空间；常驻停靠：固定占边不遮挡图片（快捷键 T 开关）",
            {
                ktui::ComboBoxItem("自动隐藏（悬浮）"),
                ktui::ComboBoxItem("常驻停靠（固定）"),
                ktui::ComboBoxItem("隐藏")
            },
            state.filmstrip_mode_idx,
            [&state](int idx) {
                if (idx == 0 || idx == 1) state.last_active_filmstrip_mode = idx;
                if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
            }));

        cards.push_back(make_combo_card(
            "缩略图胶片条位置", "选择缩略图胶片条停靠的边缘方向（上 / 下 / 左 / 右）",
            {
                ktui::ComboBoxItem("底部（横向）"),
                ktui::ComboBoxItem("顶部（横向）"),
                ktui::ComboBoxItem("左侧（竖向）"),
                ktui::ComboBoxItem("右侧（竖向）")
            },
            state.filmstrip_position_idx,
            [&state](int) {
                if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
            }));

        cards.push_back(make_toggle_card(
            "窗口置顶", "使 KPhoto 始终保持在其他普通窗口最前方",
            state.always_on_top,
            [&state](bool on) {
                if (state.window) {
                    state.window->set_always_on_top(on);
                    state.window->request_redraw();
                }
                if (state.on_chrome_sync) state.on_chrome_sync();
            }));

        if (state.file_assoc_status_text.get().empty()) {
            state.file_assoc_status_text.set(query_file_association_status().detail);
        }

        cards.push_back(
            ktui::SettingsExpander("默认打开方式与文件关联")
                .description("将 KPhoto 注册为当前用户的系统图片打开方式（无需管理员权限，支持 Windows / Linux / macOS）")
                .expanded(true)
                .items({
                    ktui::SettingsCard("当前关联状态")
                        .description("点击下方按钮注册后，即可在系统「默认应用」或右键「打开方式」中选择 KPhoto")
                        .child(
                            ktui::Text(state.file_assoc_status_text.get())
                                .font_size(12.5f)
                                .role(ktui::TextRole::Secondary)
                                .bind(state.file_assoc_status_text, [](ktui::RenderText& t, const std::string& s) {
                                    t.set_text(s);
                                })
                        ),
                    ktui::SettingsCard("注册图片文件关联")
                        .description("将全部 43 种支持的图片与纹理格式（JPEG/PNG/APNG/WebP/HEIC/AVIF/TIFF/GIF/BMP/SVG/SVGZ/ICO/PSD/HDR/TGA/DDS/KTX2/PCX/WBMP/PNM/QOI 与相机 RAW）注册到当前用户配置")
                        .child(
                            ktui::Button("注册关联")
                                .variant(ktui::ButtonVariant::Accent)
                                .on_click([&state]() {
                                    const auto res = register_file_associations();
                                    state.file_assoc_status_text.set(res.message);
                                    if (state.window) state.window->request_redraw();
                                })
                        ),
                    ktui::SettingsCard("系统默认应用设置")
                        .description("打开操作系统「默认应用」页面，将 KPhoto 一键设为默认图片查看器")
                        .child(
                            ktui::Button("打开系统设置")
                                .variant(ktui::ButtonVariant::Standard)
                                .on_click([&state]() {
                                    if (!open_system_default_apps_settings()) {
                                        state.file_assoc_status_text.set("无法自动打开系统默认应用设置，请在系统设置中手动选择 KPhoto");
                                        if (state.window) state.window->request_redraw();
                                    }
                                })
                        ),
                    ktui::SettingsCard("移除文件关联")
                        .description("清理 KPhoto 写入当前用户的注册表项或桌面入口文件")
                        .child(
                            ktui::Button("取消注册")
                                .variant(ktui::ButtonVariant::Standard)
                                .on_click([&state]() {
                                    const auto res = unregister_file_associations();
                                    state.file_assoc_status_text.set(res.message);
                                    if (state.window) state.window->request_redraw();
                                })
                        )
                })
        );

        cards.push_back(
            ktui::SettingsCard("恢复默认设置")
                .description("将主题、字体、界面密度与浏览行为全部恢复为出厂默认值")
                .child(
                    ktui::Button("恢复默认设置")
                        .variant(ktui::ButtonVariant::Standard)
                        .on_click([&state]() {
                            reset_default_settings(state);
                        })
                )
        );

        return wrap_tab(std::move(cards));
    };

    auto build_about_tab = [&state]() -> ktui::WidgetPtr {
        const bool hw_active = state.window && state.window->is_hardware_accelerated();
        const std::string render_mode_text = hw_active
            ? "DirectX 12 硬件加速"
            : "纯 CPU 软光栅（Pure-GDI 16×16 脏瓦片光栅器，零 D3D12 依赖）";

        auto make_info_row = [](const std::string& label, const std::string& value) -> ktui::WidgetPtr {
            return ktui::HStack {
                ktui::Box {
                    ktui::Text(label)
                        .font_size(13.0f)
                        .role(ktui::TextRole::Secondary)
                }
                .width(120.0f),
                ktui::Expanded {
                    ktui::TextBlock(value)
                        .font_size(13.0f)
                        .overflow(ktui::TextOverflow::Wrap)
                        .selectable(true)
                }
            }
            .align_items(ktui::AlignItems::FlexStart)
            .spacing(12.0f);
        };

        return ktui::ScrollView {
            ktui::Box {
                ktui::VStack {
                    // 头部标识与版本
                    ktui::VStack {
                        ktui::HStack {
                            ktui::Text("KPhoto")
                                .font_size(26.0f)
                                .font_weight(ktui::FontWeight::SemiBold),
                            ktui::Text("v" KPHOTO_APP_VERSION)
                                .font_size(14.0f)
                                .role(ktui::TextRole::Secondary)
                        }
                        .align_items(ktui::AlignItems::Center)
                        .spacing(10.0f),
                        ktui::TextBlock("轻量、快速的现代照片查看器 — 基于 C++20 与 KerneTile / KTUI Fluent 2 打造")
                            .font_size(13.5f)
                            .role(ktui::TextRole::Secondary)
                            .overflow(ktui::TextOverflow::Wrap)
                    }
                    .align_items(ktui::AlignItems::Stretch)
                    .spacing(6.0f),

                    ktui::Divider(),

                    // 软件介绍
                    ktui::VStack {
                        ktui::Text("关于本应用")
                            .font_size(15.5f)
                            .font_weight(ktui::FontWeight::SemiBold),
                        ktui::TextBlock("KPhoto 致力于提供极致轻量、秒开且克制的照片浏览体验。采用无异常 / 无 RTTI 的 C++20 核心与异步后台解码，支持常见静态与动图格式、EXIF 拍摄信息查看、自然排序目录切换、平滑光标锚定缩放与无边框沉浸式全屏浏览。")
                            .font_size(13.0f)
                            .role(ktui::TextRole::Secondary)
                            .overflow(ktui::TextOverflow::Wrap)
                            .selectable(true)
                    }
                    .align_items(ktui::AlignItems::Stretch)
                    .spacing(8.0f),

                    ktui::Divider(),

                    // 运行环境与技术信息
                    ktui::VStack {
                        ktui::Text("运行环境与技术栈")
                            .font_size(15.5f)
                            .font_weight(ktui::FontWeight::SemiBold),
                        make_info_row("渲染模式", render_mode_text),
                        make_info_row("内置解码器", "JPEG / PNG / APNG / WebP / HEIC / AVIF / GIF / BMP / TIFF(多页) / PSD / HDR / TGA / DDS(BC1–BC7) / KTX2(ASTC/BCn) / PCX / WBMP / PNM / QOI / ICO / SVG / SVGZ / RAW 与 skcms ICC"),
                        make_info_row("界面与渲染框架", "KerneTile & KTUI（Fluent 2 / Mica）"),
                        make_info_row("配置文件路径", state.config_path.empty() ? default_settings_config_path() : state.config_path)
                    }
                    .align_items(ktui::AlignItems::Stretch)
                    .spacing(8.0f),

                    ktui::Divider(),

                    // 开源仓库与问题反馈
                    ktui::VStack {
                        ktui::Text("开源与反馈")
                            .font_size(15.5f)
                            .font_weight(ktui::FontWeight::SemiBold),
                        ktui::TextBlock("如果你遇到图像解码异常、渲染问题或有新功能建议，欢迎在 GitHub 仓库提交 Issue 或参与讨论。")
                            .font_size(13.0f)
                            .role(ktui::TextRole::Secondary)
                            .overflow(ktui::TextOverflow::Wrap),
                        ktui::HStack {
                            ktui::HyperlinkButton("UI 框架 (KerneTile)", "https://github.com/Laster-dev/KerneTile")
                                .svg_path(icons::kPathExplorer)
                                .image_size(14.0f)
                                .font_size(13.0f)
                        }
                        .align_items(ktui::AlignItems::Center)
                        .spacing(12.0f)
                    }
                    .align_items(ktui::AlignItems::Stretch)
                    .spacing(8.0f)
                }
                .align_items(ktui::AlignItems::Stretch)
                .spacing(16.0f)
            }
            .padding(18.0f, 24.0f)
        }.reserve_scrollbar_space(true).feather(true, 12.0f);
    };

    return ktui::Box {
        ktui::Pivot {
            ktui::PivotItem("外观与性能"),
            ktui::PivotItem("浏览与行为"),
            ktui::PivotItem("关于")
        }
        .selected_index(state.settings_pivot_idx.get())
        .font_size(14.5f)
        .item_spacing(6.0f)
        .show_divider(true)
        .on_change([&state](int idx) {
            state.settings_pivot_idx.set(idx);
            save_settings_config(state);
        })
        .bind_two_way(state.settings_pivot_idx)
        .content_builder([build_appearance_tab, build_viewer_tab, build_about_tab](int idx) -> ktui::WidgetPtr {
            switch (idx) {
                case 0: return build_appearance_tab();
                case 1: return build_viewer_tab();
                case 2: return build_about_tab();
                default: return build_appearance_tab();
            }
        })
    }
    .padding(8.0f, 12.0f, 0.0f, 12.0f);
}

} // namespace kphoto
