// SPDX-License-Identifier: Apache-2.0

#include <platform/input/context.hpp>

#include <fcntl.h>
#include <libinput.h>
#include <libudev.h>
#include <unistd.h>

#include <string>

namespace {

auto open_restricted(const char* path, int flags, void* user_data) -> int {
    auto* access = static_cast<pwm::platform::input::device_access*>(user_data);
    if (access != nullptr && access->open != nullptr) {
        const pwm::handle_t fd = access->open(access->context, path);
        if (fd >= 0) {
            return fd;
        }
    }
    return ::open(path, flags | O_CLOEXEC);
}

auto close_restricted(int fd, void* user_data) -> void {
    auto* access = static_cast<pwm::platform::input::device_access*>(user_data);
    if (access != nullptr && access->close != nullptr) {
        access->close(access->context, fd);
        return;
    }
    ::close(fd);
}

constexpr libinput_interface interface{
    .open_restricted = open_restricted,
    .close_restricted = close_restricted,
};

auto map_event_type(libinput_event_type type) -> pwm::platform::input::input_event_type {
    using pwm::platform::input::input_event_type;
    switch (type) {
    case LIBINPUT_EVENT_KEYBOARD_KEY:
        return input_event_type::keyboard_key;
    case LIBINPUT_EVENT_POINTER_MOTION:
        return input_event_type::pointer_motion;
    case LIBINPUT_EVENT_POINTER_BUTTON:
        return input_event_type::pointer_button;
    case LIBINPUT_EVENT_POINTER_AXIS:
        return input_event_type::pointer_axis;
    case LIBINPUT_EVENT_TOUCH_DOWN:
        return input_event_type::touch_down;
    case LIBINPUT_EVENT_TOUCH_UP:
        return input_event_type::touch_up;
    case LIBINPUT_EVENT_TOUCH_MOTION:
        return input_event_type::touch_motion;
    case LIBINPUT_EVENT_GESTURE_SWIPE_BEGIN:
        return input_event_type::gesture_swipe_begin;
    case LIBINPUT_EVENT_GESTURE_SWIPE_UPDATE:
        return input_event_type::gesture_swipe_update;
    case LIBINPUT_EVENT_GESTURE_SWIPE_END:
        return input_event_type::gesture_swipe_end;
    case LIBINPUT_EVENT_GESTURE_PINCH_BEGIN:
        return input_event_type::gesture_pinch_begin;
    case LIBINPUT_EVENT_GESTURE_PINCH_UPDATE:
        return input_event_type::gesture_pinch_update;
    case LIBINPUT_EVENT_GESTURE_PINCH_END:
        return input_event_type::gesture_pinch_end;
    case LIBINPUT_EVENT_GESTURE_HOLD_BEGIN:
        return input_event_type::gesture_hold_begin;
    case LIBINPUT_EVENT_GESTURE_HOLD_END:
        return input_event_type::gesture_hold_end;
    case LIBINPUT_EVENT_TABLET_TOOL_PROXIMITY:
        return input_event_type::tablet_proximity_in;
    case LIBINPUT_EVENT_TABLET_TOOL_AXIS:
        return input_event_type::tablet_axis;
    case LIBINPUT_EVENT_TABLET_TOOL_TIP:
        return input_event_type::tablet_tip;
    case LIBINPUT_EVENT_TABLET_TOOL_BUTTON:
        return input_event_type::tablet_button;
    default:
        return input_event_type::other;
    }
}

auto read_keyboard_event(libinput_event* event, pwm::platform::input::input_event& result) -> void {
    auto* keyboard = libinput_event_get_keyboard_event(event);
    result.time_ms = libinput_event_keyboard_get_time(keyboard);
    result.key_code = libinput_event_keyboard_get_key(keyboard);
    result.pressed = libinput_event_keyboard_get_key_state(keyboard) == LIBINPUT_KEY_STATE_PRESSED;
}

auto read_pointer_event(libinput_event* event, pwm::platform::input::input_event& result) -> void {
    auto* pointer = libinput_event_get_pointer_event(event);
    result.time_ms = libinput_event_pointer_get_time(pointer);
    switch (libinput_event_get_type(event)) {
    case LIBINPUT_EVENT_POINTER_MOTION:
        result.dx = libinput_event_pointer_get_dx(pointer);
        result.dy = libinput_event_pointer_get_dy(pointer);
        break;
    case LIBINPUT_EVENT_POINTER_BUTTON:
        result.button = libinput_event_pointer_get_button(pointer);
        result.pressed =
            libinput_event_pointer_get_button_state(pointer) == LIBINPUT_BUTTON_STATE_PRESSED;
        break;
    case LIBINPUT_EVENT_POINTER_AXIS:
        result.axis_value =
            libinput_event_pointer_get_axis_value(pointer, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL);
        result.axis = 0;
        break;
    default:
        break;
    }
}

auto read_touch_event(libinput_event* event, pwm::platform::input::input_event& result) -> void {
    auto* touch = libinput_event_get_touch_event(event);
    result.time_ms = libinput_event_touch_get_time(touch);
    result.touch_slot = static_cast<pwm::u32>(libinput_event_touch_get_slot(touch));
    result.x = libinput_event_touch_get_x(touch);
    result.y = libinput_event_touch_get_y(touch);
}

auto read_gesture_event(libinput_event* event, pwm::platform::input::input_event& result) -> void {
    using pwm::platform::input::input_event_type;
    auto* gesture = libinput_event_get_gesture_event(event);
    result.time_ms = libinput_event_gesture_get_time(gesture);
    result.fingers = static_cast<pwm::u32>(libinput_event_gesture_get_finger_count(gesture));
    result.cancelled = libinput_event_gesture_get_cancelled(gesture);
    const auto type = libinput_event_get_type(event);
    if (type == LIBINPUT_EVENT_GESTURE_SWIPE_UPDATE ||
        type == LIBINPUT_EVENT_GESTURE_PINCH_UPDATE) {
        result.dx = libinput_event_gesture_get_dx(gesture);
        result.dy = libinput_event_gesture_get_dy(gesture);
    }
    if (type == LIBINPUT_EVENT_GESTURE_PINCH_UPDATE) {
        result.scale = libinput_event_gesture_get_scale(gesture);
        result.rotation = libinput_event_gesture_get_angle_delta(gesture);
    }
    static_cast<void>(result);
}

auto read_tablet_event(libinput_event* event, pwm::platform::input::input_event& result) -> void {
    using pwm::platform::input::input_event_type;
    auto* tablet = libinput_event_get_tablet_tool_event(event);
    result.time_ms = libinput_event_tablet_tool_get_time(tablet);
    result.tool_type = static_cast<pwm::u32>(
        libinput_tablet_tool_get_type(libinput_event_tablet_tool_get_tool(tablet)));
    const auto type = libinput_event_get_type(event);
    if (type == LIBINPUT_EVENT_TABLET_TOOL_PROXIMITY) {
        result.type = libinput_event_tablet_tool_get_proximity_state(tablet) ==
                              LIBINPUT_TABLET_TOOL_PROXIMITY_STATE_IN
                          ? input_event_type::tablet_proximity_in
                          : input_event_type::tablet_proximity_out;
        return;
    }
    result.x = libinput_event_tablet_tool_get_x(tablet);
    result.y = libinput_event_tablet_tool_get_y(tablet);
    switch (type) {
    case LIBINPUT_EVENT_TABLET_TOOL_AXIS:
        result.pressure =
            static_cast<pwm::u32>(libinput_event_tablet_tool_get_pressure(tablet) * 65535.0);
        result.distance = static_cast<pwm::u32>(libinput_event_tablet_tool_get_distance(tablet));
        result.tilt_x = libinput_event_tablet_tool_get_tilt_x(tablet);
        result.tilt_y = libinput_event_tablet_tool_get_tilt_y(tablet);
        result.rotation = libinput_event_tablet_tool_get_rotation(tablet);
        result.slider =
            static_cast<pwm::i32>(libinput_event_tablet_tool_get_slider_position(tablet));
        result.wheel = libinput_event_tablet_tool_get_wheel_delta(tablet);
        break;
    case LIBINPUT_EVENT_TABLET_TOOL_TIP:
        result.pressed =
            libinput_event_tablet_tool_get_tip_state(tablet) == LIBINPUT_TABLET_TOOL_TIP_DOWN;
        break;
    case LIBINPUT_EVENT_TABLET_TOOL_BUTTON:
        result.button = libinput_event_tablet_tool_get_button(tablet);
        result.pressed =
            libinput_event_tablet_tool_get_button_state(tablet) == LIBINPUT_BUTTON_STATE_PRESSED;
        break;
    default:
        break;
    }
}

auto read_event(libinput_event* event) -> pwm::platform::input::input_event {
    using pwm::platform::input::input_event;
    using pwm::platform::input::input_event_type;

    input_event result{};
    result.type = map_event_type(libinput_event_get_type(event));

    switch (result.type) {
    case input_event_type::keyboard_key:
        read_keyboard_event(event, result);
        break;
    case input_event_type::pointer_motion:
    case input_event_type::pointer_button:
    case input_event_type::pointer_axis:
        read_pointer_event(event, result);
        break;
    case input_event_type::touch_down:
    case input_event_type::touch_up:
    case input_event_type::touch_motion:
        read_touch_event(event, result);
        break;
    case input_event_type::gesture_swipe_begin:
    case input_event_type::gesture_swipe_update:
    case input_event_type::gesture_swipe_end:
    case input_event_type::gesture_pinch_begin:
    case input_event_type::gesture_pinch_update:
    case input_event_type::gesture_pinch_end:
    case input_event_type::gesture_hold_begin:
    case input_event_type::gesture_hold_end:
        read_gesture_event(event, result);
        break;
    case input_event_type::tablet_proximity_in:
    case input_event_type::tablet_proximity_out:
    case input_event_type::tablet_axis:
    case input_event_type::tablet_tip:
    case input_event_type::tablet_button:
        read_tablet_event(event, result);
        break;
    default:
        break;
    }

    return result;
}

}

