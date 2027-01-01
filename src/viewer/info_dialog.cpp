#include "viewer/info_dialog.hpp"

#include <cstdio>
#include <vector>

namespace kphoto {

std::string format_file_size(uint64_t bytes) {
    char buf[48];
    if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

std::string format_image_info_text(const DecodedImage* img, const std::string& full_path) {
    if (!img || !img->ok()) return {};
    std::string out;
    auto add_line = [&](const char* label, const std::string& value) {
        if (value.empty()) return;
        out += label;
        out += ": ";
        out += value;
        out += "\n";
    };

    add_line("文件名称", img->file_name);
    std::string fmt = image_format_name(img->format);
    if (!img->codec_name.empty()) {
        fmt += " (" + img->codec_name + ")";
    }
    add_line("图像格式", fmt);

    char dim_buf[64];
    std::snprintf(dim_buf, sizeof(dim_buf), "%u × %u px", img->original_width, img->original_height);
    add_line("分辨率", dim_buf);
    add_line("文件大小", format_file_size(img->file_size_bytes));

    if (img->is_animated()) {
        add_line("动画帧数", std::to_string(img->frame_count()) + " 帧");
    }
    if (img->is_multipage()) {
        add_line("当前页码",
                 "第 " + std::to_string(img->current_page + 1) + " / " + std::to_string(img->page_count()) + " 页");
    }
    if (!img->icc_profile_name.empty()) {
        std::string icc_text = img->icc_profile_name;
        if (img->icc_applied) icc_text += " → sRGB";
        add_line("色彩配置", icc_text);
    }
    add_line("文件路径", full_path);

    if (img->exif.present) {
        out += "\n[EXIF 拍摄信息]\n";
        if (!img->exif.make.empty() || !img->exif.model.empty()) {
            std::string cam = img->exif.model;
            if (!img->exif.make.empty() && cam.find(img->exif.make) == std::string::npos) {
                cam = img->exif.make + (cam.empty() ? "" : (" " + cam));
            }
            add_line("相机型号", cam);
        }
        add_line("拍摄时间", img->exif.date_time);
        add_line("焦距", img->exif.focal_length);
        add_line("光圈", img->exif.f_number);
        add_line("快门速度", img->exif.exposure_time);
        if (img->exif.iso > 0) add_line("ISO", std::to_string(img->exif.iso));
        add_line("处理软件", img->exif.software);
    }
    return out;
}

ktui::WidgetPtr build_info_dialog_content(const DecodedImage* img, const std::string& full_path) {
    auto make_row = [](const std::string& label, const std::string& value) -> ktui::WidgetPtr {
        return ktui::HStack {
            ktui::Box {
                ktui::Text(label)
                    .font_size(13.0f)
                    .color(ktui::ThemeContext::current().colors.text_secondary)
            }
            .width(72.0f),
            ktui::Expanded {
                ktui::Text(value)
                    .font_size(13.0f)
                    .color(ktui::ThemeContext::current().colors.text_primary)
            }
        }
        .align_items(ktui::AlignItems::FlexStart)
        .spacing(8.0f);
    };

    std::vector<ktui::WidgetPtr> rows;
    if (!img) {
        rows.push_back(
            ktui::Text("当前尚未打开图片。打开图片后，此处将显示格式、分辨率、文件大小及 EXIF 拍摄参数。")
                .font_size(13.0f)
                .color(ktui::ThemeContext::current().colors.text_secondary)
        );
    } else if (!img->ok()) {
        rows.push_back(
            ktui::Text(std::string("加载失败：") + img->error_message)
                .font_size(13.0f)
                .color(ktui::ThemeContext::current().colors.text_secondary)
        );
    } else {
        rows.push_back(make_row("文件名称", img->file_name));

        std::string fmt = image_format_name(img->format);
        if (!img->codec_name.empty()) {
            fmt += " (" + img->codec_name + ")";
        }
        rows.push_back(make_row("图像格式", fmt));

        char dim_buf[64];
        std::snprintf(dim_buf, sizeof(dim_buf), "%u × %u px", img->original_width, img->original_height);
        rows.push_back(make_row("分辨率", dim_buf));
        rows.push_back(make_row("文件大小", format_file_size(img->file_size_bytes)));

        if (img->is_animated()) {
            rows.push_back(make_row("动画帧数", std::to_string(img->frame_count()) + " 帧"));
        }
        if (img->is_multipage()) {
            rows.push_back(make_row("当前页码",
                "第 " + std::to_string(img->current_page + 1) + " / " + std::to_string(img->page_count()) + " 页"));
        }
        if (!img->icc_profile_name.empty()) {
            std::string icc_text = img->icc_profile_name;
            if (img->icc_applied) {
                icc_text += " → sRGB";
            }
            rows.push_back(make_row("色彩配置", icc_text));
        }
        if (!full_path.empty()) {
            rows.push_back(make_row("文件路径", full_path));
        }

        if (img->exif.present) {
            rows.push_back(
                ktui::Box {
                    ktui::Text("EXIF 拍摄信息")
                        .font_size(13.0f)
                        .font_weight(ktui::FontWeight::SemiBold)
                        .color(ktui::ThemeContext::current().colors.text_primary)
                }
                .padding(8.0f, 0.0f, 2.0f, 0.0f)
            );
            if (!img->exif.make.empty() || !img->exif.model.empty()) {
                std::string cam = img->exif.model;
                if (!img->exif.make.empty() && cam.find(img->exif.make) == std::string::npos) {
                    cam = img->exif.make + (cam.empty() ? "" : (" " + cam));
                }
                rows.push_back(make_row("相机型号", cam));
            }
            if (!img->exif.date_time.empty()) rows.push_back(make_row("拍摄时间", img->exif.date_time));
            if (!img->exif.focal_length.empty()) rows.push_back(make_row("焦距", img->exif.focal_length));
            if (!img->exif.f_number.empty()) rows.push_back(make_row("光圈", img->exif.f_number));
            if (!img->exif.exposure_time.empty()) rows.push_back(make_row("快门速度", img->exif.exposure_time));
            if (img->exif.iso > 0) rows.push_back(make_row("ISO", std::to_string(img->exif.iso)));
            if (!img->exif.software.empty()) rows.push_back(make_row("处理软件", img->exif.software));
        }
    }

    return ktui::VStack(std::move(rows))
        .align_items(ktui::AlignItems::Stretch)
        .spacing(8.0f);
}

} // namespace kphoto
