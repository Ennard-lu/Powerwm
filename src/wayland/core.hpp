// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <base/geometry.hpp>
#include <base/result.hpp>
#include <base/types.hpp>
#include <platform/wayland/fd.hpp>
#include <platform/wayland/mapped_region.hpp>
#include <wayland/wire.hpp>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pwm::wayland {

class display_service;
class core_protocol;

struct surface_commit_event {
    object_id surface = 0;
    object_id buffer = 0;
    i32 width = 0;
    i32 height = 0;
    i32 stride = 0;
    u32 format = 0;
    std::span<const std::byte> pixels;
    bool is_dmabuf = false;
    handle_t fd = -1;
    u64 modifier = 0;
};

using surface_commit_callback = auto (*)(void* context, const surface_commit_event& event) -> void;

enum class gesture_kind : u8 {
    swipe = 0,
    pinch = 1,
    hold = 2,
};

struct session_lock_event {
    object_id surface = 0;
    bool locked = false;
};

using session_lock_callback = auto (*)(void* context, const session_lock_event& event) -> void;
using capture_pixels_callback = auto (*)(void* context, object_id buffer, u32 width, u32 height)
    -> bool;
using activation_callback = auto (*)(void* context, object_id surface) -> void;
using subsurface_order_callback = auto (*)(void* context, object_id parent, object_id surface,
                                           object_id sibling, bool above) -> void;
using viewport_source_callback = auto (*)(void* context, object_id surface, f64 x, f64 y, f64 width,
                                          f64 height) -> void;

using text_input_activation_callback = auto (*)(void* context, object_id surface) -> void;
using text_input_state_callback = auto (*)(void* context, std::string_view text, i32 cursor,
                                           i32 anchor, u32 hint, u32 purpose) -> void;
using input_method_text_callback = auto (*)(void* context, std::string_view text) -> void;
using input_method_preedit_callback = auto (*)(void* context, std::string_view text, i32 cursor)
    -> void;
using input_method_delete_callback = auto (*)(void* context, i32 before, u32 after) -> void;
using input_method_key_callback = auto (*)(void* context, u32 time, u32 key, bool pressed) -> void;
using input_method_modifiers_callback = auto (*)(void* context, u32 depressed, u32 latched,
                                                 u32 locked, u32 group) -> void;

struct pointer_warp_event {
    object_id surface = 0;
    object_id pointer = 0;
    f64 x = 0.0;
    f64 y = 0.0;
    u32 serial = 0;
};

using pointer_warp_callback = auto (*)(void* context, const pointer_warp_event& event) -> void;
using bell_callback = auto (*)(void* context, object_id surface) -> void;

struct presentation_feedback_object {
    core_protocol* core = nullptr;
    object_id id = 0;
};

struct presentation_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_feedback(object_id feedback, object_id surface) -> result<void>;
};

struct activation_token_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 serial = 0;
    object_id surface = 0;
    std::string app_id;

    [[nodiscard]] auto request_set_serial(u32 serial, object_id seat) -> result<void>;
    [[nodiscard]] auto request_set_app_id(std::string_view app_id) -> result<void>;
    [[nodiscard]] auto request_set_surface(object_id surface) -> result<void>;
    [[nodiscard]] auto request_commit() -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct activation_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_activation_token(object_id token) -> result<void>;
    [[nodiscard]] auto request_activate(std::string_view token, object_id surface) -> result<void>;
};

struct viewport_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    i32 destination_width = 0;
    i32 destination_height = 0;
    f64 source_x = 0.0;
    f64 source_y = 0.0;
    f64 source_width = 0.0;
    f64 source_height = 0.0;
    bool has_source = false;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_source(f64 x, f64 y, f64 width, f64 height) -> result<void>;
    [[nodiscard]] auto request_set_destination(i32 width, i32 height) -> result<void>;
};

struct viewporter_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_viewport(object_id viewport, object_id surface) -> result<void>;
};

struct fractional_scale_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct fractional_scale_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_fractional_scale(object_id fractional_scale, object_id surface)
        -> result<void>;
};

struct toplevel_decoration_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id toplevel = 0;
    u32 mode = 1;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_mode(u32 mode) -> result<void>;
    [[nodiscard]] auto request_unset_mode() -> result<void>;
};

struct decoration_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_toplevel_decoration(object_id decoration, object_id toplevel)
        -> result<void>;
};

struct xdg_output_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 version = 1;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct xdg_output_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 version = 1;

    [[nodiscard]] auto request_get_xdg_output(object_id xdg_output, object_id output)
        -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct subsurface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id parent = 0;
    i32 x = 0;
    i32 y = 0;
    bool sync = true;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_position(i32 x, i32 y) -> result<void>;
    [[nodiscard]] auto request_place_above(object_id sibling) -> result<void>;
    [[nodiscard]] auto request_place_below(object_id sibling) -> result<void>;
    [[nodiscard]] auto request_set_sync() -> result<void>;
    [[nodiscard]] auto request_set_desync() -> result<void>;
};

struct subcompositor_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_subsurface(object_id subsurface, object_id surface,
                                              object_id parent) -> result<void>;
};

struct data_offer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 source_client = 0;
    object_id source_object = 0;
    std::vector<std::string> mime_types;

    [[nodiscard]] auto request_accept(u32 serial, std::string_view mime) -> result<void>;
    [[nodiscard]] auto request_receive(std::string_view mime, handle_t fd) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_finish() -> result<void>;
    [[nodiscard]] auto request_set_actions(u32 source_actions, u32 action) -> result<void>;
};

struct data_source_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::vector<std::string> mime_types;
    u32 actions = 0;

    [[nodiscard]] auto request_offer(std::string_view mime) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_actions(u32 actions) -> result<void>;
};

struct data_device_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id seat = 0;
    object_id selection = 0;

    [[nodiscard]] auto request_start_drag(object_id source, object_id origin, object_id icon,
                                          u32 serial) -> result<void>;
    [[nodiscard]] auto request_set_selection(object_id source, u32 serial) -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct data_device_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_data_source(object_id source) -> result<void>;
    [[nodiscard]] auto request_get_data_device(object_id device, object_id seat) -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct primary_source_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::vector<std::string> mime_types;

    [[nodiscard]] auto request_offer(std::string_view mime) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct primary_offer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 source_client = 0;
    object_id source_object = 0;
    std::vector<std::string> mime_types;

    [[nodiscard]] auto request_receive(std::string_view mime, handle_t fd) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct primary_device_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id selection = 0;

    [[nodiscard]] auto request_set_selection(object_id source, u32 serial) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct primary_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_source(object_id source) -> result<void>;
    [[nodiscard]] auto request_get_device(object_id device, object_id seat) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct linux_dmabuf_feedback_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct linux_buffer_params_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    platform::wayland::file_descriptor fd;
    u32 offset = 0;
    u32 stride = 0;
    u64 modifier = 0;
    u32 plane_count = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_add(handle_t fd, u32 plane, u32 offset, u32 stride, u32 modifier_hi,
                                   u32 modifier_lo) -> result<void>;
    [[nodiscard]] auto request_create(i32 width, i32 height, u32 format, u32 flags) -> result<void>;
    [[nodiscard]] auto request_create_immed(object_id buffer, i32 width, i32 height, u32 format,
                                            u32 flags) -> result<void>;
    [[nodiscard]] auto request_set_sampling_device(std::span<const std::byte> device)
        -> result<void>;
};

struct linux_dmabuf_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 version = 1;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_create_params(object_id params) -> result<void>;
    [[nodiscard]] auto request_get_default_feedback(object_id feedback) -> result<void>;
    [[nodiscard]] auto request_get_surface_feedback(object_id feedback, object_id surface)
        -> result<void>;
};

struct layer_surface_geometry {
    base::recti bounds;
    u32 layer = 0;
    i32 exclusive = 0;
    bool keyboard_interactive = false;
};

struct layer_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id output = 0;
    u32 layer = 0;
    std::string space;
    u32 anchor = 0;
    u32 width = 0;
    u32 height = 0;
    i32 exclusive = 0;
    i32 margin_top = 0;
    i32 margin_right = 0;
    i32 margin_bottom = 0;
    i32 margin_left = 0;
    u32 keyboard = 0;
    bool configured = false;
    u32 configure_serial = 0;

    [[nodiscard]] auto request_set_size(u32 width, u32 height) -> result<void>;
    [[nodiscard]] auto request_set_anchor(u32 anchor) -> result<void>;
    [[nodiscard]] auto request_set_exclusive_zone(i32 zone) -> result<void>;
    [[nodiscard]] auto request_set_margin(i32 top, i32 right, i32 bottom, i32 left) -> result<void>;
    [[nodiscard]] auto request_set_keyboard_interactivity(u32 value) -> result<void>;
    [[nodiscard]] auto request_get_popup(object_id popup) -> result<void>;
    [[nodiscard]] auto request_ack_configure(u32 serial) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_layer(u32 layer) -> result<void>;
};

