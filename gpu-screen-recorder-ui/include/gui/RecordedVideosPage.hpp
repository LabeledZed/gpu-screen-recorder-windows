#pragma once

#include "StaticPage.hpp"
#include "VideoEditorContext.hpp"
#include "../RecordedVideoList.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace gsr {
    class PageStack;
    class ScrollablePage;
    class GsrPage;
    class RecordedVideoGrid;
    class RadioButton;
    class NavigationBar;
    class List;
    class Label;

    class RecordedVideosPage : public StaticPage {
    public:
        RecordedVideosPage(PageStack *page_stack, VideoEditorContext video_editor_context);
        RecordedVideosPage(const RecordedVideosPage&) = delete;
        RecordedVideosPage& operator=(const RecordedVideosPage&) = delete;

        void update() override;
        void on_window_resized() override;
    private:
        enum class Tab {
            ALL,
            GAMES,
            OTHER
        };

        static Tab tab_from_id(std::string_view id);
        static RecordedVideoSortOrder sort_order_from_id(std::string_view id);

        std::unique_ptr<Widget> create_content(PageStack *page_stack);
        std::unique_ptr<Widget> create_header();
        std::unique_ptr<RadioButton> create_tabs();
        std::unique_ptr<Widget> create_sort_order_selection();
        std::unique_ptr<ScrollablePage> create_video_grid(PageStack *page_stack);

        void on_videos_changed();
        void change_sort_order(RecordedVideoSortOrder new_sort_order);
        void select_tab(Tab new_tab);
        void open_game(const std::string &game_title);
        void close_game();

        void show_current_view();
        bool set_video_grid_items();
        bool is_video_in_view(const RecordedVideo &video) const;
        const char* get_no_videos_text() const;
        mgl::vec2f get_video_grid_page_size();
    private:
        VideoEditorContext video_editor_context;
        GsrPage *content_page_ptr = nullptr;
        mgl::vec2f content_size;
        RecordedVideoList video_list;

        Tab tab = Tab::ALL;
        RecordedVideoSortOrder sort_order = RecordedVideoSortOrder::DATE_RECORDED;
        std::string open_game_title;
        std::array<int, 3> tab_scroll_y{};

        List *content_list_ptr = nullptr;
        NavigationBar *navigation_bar_ptr = nullptr;
        ScrollablePage *scrollable_page_ptr = nullptr;
        RecordedVideoGrid *video_grid_ptr = nullptr;
        Label *no_videos_label_ptr = nullptr;
    };
}
