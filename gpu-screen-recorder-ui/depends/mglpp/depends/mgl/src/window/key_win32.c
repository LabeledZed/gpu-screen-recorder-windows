#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>
#include <stdint.h>

#include "../../include/mgl/window/key.h"
#include "../../include/mgl/window/win32.h"

/* Standard X11 keysym values (portable numeric constants) */
#define MGL_XK_VoidSymbol  0xffffff
#define MGL_XK_BackSpace   0xff08
#define MGL_XK_Tab         0xff09
#define MGL_XK_Return      0xff0d
#define MGL_XK_Pause       0xff13
#define MGL_XK_Scroll_Lock 0xff14
#define MGL_XK_Escape      0xff1b
#define MGL_XK_Delete      0xffff
#define MGL_XK_Home        0xff50
#define MGL_XK_Left        0xff51
#define MGL_XK_Up          0xff52
#define MGL_XK_Right       0xff53
#define MGL_XK_Down        0xff54
#define MGL_XK_Page_Up     0xff55
#define MGL_XK_Page_Down   0xff56
#define MGL_XK_End         0xff57
#define MGL_XK_Print       0xff61
#define MGL_XK_Insert      0xff63
#define MGL_XK_KP_Enter    0xff8d
#define MGL_XK_KP_Multiply 0xffaa
#define MGL_XK_KP_Add      0xffab
#define MGL_XK_KP_Subtract 0xffad
#define MGL_XK_KP_Delete   0xff9f
#define MGL_XK_KP_Divide   0xffaf
#define MGL_XK_KP_0        0xffb0
#define MGL_XK_F1          0xffbe
#define MGL_XK_Shift_L     0xffe1
#define MGL_XK_Shift_R     0xffe2
#define MGL_XK_Control_L   0xffe3
#define MGL_XK_Control_R   0xffe4
#define MGL_XK_Caps_Lock   0xffe5
#define MGL_XK_Alt_L       0xffe9
#define MGL_XK_Alt_R       0xffea
#define MGL_XK_Super_L     0xffeb
#define MGL_XK_Super_R     0xffec
#define MGL_XK_dead_acute  0xfe51

#define MGL_XF86XK_AudioLowerVolume 0x1008ff11
#define MGL_XF86XK_AudioMute        0x1008ff12
#define MGL_XF86XK_AudioRaiseVolume 0x1008ff13
#define MGL_XF86XK_AudioPlay        0x1008ff14
#define MGL_XF86XK_AudioStop        0x1008ff15
#define MGL_XF86XK_AudioPrev        0x1008ff16
#define MGL_XF86XK_AudioNext        0x1008ff17
#define MGL_XF86XK_AudioPause       0x1008ff31
#define MGL_XF86XK_AudioRewind      0x1008ff3e
#define MGL_XF86XK_AudioForward     0x1008ff97