struct layer_shell_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 version = 1;

    [[nodiscard]] auto request_get_layer_surface(object_id id, object_id surface, object_id output,
                                                 u32 layer, std::string_view space) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct idle_inhibitor_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct idle_inhibit_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_create_inhibitor(object_id inhibitor, object_id surface)
        -> result<void>;
};

struct shortcuts_inhibitor_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct shortcuts_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_inhibit_shortcuts(object_id inhibitor, object_id seat,
                                                 object_id surface) -> result<void>;
};

struct relative_pointer_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct relative_pointer_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_relative_pointer(object_id relative_pointer, object_id pointer)
        -> result<void>;
};

struct locked_pointer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id region = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_cursor_position_hint(f64 x, f64 y) -> result<void>;
    [[nodiscard]] auto request_set_region(object_id region) -> result<void>;
};

struct confined_pointer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id region = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_region(object_id region) -> result<void>;
};

struct pointer_constraints_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_lock_pointer(object_id constraint, object_id surface,
                                            object_id pointer, object_id region, u32 lifetime)
        -> result<void>;
    [[nodiscard]] auto request_confine_pointer(object_id constraint, object_id surface,
                                               object_id pointer, object_id region, u32 lifetime)
        -> result<void>;
};

struct input_method_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id context = 0;
};

struct input_method_context_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id keyboard = 0;
    std::string preedit_text;
    i32 preedit_cursor = 0;
    bool has_preedit_cursor = false;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_commit_string(u32 serial, std::string_view text) -> result<void>;
    [[nodiscard]] auto request_preedit_string(u32 serial, std::string_view text,
                                              std::string_view commit) -> result<void>;
    [[nodiscard]] auto request_preedit_styling(u32 index, u32 length, u32 style) -> result<void>;
    [[nodiscard]] auto request_preedit_cursor(i32 index) -> result<void>;
    [[nodiscard]] auto request_cursor_position(i32 x, i32 y) -> result<void>;
    [[nodiscard]] auto request_modifiers_map(std::span<const std::byte> map) -> result<void>;
    [[nodiscard]] auto request_keysym(u32 serial, u32 time, u32 sym, u32 state, u32 modifiers)
        -> result<void>;
    [[nodiscard]] auto request_grab_keyboard(object_id keyboard) -> result<void>;
    [[nodiscard]] auto request_key(u32 serial, u32 time, u32 key, u32 state) -> result<void>;
    [[nodiscard]] auto request_modifiers(u32 serial, u32 depressed, u32 latched, u32 locked,
                                         u32 group) -> result<void>;
    [[nodiscard]] auto request_language(u32 serial, std::string_view language) -> result<void>;
    [[nodiscard]] auto request_text_direction(u32 serial, u32 direction) -> result<void>;
    [[nodiscard]] auto request_delete_surrounding_text(i32 before, u32 after) -> result<void>;
};

struct input_panel_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id output = 0;

    [[nodiscard]] auto request_set_toplevel(object_id output, u32 position) -> result<void>;
    [[nodiscard]] auto request_set_overlay_panel() -> result<void>;
};

struct input_panel_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_get_input_panel_surface(object_id panel_surface, object_id surface)
        -> result<void>;
};

struct cursor_shape_device_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 shape = 1;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_shape(u32 serial, u32 shape) -> result<void>;
};

struct cursor_shape_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_pointer(object_id device, object_id pointer) -> result<void>;
    [[nodiscard]] auto request_get_tablet_tool_v2(object_id device, object_id tool) -> result<void>;
};

struct single_pixel_buffer_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_create_u32_rgba_buffer(object_id buffer, u32 r, u32 g, u32 b, u32 a)
        -> result<void>;
};

struct commit_timer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 timestamp_hi = 0;
    u32 timestamp_lo = 0;
    u32 flags = 0;

    [[nodiscard]] auto request_set_timestamp(u32 hi, u32 lo, u32 flags) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct commit_timing_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_timer(object_id timer, object_id surface) -> result<void>;
};

struct tearing_control_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 hint = 0;

    [[nodiscard]] auto request_set_presentation_hint(u32 hint) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct tearing_control_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_tearing_control(object_id control, object_id surface)
        -> result<void>;
};

struct gesture_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 kind = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct gesture_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_get_swipe_gesture(object_id gesture, object_id pointer)
        -> result<void>;
    [[nodiscard]] auto request_get_pinch_gesture(object_id gesture, object_id pointer)
        -> result<void>;
    [[nodiscard]] auto request_get_hold_gesture(object_id gesture, object_id pointer)
        -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct idle_notification_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 timeout = 0;
    bool idle = false;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct idle_notifier_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_idle_notification(object_id notification, u32 timeout,
                                                     object_id seat) -> result<void>;
    [[nodiscard]] auto request_get_input_idle_notification(object_id notification, u32 timeout,
                                                           object_id seat) -> result<void>;
};

struct session_lock_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_ack_configure(u32 serial) -> result<void>;
};

struct session_lock_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    bool locked = false;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_lock_surface(object_id lock_surface, object_id surface,
                                                object_id output) -> result<void>;
    [[nodiscard]] auto request_unlock_and_destroy() -> result<void>;
};

struct session_lock_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_lock(object_id lock) -> result<void>;
};

struct color_description_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    bool ready = false;

    [[nodiscard]] auto request_get_information(object_id information) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct color_information_object {
    core_protocol* core = nullptr;
    object_id id = 0;
};

struct color_icc_creator_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    platform::wayland::file_descriptor icc_file;
    u32 offset = 0;
    u32 size = 0;

    [[nodiscard]] auto request_set_icc_file(handle_t fd, u32 offset, u32 size) -> result<void>;
    [[nodiscard]] auto request_create(object_id description) -> result<void>;
};

struct color_params_creator_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 tf_named = 0;
    u32 tf_power_value = 0;
    u32 primaries_named = 0;
    std::array<i32, 8> primaries{};
    std::array<i32, 8> mastering_primaries{};
    u32 min_luminance = 0;
    u32 max_luminance = 0;
    u32 reference_luminance = 0;
    u32 mastering_min_luminance = 0;
    u32 mastering_max_luminance = 0;
    u32 max_cll = 0;
    u32 max_fall = 0;

    [[nodiscard]] auto request_set_tf_named(u32 value) -> result<void>;
    [[nodiscard]] auto request_set_tf_power(u32 value) -> result<void>;
    [[nodiscard]] auto request_set_primaries_named(u32 value) -> result<void>;
    [[nodiscard]] auto request_set_primaries(i32 x1, i32 y1, i32 x2, i32 y2, i32 x3, i32 y3,
                                             i32 white_x, i32 white_y) -> result<void>;
    [[nodiscard]] auto request_set_luminances(u32 min, u32 max, u32 reference) -> result<void>;
    [[nodiscard]] auto request_set_mastering_display_primaries(i32 x1, i32 y1, i32 x2, i32 y2,
                                                               i32 x3, i32 y3, i32 white_x,
                                                               i32 white_y) -> result<void>;
    [[nodiscard]] auto request_set_mastering_luminance(u32 min, u32 max) -> result<void>;
    [[nodiscard]] auto request_set_max_cll(u32 value) -> result<void>;
    [[nodiscard]] auto request_set_max_fall(u32 value) -> result<void>;
    [[nodiscard]] auto request_create(object_id description) -> result<void>;
};