namespace pwm::platform::input {

auto context::create(std::string_view seat_name) noexcept -> result<context> {
    return create(seat_name, {});
}

auto context::create(std::string_view seat_name, device_access access) noexcept -> result<context> {
    udev* udev = udev_new();
    if (udev == nullptr) {
        return std::unexpected(make_error(error_code::resource_exhausted, "udev_new failed"));
    }

    auto* stored_access = new device_access{access};
    libinput* input = libinput_udev_create_context(&interface, stored_access, udev);
    if (input == nullptr) {
        delete stored_access;
        udev_unref(udev);
        return std::unexpected(make_error(error_code::io, "libinput_udev_create_context failed"));
    }

    const std::string seat{seat_name};
    if (libinput_udev_assign_seat(input, seat.c_str()) != 0) {
        libinput_unref(input);
        delete stored_access;
        udev_unref(udev);
        return std::unexpected(make_error(error_code::io, "libinput_udev_assign_seat failed"));
    }

    return context{input, udev, libinput_get_fd(input), stored_access};
}

auto context::valid() const noexcept -> bool {
    return handle_ != nullptr;
}

auto context::fd() const noexcept -> handle_t {
    return fd_;
}

auto context::dispatch() noexcept -> result<void> {
    if (libinput_dispatch(static_cast<libinput*>(handle_)) != 0) {
        return std::unexpected(make_error(error_code::io, "libinput_dispatch failed"));
    }
    return {};
}

auto context::next_event() noexcept -> std::optional<input_event> {
    libinput_event* event = libinput_get_event(static_cast<libinput*>(handle_));
    if (event == nullptr) {
        return std::nullopt;
    }

    const input_event result = read_event(event);
    libinput_event_destroy(event);
    return result;
}

auto context::destroy() const noexcept -> void {
    libinput_unref(static_cast<libinput*>(handle_));
    udev_unref(static_cast<udev*>(udev_));
    handle_ = nullptr;
    udev_ = nullptr;
    fd_ = -1;
}

}