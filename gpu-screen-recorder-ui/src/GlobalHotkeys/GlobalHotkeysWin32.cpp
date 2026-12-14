#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>

#include "../../include/GlobalHotkeys/GlobalHotkeysWin32.hpp"

extern "C" {
#include <mgl/window/key.h>
#include <mgl/window/win32.h>
}

namespace gsr {

GlobalHotkeysWin32 *GlobalHotkeysWin32::instance = nullptr;

/* Helper bridge so LL hook can invoke private on_key_event cleanly */
struct GlobalHotkeysWin32HookBridge {
    static LRESULT CALLBACK proc(int nCode, WPARAM wParam, LPARAM lParam);
};

} // namespace gsr

/* Redefine GlobalHotkeysWin32 hook cleanly with static pointer */
#include <cstdio>

namespace gsr {

static GlobalHotkeysWin32 *g_hotkeys_inst = nullptr;
static std::mutex g_hotkeys_inst_mutex;
static std::function<bool(uint32_t, uint32_t, bool, bool, bool)> g_hotkeys_dispatch;

#ifndef LLKHF_LOWER_IL_INJECTED
#define LLKHF_LOWER_IL_INJECTED 0x00000002
#endif

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

#ifndef VK_NONAME
#define VK_NONAME 0xFC
#endif

static constexpr UINT WM_GSR_SYNC_HOTKEYS = WM_APP + 1;
static constexpr ULONG_PTR GSR_MASK_KEY_EXTRA_INFO = 0x4753524Du; /* 'GSRM' */

static void send_menu_mask_key() {
    /* Inject a harmless unassigned key (0xE8) tagged with GSR_MASK_KEY_EXTRA_INFO so Windows
     * suppresses Alt menu-bar activation, Win Start-menu activation, and Alt+Shift layout switch
     * when a grabbed hotkey is released. */
    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = 0xE8;
    inputs[0].ki.dwExtraInfo = GSR_MASK_KEY_EXTRA_INFO;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = 0xE8;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[1].ki.dwExtraInfo = GSR_MASK_KEY_EXTRA_INFO;
    SendInput(2, inputs, sizeof(INPUT));
}

static uint32_t win32_vk_from_hotkey(const Hotkey &hk) {
    for(uint32_t vk = 0x08; vk <= 0xFE; ++vk) {
        if(vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
           vk == VK_LWIN || vk == VK_RWIN)
            continue;
        int evdev = 0;
        mgl_key k = mgl_key_from_win32_vk(vk, 0, false, &evdev);
        if(k == MGL_KEY_UNKNOWN)
            continue;
        uint64_t ks = mgl_key_to_x11_keysym(k);
        if((hk.key != 0 && hk.key == (uint32_t)ks) || (hk.keycode != 0 && hk.keycode == (uint32_t)evdev))
            return vk;
    }
    return 0;
}

static UINT win32_register_mods_from_hotkey_mods(uint32_t mods) {
    UINT out = MOD_NOREPEAT;
    if(mods & (HOTKEY_MOD_LALT | HOTKEY_MOD_RALT))     out |= MOD_ALT;
    if(mods & (HOTKEY_MOD_LCTRL | HOTKEY_MOD_RCTRL))   out |= MOD_CONTROL;
    if(mods & (HOTKEY_MOD_LSHIFT | HOTKEY_MOD_RSHIFT)) out |= MOD_SHIFT;
    if(mods & (HOTKEY_MOD_LSUPER | HOTKEY_MOD_RSUPER)) out |= MOD_WIN;
    return out;
}

static LRESULT CALLBACK gsr_ll_kbd_hook_cb(int nCode, WPARAM wParam, LPARAM lParam) {
    if(nCode == HC_ACTION) {
        const KBDLLHOOKSTRUCT *kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if(kb->dwExtraInfo == GSR_MASK_KEY_EXTRA_INFO)
            return CallNextHookEx(nullptr, nCode, wParam, lParam);
        bool pressed = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        bool released = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        if((pressed || released) && g_hotkeys_dispatch) {
            bool extended = (kb->flags & LLKHF_EXTENDED) != 0;
            bool injected = (kb->flags & (LLKHF_INJECTED | LLKHF_LOWER_IL_INJECTED)) != 0;
            if(g_hotkeys_dispatch((uint32_t)kb->vkCode, (uint32_t)kb->scanCode, extended, injected, pressed))
                return 1;
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

GlobalHotkeysWin32::GlobalHotkeysWin32(GrabMode grab_mode) : grab_mode(grab_mode) {
    start();
}

GlobalHotkeysWin32::~GlobalHotkeysWin32() {
    {
        std::unique_lock<std::mutex> lk(ready_mutex);
        ready_cv.wait(lk, [this] { return hook_ready || !hook_thread.joinable(); });
    }
    running = false;
    const uint32_t tid = hook_thread_id.load();
    if(tid != 0)
        PostThreadMessageW(tid, WM_QUIT, 0, 0);
    if(hook_thread.joinable())
        hook_thread.join();

    std::lock_guard<std::mutex> lock(g_hotkeys_inst_mutex);
    if(g_hotkeys_inst == this) {
        g_hotkeys_inst = nullptr;
        g_hotkeys_dispatch = nullptr;
    }
}

bool GlobalHotkeysWin32::start() {
    if(running) return true;
    {
        std::lock_guard<std::mutex> lock(g_hotkeys_inst_mutex);
        g_hotkeys_inst = this;
        g_hotkeys_dispatch = [this](uint32_t vk, uint32_t sc, bool ext, bool injected, bool pressed) -> bool {
            return this->on_key_event(vk, sc, ext, injected, pressed);
        };
    }
    {
        std::lock_guard<std::mutex> lk(ready_mutex);
        hook_ready = false;
    }
    running = true;
    hook_thread = std::thread(&GlobalHotkeysWin32::hook_thread_func, this);
    return true;
}

void GlobalHotkeysWin32::hook_thread_func() {
    /* Force creation of the thread message queue before publishing thread ID so PostThreadMessageW(WM_QUIT) cannot race */
    MSG tmp_msg;
    PeekMessageW(&tmp_msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);

    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, gsr_ll_kbd_hook_cb, GetModuleHandleW(nullptr), 0);
    if(!hook) {
        fprintf(stderr, "Warning: GlobalHotkeysWin32: SetWindowsHookExW failed (%lu)\n", (unsigned long)GetLastError());
        running = false;
        {
            std::lock_guard<std::mutex> lk(ready_mutex);
            hook_ready = true;
        }
        ready_cv.notify_all();
        return;
    }

    hook_thread_id.store(GetCurrentThreadId());
    {
        std::lock_guard<std::mutex> lk(ready_mutex);
        hook_ready = true;
    }
    ready_cv.notify_all();

    sync_registered_hotkeys();

    MSG msg;
    while(running && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if(msg.message == WM_GSR_SYNC_HOTKEYS) {
            sync_registered_hotkeys();
            continue;
        }
        if(msg.message == WM_HOTKEY) {
            /* Already handled and swallowed by WH_KEYBOARD_LL; ignore to avoid double-triggering */
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    unregister_all_registered_hotkeys();
    UnhookWindowsHookEx(hook);
    hook_thread_id.store(0);
}

void GlobalHotkeysWin32::unregister_all_registered_hotkeys() {
    for(int id : registered_hotkey_ids)
        UnregisterHotKey(nullptr, id);
    registered_hotkey_ids.clear();
}

void GlobalHotkeysWin32::sync_registered_hotkeys() {
    unregister_all_registered_hotkeys();
    if(grab_mode != GrabMode::ALL)
        return;

    std::vector<Hotkey> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex);
        snapshot.reserve(bindings.size());
        for(const auto &b : bindings)
            snapshot.push_back(b.hotkey);
    }

    int next_id = 1;
    for(const Hotkey &hk : snapshot) {
        const uint32_t vk = win32_vk_from_hotkey(hk);
        if(vk == 0)
            continue;
        /* Avoid globally stealing bare Escape when no modifiers are used */
        if(vk == VK_ESCAPE && hk.modifiers == 0)
            continue;
        const UINT fs_mods = win32_register_mods_from_hotkey_mods(hk.modifiers);
        if(RegisterHotKey(nullptr, next_id, fs_mods, vk)) {
            registered_hotkey_ids.push_back(next_id);
            ++next_id;
        }
    }
}

void GlobalHotkeysWin32::post_sync_registered_hotkeys() {
    const uint32_t tid = hook_thread_id.load();
    if(tid != 0)
        PostThreadMessageW(tid, WM_GSR_SYNC_HOTKEYS, 0, 0);
}

static uint32_t mgl_key_to_hotkey_mod(mgl_key k) {
    switch(k) {
        case MGL_KEY_LSHIFT:   return HOTKEY_MOD_LSHIFT;
        case MGL_KEY_RSHIFT:   return HOTKEY_MOD_RSHIFT;
        case MGL_KEY_LCONTROL: return HOTKEY_MOD_LCTRL;
        case MGL_KEY_RCONTROL: return HOTKEY_MOD_RCTRL;
        case MGL_KEY_LALT:     return HOTKEY_MOD_LALT;
        case MGL_KEY_RALT:     return HOTKEY_MOD_RALT;
        case MGL_KEY_LSYSTEM:  return HOTKEY_MOD_LSUPER;
        case MGL_KEY_RSYSTEM:  return HOTKEY_MOD_RSUPER;
        default:               return 0;
    }
}

bool GlobalHotkeysWin32::on_key_event(uint32_t vk, uint32_t scancode, bool extended, bool injected, bool pressed) {
    int evdev = 0;
    mgl_key key = mgl_key_from_win32_vk(vk, scancode, extended, &evdev);
    uint32_t mod_bit = mgl_key_to_hotkey_mod(key);

    bool should_grab = false;
    bool need_menu_mask = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if(vk < key_down.size()) {
            if(pressed) {
                if(key_down[vk])
                    return swallowed_key_down[vk]; /* Ignore key-hold auto-repeat; keep swallowing if initial press was grabbed */
                key_down[vk] = true;
            } else {
                key_down[vk] = false;
                if(swallowed_key_down[vk]) {
                    swallowed_key_down[vk] = false;
                    return true; /* Consume matching key-up of a grabbed hotkey */
                }
            }
        }

        /* Never grab/swallow modifier keys so OS modifier state stays consistent */
        if(mod_bit != 0) {
            if(pressed) held_modifiers |= mod_bit;
            else held_modifiers &= ~mod_bit;
            return false;
        }

        if(!pressed || key == MGL_KEY_UNKNOWN)
            return false;

        uint64_t keysym = mgl_key_to_x11_keysym(key);
        /* Refresh held modifiers from GetAsyncKeyState as safety net against stuck modifiers.
         * For software-injected key batches (SendInput), OR in hook-tracked held_modifiers in case
         * GetAsyncKeyState hasn't observed the injected modifier yet. */
        uint32_t async_mods = 0;
        if(GetAsyncKeyState(VK_LSHIFT) & 0x8000)   async_mods |= HOTKEY_MOD_LSHIFT;
        if(GetAsyncKeyState(VK_RSHIFT) & 0x8000)   async_mods |= HOTKEY_MOD_RSHIFT;
        if(GetAsyncKeyState(VK_LCONTROL) & 0x8000) async_mods |= HOTKEY_MOD_LCTRL;
        if(GetAsyncKeyState(VK_RCONTROL) & 0x8000) async_mods |= HOTKEY_MOD_RCTRL;
        if(GetAsyncKeyState(VK_LMENU) & 0x8000)    async_mods |= HOTKEY_MOD_LALT;
        if(GetAsyncKeyState(VK_RMENU) & 0x8000)    async_mods |= HOTKEY_MOD_RALT;
        if(GetAsyncKeyState(VK_LWIN) & 0x8000)     async_mods |= HOTKEY_MOD_LSUPER;
        if(GetAsyncKeyState(VK_RWIN) & 0x8000)     async_mods |= HOTKEY_MOD_RSUPER;
        uint32_t cur_mods = injected ? (async_mods | held_modifiers) : async_mods;
        if(!injected)
            held_modifiers = async_mods;

        bool matched_any = false;
        for(const auto &b : bindings) {
            if(b.hotkey.modifiers != cur_mods)
                continue;
            bool match = false;
            if(b.hotkey.key != 0 && b.hotkey.key == (uint32_t)keysym)
                match = true;
            else if(b.hotkey.keycode != 0 && b.hotkey.keycode == (uint32_t)evdev)
                match = true;
            if(match) {
                triggered_ids.push_back(b.id);
                matched_any = true;
            }
        }

        if(matched_any) {
            switch(grab_mode) {
                case GrabMode::ALL:     should_grab = true; break;
                case GrabMode::VIRTUAL: should_grab = injected; break;
                case GrabMode::NO_GRAB: should_grab = false; break;
            }
            if(should_grab) {
                if(vk < swallowed_key_down.size())
                    swallowed_key_down[vk] = true;
                need_menu_mask = (cur_mods & (HOTKEY_MOD_LALT | HOTKEY_MOD_RALT | HOTKEY_MOD_LSUPER | HOTKEY_MOD_RSUPER)) != 0;
            }
        }
    }

    if(should_grab) {
        if(need_menu_mask)
            send_menu_mask_key();
        return true;
    }
    return false;
}

bool GlobalHotkeysWin32::bind_key_press(Hotkey hotkey, const std::string &id, GlobalHotkeyCallback callback) {
    if(hotkey.key == 0 && hotkey.keycode == 0)
        return false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        bool updated = false;
        for(auto &b : bindings) {
            if(b.id == id) {
                b.hotkey = hotkey;
                b.callback = std::move(callback);
                updated = true;
                break;
            }
        }
        if(!updated)
            bindings.push_back({ hotkey, id, std::move(callback) });
    }
    post_sync_registered_hotkeys();
    return true;
}

void GlobalHotkeysWin32::unbind_key_press(const std::string &id) {
    {
        std::lock_guard<std::mutex> lock(mutex);
        bindings.erase(std::remove_if(bindings.begin(), bindings.end(), [&](const Binding &b) {
            return b.id == id;
        }), bindings.end());
    }
    post_sync_registered_hotkeys();
}

void GlobalHotkeysWin32::unbind_all_keys() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        bindings.clear();
        swallowed_key_down.fill(false);
    }
    post_sync_registered_hotkeys();
}

void GlobalHotkeysWin32::poll_events() {
    std::vector<std::pair<std::string, GlobalHotkeyCallback>> to_fire;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if(triggered_ids.empty())
            return;
        for(const auto &id : triggered_ids) {
            for(const auto &b : bindings) {
                if(b.id == id && b.callback) {
                    to_fire.emplace_back(id, b.callback);
                    break;
                }
            }
        }
        triggered_ids.clear();
    }
    for(auto &item : to_fire)
        item.second(item.first);
}

} // namespace gsr

#endif /* _WIN32 */
