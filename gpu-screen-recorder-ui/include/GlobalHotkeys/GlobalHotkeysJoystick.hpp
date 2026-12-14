#pragma once

#include "GlobalHotkeys.hpp"
#include "ControllerHotkeys.hpp"
#include "../Hotplug.hpp"
#include <unordered_map>
#include <thread>
#include <vector> // std::vector
#include <mutex>
#include <condition_variable>
#include <atomic>

namespace gsr {
    static constexpr int max_js_poll_fd = 16;

    class GlobalHotkeysJoystick : public GlobalHotkeys {
        class GlobalHotkeysJoystickHotplugDelegate;
    public:
        GlobalHotkeysJoystick() = default;
        GlobalHotkeysJoystick(const GlobalHotkeysJoystick&) = delete;
        GlobalHotkeysJoystick& operator=(const GlobalHotkeysJoystick&) = delete;
        ~GlobalHotkeysJoystick() override;

        bool start();
        void unbind_all_keys() override;
        // The action ids are the ids set with |set_bindings|
        bool bind_action(const std::string &id, GlobalHotkeyCallback callback) override;
        // Sets which buttons trigger which action (by action id)
        void set_bindings(std::vector<ControllerHotkeyBinding> bindings);
        void poll_events() override;

        // While capturing no actions are triggered. Capturing stops automatically when a hotkey has been captured.
        void start_capture();
        void stop_capture();
        // The buttons of the hotkey that is currently being captured
        uint32_t get_capture_buttons();
        ControllerCaptureResult take_capture_result();
    private:
        void poll_thread_func();
        std::unordered_map<std::string, GlobalHotkeyCallback> bound_actions_by_id;
        std::mutex matcher_mutex;
        ControllerHotkeyMatcher matcher;
        std::vector<std::string> triggered_actions;
        ControllerCaptureResult capture_result;
        std::thread read_thread;
        std::atomic<bool> running{false};
    };
}