struct color_output_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id output = 0;

    [[nodiscard]] auto request_get_image_description(object_id description) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct color_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id description = 0;
    u32 intent = 0;

    [[nodiscard]] auto request_set_image_description(object_id description, u32 intent)
        -> result<void>;
    [[nodiscard]] auto request_unset_image_description() -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct color_feedback_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;

    [[nodiscard]] auto request_get_preferred(object_id description) -> result<void>;
    [[nodiscard]] auto request_get_preferred_parametric(object_id creator) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct color_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_get_output(object_id color_output, object_id output) -> result<void>;
    [[nodiscard]] auto request_get_surface(object_id color_surface, object_id surface)
        -> result<void>;
    [[nodiscard]] auto request_get_surface_feedback(object_id feedback, object_id surface)
        -> result<void>;
    [[nodiscard]] auto request_create_icc_creator(object_id creator) -> result<void>;
    [[nodiscard]] auto request_create_parametric_creator(object_id creator) -> result<void>;
    [[nodiscard]] auto request_create_windows_scrgb(object_id description) -> result<void>;
    [[nodiscard]] auto request_get_image_description(object_id description, object_id reference)
        -> result<void>;
    [[nodiscard]] auto request_create_windows_bt2100(object_id description) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct color_reference_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct capture_source_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id output = 0;
    object_id toplevel = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct output_capture_source_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_source(object_id source, object_id output) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct toplevel_capture_source_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_source(object_id source, object_id toplevel) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct capture_frame_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id session = 0;
    object_id buffer = 0;
    i32 damage_x = 0;
    i32 damage_y = 0;
    i32 damage_width = 0;
    i32 damage_height = 0;

    [[nodiscard]] auto request_attach_buffer(object_id buffer) -> result<void>;
    [[nodiscard]] auto request_damage_buffer(i32 x, i32 y, i32 width, i32 height) -> result<void>;
    [[nodiscard]] auto request_capture() -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct capture_session_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id source = 0;
    u32 options = 0;
    i32 width = 1280;
    i32 height = 720;

    [[nodiscard]] auto request_create_frame(object_id frame) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct capture_cursor_session_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id source = 0;
    object_id pointer = 0;

    [[nodiscard]] auto request_get_capture_session(object_id session) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct capture_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_session(object_id session, object_id source, u32 options)
        -> result<void>;
    [[nodiscard]] auto request_create_pointer_cursor_session(object_id cursor_session,
                                                             object_id source, object_id pointer)
        -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct buffer_release_object {
    core_protocol* core = nullptr;
    object_id id = 0;
};

struct surface_synchronization_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    platform::wayland::file_descriptor acquire_fence;

    [[nodiscard]] auto request_set_acquire_fence(handle_t fd) -> result<void>;
    [[nodiscard]] auto request_get_release(object_id release) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct explicit_synchronization_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_get_synchronization(object_id synchronization, object_id surface)
        -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct data_control_source_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::vector<std::string> mime_types;

    [[nodiscard]] auto request_offer(std::string_view mime) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct data_control_offer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id source = 0;
    std::vector<std::string> mime_types;

    [[nodiscard]] auto request_receive(std::string_view mime, handle_t fd) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct data_control_device_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id seat = 0;
    object_id selection = 0;
    object_id primary_selection = 0;

    [[nodiscard]] auto request_set_selection(object_id source) -> result<void>;
    [[nodiscard]] auto request_set_primary_selection(object_id source) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct data_control_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_data_source(object_id source) -> result<void>;
    [[nodiscard]] auto request_get_data_device(object_id device, object_id seat) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct fullscreen_feedback_object {
    core_protocol* core = nullptr;
    object_id id = 0;
};

struct fullscreen_shell_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id presented_surface = 0;
    object_id presented_output = 0;
    u32 present_method = 0;

    [[nodiscard]] auto request_present_surface(object_id surface, u32 method, object_id output)
        -> result<void>;
    [[nodiscard]] auto request_present_surface_for_mode(object_id surface, object_id output,
                                                        i32 framerate, object_id feedback)
        -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct keyboard_grab_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id seat = 0;
    object_id surface = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct keyboard_grab_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_grab_keyboard(object_id grab, object_id seat, object_id surface)
        -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct syncobj_timeline_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    platform::wayland::file_descriptor timeline_fd;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct syncobj_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id acquire_timeline = 0;
    object_id release_timeline = 0;
    u64 acquire_point = 0;
    u64 release_point = 0;

    [[nodiscard]] auto request_set_acquire_point(object_id timeline, u32 point_hi, u32 point_lo)
        -> result<void>;
    [[nodiscard]] auto request_set_release_point(object_id timeline, u32 point_hi, u32 point_lo)
        -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct syncobj_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_get_surface(object_id syncobj_surface, object_id surface)
        -> result<void>;
    [[nodiscard]] auto request_import_timeline(object_id timeline, handle_t fd) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct security_context_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    platform::wayland::file_descriptor listen_fd;
    platform::wayland::file_descriptor close_fd;
    std::string sandbox_engine;
    std::string app_id;
    std::string instance_id;
    bool committed = false;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_sandbox_engine(std::string_view engine) -> result<void>;
    [[nodiscard]] auto request_set_app_id(std::string_view value) -> result<void>;
    [[nodiscard]] auto request_set_instance_id(std::string_view value) -> result<void>;
    [[nodiscard]] auto request_commit() -> result<void>;
};

struct security_context_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_create_listener(object_id context, handle_t listen_fd,
                                               handle_t close_fd) -> result<void>;
};

struct drm_lease_request_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::vector<object_id> connectors;

    [[nodiscard]] auto request_request_connector(object_id connector) -> result<void>;
    [[nodiscard]] auto request_submit(object_id lease) -> result<void>;
};

struct drm_lease_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    platform::wayland::file_descriptor lease_fd;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct drm_lease_device_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    platform::wayland::file_descriptor drm_fd;

    [[nodiscard]] auto request_create_lease_request(object_id request) -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct color_representation_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    u32 alpha_mode = 0;
    u32 coefficients = 0;
    u32 range = 0;
    u32 chroma_location = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_alpha_mode(u32 mode) -> result<void>;
    [[nodiscard]] auto request_set_coefficients_and_range(u32 coefficients, u32 range)
        -> result<void>;
    [[nodiscard]] auto request_set_chroma_location(u32 location) -> result<void>;
};

struct color_representation_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_surface(object_id surface, object_id wl_surface) -> result<void>;
};

struct toplevel_tag_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::vector<std::pair<object_id, std::string>> tags;
    std::vector<std::pair<object_id, std::string>> descriptions;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_toplevel_tag(object_id toplevel, std::string_view tag)
        -> result<void>;
    [[nodiscard]] auto request_set_toplevel_description(object_id toplevel,
                                                        std::string_view description)
        -> result<void>;
};

struct xwayland_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    u32 serial_lo = 0;
    u32 serial_hi = 0;

    [[nodiscard]] auto request_set_serial(u32 serial_lo, u32 serial_hi) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct xwayland_shell_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_xwayland_surface(object_id xwayland_surface, object_id surface)
        -> result<void>;
};

struct input_timestamps_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct input_timestamps_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_keyboard_timestamps(object_id timestamps, object_id keyboard)
        -> result<void>;
    [[nodiscard]] auto request_get_pointer_timestamps(object_id timestamps, object_id pointer)
        -> result<void>;
    [[nodiscard]] auto request_get_touch_timestamps(object_id timestamps, object_id touch)
        -> result<void>;
};

struct background_effect_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    object_id region = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_blur_region(object_id blur_region) -> result<void>;
};

struct background_effect_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_background_effect(object_id effect, object_id surface)
        -> result<void>;
};

struct pointer_warp_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_warp_pointer(object_id surface, object_id pointer, f64 x, f64 y,
                                            u32 serial) -> result<void>;
};

struct system_bell_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_ring(object_id surface) -> result<void>;
};

struct transient_seat_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 global_name = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct transient_seat_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_create(object_id seat) -> result<void>;
};

struct alpha_modifier_surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    u32 multiplier = 0x10000;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_multiplier(u32 value) -> result<void>;
};

struct alpha_modifier_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_surface(object_id surface, object_id wl_surface) -> result<void>;
};

struct fifo_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    bool barrier = false;
    bool waiting = false;

    [[nodiscard]] auto request_set_barrier() -> result<void>;
    [[nodiscard]] auto request_wait_barrier() -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct fifo_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_fifo(object_id fifo, object_id surface) -> result<void>;
};

struct toplevel_icon_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::string name;
    std::vector<std::pair<object_id, i32>> buffers;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_name(std::string_view value) -> result<void>;
    [[nodiscard]] auto request_add_buffer(object_id buffer, i32 scale) -> result<void>;
};

struct toplevel_icon_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::vector<std::pair<object_id, object_id>> assignments;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_create_icon(object_id icon) -> result<void>;
    [[nodiscard]] auto request_set_icon(object_id icon, object_id toplevel) -> result<void>;
};

struct content_type_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    u32 content_type = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_content_type(u32 value) -> result<void>;
};

struct content_type_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_surface_content_type(object_id content_type, object_id surface)
        -> result<void>;
};

struct toplevel_drag_object {
    struct attachment {
        object_id surface = 0;
        i32 x = 0;
        i32 y = 0;
    };

    core_protocol* core = nullptr;
    object_id id = 0;
    object_id toplevel = 0;
    std::vector<attachment> attachments;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_attach(object_id surface, i32 x, i32 y) -> result<void>;
};

