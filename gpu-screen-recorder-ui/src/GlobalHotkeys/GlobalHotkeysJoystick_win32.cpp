#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include <cstring>

#include "../../include/GlobalHotkeys/GlobalHotkeysJoystick.hpp"
#include <mglpp/system/Clock.hpp>

namespace gsr {

typedef DWORD (WINAPI *PFN_XInputGetState)(DWORD, XINPUT_STATE*);

static PFN_XInputGetState load_xinput_get_state(HMODULE *out_mod) {
    const wchar_t *dlls[] = { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" };
    for(const wchar_t *dll : dlls) {
        HMODULE mod = LoadLibraryW(dll);
        if(mod) {
            /* Try ordinal 100 (XInputGetStateEx) first so Xbox Guide button (0x0400) is also reported! */
            auto fn = (PFN_XInputGetState)(void*)GetProcAddress(mod, (LPCSTR)100);
            if(!fn)
                fn = (PFN_XInputGetState)(void*)GetProcAddress(mod, "XInputGetState");
            if(fn) {
                *out_mod = mod;
                return fn;
            }
            FreeLibrary(mod);
        }
    }
    *out_mod = nullptr;
    return nullptr;
}

static uint32_t xinput_state_to_mask(const XINPUT_STATE &st) {
    uint32_t mask = 0;
    WORD b = st.Gamepad.wButtons;
    if(b & 0x0400)                    mask |= controller_button_mask(ControllerButton::GUIDE);
    if(b & XINPUT_GAMEPAD_START)      mask |= controller_button_mask(ControllerButton::MENU);
    if(b & XINPUT_GAMEPAD_BACK)       mask |= controller_button_mask(ControllerButton::VIEW);
    if(b & XINPUT_GAMEPAD_A)          mask |= controller_button_mask(ControllerButton::A);
    if(b & XINPUT_GAMEPAD_B)          mask |= controller_button_mask(ControllerButton::B);
    if(b & XINPUT_GAMEPAD_X)          mask |= controller_button_mask(ControllerButton::X);
    if(b & XINPUT_GAMEPAD_Y)          mask |= controller_button_mask(ControllerButton::Y);
    if(b & XINPUT_GAMEPAD_LEFT_SHOULDER)  mask |= controller_button_mask(ControllerButton::LEFT_BUMPER);
    if(b & XINPUT_GAMEPAD_RIGHT_SHOULDER) mask |= controller_button_mask(ControllerButton::RIGHT_BUMPER);
    if(b & XINPUT_GAMEPAD_LEFT_THUMB)     mask |= controller_button_mask(ControllerButton::LEFT_STICK);
    if(b & XINPUT_GAMEPAD_RIGHT_THUMB)    mask |= controller_button_mask(ControllerButton::RIGHT_STICK);
    if(b & XINPUT_GAMEPAD_DPAD_UP)        mask |= controller_button_mask(ControllerButton::DPAD_UP);
    if(b & XINPUT_GAMEPAD_DPAD_DOWN)      mask |= controller_button_mask(ControllerButton::DPAD_DOWN);
    if(b & XINPUT_GAMEPAD_DPAD_LEFT)      mask |= controller_button_mask(ControllerButton::DPAD_LEFT);
    if(b & XINPUT_GAMEPAD_DPAD_RIGHT)     mask |= controller_button_mask(ControllerButton::DPAD_RIGHT);
    if(st.Gamepad.bLeftTrigger > 128)     mask |= controller_button_mask(ControllerButton::LEFT_TRIGGER);
    if(st.Gamepad.bRightTrigger > 128)    mask |= controller_button_mask(ControllerButton::RIGHT_TRIGGER);
    return mask;
}

GlobalHotkeysJoystick::~GlobalHotkeysJoystick() {
    running = false;
    if(read_thread.joinable())
        read_thread.join();
}

bool GlobalHotkeysJoystick::start() {
    if(running) return true;
    running = true;
    read_thread = std::thread(&GlobalHotkeysJoystick::poll_thread_func, this);
    return true;
}

void GlobalHotkeysJoystick::poll_thread_func() {
    HMODULE xinput_mod = nullptr;
    PFN_XInputGetState fn_get_state = load_xinput_get_state(&xinput_mod);
    if(!fn_get_state) {
        running = false;
        return;
    }

    mgl::Clock clk;
    uint32_t prev_masks[XUSER_MAX_COUNT] = { 0, 0, 0, 0 };
    bool connected[XUSER_MAX_COUNT] = { false, false, false, false };

    while(running) {
        double now = clk.get_elapsed_time_seconds();
        for(DWORD idx = 0; idx < XUSER_MAX_COUNT; ++idx) {
            XINPUT_STATE st;
            memset(&st, 0, sizeof(st));
            DWORD res = fn_get_state(idx, &st);
            if(res == ERROR_SUCCESS) {
                connected[idx] = true;
                uint32_t mask = xinput_state_to_mask(st);
                uint32_t diff = mask ^ prev_masks[idx];
                if(diff != 0) {
                    std::lock_guard<std::mutex> lock(matcher_mutex);
                    for(int bi = 0; bi < (int)ControllerButton::COUNT; ++bi) {
                        uint32_t bit = controller_button_mask((ControllerButton)bi);
                        if(diff & bit) {
                            matcher.on_button((int)idx, (ControllerButton)bi, (mask & bit) != 0, now, triggered_actions);
                        }
                    }
                    if(matcher.is_capturing() || capture_result.type == ControllerCaptureResultType::NONE) {
                        auto cap = matcher.take_capture_result();
                        if(cap.type != ControllerCaptureResultType::NONE)
                            capture_result = cap;
                    }
                }
                prev_masks[idx] = mask;
            } else if(connected[idx]) {
                connected[idx] = false;
                prev_masks[idx] = 0;
                std::lock_guard<std::mutex> lock(matcher_mutex);
                matcher.on_device_removed((int)idx);
            }
        }

        {
            std::lock_guard<std::mutex> lock(matcher_mutex);
            matcher.update(now, triggered_actions);
        }

        Sleep(16);
    }

    if(xinput_mod)
        FreeLibrary(xinput_mod);
}

void GlobalHotkeysJoystick::unbind_all_keys() {
    bound_actions_by_id.clear();
}

bool GlobalHotkeysJoystick::bind_action(const std::string &id, GlobalHotkeyCallback callback) {
    bound_actions_by_id[id] = std::move(callback);
    return true;
}

void GlobalHotkeysJoystick::set_bindings(std::vector<ControllerHotkeyBinding> bindings) {
    std::lock_guard<std::mutex> lock(matcher_mutex);
    matcher.set_bindings(std::move(bindings));
}

void GlobalHotkeysJoystick::poll_events() {
    std::vector<std::string> actions;
    {
        std::lock_guard<std::mutex> lock(matcher_mutex);
        actions.swap(triggered_actions);
    }
    for(const auto &id : actions) {
        auto it = bound_actions_by_id.find(id);
        if(it != bound_actions_by_id.end() && it->second)
            it->second(id);
    }
}

void GlobalHotkeysJoystick::start_capture() {
    std::lock_guard<std::mutex> lock(matcher_mutex);
    capture_result = {};
    matcher.start_capture();
}

void GlobalHotkeysJoystick::stop_capture() {
    std::lock_guard<std::mutex> lock(matcher_mutex);
    matcher.stop_capture();
}

uint32_t GlobalHotkeysJoystick::get_capture_buttons() {
    std::lock_guard<std::mutex> lock(matcher_mutex);
    return matcher.get_capture_buttons();
}

ControllerCaptureResult GlobalHotkeysJoystick::take_capture_result() {
    std::lock_guard<std::mutex> lock(matcher_mutex);
    ControllerCaptureResult r = capture_result;
    if(r.type == ControllerCaptureResultType::NONE)
        r = matcher.take_capture_result();
    capture_result = {};
    return r;
}

} // namespace gsr

#endif /* _WIN32 */