const char* mgl_key_to_string(mgl_key key) {
    switch(key) {
        case MGL_KEY_UNKNOWN:            return "";
        case MGL_KEY_A:                  return "A";
        case MGL_KEY_B:                  return "B";
        case MGL_KEY_C:                  return "C";
        case MGL_KEY_D:                  return "D";
        case MGL_KEY_E:                  return "E";
        case MGL_KEY_F:                  return "F";
        case MGL_KEY_G:                  return "G";
        case MGL_KEY_H:                  return "H";
        case MGL_KEY_I:                  return "I";
        case MGL_KEY_J:                  return "J";
        case MGL_KEY_K:                  return "K";
        case MGL_KEY_L:                  return "L";
        case MGL_KEY_M:                  return "M";
        case MGL_KEY_N:                  return "N";
        case MGL_KEY_O:                  return "O";
        case MGL_KEY_P:                  return "P";
        case MGL_KEY_Q:                  return "Q";
        case MGL_KEY_R:                  return "R";
        case MGL_KEY_S:                  return "S";
        case MGL_KEY_T:                  return "T";
        case MGL_KEY_U:                  return "U";
        case MGL_KEY_V:                  return "V";
        case MGL_KEY_W:                  return "W";
        case MGL_KEY_X:                  return "X";
        case MGL_KEY_Y:                  return "Y";
        case MGL_KEY_Z:                  return "Z";
        case MGL_KEY_NUM0:               return "0";
        case MGL_KEY_NUM1:               return "1";
        case MGL_KEY_NUM2:               return "2";
        case MGL_KEY_NUM3:               return "3";
        case MGL_KEY_NUM4:               return "4";
        case MGL_KEY_NUM5:               return "5";
        case MGL_KEY_NUM6:               return "6";
        case MGL_KEY_NUM7:               return "7";
        case MGL_KEY_NUM8:               return "8";
        case MGL_KEY_NUM9:               return "9";
        case MGL_KEY_ESCAPE:             return "Escape";
        case MGL_KEY_LCONTROL:           return "Left Ctrl";
        case MGL_KEY_LSHIFT:             return "Left Shift";
        case MGL_KEY_LALT:               return "Left Alt";
        case MGL_KEY_LSYSTEM:            return "Left System";
        case MGL_KEY_RCONTROL:           return "Right Ctrl";
        case MGL_KEY_RSHIFT:             return "Right Shift";
        case MGL_KEY_RALT:               return "Right Alt";
        case MGL_KEY_RSYSTEM:            return "Right System";
        case MGL_KEY_MENU:               return "Menu";
        case MGL_KEY_LBRACKET:           return "[";
        case MGL_KEY_RBRACKET:           return "]";
        case MGL_KEY_SEMICOLON:          return ";";
        case MGL_KEY_COMMA:              return ",";
        case MGL_KEY_PERIOD:             return ".";
        case MGL_KEY_QUOTE:              return "'";
        case MGL_KEY_SLASH:              return "/";
        case MGL_KEY_BACKSLASH:          return "\\";
        case MGL_KEY_TILDE:              return "~";
        case MGL_KEY_EQUAL:              return "=";
        case MGL_KEY_HYPHEN:             return "-";
        case MGL_KEY_SPACE:              return "Space";
        case MGL_KEY_ENTER:              return "Enter";
        case MGL_KEY_BACKSPACE:          return "Backspace";
        case MGL_KEY_TAB:                return "Tab";
        case MGL_KEY_PAGEUP:             return "PageUp";
        case MGL_KEY_PAGEDOWN:           return "PageDown";
        case MGL_KEY_END:                return "End";
        case MGL_KEY_HOME:               return "Home";
        case MGL_KEY_INSERT:             return "Insert";
        case MGL_KEY_DELETE:             return "Delete";
        case MGL_KEY_ADD:                return "Add";
        case MGL_KEY_SUBTRACT:           return "Subtract";
        case MGL_KEY_MULTIPLY:           return "Multiply";
        case MGL_KEY_DIVIDE:             return "Divide";
        case MGL_KEY_LEFT:               return "Left";
        case MGL_KEY_RIGHT:              return "Right";
        case MGL_KEY_UP:                 return "Up";
        case MGL_KEY_DOWN:               return "Down";
        case MGL_KEY_NUMPAD0:            return "Numpad0";
        case MGL_KEY_NUMPAD1:            return "Numpad1";
        case MGL_KEY_NUMPAD2:            return "Numpad2";
        case MGL_KEY_NUMPAD3:            return "Numpad3";
        case MGL_KEY_NUMPAD4:            return "Numpad4";
        case MGL_KEY_NUMPAD5:            return "Numpad5";
        case MGL_KEY_NUMPAD6:            return "Numpad6";
        case MGL_KEY_NUMPAD7:            return "Numpad7";
        case MGL_KEY_NUMPAD8:            return "Numpad8";
        case MGL_KEY_NUMPAD9:            return "Numpad9";
        case MGL_KEY_F1:                 return "F1";
        case MGL_KEY_F2:                 return "F2";
        case MGL_KEY_F3:                 return "F3";
        case MGL_KEY_F4:                 return "F4";
        case MGL_KEY_F5:                 return "F5";
        case MGL_KEY_F6:                 return "F6";
        case MGL_KEY_F7:                 return "F7";
        case MGL_KEY_F8:                 return "F8";
        case MGL_KEY_F9:                 return "F9";
        case MGL_KEY_F10:                return "F10";
        case MGL_KEY_F11:                return "F11";
        case MGL_KEY_F12:                return "F12";
        case MGL_KEY_F13:                return "F13";
        case MGL_KEY_F14:                return "F14";
        case MGL_KEY_F15:                return "F15";
        case MGL_KEY_PAUSE:              return "Pause";
        case MGL_KEY_PRINTSCREEN:        return "PrintScreen";
        case MGL_KEY_NUMPAD_ENTER:       return "Numpad enter";
        case MGL_KEY_AUDIO_LOWER_VOLUME: return "Audio Lower";
        case MGL_KEY_AUDIO_RAISE_VOLUME: return "Audio Raise";
        case MGL_KEY_AUDIO_PLAY:         return "Audio Play";
        case MGL_KEY_AUDIO_STOP:         return "Audio Stop";
        case MGL_KEY_AUDIO_PAUSE:        return "Audio Pause";
        case MGL_KEY_AUDIO_MUTE:         return "Audio Mute";
        case MGL_KEY_AUDIO_PREV:         return "Audio Prev";
        case MGL_KEY_AUDIO_NEXT:         return "Audio Next";
        case MGL_KEY_AUDIO_REWIND:       return "Audio Rewind";
        case MGL_KEY_AUDIO_FORWARD:      return "Audio Forward";
        case MGL_KEY_DEAD_ACUTE:         return "\xc2\xb4";
        case MGL_KEY_APOSTROPHE:         return "'";
        case MGL_KEY_F16:                return "F16";
        case MGL_KEY_F17:                return "F17";
        case MGL_KEY_F18:                return "F18";
        case MGL_KEY_F19:                return "F19";
        case MGL_KEY_F20:                return "F20";
        case MGL_KEY_F21:                return "F21";
        case MGL_KEY_F22:                return "F22";
        case MGL_KEY_F23:                return "F23";
        case MGL_KEY_F24:                return "F24";
        case MGL_KEY_EXCLAM:             return "!";
        case MGL_KEY_QUOTEDBL:           return "\"";
        case MGL_KEY_NUMBERSIGN:         return "#";
        case MGL_KEY_DOLLAR:             return "$";
        case MGL_KEY_PERCENT:            return "%";
        case MGL_KEY_AMPERSAND:          return "&";
        case MGL_KEY_PARENLEFT:          return "(";
        case MGL_KEY_PARENRIGHT:         return ")";
        case MGL_KEY_ASTERISK:           return "*";
        case MGL_KEY_PLUS:               return "+";
        case MGL_KEY_MINUS:              return "-";
        case MGL_KEY_COLON:              return ":";
        case MGL_KEY_LESS:               return "<";
        case MGL_KEY_GREATER:            return ">";
        case MGL_KEY_QUESTION:           return "?";
        case MGL_KEY_BRACKETLEFT:        return "[";
        case MGL_KEY_BRACKETRIGHT:       return "]";
        case MGL_KEY_ASCIICIRCUM:        return "^";
        case MGL_KEY_UNDERSCORE:         return "_";
        case MGL_KEY_GRAVE:              return "`";
        case MGL_KEY_NUMPAD_DIVIDE:      return "Numpad /";
        case MGL_KEY_NUMPAD_MULTIPLY:    return "Numpad *";
        case MGL_KEY_NUMPAD_SUBTRACT:    return "Numpad -";
        case MGL_KEY_NUMPAD_ADD:         return "Numpad +";
        case MGL_KEY_NUMPAD_DELETE:      return "Numpad .";
        case MGL_KEY_CAPS_LOCK:          return "Caps Lock";
        case MGL_KEY_SCROLL_LOCK:        return "Scroll Lock";
        case __MGL_NUM_KEYS__:           return "";
    }
    return "";
}

