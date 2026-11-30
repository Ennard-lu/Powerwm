// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <base/result.hpp>
#include <base/types.hpp>

#include <optional>
#include <string_view>

namespace pwm::platform::input {

enum class input_event_type : u8 {
    other,
    keyboard_key,
    pointer_motion,
    pointer_button,
    pointer_axis,
    touch_down,
    touch_up,
    touch_motion,
    gesture_swipe_begin,
    gesture_swipe_update,
    gesture_swipe_end,
    gesture_pinch_begin,
    gesture_pinch_update,
    gesture_pinch_end,
    gesture_hold_begin,
    gesture_hold_end,
    tablet_proximity_in,
    tablet_proximity_out,
    tablet_axis,
    tablet_tip,
    tablet_button,
};

struct input_event {
    input_event_type type = input_event_type::other;
    u32 time_ms = 0;
    u32 key_code = 0;
    u32 button = 0;
    bool pressed = false;
    f64 dx = 0.0;
    f64 dy = 0.0;
    f64 axis_value = 0.0;
    u8 axis = 0;
    u32 touch_slot = 0;
    f64 x = 0.0;
    f64 y = 0.0;
    u32 fingers = 0;
    bool cancelled = false;
    f64 scale = 1.0;
    f64 rotation = 0.0;
    f64 tilt_x = 0.0;
    f64 tilt_y = 0.0;
    f64 wheel = 0.0;
    pwm::i32 slider = 0;
    pwm::u32 pressure = 0;
    pwm::u32 distance = 0;
    pwm::u32 tool_type = 0;
};

struct device_access {
    auto (*open)(void* context, const char* path) -> handle_t = nullptr;
    auto (*close)(void* context, handle_t fd) -> void = nullptr;
    void* context = nullptr;
};

class context {
  public:
    context() noexcept = default;

    [[nodiscard]] static auto create(std::string_view seat_name) noexcept -> result<context>;

    [[nodiscard]] static auto create(std::string_view seat_name, device_access access) noexcept
        -> result<context>;

    [[nodiscard]] auto valid() const noexcept -> bool;

    [[nodiscard]] auto fd() const noexcept -> handle_t;

    [[nodiscard]] auto dispatch() noexcept -> result<void>;

    [[nodiscard]] auto next_event() noexcept -> std::optional<input_event>;

    auto destroy() const noexcept -> void;

  private:
    context(void* handle, void* udev, handle_t fd, void* access) noexcept
        : handle_(handle), udev_(udev), fd_(fd), access_(access) {
    }

    mutable void* handle_ = nullptr;
    mutable void* udev_ = nullptr;
    mutable handle_t fd_ = -1;
    void* access_ = nullptr;
};

}