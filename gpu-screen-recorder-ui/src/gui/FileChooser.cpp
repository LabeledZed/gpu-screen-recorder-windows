#include "../../include/gui/FileChooser.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/Utils.hpp"
#include "../../include/Theme.hpp"

#include <mglpp/graphics/Sprite.hpp>
#include <mglpp/window/Window.hpp>
#include <mglpp/window/Event.hpp>
#include <mglpp/system/FloatRect.hpp>

#include <limits.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../../include/Win32Compat.hpp"
#include <errno.h>
#include <string.h>
#include <algorithm>

namespace gsr {
    static const float spacing_between_current_directory_and_content = 0.015f;
    static const float folder_width_scale = 0.055f;
    static const float content_padding_top_scale = 0.03f;
    static const float content_padding_bottom_scale = 0.03f;
    static const float content_padding_left_scale = 0.027f;
    static const float content_padding_right_scale = 0.027f;
    static const float content_margin_left_scale = 0.005f;
    static const float content_margin_right_scale = 0.005f;
    static const float folder_text_spacing_scale = 0.005f;

    FileChooserBody::FileChooserBody(FileChooser *file_chooser, mgl::vec2f size) :
        file_chooser(file_chooser), size(size), inner_size(size) {}

    bool FileChooserBody::on_event(mgl::Event &event, mgl::Window&, mgl::vec2f) {
        if(!visible)
            return true;

        if(event.type == mgl::Event::MouseButtonPressed && event.mouse_button.button == mgl::Mouse::Left) {
            if(double_click_timer.get_elapsed_time_seconds() <= get_theme().double_click_timeout_seconds) {
                ++times_clicked_within_timer;
            } else {
                times_clicked_within_timer = 1;
            }
            double_click_timer.restart();

            const int prev_selected_item = selected_item;
            selected_item = mouse_over_item;
            const bool item_changed = selected_item != prev_selected_item;
            if(item_changed)
                times_clicked_within_timer = 1;

            if(selected_item != -1 && times_clicked_within_timer > 0 && times_clicked_within_timer % 2 == 0) {
                file_chooser->open_subdirectory(folders[selected_item].text.get_string());
            }
        }
        return true;
    }