struct toplevel_drag_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_xdg_toplevel_drag(object_id drag, object_id toplevel)
        -> result<void>;
};

struct workspace_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id manager = 0;
    object_id group = 0;
    std::string name;
    object_id output = 0;
    bool active = false;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_activate() -> result<void>;
    [[nodiscard]] auto request_deactivate() -> result<void>;
    [[nodiscard]] auto request_assign(object_id output) -> result<void>;
    [[nodiscard]] auto request_remove() -> result<void>;
};

struct workspace_group_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id manager = 0;

    [[nodiscard]] auto request_create_workspace(std::string_view name) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct workspace_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    bool stopped = false;
    std::vector<object_id> groups;
    std::vector<object_id> workspaces;

    [[nodiscard]] auto request_commit() -> result<void>;
    [[nodiscard]] auto request_stop() -> result<void>;
};

struct xdg_dialog_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id toplevel = 0;
    bool modal = false;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_modal() -> result<void>;
    [[nodiscard]] auto request_unset_modal() -> result<void>;
};

struct xdg_wm_dialog_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_xdg_dialog(object_id dialog, object_id toplevel) -> result<void>;
};

struct foreign_toplevel_handle_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id toplevel = 0;
    object_id surface = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct foreign_toplevel_list_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    bool stopped = false;

    [[nodiscard]] auto request_stop() -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct toplevel_session_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id toplevel = 0;
    std::string name;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_rename(std::string_view name) -> result<void>;
};

struct session_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 next_toplevel_id = 1;
    std::vector<std::string> names;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_remove() -> result<void>;
    [[nodiscard]] auto request_add_toplevel(object_id toplevel_session, object_id toplevel,
                                            std::string_view name) -> result<void>;
    [[nodiscard]] auto request_restore_toplevel(object_id toplevel_session, object_id toplevel,
                                                std::string_view name) -> result<void>;
    [[nodiscard]] auto request_remove_toplevel(std::string_view name) -> result<void>;
};

struct session_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_session(object_id session, u32 reason,
                                           std::string_view session_id) -> result<void>;
};

struct tablet_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct tablet_tool_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id tablet = 0;

    [[nodiscard]] auto request_set_cursor(u32 serial, object_id surface, i32 hotspot_x,
                                          i32 hotspot_y) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct tablet_pad_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_set_feedback(u32 button, std::string_view description, u32 serial)
        -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct tablet_seat_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct tablet_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_get_tablet_seat(object_id tablet_seat, object_id seat)
        -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct text_input_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    bool enabled = false;
    u32 content_type = 0;
    u32 content_hint = 0;
    u32 change_cause = 0;
    u32 available_actions = 0;
    i32 cursor_x = 0;
    i32 cursor_y = 0;
    i32 cursor_width = 0;
    i32 cursor_height = 0;
    std::string surrounding_text;
    i32 surrounding_cursor = 0;
    i32 surrounding_anchor = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_enable() -> result<void>;
    [[nodiscard]] auto request_disable() -> result<void>;
    [[nodiscard]] auto request_set_surrounding_text(std::string_view text, i32 cursor, i32 anchor)
        -> result<void>;
    [[nodiscard]] auto request_set_text_change_cause(u32 cause) -> result<void>;
    [[nodiscard]] auto request_set_content_type(u32 hint, u32 purpose) -> result<void>;
    [[nodiscard]] auto request_set_cursor_rectangle(i32 x, i32 y, i32 width, i32 height)
        -> result<void>;
    [[nodiscard]] auto request_commit() -> result<void>;
    [[nodiscard]] auto request_set_available_actions(std::span<const std::byte> actions)
        -> result<void>;
    [[nodiscard]] auto request_show_input_panel() -> result<void>;
    [[nodiscard]] auto request_hide_input_panel() -> result<void>;
};

struct text_input_manager_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_get_text_input(object_id text_input, object_id seat) -> result<void>;
};

struct exported_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id surface = 0;
    std::string handle;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct imported_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id parent_surface = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_set_parent_of(object_id surface) -> result<void>;
};

struct exporter_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_export(object_id exported, object_id surface) -> result<void>;
};

struct importer_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_import(object_id imported, std::string_view handle) -> result<void>;
};

struct output_descriptor {
    i32 x = 0;
    i32 y = 0;
    u32 width = 1280;
    u32 height = 720;
    u32 refresh_hz = 60;
    u32 scale = 1;
    std::string name = "powerwm-0";
    std::string description = "powerwm virtual output";
};

struct output_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 version = 1;
    u32 descriptor_index = 0;

    [[nodiscard]] auto request_release() -> result<void>;
};

struct pointer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id cursor_surface = 0;
    i32 hotspot_x = 0;
    i32 hotspot_y = 0;

    [[nodiscard]] auto request_set_cursor(u32 serial, object_id surface, i32 hotspot_x,
                                          i32 hotspot_y) -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct keyboard_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_release() -> result<void>;
};

struct touch_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_release() -> result<void>;
};

struct seat_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    u32 version = 1;

    [[nodiscard]] auto request_get_pointer(object_id pointer) -> result<void>;
    [[nodiscard]] auto request_get_keyboard(object_id keyboard) -> result<void>;
    [[nodiscard]] auto request_get_touch(object_id touch) -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct compositor_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_surface(object_id surface) -> result<void>;
    [[nodiscard]] auto request_create_region(object_id region) -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct region_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    std::vector<base::recti> rectangles;

    [[nodiscard]] auto request_add(i32 x, i32 y, i32 width, i32 height) -> result<void>;
    [[nodiscard]] auto request_subtract(i32 x, i32 y, i32 width, i32 height) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct buffer_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id pool = 0;
    i32 offset = 0;
    i32 width = 0;
    i32 height = 0;
    i32 stride = 0;
    u32 format = 0;
    bool is_dmabuf = false;
    bool server_created = false;
    platform::wayland::file_descriptor dmabuf_fd;
    u64 modifier = 0;
    std::vector<std::byte> owned_pixels;
    std::shared_ptr<platform::wayland::mapped_region> mapping;

    [[nodiscard]] auto request_destroy() -> result<void>;
};

struct shm_pool_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    platform::wayland::file_descriptor fd;
    i32 size = 0;
    std::shared_ptr<platform::wayland::mapped_region> mapping;

    [[nodiscard]] auto request_create_buffer(object_id buffer, i32 offset, i32 width, i32 height,
                                             i32 stride, u32 format) -> result<void>;
    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_resize(i32 size) -> result<void>;
};

struct shm_object {
    core_protocol* core = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_create_pool(object_id pool, handle_t fd, i32 size) -> result<void>;
    [[nodiscard]] auto request_release() -> result<void>;
};

struct surface_object {
    core_protocol* core = nullptr;
    object_id id = 0;
    object_id buffer = 0;
    object_id current_buffer = 0;
    object_id opaque_region = 0;
    object_id input_region = 0;
    i32 offset_x = 0;
    i32 offset_y = 0;
    i32 buffer_scale = 1;
    i32 buffer_transform = 0;
    object_id pending_buffer = 0;
    bool buffer_pending = false;
    object_id pending_opaque_region = 0;
    object_id pending_input_region = 0;
    i32 pending_offset_x = 0;
    i32 pending_offset_y = 0;
    i32 pending_buffer_scale = 1;
    i32 pending_buffer_transform = 0;
    std::vector<base::recti> pending_damage;
    std::vector<object_id> pending_frame_callbacks;
    bool mapped_outputs = false;
    bool pending_sync_commit = false;
    std::vector<object_id> buffers_to_release;

    [[nodiscard]] auto request_destroy() -> result<void>;
    [[nodiscard]] auto request_attach(object_id buffer, i32 x, i32 y) -> result<void>;
    [[nodiscard]] auto request_damage(i32 x, i32 y, i32 width, i32 height) -> result<void>;
    [[nodiscard]] auto request_frame(object_id callback) -> result<void>;
    [[nodiscard]] auto request_set_opaque_region(object_id region) -> result<void>;
    [[nodiscard]] auto request_set_input_region(object_id region) -> result<void>;
    [[nodiscard]] auto request_commit() -> result<void>;
    [[nodiscard]] auto request_set_buffer_transform(i32 transform) -> result<void>;
    [[nodiscard]] auto request_set_buffer_scale(i32 scale) -> result<void>;
    [[nodiscard]] auto request_damage_buffer(i32 x, i32 y, i32 width, i32 height) -> result<void>;
    [[nodiscard]] auto request_offset(i32 x, i32 y) -> result<void>;
    [[nodiscard]] auto request_get_release(object_id callback) -> result<void>;
};