bool mgl_key_is_modifier(mgl_key key) {
    return key >= MGL_KEY_LCONTROL && key <= MGL_KEY_RSYSTEM;
}

uint64_t mgl_key_to_x11_keysym(mgl_key key) {
    if(key >= MGL_KEY_A && key <= MGL_KEY_Z)
        return 0x0041 + (uint64_t)(key - MGL_KEY_A);
    if(key >= MGL_KEY_NUM0 && key <= MGL_KEY_NUM9)
        return 0x0030 + (uint64_t)(key - MGL_KEY_NUM0);
    if(key >= MGL_KEY_NUMPAD0 && key <= MGL_KEY_NUMPAD9)
        return MGL_XK_KP_0 + (uint64_t)(key - MGL_KEY_NUMPAD0);
    if(key >= MGL_KEY_F1 && key <= MGL_KEY_F15)
        return MGL_XK_F1 + (uint64_t)(key - MGL_KEY_F1);
    if(key >= MGL_KEY_F16 && key <= MGL_KEY_F24)
        return (MGL_XK_F1 + 15) + (uint64_t)(key - MGL_KEY_F16);

    switch(key) {
        case MGL_KEY_SPACE:              return 0x0020;
        case MGL_KEY_BACKSPACE:          return MGL_XK_BackSpace;
        case MGL_KEY_TAB:                return MGL_XK_Tab;
        case MGL_KEY_ENTER:              return MGL_XK_Return;
        case MGL_KEY_ESCAPE:             return MGL_XK_Escape;
        case MGL_KEY_LCONTROL:           return MGL_XK_Control_L;
        case MGL_KEY_LSHIFT:             return MGL_XK_Shift_L;
        case MGL_KEY_LALT:               return MGL_XK_Alt_L;
        case MGL_KEY_LSYSTEM:            return MGL_XK_Super_L;
        case MGL_KEY_RCONTROL:           return MGL_XK_Control_R;
        case MGL_KEY_RSHIFT:             return MGL_XK_Shift_R;
        case MGL_KEY_RALT:               return MGL_XK_Alt_R;
        case MGL_KEY_RSYSTEM:            return MGL_XK_Super_R;
        case MGL_KEY_DELETE:             return MGL_XK_Delete;
        case MGL_KEY_HOME:               return MGL_XK_Home;
        case MGL_KEY_LEFT:               return MGL_XK_Left;
        case MGL_KEY_UP:                 return MGL_XK_Up;
        case MGL_KEY_RIGHT:              return MGL_XK_Right;
        case MGL_KEY_DOWN:               return MGL_XK_Down;
        case MGL_KEY_PAGEUP:             return MGL_XK_Page_Up;
        case MGL_KEY_PAGEDOWN:           return MGL_XK_Page_Down;
        case MGL_KEY_END:                return MGL_XK_End;
        case MGL_KEY_INSERT:             return MGL_XK_Insert;
        case MGL_KEY_PAUSE:              return MGL_XK_Pause;
        case MGL_KEY_PRINTSCREEN:        return MGL_XK_Print;
        case MGL_KEY_NUMPAD_ENTER:       return MGL_XK_KP_Enter;
        case MGL_KEY_AUDIO_LOWER_VOLUME: return MGL_XF86XK_AudioLowerVolume;
        case MGL_KEY_AUDIO_RAISE_VOLUME: return MGL_XF86XK_AudioRaiseVolume;
        case MGL_KEY_AUDIO_PLAY:         return MGL_XF86XK_AudioPlay;
        case MGL_KEY_AUDIO_STOP:         return MGL_XF86XK_AudioStop;
        case MGL_KEY_AUDIO_PAUSE:        return MGL_XF86XK_AudioPause;
        case MGL_KEY_AUDIO_MUTE:         return MGL_XF86XK_AudioMute;
        case MGL_KEY_AUDIO_PREV:         return MGL_XF86XK_AudioPrev;
        case MGL_KEY_AUDIO_NEXT:         return MGL_XF86XK_AudioNext;
        case MGL_KEY_AUDIO_REWIND:       return MGL_XF86XK_AudioRewind;
        case MGL_KEY_AUDIO_FORWARD:      return MGL_XF86XK_AudioForward;
        case MGL_KEY_DEAD_ACUTE:         return MGL_XK_dead_acute;
        case MGL_KEY_APOSTROPHE:         return 0x0027;
        case MGL_KEY_EXCLAM:             return 0x0021;
        case MGL_KEY_QUOTEDBL:           return 0x0022;
        case MGL_KEY_NUMBERSIGN:         return 0x0023;
        case MGL_KEY_DOLLAR:             return 0x0024;
        case MGL_KEY_PERCENT:            return 0x0025;
        case MGL_KEY_AMPERSAND:          return 0x0026;
        case MGL_KEY_PARENLEFT:          return 0x0028;
        case MGL_KEY_PARENRIGHT:         return 0x0029;
        case MGL_KEY_ASTERISK:           return 0x002a;
        case MGL_KEY_PLUS:               return 0x002b;
        case MGL_KEY_COMMA:              return 0x002c;
        case MGL_KEY_MINUS:              return 0x002d;
        case MGL_KEY_PERIOD:             return 0x002e;
        case MGL_KEY_SLASH:              return 0x002f;
        case MGL_KEY_COLON:              return 0x003a;
        case MGL_KEY_SEMICOLON:          return 0x003b;
        case MGL_KEY_LESS:               return 0x003c;
        case MGL_KEY_EQUAL:              return 0x003d;
        case MGL_KEY_GREATER:            return 0x003e;
        case MGL_KEY_QUESTION:           return 0x003f;
        case MGL_KEY_BRACKETLEFT:        return 0x005b;
        case MGL_KEY_BACKSLASH:          return 0x005c;
        case MGL_KEY_BRACKETRIGHT:       return 0x005d;
        case MGL_KEY_ASCIICIRCUM:        return 0x005e;
        case MGL_KEY_UNDERSCORE:         return 0x005f;
        case MGL_KEY_GRAVE:              return 0x0060;
        case MGL_KEY_NUMPAD_DIVIDE:      return MGL_XK_KP_Divide;
        case MGL_KEY_NUMPAD_MULTIPLY:    return MGL_XK_KP_Multiply;
        case MGL_KEY_NUMPAD_SUBTRACT:    return MGL_XK_KP_Subtract;
        case MGL_KEY_NUMPAD_ADD:         return MGL_XK_KP_Add;
        case MGL_KEY_NUMPAD_DELETE:      return MGL_XK_KP_Delete;
        case MGL_KEY_CAPS_LOCK:          return MGL_XK_Caps_Lock;
        case MGL_KEY_SCROLL_LOCK:        return MGL_XK_Scroll_Lock;
        default:                         return MGL_XK_VoidSymbol;
    }
}

