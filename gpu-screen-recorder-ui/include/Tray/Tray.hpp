#pragma once

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <stdint.h>

namespace gsr {
    class TraySni;
    class TrayXEmbed;
    class TrayWin32;

    enum class TrayIcon {
        IDLE,
        RECORDING,
        PAUSED
    };

    enum class TrayAction {
        SHOW_UI,
        HIDE_UI,
        QUIT
    };

    struct TrayMenuItem {
        int32_t id;
        const char *label;
        TrayAction action;
    };

    using TrayMenuItems = std::array<TrayMenuItem, 2>;
    TrayMenuItems get_tray_menu_items(bool ui_visible);

    struct TrayPixmap {
        int32_t width = 0;
        int32_t height = 0;
        std::vector<unsigned char> argb_data;
    };

    class Tray {
    public:
        Tray();
        Tray(const Tray&) = delete;
        Tray& operator=(const Tray&) = delete;
        ~Tray();

        void init(const std::string &resources_path, bool enabled);
        void poll();
        void set_icon(TrayIcon icon);
        void set_enabled(bool enabled);
        void set_ui_visible(bool visible);

        std::function<void()> on_show_ui;
        std::function<void()> on_hide_ui;
        std::function<void()> on_quit;
    private:
        void update_backend();
        void run_action(TrayAction action);
        const TrayPixmap* get_current_pixmap() const;
    private:
        std::unique_ptr<TrayWin32> win32_tray;
        bool enabled = false;
        bool ui_visible = false;
        TrayPixmap pixmaps[3];
        TrayIcon icon = TrayIcon::IDLE;
    };
}
