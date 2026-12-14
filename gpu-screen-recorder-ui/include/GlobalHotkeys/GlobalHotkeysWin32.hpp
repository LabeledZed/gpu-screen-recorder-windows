#pragma once

#include "GlobalHotkeys.hpp"
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace gsr {
    class GlobalHotkeysWin32 : public GlobalHotkeys {
    public:
        enum class GrabMode {
            ALL,
            VIRTUAL,
            NO_GRAB
        };

        GlobalHotkeysWin32(GrabMode grab_mode = GrabMode::ALL);
        ~GlobalHotkeysWin32() override;

        bool start();
        bool bind_key_press(Hotkey hotkey, const std::string &id, GlobalHotkeyCallback callback) override;
        void unbind_key_press(const std::string &id) override;
        void unbind_all_keys() override;
        void poll_events() override;
    private:
        struct Binding {
            Hotkey hotkey;
            std::string id;
            GlobalHotkeyCallback callback;
        };

        void hook_thread_func();
        bool on_key_event(uint32_t vk, uint32_t scancode, bool extended, bool injected, bool pressed);
        void sync_registered_hotkeys();
        void unregister_all_registered_hotkeys();
        void post_sync_registered_hotkeys();
        static GlobalHotkeysWin32 *instance;

        GrabMode grab_mode = GrabMode::ALL;
        std::mutex mutex;
        std::vector<Binding> bindings;
        std::vector<std::string> triggered_ids;
        std::vector<int> registered_hotkey_ids;
        uint32_t held_modifiers = 0;
        std::array<bool, 256> key_down{};
        std::array<bool, 256> swallowed_key_down{};

        std::thread hook_thread;
        std::atomic<bool> running{false};
        std::atomic<uint32_t> hook_thread_id{0};
        std::mutex ready_mutex;
        std::condition_variable ready_cv;
        bool hook_ready = false;
    };
}