    void FileChooserBody::draw(mgl::Window &window, mgl::vec2f offset) {
        mouse_over_item = -1;

        if(!visible)
            return;

        const mgl::Scissor scissor = window.get_scissor();

        const mgl::vec2f draw_pos = position + offset;
        const mgl::vec2f mouse_pos = window.get_mouse_position().to_vec2f();

        const int content_padding_top = content_padding_top_scale * get_theme().scale_height;
        const int content_padding_bottom = content_padding_bottom_scale * get_theme().scale_height;
        const int content_padding_left = content_padding_left_scale * get_theme().scale_height;
        const int content_padding_right = content_padding_right_scale * get_theme().scale_height;

        const float folder_width = (int)(folder_width_scale * get_theme().scale_height);
        const float width_per_item_after = content_padding_right + folder_width + content_padding_left;
        const int num_columns = std::max(1, (int)(size.x / width_per_item_after));
        const float row_start_x = draw_pos.x + content_padding_left;
        mgl::vec2f folder_pos(row_start_x, draw_pos.y + content_padding_top);
        bool end_is_newline = false;

        for(int i = 0; i < (int)folders.size(); ++i) {
            auto &folder = folders[i];

            mgl::Sprite folder_sprite(&get_theme().folder_texture);
            folder_sprite.set_width((int)folder_width);
            folder_sprite.set_position((folder_pos - mgl::vec2f(0.0f, folder_sprite.get_size().y * 0.3f)).floor());

            const mgl::vec2f item_pos = folder_pos - mgl::vec2f(content_padding_left, content_padding_top);
            const mgl::vec2f item_size = folder_sprite.get_size() + mgl::vec2f(content_padding_left + content_padding_right, content_padding_top + content_padding_bottom);
            if(i == selected_item) {
                draw_rectangle(window, item_pos, item_size, get_color_theme().tint_color);
            }

            if(!has_parent_with_selected_child_widget() && mouse_over_item == -1 &&
                mouse_pos.x >= scissor.position.x && mouse_pos.x <= scissor.position.x + scissor.size.x &&
                mouse_pos.y >= scissor.position.y && mouse_pos.y <= scissor.position.y + scissor.size.y &&
                mgl::FloatRect(item_pos, item_size).contains(mouse_pos))
            {
                // mgl::Rectangle selected_item_background(item_size.floor());
                // selected_item_background.set_position(item_pos.floor());
                // selected_item_background.set_color(mgl::Color(20, 20, 20, 150));
                // window.draw(selected_item_background);
                const float border_scale = 0.0015f;
                draw_rectangle_outline(window, item_pos.floor(), item_size.floor(), get_color_theme().tint_color, border_scale * get_theme().scale_height);
                mouse_over_item = i;
            }

            if(item_pos.y + item_size.y >= scissor.position.y && item_pos.y < scissor.position.y + scissor.size.y) {
                window.draw(folder_sprite);

                // TODO: Dont allow text to go further left/right than item_pos (on the left side) and item_pos + item_size (on the right side).
                folder.text.set_wrap_width(item_size.x);
                folder.text.set_max_rows(2);
                folder.text.set_position((folder_sprite.get_position() + mgl::vec2f(folder_sprite.get_size().x * 0.5f - folder.text.get_bounds().size.x * 0.5f, folder_sprite.get_size().y + folder_text_spacing_scale * get_theme().scale_height)).floor());
                window.draw(folder.text);
            }

            folder_pos.x += width_per_item_after;
            if((i + 1) % num_columns == 0) {
                folder_pos.x = row_start_x;
                folder_pos.y += content_padding_bottom + folder_sprite.get_size().y + content_padding_top;
                if(i == (int)folders.size() - 1)
                    end_is_newline = true;
            }
        }

        if(!end_is_newline)
            folder_pos.y += content_padding_bottom + folder_width;

        inner_size = mgl::vec2f(size.x, folder_pos.y - draw_pos.y);
    }

    void FileChooserBody::set_current_directory(std::string_view directory) {
        folders.clear();
        selected_item = -1;
        mouse_over_item = -1;

        std::string dir_str(directory);
        for(char &c : dir_str) if(c == '\\') c = '/';
        while(dir_str.size() > 1 && dir_str.back() == '/') {
            if(dir_str.size() == 3 && dir_str[1] == ':')
                break;
            dir_str.pop_back();
        }

        if(dir_str == "/" || dir_str.empty()) {
            DWORD drives = GetLogicalDrives();
            for(int i = 0; i < 26; ++i) {
                if(drives & (1u << i)) {
                    char drv[4] = { (char)('A' + i), ':', '\0', '\0' };
                    folders.push_back({mgl::Text(drv, get_theme().body_font_desc.c_str()), 0});
                }
            }
            return;
        }

        std::string pattern = dir_str;
        if(pattern.back() != '/') pattern.push_back('/');
        pattern.push_back('*');
        std::wstring wpat = win32_utf8_to_wide(pattern);

        WIN32_FIND_DATAW fd;
        HANDLE hf = FindFirstFileW(wpat.c_str(), &fd);
        if(hf == INVALID_HANDLE_VALUE)
            return;

        do {
            if(!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                continue;
            if(fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))
                continue;
            if(wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                continue;

            std::string name = win32_wide_to_utf8(fd.cFileName);
            if(name.empty() || name[0] == '.')
                continue;

            ULARGE_INTEGER ull;
            ull.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            ull.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            int64_t secs = (int64_t)((ull.QuadPart - 116444736000000000ULL) / 10000000ULL);
            folders.push_back({mgl::Text(name.c_str(), get_theme().body_font_desc.c_str()), (time_t)secs});
        } while(FindNextFileW(hf, &fd));
        FindClose(hf);

        std::sort(folders.begin(), folders.end(), [](const Folder &folder_a, const Folder &folder_b) {
            return folder_a.last_modified_seconds > folder_b.last_modified_seconds;
        });
    }

    mgl::vec2f FileChooserBody::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        return size;
    }