/* Linux evdev keycodes (numeric constants matching linux/input-event-codes.h) */
typedef struct { uint32_t evdev; mgl_key key; } mgl_evdev_pair;
static const mgl_evdev_pair g_evdev_map[] = {
    { 1,   MGL_KEY_ESCAPE },
    { 2,   MGL_KEY_NUM1 },
    { 3,   MGL_KEY_NUM2 },
    { 4,   MGL_KEY_NUM3 },
    { 5,   MGL_KEY_NUM4 },
    { 6,   MGL_KEY_NUM5 },
    { 7,   MGL_KEY_NUM6 },
    { 8,   MGL_KEY_NUM7 },
    { 9,   MGL_KEY_NUM8 },
    { 10,  MGL_KEY_NUM9 },
    { 11,  MGL_KEY_NUM0 },
    { 12,  MGL_KEY_MINUS },
    { 13,  MGL_KEY_EQUAL },
    { 14,  MGL_KEY_BACKSPACE },
    { 15,  MGL_KEY_TAB },
    { 16,  MGL_KEY_Q },
    { 17,  MGL_KEY_W },
    { 18,  MGL_KEY_E },
    { 19,  MGL_KEY_R },
    { 20,  MGL_KEY_T },
    { 21,  MGL_KEY_Y },
    { 22,  MGL_KEY_U },
    { 23,  MGL_KEY_I },
    { 24,  MGL_KEY_O },
    { 25,  MGL_KEY_P },
    { 26,  MGL_KEY_BRACKETLEFT },
    { 27,  MGL_KEY_BRACKETRIGHT },
    { 28,  MGL_KEY_ENTER },
    { 29,  MGL_KEY_LCONTROL },
    { 30,  MGL_KEY_A },
    { 31,  MGL_KEY_S },
    { 32,  MGL_KEY_D },
    { 33,  MGL_KEY_F },
    { 34,  MGL_KEY_G },
    { 35,  MGL_KEY_H },
    { 36,  MGL_KEY_J },
    { 37,  MGL_KEY_K },
    { 38,  MGL_KEY_L },
    { 39,  MGL_KEY_SEMICOLON },
    { 40,  MGL_KEY_APOSTROPHE },
    { 41,  MGL_KEY_GRAVE },
    { 42,  MGL_KEY_LSHIFT },
    { 43,  MGL_KEY_BACKSLASH },
    { 44,  MGL_KEY_Z },
    { 45,  MGL_KEY_X },
    { 46,  MGL_KEY_C },
    { 47,  MGL_KEY_V },
    { 48,  MGL_KEY_B },
    { 49,  MGL_KEY_N },
    { 50,  MGL_KEY_M },
    { 51,  MGL_KEY_COMMA },
    { 52,  MGL_KEY_PERIOD },
    { 53,  MGL_KEY_SLASH },
    { 54,  MGL_KEY_RSHIFT },
    { 55,  MGL_KEY_NUMPAD_MULTIPLY },
    { 56,  MGL_KEY_LALT },
    { 57,  MGL_KEY_SPACE },
    { 58,  MGL_KEY_CAPS_LOCK },
    { 59,  MGL_KEY_F1 },
    { 60,  MGL_KEY_F2 },
    { 61,  MGL_KEY_F3 },
    { 62,  MGL_KEY_F4 },
    { 63,  MGL_KEY_F5 },
    { 64,  MGL_KEY_F6 },
    { 65,  MGL_KEY_F7 },
    { 66,  MGL_KEY_F8 },
    { 67,  MGL_KEY_F9 },
    { 68,  MGL_KEY_F10 },
    { 70,  MGL_KEY_SCROLL_LOCK },
    { 71,  MGL_KEY_NUMPAD7 },
    { 72,  MGL_KEY_NUMPAD8 },
    { 73,  MGL_KEY_NUMPAD9 },
    { 74,  MGL_KEY_NUMPAD_SUBTRACT },
    { 75,  MGL_KEY_NUMPAD4 },
    { 76,  MGL_KEY_NUMPAD5 },
    { 77,  MGL_KEY_NUMPAD6 },
    { 78,  MGL_KEY_NUMPAD_ADD },
    { 79,  MGL_KEY_NUMPAD1 },
    { 80,  MGL_KEY_NUMPAD2 },
    { 81,  MGL_KEY_NUMPAD3 },
    { 82,  MGL_KEY_NUMPAD0 },
    { 83,  MGL_KEY_NUMPAD_DELETE },
    { 87,  MGL_KEY_F11 },
    { 88,  MGL_KEY_F12 },
    { 96,  MGL_KEY_NUMPAD_ENTER },
    { 97,  MGL_KEY_RCONTROL },
    { 98,  MGL_KEY_NUMPAD_DIVIDE },
    { 99,  MGL_KEY_PRINTSCREEN },
    { 100, MGL_KEY_RALT },
    { 102, MGL_KEY_HOME },
    { 103, MGL_KEY_UP },
    { 104, MGL_KEY_PAGEUP },
    { 105, MGL_KEY_LEFT },
    { 106, MGL_KEY_RIGHT },
    { 107, MGL_KEY_END },
    { 108, MGL_KEY_DOWN },
    { 109, MGL_KEY_PAGEDOWN },
    { 110, MGL_KEY_INSERT },
    { 111, MGL_KEY_DELETE },
    { 113, MGL_KEY_AUDIO_MUTE },
    { 114, MGL_KEY_AUDIO_LOWER_VOLUME },
    { 115, MGL_KEY_AUDIO_RAISE_VOLUME },
    { 119, MGL_KEY_PAUSE },
    { 125, MGL_KEY_LSYSTEM },
    { 126, MGL_KEY_RSYSTEM },
    { 127, MGL_KEY_MENU },
    { 139, MGL_KEY_MENU },
    { 164, MGL_KEY_AUDIO_PLAY },
    { 166, MGL_KEY_AUDIO_STOP },
    { 165, MGL_KEY_AUDIO_PREV },
    { 163, MGL_KEY_AUDIO_NEXT },
    { 168, MGL_KEY_AUDIO_REWIND },
    { 201, MGL_KEY_AUDIO_PAUSE },
    { 208, MGL_KEY_AUDIO_FORWARD },
    { 183, MGL_KEY_F13 },
    { 184, MGL_KEY_F14 },
    { 185, MGL_KEY_F15 },
    { 186, MGL_KEY_F16 },
    { 187, MGL_KEY_F17 },
    { 188, MGL_KEY_F18 },
    { 189, MGL_KEY_F19 },
    { 190, MGL_KEY_F20 },
    { 191, MGL_KEY_F21 },
    { 192, MGL_KEY_F22 },
    { 193, MGL_KEY_F23 },
    { 194, MGL_KEY_F24 },
};