class core_protocol {
  public:
    explicit core_protocol(display_service& service) noexcept;

    [[nodiscard]] auto bind_global(std::string_view interface, object_id id, u32 version)
        -> result<void>;

    [[nodiscard]] auto create_surface(object_id id) -> result<void>;
    [[nodiscard]] auto create_region(object_id id) -> result<void>;
    [[nodiscard]] auto create_pool(object_id id, handle_t fd, i32 size) -> result<void>;
    [[nodiscard]] auto create_buffer(object_id id, object_id pool, i32 offset, i32 width,
                                     i32 height, i32 stride, u32 format) -> result<void>;
    [[nodiscard]] auto create_dmabuf_buffer(object_id id, platform::wayland::file_descriptor fd,
                                            i32 width, i32 height, u32 stride, u32 format,
                                            u64 modifier, bool server_created) -> result<void>;
    [[nodiscard]] auto allocate_server_object_id() noexcept -> object_id;
    [[nodiscard]] auto create_linux_buffer_params(object_id id) -> result<void>;
    auto set_dma_buf_device(std::span<const std::byte> device) -> void;
    [[nodiscard]] auto create_dmabuf_feedback(object_id id) -> result<void>;
    [[nodiscard]] auto create_layer_shell(object_id id, u32 version) -> result<void>;
    [[nodiscard]] auto create_layer_surface(object_id id, object_id surface, object_id output,
                                            u32 layer, std::string_view space) -> result<void>;
    [[nodiscard]] auto viewport_destination(object_id surface) const -> std::optional<base::recti>;
    [[nodiscard]] auto surface_buffer_scale(object_id surface) const noexcept -> i32;

    [[nodiscard]] auto subsurface(object_id surface) const noexcept -> const subsurface_object*;

    [[nodiscard]] auto subsurface_children(object_id parent) const
        -> std::vector<const subsurface_object*>;

    [[nodiscard]] auto synced_subsurface(object_id surface) const noexcept -> bool;
    [[nodiscard]] auto notify_surface(surface_object& surface) -> result<void>;
    [[nodiscard]] auto cursor_hotspot(object_id surface, i32& x, i32& y) const noexcept -> bool;
    [[nodiscard]] auto pointer_constraint(object_id surface) const -> std::optional<bool>;

    [[nodiscard]] auto pointer_region(object_id surface) const -> std::optional<object_id>;
    auto set_text_input_focus(object_id surface) -> void;
    [[nodiscard]] auto activate_input_methods(object_id surface) -> result<void>;

    [[nodiscard]] auto input_method_count() const noexcept -> usize;
    [[nodiscard]] auto send_text_input_commit(std::string_view text) -> result<void>;
    [[nodiscard]] auto send_text_input_preedit(std::string_view text) -> result<void>;

    [[nodiscard]] auto send_text_input_preedit_at(std::string_view text, i32 cursor)
        -> result<void>;
    [[nodiscard]] auto send_text_input_delete(i32 before, u32 after) -> result<void>;
    [[nodiscard]] auto send_relative_motion(u32 time_hi, u32 time_lo, f64 dx, f64 dy,
                                            f64 dx_unaccelerated, f64 dy_unaccelerated)
        -> result<void>;
    [[nodiscard]] auto apply_synced_children(object_id parent) -> result<void>;

    [[nodiscard]] auto subsurface_objects() const -> std::vector<const subsurface_object*>;

    [[nodiscard]] auto layer_geometry(object_id surface, u32 output_width, u32 output_height,
                                      i32 buffer_width, i32 buffer_height) const
        -> std::optional<layer_surface_geometry>;
    [[nodiscard]] auto configure_layer_surface(object_id surface) -> result<void>;
    [[nodiscard]] auto send_linux_buffer_created(object_id params, object_id buffer)
        -> result<void>;
    [[nodiscard]] auto send_linux_buffer_failed(object_id params) -> result<void>;
    [[nodiscard]] auto create_primary_offer(u32 source_client, object_id source_object,
                                            std::span<const std::string> mime_types)
        -> result<object_id>;
    [[nodiscard]] auto primary_source_mime_types(object_id source) const
        -> std::span<const std::string>;
    [[nodiscard]] auto send_primary_selection(object_id offer) -> result<void>;
    [[nodiscard]] auto send_primary_source_send(object_id source, std::string_view mime,
                                                handle_t fd) -> result<void>;
    [[nodiscard]] auto send_primary_source_cancelled(object_id source) -> result<void>;
    auto set_defer_frame_callbacks(bool value) noexcept -> void;
    auto discard_object(object_id id) noexcept -> void;
    [[nodiscard]] auto queue_frame_callback(object_id callback) -> result<bool>;
    [[nodiscard]] auto flush_frame_callbacks() -> result<void>;
    [[nodiscard]] auto send_buffer_release(object_id buffer) -> result<void>;
    [[nodiscard]] auto flush_buffer_releases() -> result<void>;
    auto forget_buffer(object_id buffer) noexcept -> void;
    [[nodiscard]] auto send_surface_output_state(object_id surface, bool enter) -> result<void>;

    auto configure_output(u32 width, u32 height, u32 refresh_hz) noexcept -> void;

    auto configure_outputs(std::span<const output_descriptor> outputs) noexcept -> void;

    [[nodiscard]] auto output_descriptor_for(object_id id) const
        -> std::optional<output_descriptor>;

    [[nodiscard]] auto create_output(object_id id, u32 version) -> result<void>;
    [[nodiscard]] auto create_seat(object_id id, u32 version) -> result<void>;

    [[nodiscard]] auto surface(object_id id) noexcept -> surface_object*;

    [[nodiscard]] auto buffer(object_id id) noexcept -> buffer_object*;

    [[nodiscard]] auto buffer_pixels(object_id id) noexcept -> result<std::span<const std::byte>>;

    [[nodiscard]] auto buffer_pixels_writable(object_id id) noexcept
        -> result<std::span<std::byte>>;

    [[nodiscard]] auto buffer_stride(object_id id) const noexcept -> u32;

    [[nodiscard]] auto cursor_shape(object_id device) const -> std::optional<u32>;

    [[nodiscard]] auto tearing_hint(object_id control) const -> std::optional<u32>;

    [[nodiscard]] auto commit_timer(object_id timer) const -> std::optional<u64>;

    [[nodiscard]] auto dialog_modal(object_id dialog) const -> std::optional<bool>;

    [[nodiscard]] auto content_type(object_id content_type) const -> std::optional<u32>;

    [[nodiscard]] auto toplevel_drag_attachment(object_id drag, object_id surface) const
        -> std::optional<std::pair<i32, i32>>;

    [[nodiscard]] auto workspace_active(object_id workspace) const -> std::optional<bool>;

    [[nodiscard]] auto workspace_output(object_id workspace) const -> std::optional<object_id>;

    auto set_pointer_warp_callback(pointer_warp_callback callback, void* context) noexcept -> void;

    auto set_bell_callback(bell_callback callback, void* context) noexcept -> void;

    [[nodiscard]] auto alpha_multiplier(object_id surface) const -> std::optional<u32>;

    [[nodiscard]] auto blur_region(object_id surface) const -> std::optional<object_id>;

    [[nodiscard]] auto alpha_mode(object_id surface) const -> std::optional<u32>;

    [[nodiscard]] auto coefficients_and_range(object_id surface) const
        -> std::optional<std::pair<u32, u32>>;

    [[nodiscard]] auto toplevel_tag(object_id toplevel) const -> std::optional<std::string>;

    [[nodiscard]] auto toplevel_description(object_id toplevel) const -> std::optional<std::string>;

    [[nodiscard]] auto xwayland_serial(object_id surface) const
        -> std::optional<std::pair<u32, u32>>;

    [[nodiscard]] auto security_context_committed(object_id context) const -> std::optional<bool>;

    [[nodiscard]] auto security_context_app_id(object_id context) const
        -> std::optional<std::string>;

    [[nodiscard]] auto data_control_selection(object_id device) const -> std::optional<object_id>;

    [[nodiscard]] auto fullscreen_surface() const -> std::optional<object_id>;

    [[nodiscard]] auto keyboard_grab(object_id surface) const -> std::optional<bool>;

    [[nodiscard]] auto syncobj_acquire(object_id surface) const
        -> std::optional<std::pair<object_id, u64>>;

    [[nodiscard]] auto syncobj_release(object_id surface) const
        -> std::optional<std::pair<object_id, u64>>;

    [[nodiscard]] auto capture_source(object_id source) const -> std::optional<object_id>;

    [[nodiscard]] auto color_surface_description(object_id surface) const
        -> std::optional<std::pair<object_id, u32>>;