    mgl::vec2f FileChooserBody::get_inner_size() {
        if(!visible)
            return {0.0f, 0.0f};

        return inner_size;
    }

    void FileChooserBody::set_size(mgl::vec2f size) {
        this->size = size;
    }

    FileChooser::FileChooser(std::string_view start_directory, mgl::vec2f size) :
        size(size),
        navigation_bar(start_directory, size.x),
        scrollable_page(size)
    {
        navigation_bar.parent_widget = this;
        navigation_bar.on_navigate_up = [this]() {
            open_parent_directory();
        };

        auto file_chooser_body = std::make_unique<FileChooserBody>(this, size);
        file_chooser_body_ptr = file_chooser_body.get();
        scrollable_page.add_widget(std::move(file_chooser_body));
        set_current_directory(start_directory);
    }

    bool FileChooser::on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return true;

        if(!navigation_bar.on_event(event, window, position + offset))
            return false;

        return scrollable_page.on_event(event, window, offset);
    }

    void FileChooser::draw(mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return;

        const mgl::vec2f draw_pos_start = position + offset;
        mgl::vec2f draw_pos = draw_pos_start;
        draw_pos += mgl::vec2f(0.0f, navigation_bar.get_size().y + spacing_between_current_directory_and_content * get_theme().scale_height);
        const mgl::vec2f body_size = mgl::vec2f(size.x, size.y - (draw_pos.y - draw_pos_start.y)).floor();
        scrollable_page.set_size(body_size);
        file_chooser_body_ptr->set_size(scrollable_page.get_inner_size());

        draw_rectangle(window, draw_pos, scrollable_page.get_inner_size(), mgl::Color(0, 0, 0, 120));

        navigation_bar.set_width(file_chooser_body_ptr->get_size().x);
        navigation_bar.draw(window, draw_pos_start);

        scrollable_page.draw(window, draw_pos.floor());
    }

    mgl::vec2f FileChooser::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        return size;
    }

    void FileChooser::set_size(mgl::vec2f size) {
        this->size = size;
    }

    void FileChooser::set_current_directory(std::string_view directory) {
        navigation_bar.set_text(directory);
        file_chooser_body_ptr->set_current_directory(directory);
        scrollable_page.reset_scroll();
    }

    void FileChooser::open_subdirectory(std::string_view name) {
        char filepath[PATH_MAX];
        const std::string_view current_dir = navigation_bar.get_text();
        if(current_dir == "/" || current_dir.empty()) {
            snprintf(filepath, sizeof(filepath), "%.*s/", (int)name.size(), name.data());
        } else if(!current_dir.empty() && (current_dir.back() == '/' || current_dir.back() == '\\')) {
            snprintf(filepath, sizeof(filepath), "%.*s%.*s", (int)current_dir.size(), current_dir.data(), (int)name.size(), name.data());
        } else {
            snprintf(filepath, sizeof(filepath), "%.*s/%.*s", (int)current_dir.size(), current_dir.data(), (int)name.size(), name.data());
        }
        set_current_directory(filepath);
    }

    void FileChooser::open_parent_directory() {
        std::string_view cur = navigation_bar.get_text();
        if(cur.size() == 3 && cur[1] == ':' && (cur[2] == '/' || cur[2] == '\\')) {
            set_current_directory("/");
            return;
        }
        set_current_directory(get_parent_directory(navigation_bar.get_text()).c_str());
    }

    std::string_view FileChooser::get_current_directory() const {
        return navigation_bar.get_text();
    }
}
