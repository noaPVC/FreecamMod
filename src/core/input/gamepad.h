#pragma once
#include "utils/windows_lean.h"
#include <Xinput.h>
#include <array>
#include <cstdint>
#include <string_view>

namespace Pad {
enum class Action { Step, Sprint, Reset, Weather, Record, Replay, TiltLeft, TiltRight, Up, Down, Count };
struct Button { const char* token; WORD mask; };
constexpr Button buttons[]{
    {"NONE",0},{"A",XINPUT_GAMEPAD_A},{"B",XINPUT_GAMEPAD_B},{"X",XINPUT_GAMEPAD_X},{"Y",XINPUT_GAMEPAD_Y},
    {"LB",XINPUT_GAMEPAD_LEFT_SHOULDER},{"RB",XINPUT_GAMEPAD_RIGHT_SHOULDER},{"LS",XINPUT_GAMEPAD_LEFT_THUMB},
    {"RS",XINPUT_GAMEPAD_RIGHT_THUMB},{"DPAD_UP",XINPUT_GAMEPAD_DPAD_UP},{"DPAD_DOWN",XINPUT_GAMEPAD_DPAD_DOWN},
    {"DPAD_LEFT",XINPUT_GAMEPAD_DPAD_LEFT},{"DPAD_RIGHT",XINPUT_GAMEPAD_DPAD_RIGHT},
    {"START",XINPUT_GAMEPAD_START},{"BACK",XINPUT_GAMEPAD_BACK}
};
struct Binding { const char* name; const char* label; uint8_t initial; };
constexpr Binding actions[]{
    {"step_frames","Step frames",10},{"sprint","Sprint",3},{"reset_camera","Full reset",4},
    {"cycle_weather","Cycle weather",9},{"record","Record take",11},{"replay","Replay take",12},
    {"tilt_left","Tilt left",5},{"tilt_right","Tilt right",6},{"move_up","Move up",1},{"move_down","Move down",2}
};
static_assert(std::size(actions) == size_t(Action::Count) && std::size(buttons) == 15);
constexpr uint8_t Invalid = 15;
struct Layout {
    std::array<uint8_t, std::size(actions)> values{};
    Layout() { for (size_t i=0; i<values.size(); ++i) values[i]=actions[i].initial; }
    bool operator==(const Layout&) const = default;
    void Parse(size_t index, std::string_view text) {
        values[index]=Invalid;
        for (size_t i=0; i<std::size(buttons); ++i) if (text==buttons[i].token) values[index]=uint8_t(i);
    }
    const char* Issue(size_t i) const {
        if (values[i]>=Invalid) return "Invalid button";
        if (values[i]) for (size_t j=0; j<values.size(); ++j)
            if (i!=j && values[i]==values[j]) return actions[j].label;
        return nullptr;
    }
    uint64_t Pack() const {
        uint64_t word=0;
        for (size_t i=0; i<values.size(); ++i)
            if (!Issue(i)) word |= uint64_t(values[i]) << (4*i);
        return word;
    }
    bool Assign(size_t index, size_t button) {
        if (index >= values.size() || button >= Invalid) return false;
        if (button) for (size_t j=0; j<values.size(); ++j) {
            if (j==index || values[j]!=button) continue;
            if (Issue(j)) return false; // Repair ambiguous mappings by unbinding first.
            values[j]=Issue(index) ? 0 : values[index];
            break;
        }
        values[index]=uint8_t(button);
        return true;
    }
};
inline WORD Mask(uint64_t packed, Action action) {
    if (action >= Action::Count) return 0;
    const auto button = (packed >> (4*size_t(action))) & 15;
    return button < Invalid ? buttons[button].mask : 0;
}
}