mgl_key mgl_key_from_evdev_keycode(uint32_t keycode) {
    if(keycode == 0)
        return MGL_KEY_UNKNOWN;
    for(size_t i = 0; i < sizeof(g_evdev_map) / sizeof(g_evdev_map[0]); ++i) {
        if(g_evdev_map[i].evdev == keycode)
            return g_evdev_map[i].key;
    }
    return MGL_KEY_UNKNOWN;
}

static int mgl_key_to_evdev(mgl_key key) {
    for(size_t i = 0; i < sizeof(g_evdev_map) / sizeof(g_evdev_map[0]); ++i) {
        if(g_evdev_map[i].key == key)
            return (int)g_evdev_map[i].evdev;
    }
    return 0;
}

mgl_key mgl_key_from_win32_vk(uint32_t vk, uint32_t scancode, bool extended, int *out_evdev) {
    mgl_key key = MGL_KEY_UNKNOWN;

    if(vk >= 'A' && vk <= 'Z') {
        key = (mgl_key)(MGL_KEY_A + (vk - 'A'));
    } else if(vk >= '0' && vk <= '9') {
        key = (mgl_key)(MGL_KEY_NUM0 + (vk - '0'));
    } else if(vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        key = (mgl_key)(MGL_KEY_NUMPAD0 + (vk - VK_NUMPAD0));
    } else if(vk >= VK_F1 && vk <= VK_F15) {
        key = (mgl_key)(MGL_KEY_F1 + (vk - VK_F1));
    } else if(vk >= VK_F16 && vk <= VK_F24) {
        key = (mgl_key)(MGL_KEY_F16 + (vk - VK_F16));
    } else {
        switch(vk) {
            case VK_SHIFT: {
                UINT mapped = MapVirtualKeyW(scancode, MAPVK_VSC_TO_VK_EX);
                key = (mapped == VK_RSHIFT) ? MGL_KEY_RSHIFT : MGL_KEY_LSHIFT;
                break;
            }
            case VK_LSHIFT:   key = MGL_KEY_LSHIFT; break;
            case VK_RSHIFT:   key = MGL_KEY_RSHIFT; break;
            case VK_CONTROL:  key = extended ? MGL_KEY_RCONTROL : MGL_KEY_LCONTROL; break;
            case VK_LCONTROL: key = MGL_KEY_LCONTROL; break;
            case VK_RCONTROL: key = MGL_KEY_RCONTROL; break;
            case VK_MENU:     key = extended ? MGL_KEY_RALT : MGL_KEY_LALT; break;
            case VK_LMENU:    key = MGL_KEY_LALT; break;
            case VK_RMENU:    key = MGL_KEY_RALT; break;
            case VK_LWIN:     key = MGL_KEY_LSYSTEM; break;
            case VK_RWIN:     key = MGL_KEY_RSYSTEM; break;
            case VK_APPS:     key = MGL_KEY_MENU; break;
            case VK_ESCAPE:   key = MGL_KEY_ESCAPE; break;
            case VK_SPACE:    key = MGL_KEY_SPACE; break;
            case VK_RETURN:   key = extended ? MGL_KEY_NUMPAD_ENTER : MGL_KEY_ENTER; break;
            case VK_BACK:     key = MGL_KEY_BACKSPACE; break;
            case VK_TAB:      key = MGL_KEY_TAB; break;
            case VK_PRIOR:    key = MGL_KEY_PAGEUP; break;
            case VK_NEXT:     key = MGL_KEY_PAGEDOWN; break;
            case VK_END:      key = MGL_KEY_END; break;
            case VK_HOME:     key = MGL_KEY_HOME; break;
            case VK_INSERT:   key = MGL_KEY_INSERT; break;
            case VK_DELETE:   key = MGL_KEY_DELETE; break;
            case VK_LEFT:     key = MGL_KEY_LEFT; break;
            case VK_RIGHT:    key = MGL_KEY_RIGHT; break;
            case VK_UP:       key = MGL_KEY_UP; break;
            case VK_DOWN:     key = MGL_KEY_DOWN; break;
            case VK_PAUSE:    key = MGL_KEY_PAUSE; break;
            case VK_SNAPSHOT: key = MGL_KEY_PRINTSCREEN; break;
            case VK_CAPITAL:  key = MGL_KEY_CAPS_LOCK; break;
            case VK_SCROLL:   key = MGL_KEY_SCROLL_LOCK; break;
            case VK_ADD:      key = MGL_KEY_NUMPAD_ADD; break;
            case VK_SUBTRACT: key = MGL_KEY_NUMPAD_SUBTRACT; break;
            case VK_MULTIPLY: key = MGL_KEY_NUMPAD_MULTIPLY; break;
            case VK_DIVIDE:   key = MGL_KEY_NUMPAD_DIVIDE; break;
            case VK_DECIMAL:  key = MGL_KEY_NUMPAD_DELETE; break;
            case VK_OEM_1:      key = MGL_KEY_SEMICOLON; break;
            case VK_OEM_PLUS:   key = MGL_KEY_EQUAL; break;
            case VK_OEM_COMMA:  key = MGL_KEY_COMMA; break;
            case VK_OEM_MINUS:  key = MGL_KEY_MINUS; break;
            case VK_OEM_PERIOD: key = MGL_KEY_PERIOD; break;
            case VK_OEM_2:      key = MGL_KEY_SLASH; break;
            case VK_OEM_3:      key = MGL_KEY_GRAVE; break;
            case VK_OEM_4:      key = MGL_KEY_BRACKETLEFT; break;
            case VK_OEM_5:      key = MGL_KEY_BACKSLASH; break;
            case VK_OEM_6:      key = MGL_KEY_BRACKETRIGHT; break;
            case VK_OEM_7:      key = MGL_KEY_APOSTROPHE; break;
            case VK_VOLUME_MUTE:       key = MGL_KEY_AUDIO_MUTE; break;
            case VK_VOLUME_DOWN:       key = MGL_KEY_AUDIO_LOWER_VOLUME; break;
            case VK_VOLUME_UP:         key = MGL_KEY_AUDIO_RAISE_VOLUME; break;
            case VK_MEDIA_NEXT_TRACK:  key = MGL_KEY_AUDIO_NEXT; break;
            case VK_MEDIA_PREV_TRACK:  key = MGL_KEY_AUDIO_PREV; break;
            case VK_MEDIA_STOP:        key = MGL_KEY_AUDIO_STOP; break;
            case VK_MEDIA_PLAY_PAUSE:  key = MGL_KEY_AUDIO_PLAY; break;
            default:                   key = MGL_KEY_UNKNOWN; break;
        }
    }

    if(out_evdev)
        *out_evdev = mgl_key_to_evdev(key);
    return key;
}