    [[nodiscard]] auto color_description_ready(object_id description) const -> std::optional<bool>;

    [[nodiscard]] auto color_icc_size(object_id creator) const -> std::optional<u32>;

    auto set_session_lock_callback(session_lock_callback callback, void* context) noexcept -> void;

    auto set_text_input_activation_callback(text_input_activation_callback callback,
                                            void* context) noexcept -> void;

    auto set_text_input_state_callback(text_input_state_callback callback, void* context) noexcept
        -> void;

    auto set_capture_pixels_callback(capture_pixels_callback callback, void* context) noexcept
        -> void;

    auto set_activation_callback(activation_callback callback, void* context) noexcept -> void;

    auto set_subsurface_order_callback(subsurface_order_callback callback, void* context) noexcept
        -> void;

    auto set_viewport_source_callback(viewport_source_callback callback, void* context) noexcept
        -> void;

    [[nodiscard]] auto send_input_method_context_state(std::string_view text, i32 cursor,
                                                       i32 anchor, u32 hint, u32 purpose)
        -> result<void>;

    auto set_input_method_text_callbacks(input_method_text_callback commit,
                                         input_method_preedit_callback preedit,
                                         input_method_delete_callback deletion,
                                         void* context) noexcept -> void;

    auto set_input_method_key_callbacks(input_method_key_callback key,
                                        input_method_modifiers_callback modifiers,
                                        void* context) noexcept -> void;

    [[nodiscard]] auto update_idle(u64 idle_ms) -> result<void>;

    [[nodiscard]] auto send_gesture_begin(gesture_kind kind, u32 serial, u32 time,
                                          object_id surface, u32 fingers) -> result<void>;

    [[nodiscard]] auto send_gesture_update(gesture_kind kind, u32 time, f64 dx, f64 dy, f64 scale,
                                           f64 rotation) -> result<void>;

    [[nodiscard]] auto send_gesture_end(gesture_kind kind, u32 serial, u32 time, bool cancelled)
        -> result<void>;

    [[nodiscard]] auto send_tablet_proximity_in(object_id tool, u32 serial, object_id tablet,
                                                object_id surface) -> result<void>;

    [[nodiscard]] auto send_tablet_proximity_out(object_id tool) -> result<void>;

    [[nodiscard]] auto send_tablet_down(object_id tool, u32 serial) -> result<void>;

    [[nodiscard]] auto send_tablet_up(object_id tool) -> result<void>;

    [[nodiscard]] auto send_tablet_motion(object_id tool, f64 x, f64 y) -> result<void>;

    [[nodiscard]] auto send_tablet_pressure(object_id tool, u32 pressure) -> result<void>;

    [[nodiscard]] auto send_tablet_button(object_id tool, u32 serial, u32 button, bool pressed)
        -> result<void>;

    [[nodiscard]] auto send_tablet_frame(object_id tool, u32 time) -> result<void>;

    [[nodiscard]] auto first_tablet_tool() const noexcept -> object_id;

    [[nodiscard]] auto input_method_grab_active() const noexcept -> bool;

    [[nodiscard]] auto explicit_acquire_fence(object_id surface) const -> std::optional<bool>;

    [[nodiscard]] auto send_input_timestamps(u32 seconds_hi, u32 seconds_lo, u32 nanoseconds)
        -> result<void>;

    [[nodiscard]] auto fifo_barrier(object_id surface) const
        -> std::optional<std::pair<bool, bool>>;

    [[nodiscard]] auto icon_name(object_id icon) const -> std::optional<std::string>;

    [[nodiscard]] auto icon_buffer_scale(object_id icon) const -> std::optional<i32>;

    [[nodiscard]] auto toplevel_icon(object_id toplevel) const -> std::optional<object_id>;

    [[nodiscard]] auto announce_foreign_toplevel(object_id toplevel, object_id surface)
        -> result<void>;

    auto close_foreign_toplevel(object_id toplevel) noexcept -> void;

    [[nodiscard]] auto keyboards() const noexcept -> std::span<const object_id>;

    [[nodiscard]] auto pointers() const noexcept -> std::span<const object_id>;

    [[nodiscard]] auto touches() const noexcept -> std::span<const object_id>;

    [[nodiscard]] auto send_keyboard_keymap(object_id id) -> result<void>;
    [[nodiscard]] auto send_ime_key(u32 time_ms, u32 key, bool pressed) -> result<void>;

    [[nodiscard]] auto send_ime_modifiers(u32 depressed, u32 latched, u32 locked, u32 group)
        -> result<void>;
    auto set_keyboard_keymap(std::string_view keymap) -> void;

    [[nodiscard]] auto create_data_offer(u32 source_client, object_id source_object,
                                         std::span<const std::string> mime_types, u32 actions)
        -> result<object_id>;
    [[nodiscard]] auto data_source_mime_types(object_id source) const
        -> std::span<const std::string>;
    [[nodiscard]] auto data_source_actions(object_id source) const noexcept -> u32;
    [[nodiscard]] auto send_selection(object_id offer) -> result<void>;
    [[nodiscard]] auto send_data_source_send(object_id source, std::string_view mime, handle_t fd)
        -> result<void>;
    [[nodiscard]] auto send_data_source_target(object_id source, std::string_view mime)
        -> result<void>;
    [[nodiscard]] auto send_data_source_cancelled(object_id source) -> result<void>;
    [[nodiscard]] auto send_data_source_action(object_id source, u32 action) -> result<void>;
    [[nodiscard]] auto send_data_source_dnd_drop_performed(object_id source) -> result<void>;
    [[nodiscard]] auto send_data_source_dnd_finished(object_id source) -> result<void>;
    [[nodiscard]] auto send_data_offer_event(object_id offer) -> result<void>;
    [[nodiscard]] auto send_data_device_enter(u32 serial, object_id surface, f64 x, f64 y,
                                              object_id offer) -> result<void>;
    [[nodiscard]] auto send_data_device_leave() -> result<void>;
    [[nodiscard]] auto send_data_device_motion(u32 time_ms, f64 x, f64 y) -> result<void>;
    [[nodiscard]] auto send_data_device_drop() -> result<void>;
    auto destroy_data_offer(object_id offer) -> void;

    auto set_surface_commit_callback(surface_commit_callback callback, void* context) noexcept
        -> void;

    [[nodiscard]] auto service() noexcept -> display_service&;

    auto notify_commit(const surface_commit_event& event) noexcept -> void;

  private:
    friend struct seat_object;
    friend struct subcompositor_object;
    friend struct xdg_output_manager_object;
    friend struct viewporter_object;
    friend struct presentation_object;
    friend struct activation_object;
    friend struct fractional_scale_manager_object;
    friend struct decoration_manager_object;
    friend struct data_device_manager_object;
    friend struct data_offer_object;
    friend struct data_source_object;
    friend struct data_device_object;
    friend struct linux_buffer_params_object;
    friend struct linux_dmabuf_object;
    friend struct layer_surface_object;
    friend struct layer_shell_object;
    friend struct primary_source_object;
    friend struct primary_offer_object;
    friend struct primary_device_object;
    friend struct primary_manager_object;
    friend struct idle_inhibit_manager_object;
    friend struct idle_inhibitor_object;
    friend struct shortcuts_manager_object;
    friend struct shortcuts_inhibitor_object;
    friend struct relative_pointer_manager_object;
    friend struct relative_pointer_object;
    friend struct pointer_constraints_object;
    friend struct locked_pointer_object;
    friend struct confined_pointer_object;
    friend struct exporter_object;
    friend struct importer_object;
    friend struct exported_object;
    friend struct imported_object;
    friend struct tablet_manager_object;
    friend struct xdg_wm_dialog_object;
    friend struct content_type_manager_object;
    friend struct alpha_modifier_object;
    friend struct background_effect_manager_object;
    friend struct color_representation_manager_object;
    friend struct security_context_manager_object;
    friend struct data_control_manager_object;
    friend struct output_capture_source_manager_object;
    friend struct toplevel_capture_source_manager_object;
    friend struct capture_manager_object;
    friend struct subsurface_object;
    friend struct viewport_object;
    friend struct color_manager_object;
    friend struct color_description_object;
    friend struct color_output_object;
    friend struct color_feedback_object;
    friend struct color_icc_creator_object;
    friend struct color_params_creator_object;
    friend struct capture_session_object;
    friend struct capture_cursor_session_object;
    friend struct surface_synchronization_object;
    friend struct capture_frame_object;
    friend struct explicit_synchronization_object;
    friend struct data_control_device_object;
    friend struct data_control_offer_object;
    friend struct fullscreen_shell_object;
    friend struct keyboard_grab_manager_object;
    friend struct syncobj_manager_object;
    friend struct drm_lease_device_object;
    friend struct drm_lease_request_object;
    friend struct toplevel_tag_manager_object;
    friend struct xwayland_shell_object;
    friend struct input_timestamps_manager_object;
    friend struct pointer_warp_object;
    friend struct system_bell_object;
    friend struct transient_seat_manager_object;
    friend struct fifo_manager_object;
    friend struct toplevel_icon_manager_object;
    friend struct toplevel_drag_manager_object;
    friend struct workspace_manager_object;
    friend struct workspace_group_object;
    friend struct foreign_toplevel_list_object;
    friend struct session_manager_object;
    friend struct session_object;
    friend struct gesture_manager_object;
    friend struct cursor_shape_manager_object;
    friend struct single_pixel_buffer_manager_object;
    friend struct single_pixel_buffer_object;
    friend struct commit_timing_manager_object;
    friend struct tearing_control_manager_object;
    friend struct idle_notifier_object;
    friend struct session_lock_manager_object;
    friend struct session_lock_object;
    friend struct session_lock_surface_object;
    friend struct tablet_object;
    friend struct tablet_tool_object;
    friend struct tablet_pad_object;
    friend struct text_input_manager_object;
    friend struct text_input_object;
    friend struct input_method_object;
    friend struct input_method_context_object;
    friend struct input_panel_manager_object;
    friend struct input_panel_surface_object;

    [[nodiscard]] auto send_foreign_handle(foreign_toplevel_list_object& list, object_id toplevel,
                                           object_id surface) -> result<void>;
    [[nodiscard]] auto find_workspace_manager(object_id manager_id) noexcept
        -> workspace_manager_object*;
    [[nodiscard]] auto send_workspace_events(workspace_manager_object& manager,
                                             workspace_object& workspace) -> result<void>;
    [[nodiscard]] auto create_color_description(object_id description) -> result<void>;
    [[nodiscard]] auto forward_text_input_state(object_id context) -> result<void>;

    [[nodiscard]] auto broadcast_data_control_selection(data_control_device_object& device,
                                                        data_control_source_object* source,
                                                        bool primary) -> result<void>;
    [[nodiscard]] auto send_shm_formats(object_id id) -> result<void>;
    [[nodiscard]] auto send_output_events(object_id id, u32 version) -> result<void>;
    [[nodiscard]] auto send_seat_events(object_id id, u32 version) -> result<void>;

    template <typename T>
    auto store(std::vector<std::unique_ptr<T>>& objects, T object) -> T* {
        const object_id reused = object.id;
        std::erase_if(objects, [reused](const std::unique_ptr<T>& existing) {
            return existing->id == reused;
        });
        auto held = std::make_unique<T>(std::move(object));
        T* pointer = held.get();
        objects.push_back(std::move(held));
        return pointer;
    }