uint32_t mgl_key_to_win32_vk(mgl_key key) {
    if(key >= MGL_KEY_A && key <= MGL_KEY_Z)
        return 'A' + (uint32_t)(key - MGL_KEY_A);
    if(key >= MGL_KEY_NUM0 && key <= MGL_KEY_NUM9)
        return '0' + (uint32_t)(key - MGL_KEY_NUM0);
    if(key >= MGL_KEY_NUMPAD0 && key <= MGL_KEY_NUMPAD9)
        return VK_NUMPAD0 + (uint32_t)(key - MGL_KEY_NUMPAD0);
    if(key >= MGL_KEY_F1 && key <= MGL_KEY_F15)
        return VK_F1 + (uint32_t)(key - MGL_KEY_F1);
    if(key >= MGL_KEY_F16 && key <= MGL_KEY_F24)
        return VK_F16 + (uint32_t)(key - MGL_KEY_F16);

    switch(key) {
        case MGL_KEY_ESCAPE:             return VK_ESCAPE;
        case MGL_KEY_LCONTROL:           return VK_LCONTROL;
        case MGL_KEY_RCONTROL:           return VK_RCONTROL;
        case MGL_KEY_LSHIFT:             return VK_LSHIFT;
        case MGL_KEY_RSHIFT:             return VK_RSHIFT;
        case MGL_KEY_LALT:               return VK_LMENU;
        case MGL_KEY_RALT:               return VK_RMENU;
        case MGL_KEY_LSYSTEM:            return VK_LWIN;
        case MGL_KEY_RSYSTEM:            return VK_RWIN;
        case MGL_KEY_MENU:               return VK_APPS;
        case MGL_KEY_SPACE:              return VK_SPACE;
        case MGL_KEY_ENTER:
        case MGL_KEY_NUMPAD_ENTER:       return VK_RETURN;
        case MGL_KEY_BACKSPACE:          return VK_BACK;
        case MGL_KEY_TAB:                return VK_TAB;
        case MGL_KEY_PAGEUP:             return VK_PRIOR;
        case MGL_KEY_PAGEDOWN:           return VK_NEXT;
        case MGL_KEY_END:                return VK_END;
        case MGL_KEY_HOME:               return VK_HOME;
        case MGL_KEY_INSERT:             return VK_INSERT;
        case MGL_KEY_DELETE:             return VK_DELETE;
        case MGL_KEY_LEFT:               return VK_LEFT;
        case MGL_KEY_RIGHT:              return VK_RIGHT;
        case MGL_KEY_UP:                 return VK_UP;
        case MGL_KEY_DOWN:               return VK_DOWN;
        case MGL_KEY_PAUSE:              return VK_PAUSE;
        case MGL_KEY_PRINTSCREEN:        return VK_SNAPSHOT;
        case MGL_KEY_CAPS_LOCK:          return VK_CAPITAL;
        case MGL_KEY_SCROLL_LOCK:        return VK_SCROLL;
        case MGL_KEY_NUMPAD_ADD:
        case MGL_KEY_ADD:                return VK_ADD;
        case MGL_KEY_NUMPAD_SUBTRACT:
        case MGL_KEY_SUBTRACT:           return VK_SUBTRACT;
        case MGL_KEY_NUMPAD_MULTIPLY:
        case MGL_KEY_MULTIPLY:           return VK_MULTIPLY;
        case MGL_KEY_NUMPAD_DIVIDE:
        case MGL_KEY_DIVIDE:             return VK_DIVIDE;
        case MGL_KEY_NUMPAD_DELETE:      return VK_DECIMAL;
        case MGL_KEY_SEMICOLON:          return VK_OEM_1;
        case MGL_KEY_EQUAL:              return VK_OEM_PLUS;
        case MGL_KEY_COMMA:              return VK_OEM_COMMA;
        case MGL_KEY_MINUS:
        case MGL_KEY_HYPHEN:             return VK_OEM_MINUS;
        case MGL_KEY_PERIOD:             return VK_OEM_PERIOD;
        case MGL_KEY_SLASH:              return VK_OEM_2;
        case MGL_KEY_GRAVE:
        case MGL_KEY_TILDE:              return VK_OEM_3;
        case MGL_KEY_BRACKETLEFT:
        case MGL_KEY_LBRACKET:           return VK_OEM_4;
        case MGL_KEY_BACKSLASH:          return VK_OEM_5;
        case MGL_KEY_BRACKETRIGHT:
        case MGL_KEY_RBRACKET:           return VK_OEM_6;
        case MGL_KEY_APOSTROPHE:
        case MGL_KEY_QUOTE:              return VK_OEM_7;
        case MGL_KEY_AUDIO_MUTE:         return VK_VOLUME_MUTE;
        case MGL_KEY_AUDIO_LOWER_VOLUME: return VK_VOLUME_DOWN;
        case MGL_KEY_AUDIO_RAISE_VOLUME: return VK_VOLUME_UP;
        case MGL_KEY_AUDIO_NEXT:         return VK_MEDIA_NEXT_TRACK;
        case MGL_KEY_AUDIO_PREV:         return VK_MEDIA_PREV_TRACK;
        case MGL_KEY_AUDIO_STOP:         return VK_MEDIA_STOP;
        case MGL_KEY_AUDIO_PLAY:         return VK_MEDIA_PLAY_PAUSE;
        default:                         return 0;
    }
}

#endif /* _WIN32 */