    display_service* service_;
    std::vector<std::unique_ptr<compositor_object>> compositors_;
    std::vector<std::unique_ptr<region_object>> regions_;
    std::vector<std::unique_ptr<buffer_object>> buffers_;
    std::vector<std::unique_ptr<shm_pool_object>> pools_;
    std::vector<std::unique_ptr<shm_object>> shms_;
    std::vector<std::unique_ptr<surface_object>> surfaces_;
    std::vector<std::unique_ptr<output_object>> outputs_;
    std::vector<std::unique_ptr<seat_object>> seats_;
    std::vector<std::unique_ptr<pointer_object>> pointers_;
    std::vector<std::unique_ptr<keyboard_object>> keyboards_;
    std::vector<std::unique_ptr<touch_object>> touches_;
    std::vector<std::unique_ptr<presentation_object>> presentations_;
    std::vector<std::unique_ptr<presentation_feedback_object>> presentation_feedbacks_;
    std::vector<std::unique_ptr<activation_object>> activations_;
    std::vector<std::unique_ptr<activation_token_object>> activation_tokens_;
    std::vector<std::unique_ptr<viewporter_object>> viewporters_;
    std::vector<std::unique_ptr<viewport_object>> viewports_;
    std::vector<std::unique_ptr<fractional_scale_manager_object>> fractional_scale_managers_;
    std::vector<std::unique_ptr<fractional_scale_object>> fractional_scales_;
    std::vector<std::unique_ptr<decoration_manager_object>> decoration_managers_;
    std::vector<std::unique_ptr<toplevel_decoration_object>> toplevel_decorations_;
    std::vector<std::unique_ptr<xdg_output_manager_object>> xdg_output_managers_;
    std::vector<std::unique_ptr<xdg_output_object>> xdg_outputs_;
    std::vector<std::unique_ptr<subcompositor_object>> subcompositors_;
    std::vector<std::unique_ptr<subsurface_object>> subsurfaces_;
    std::vector<std::unique_ptr<data_device_manager_object>> data_managers_;
    std::vector<std::unique_ptr<data_device_object>> data_devices_;
    std::vector<std::unique_ptr<data_source_object>> data_sources_;
    std::vector<std::unique_ptr<data_offer_object>> data_offers_;
    std::vector<std::unique_ptr<linux_dmabuf_object>> linux_dmabufs_;
    std::vector<std::unique_ptr<linux_buffer_params_object>> linux_buffer_params_;
    std::vector<std::unique_ptr<linux_dmabuf_feedback_object>> dmabuf_feedbacks_;
    std::array<std::byte, 8> dma_buf_device_{};
    std::vector<std::unique_ptr<layer_shell_object>> layer_shells_;
    std::vector<std::unique_ptr<layer_surface_object>> layer_surfaces_;
    std::vector<std::unique_ptr<primary_manager_object>> primary_managers_;
    std::vector<std::unique_ptr<primary_device_object>> primary_devices_;
    std::vector<std::unique_ptr<primary_source_object>> primary_sources_;
    std::vector<std::unique_ptr<primary_offer_object>> primary_offers_;
    std::vector<std::unique_ptr<idle_inhibit_manager_object>> idle_managers_;
    std::vector<std::unique_ptr<idle_inhibitor_object>> idle_inhibitors_;
    std::vector<std::unique_ptr<shortcuts_manager_object>> shortcuts_managers_;
    std::vector<std::unique_ptr<shortcuts_inhibitor_object>> shortcuts_inhibitors_;
    std::vector<std::unique_ptr<relative_pointer_manager_object>> relative_pointer_managers_;
    std::vector<std::unique_ptr<relative_pointer_object>> relative_pointers_;
    std::vector<std::unique_ptr<pointer_constraints_object>> pointer_constraint_managers_;
    std::vector<std::unique_ptr<locked_pointer_object>> locked_pointers_;
    std::vector<std::unique_ptr<confined_pointer_object>> confined_pointers_;
    std::vector<std::unique_ptr<exporter_object>> exporters_;
    std::vector<std::unique_ptr<importer_object>> importers_;
    std::vector<std::unique_ptr<exported_object>> exported_surfaces_;
    std::vector<std::unique_ptr<imported_object>> imported_surfaces_;
    std::vector<std::unique_ptr<tablet_manager_object>> tablet_managers_;
    std::vector<std::unique_ptr<tablet_seat_object>> tablet_seats_;
    std::vector<std::unique_ptr<tablet_object>> tablets_;
    std::vector<std::unique_ptr<tablet_tool_object>> tablet_tools_;
    std::vector<std::unique_ptr<tablet_pad_object>> tablet_pads_;
    std::vector<std::unique_ptr<gesture_manager_object>> gesture_managers_;
    std::vector<std::unique_ptr<gesture_object>> gestures_;
    std::vector<std::unique_ptr<cursor_shape_manager_object>> cursor_shape_managers_;
    std::vector<std::unique_ptr<cursor_shape_device_object>> cursor_shape_devices_;
    std::vector<std::unique_ptr<single_pixel_buffer_manager_object>> single_pixel_managers_;
    std::vector<std::unique_ptr<commit_timing_manager_object>> commit_timing_managers_;
    std::vector<std::unique_ptr<commit_timer_object>> commit_timers_;
    std::vector<std::unique_ptr<tearing_control_manager_object>> tearing_managers_;
    std::vector<std::unique_ptr<tearing_control_object>> tearing_controls_;
    std::vector<std::unique_ptr<idle_notifier_object>> idle_notifiers_;
    std::vector<std::unique_ptr<idle_notification_object>> idle_notifications_;
    std::vector<std::unique_ptr<session_lock_manager_object>> session_lock_managers_;
    std::vector<std::unique_ptr<session_lock_object>> session_locks_;
    std::vector<std::unique_ptr<session_lock_surface_object>> session_lock_surfaces_;
    std::vector<std::unique_ptr<xdg_wm_dialog_object>> xdg_wm_dialogs_;
    std::vector<std::unique_ptr<xdg_dialog_object>> xdg_dialogs_;
    std::vector<std::unique_ptr<foreign_toplevel_list_object>> foreign_toplevel_lists_;
    std::vector<std::unique_ptr<foreign_toplevel_handle_object>> foreign_toplevel_handles_;
    std::vector<std::unique_ptr<session_manager_object>> session_managers_;
    std::vector<std::unique_ptr<session_object>> sessions_;
    std::vector<std::unique_ptr<toplevel_session_object>> toplevel_sessions_;
    std::vector<std::unique_ptr<content_type_manager_object>> content_type_managers_;
    std::vector<std::unique_ptr<content_type_object>> content_types_;
    std::vector<std::unique_ptr<toplevel_drag_manager_object>> toplevel_drag_managers_;
    std::vector<std::unique_ptr<toplevel_drag_object>> toplevel_drags_;
    std::vector<std::unique_ptr<workspace_manager_object>> workspace_managers_;
    std::vector<std::unique_ptr<workspace_group_object>> workspace_groups_;
    std::vector<std::unique_ptr<workspace_object>> workspaces_;
    std::vector<std::unique_ptr<alpha_modifier_object>> alpha_modifiers_;
    std::vector<std::unique_ptr<alpha_modifier_surface_object>> alpha_modifier_surfaces_;
    std::vector<std::unique_ptr<fifo_manager_object>> fifo_managers_;
    std::vector<std::unique_ptr<fifo_object>> fifos_;
    std::vector<std::unique_ptr<toplevel_icon_manager_object>> toplevel_icon_managers_;
    std::vector<std::unique_ptr<toplevel_icon_object>> toplevel_icons_;
    std::vector<std::unique_ptr<background_effect_manager_object>> background_effect_managers_;
    std::vector<std::unique_ptr<background_effect_surface_object>> background_effect_surfaces_;
    std::vector<std::unique_ptr<pointer_warp_object>> pointer_warps_;
    std::vector<std::unique_ptr<system_bell_object>> system_bells_;
    std::vector<std::unique_ptr<transient_seat_manager_object>> transient_seat_managers_;
    std::vector<std::unique_ptr<transient_seat_object>> transient_seats_;
    std::vector<std::unique_ptr<color_representation_manager_object>>
        color_representation_managers_;
    std::vector<std::unique_ptr<color_representation_surface_object>>
        color_representation_surfaces_;
    std::vector<std::unique_ptr<toplevel_tag_manager_object>> toplevel_tag_managers_;
    std::vector<std::unique_ptr<xwayland_shell_object>> xwayland_shells_;
    std::vector<std::unique_ptr<xwayland_surface_object>> xwayland_surfaces_;
    std::vector<std::unique_ptr<input_timestamps_manager_object>> input_timestamps_managers_;
    std::vector<std::unique_ptr<input_timestamps_object>> input_timestamps_;
    std::vector<std::unique_ptr<security_context_manager_object>> security_context_managers_;
    std::vector<std::unique_ptr<security_context_object>> security_contexts_;
    std::vector<std::unique_ptr<drm_lease_device_object>> drm_lease_devices_;
    std::vector<std::unique_ptr<drm_lease_request_object>> drm_lease_requests_;
    std::vector<std::unique_ptr<drm_lease_object>> drm_leases_;
    std::vector<std::unique_ptr<data_control_manager_object>> data_control_managers_;
    std::vector<std::unique_ptr<data_control_device_object>> data_control_devices_;
    std::vector<std::unique_ptr<data_control_source_object>> data_control_sources_;
    std::vector<std::unique_ptr<data_control_offer_object>> data_control_offers_;
    std::vector<std::unique_ptr<fullscreen_shell_object>> fullscreen_shells_;
    std::vector<std::unique_ptr<fullscreen_feedback_object>> fullscreen_feedbacks_;
    std::vector<std::unique_ptr<keyboard_grab_manager_object>> keyboard_grab_managers_;
    std::vector<std::unique_ptr<keyboard_grab_object>> keyboard_grabs_;
    std::vector<std::unique_ptr<syncobj_manager_object>> syncobj_managers_;
    std::vector<std::unique_ptr<syncobj_timeline_object>> syncobj_timelines_;
    std::vector<std::unique_ptr<syncobj_surface_object>> syncobj_surfaces_;
    std::vector<std::unique_ptr<output_capture_source_manager_object>> capture_source_managers_;
    std::vector<std::unique_ptr<toplevel_capture_source_manager_object>>
        toplevel_capture_source_managers_;
    std::vector<std::unique_ptr<capture_source_object>> capture_sources_;
    std::vector<std::unique_ptr<capture_manager_object>> capture_managers_;
    std::vector<std::unique_ptr<capture_session_object>> capture_sessions_;
    std::vector<std::unique_ptr<capture_cursor_session_object>> capture_cursor_sessions_;
    std::vector<std::unique_ptr<capture_frame_object>> capture_frames_;
    std::vector<std::unique_ptr<explicit_synchronization_object>> explicit_synchronizations_;
    std::vector<std::unique_ptr<surface_synchronization_object>> surface_synchronizations_;
    std::vector<std::unique_ptr<buffer_release_object>> buffer_releases_;
    std::vector<std::unique_ptr<color_manager_object>> color_managers_;
    std::vector<std::unique_ptr<color_output_object>> color_outputs_;
    std::vector<std::unique_ptr<color_surface_object>> color_surfaces_;
    std::vector<std::unique_ptr<color_feedback_object>> color_feedbacks_;
    std::vector<std::unique_ptr<color_icc_creator_object>> color_icc_creators_;
    std::vector<std::unique_ptr<color_params_creator_object>> color_params_creators_;
    std::vector<std::unique_ptr<color_description_object>> color_descriptions_;
    std::vector<std::unique_ptr<color_information_object>> color_informations_;
    std::vector<std::unique_ptr<color_reference_object>> color_references_;
    std::vector<std::unique_ptr<text_input_manager_object>> text_input_managers_;
    std::vector<std::unique_ptr<text_input_object>> text_inputs_;
    std::vector<std::unique_ptr<input_method_object>> input_methods_;
    std::vector<std::unique_ptr<input_method_context_object>> input_method_contexts_;
    std::vector<std::unique_ptr<input_panel_manager_object>> input_panel_managers_;
    std::vector<std::unique_ptr<input_panel_surface_object>> input_panel_surfaces_;
    object_id text_input_focus_ = 0;
    std::vector<object_id> pointer_ids_;
    std::string keyboard_keymap_;
    std::vector<object_id> keyboard_ids_;
    std::vector<object_id> touch_ids_;
    u32 output_width_ = 1280;
    u32 output_height_ = 720;
    u32 output_refresh_hz_ = 60;
    std::vector<output_descriptor> output_descriptors_;
    u32 next_output_index_ = 0;
    surface_commit_callback commit_callback_ = nullptr;
    void* commit_context_ = nullptr;
    session_lock_callback session_lock_callback_ = nullptr;
    text_input_activation_callback text_input_activation_callback_ = nullptr;
    text_input_state_callback text_input_state_callback_ = nullptr;
    capture_pixels_callback capture_pixels_callback_ = nullptr;
    void* capture_pixels_context_ = nullptr;
    activation_callback activation_callback_ = nullptr;
    void* activation_context_ = nullptr;
    subsurface_order_callback subsurface_order_callback_ = nullptr;
    void* subsurface_order_context_ = nullptr;
    viewport_source_callback viewport_source_callback_ = nullptr;
    void* viewport_source_context_ = nullptr;
    void* text_input_state_context_ = nullptr;
    void* text_input_activation_context_ = nullptr;
    input_method_text_callback input_method_commit_callback_ = nullptr;
    input_method_preedit_callback input_method_preedit_callback_ = nullptr;
    input_method_delete_callback input_method_delete_callback_ = nullptr;
    input_method_key_callback input_method_key_callback_ = nullptr;
    input_method_modifiers_callback input_method_modifiers_callback_ = nullptr;
    void* input_method_text_context_ = nullptr;
    void* session_lock_context_ = nullptr;
    pointer_warp_callback pointer_warp_callback_ = nullptr;
    void* pointer_warp_context_ = nullptr;
    bell_callback bell_callback_ = nullptr;
    void* bell_context_ = nullptr;
    object_id input_panel_surface_ = 0;
    object_id next_server_id_ = 0xff000000;
    u32 next_color_identity_ = 1;
    bool defer_frame_callbacks_ = false;
    std::vector<object_id> deferred_frame_callbacks_;
};

}
