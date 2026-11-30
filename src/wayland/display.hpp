// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <base/result.hpp>
#include <wayland/connection.hpp>
#include <wayland/core.hpp>
#include <wayland/object_table.hpp>
#include <wayland/xdg_shell.hpp>

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pwm::wayland {

struct registry_global {
    u32 name = 0;
    std::string interface;
    u32 version = 1;
};

class display_service;

struct presentation_feedback_event {
    object_id feedback = 0;
    object_id surface = 0;
};

using presentation_feedback_callback = auto (*)(void* context,
                                                const presentation_feedback_event& event) -> void;

struct data_source_event {
    object_id source = 0;
    u32 serial = 0;
    u32 actions = 0;
    std::span<const std::string> mime_types;
};

struct cursor_event {
    object_id surface = 0;
    i32 hotspot_x = 0;
    i32 hotspot_y = 0;
};

using cursor_callback = auto (*)(void* context, const cursor_event& event) -> void;

using data_source_callback = auto (*)(void* context, const data_source_event& event) -> void;
using data_source_destroyed_callback = auto (*)(void* context, object_id source) -> void;

struct data_offer_receive_event {
    object_id offer = 0;
    u32 source_client = 0;
    object_id source_object = 0;
    std::string_view mime_type;
    handle_t fd = -1;
};

using data_offer_receive_callback = auto (*)(void* context, const data_offer_receive_event& event)
    -> void;

struct data_offer_accept_event {
    object_id offer = 0;
    u32 source_client = 0;
    object_id source_object = 0;
    u32 serial = 0;
    std::string_view mime_type;
};

using data_offer_accept_callback = auto (*)(void* context, const data_offer_accept_event& event)
    -> void;

struct data_drag_event {
    object_id source = 0;
    object_id origin = 0;
    object_id icon = 0;
    u32 serial = 0;
};

using data_drag_callback = auto (*)(void* context, const data_drag_event& event) -> void;

struct data_offer_actions_event {
    object_id offer = 0;
    u32 source_client = 0;
    object_id source_object = 0;
    u32 source_actions = 0;
    u32 action = 0;
};

using data_offer_actions_callback = auto (*)(void* context, const data_offer_actions_event& event)
    -> void;

struct data_offer_finished_event {
    object_id offer = 0;
    u32 source_client = 0;
    object_id source_object = 0;
};

using data_offer_finished_callback = auto (*)(void* context, const data_offer_finished_event& event)
    -> void;

struct primary_source_event {
    object_id source = 0;
    u32 serial = 0;
    std::span<const std::string> mime_types;
};

using primary_source_callback = auto (*)(void* context, const primary_source_event& event) -> void;
using primary_source_destroyed_callback = auto (*)(void* context, object_id source) -> void;

struct primary_offer_receive_event {
    object_id offer = 0;
    u32 source_client = 0;
    object_id source_object = 0;
    std::string_view mime_type;
    handle_t fd = -1;
};

using primary_offer_receive_callback = auto (*)(void* context,
                                                const primary_offer_receive_event& event) -> void;

struct display_object {
    display_service* service = nullptr;

    [[nodiscard]] auto request_sync(object_id callback) -> result<void>;
    [[nodiscard]] auto request_get_registry(object_id registry) -> result<void>;
};

struct registry_object {
    display_service* service = nullptr;
    object_id id = 0;

    [[nodiscard]] auto request_bind(u32 name, std::string_view interface, u32 version,
                                    object_id new_id) -> result<void>;
};

class display_service {
  public:
    explicit display_service(connection& connection) noexcept;

    [[nodiscard]] auto start() -> result<void>;

    [[nodiscard]] auto add_global(std::string_view interface, u32 version) -> u32;

    [[nodiscard]] auto announce_global(u32 name) -> result<void>;

    [[nodiscard]] auto withdraw_global(u32 name) -> result<void>;

    auto advertise_core(u32 output_width, u32 output_height, u32 refresh_hz) -> void;

    auto configure_output(u32 width, u32 height, u32 refresh_hz) -> void;

    auto configure_outputs(std::span<const output_descriptor> outputs) -> void;

    [[nodiscard]] auto output_descriptor_for(object_id id) const
        -> std::optional<output_descriptor>;

    [[nodiscard]] auto globals() const noexcept -> const std::vector<registry_global>&;

    [[nodiscard]] auto next_serial() noexcept -> u32;

    [[nodiscard]] auto send_registry_globals(object_id registry) -> result<void>;

    [[nodiscard]] auto connection_ref() noexcept -> connection&;

    [[nodiscard]] auto queue_event(const protocol_writer& writer) -> result<void>;

    [[nodiscard]] auto destroy_object(object_id id) -> result<void>;

    auto set_keyboard_keymap(std::string_view keymap) -> void;

    auto queue_discard(object_id id) noexcept -> void;

    auto process_discards() noexcept -> void;

    [[nodiscard]] auto bind_global(std::string_view interface, object_id id, u32 version)
        -> result<void>;

    [[nodiscard]] auto send_callback_done(object_id callback, u32 data) -> result<void>;

    [[nodiscard]] auto send_delete_id(object_id id) -> result<void>;

    [[nodiscard]] auto keyboards() const noexcept -> std::span<const object_id>;

    [[nodiscard]] auto send_keyboard_enter(object_id surface) -> result<void>;

    [[nodiscard]] auto send_keyboard_key(u32 time_ms, u32 key, bool pressed) -> result<void>;

    [[nodiscard]] auto send_ime_key(u32 time_ms, u32 key, bool pressed) -> result<void>;

    [[nodiscard]] auto send_ime_modifiers(u32 depressed, u32 latched, u32 locked, u32 group)
        -> result<void>;

    [[nodiscard]] auto send_keyboard_modifiers(u32 depressed, u32 latched, u32 locked, u32 group)
        -> result<void>;

    [[nodiscard]] auto send_pointer_enter(object_id surface, f64 x, f64 y) -> result<void>;

    [[nodiscard]] auto send_pointer_leave(object_id surface) -> result<void>;

    [[nodiscard]] auto send_pointer_motion(u32 time_ms, f64 x, f64 y) -> result<void>;

    [[nodiscard]] auto send_pointer_button(u32 time_ms, u32 button, bool pressed) -> result<void>;

    [[nodiscard]] auto send_pointer_axis(u32 time_ms, u32 axis, f64 value) -> result<void>;

    [[nodiscard]] auto send_pointer_frame() -> result<void>;

    [[nodiscard]] auto send_touch_down(object_id surface, u32 time_ms, i32 id, f64 x, f64 y)
        -> result<void>;

    [[nodiscard]] auto send_touch_up(u32 time_ms, i32 id) -> result<void>;

    [[nodiscard]] auto send_touch_motion(u32 time_ms, i32 id, f64 x, f64 y) -> result<void>;

    [[nodiscard]] auto send_touch_frame() -> result<void>;

    auto set_surface_commit_callback(surface_commit_callback callback, void* context) noexcept
        -> void;

    auto set_presentation_feedback_callback(presentation_feedback_callback callback,
                                            void* context) noexcept -> void;

    [[nodiscard]] auto request_presentation_feedback(object_id feedback, object_id surface)
        -> result<void>;

    [[nodiscard]] auto send_presentation_feedback(object_id feedback, u32 seconds_low,
                                                  u32 nanoseconds, u32 refresh_ns) -> result<void>;

    auto set_data_source_callback(data_source_callback callback, void* context) noexcept -> void;

    auto set_data_source_destroyed_callback(data_source_destroyed_callback callback,
                                            void* context) noexcept -> void;

    auto set_data_offer_receive_callback(data_offer_receive_callback callback,
                                         void* context) noexcept -> void;

    auto set_data_offer_accept_callback(data_offer_accept_callback callback, void* context) noexcept
        -> void;

    [[nodiscard]] auto notify_data_source(object_id source, u32 serial) -> result<void>;

    [[nodiscard]] auto notify_data_source_destroyed(object_id source) -> void;

    [[nodiscard]] auto data_source_mime_types(object_id source) const
        -> std::span<const std::string>;

    [[nodiscard]] auto data_source_actions(object_id source) const noexcept -> u32;

    [[nodiscard]] auto create_data_offer(u32 source_client, object_id source_object,
                                         std::span<const std::string> mime_types, u32 actions)
        -> result<object_id>;

    [[nodiscard]] auto send_selection(object_id offer) -> result<void>;

    auto set_cursor_callback(cursor_callback callback, void* context) noexcept -> void;

    auto notify_cursor(object_id surface, i32 hotspot_x, i32 hotspot_y) -> void;

    [[nodiscard]] auto cursor_hotspot(object_id surface, i32& x, i32& y) const noexcept -> bool;

    [[nodiscard]] auto pointer_constraint(object_id surface) const -> std::optional<bool>;

    [[nodiscard]] auto buffer_pixels(object_id id) -> result<std::span<const std::byte>>;

    [[nodiscard]] auto buffer_pixels_writable(object_id id) -> result<std::span<std::byte>>;

    [[nodiscard]] auto buffer_stride(object_id id) const noexcept -> u32;

    [[nodiscard]] auto cursor_shape(object_id device) const -> std::optional<u32>;

    [[nodiscard]] auto tearing_hint(object_id control) const -> std::optional<u32>;

    [[nodiscard]] auto commit_timer(object_id timer) const -> std::optional<u64>;

    [[nodiscard]] auto toplevel_listings() const -> std::vector<toplevel_listing>;

    [[nodiscard]] auto dialog_modal(object_id dialog) const -> std::optional<bool>;

    [[nodiscard]] auto content_type(object_id content_type) const -> std::optional<u32>;

    [[nodiscard]] auto toplevel_drag_attachment(object_id drag, object_id surface) const
        -> std::optional<std::pair<i32, i32>>;

    [[nodiscard]] auto workspace_active(object_id workspace) const -> std::optional<bool>;

    [[nodiscard]] auto workspace_output(object_id workspace) const -> std::optional<object_id>;

    [[nodiscard]] auto pointer_region(object_id surface) const -> std::optional<object_id>;

    auto set_activation_callback(activation_callback callback, void* context) noexcept -> void;

    auto set_subsurface_order_callback(subsurface_order_callback callback, void* context) noexcept
        -> void;

    auto set_viewport_source_callback(viewport_source_callback callback, void* context) noexcept
        -> void;

    [[nodiscard]] auto toplevel_size_limits(object_id toplevel) const
        -> std::optional<std::array<i32, 4>>;

    [[nodiscard]] auto assign_popup_parent(object_id popup, object_id parent_surface,
                                           i32 parent_width, i32 parent_height) -> result<void>;

    [[nodiscard]] auto popup_parent(object_id popup) const -> std::optional<object_id>;

    [[nodiscard]] auto popup_bounds(object_id popup) const -> std::optional<std::array<i32, 4>>;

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

    [[nodiscard]] auto activate_input_methods(object_id surface) -> result<void>;

    [[nodiscard]] auto input_method_count() const noexcept -> usize;

    [[nodiscard]] auto keyboard_count() const noexcept -> usize;

    [[nodiscard]] auto send_text_input_commit(std::string_view text) -> result<void>;

    [[nodiscard]] auto send_text_input_preedit(std::string_view text) -> result<void>;

    [[nodiscard]] auto send_text_input_preedit_at(std::string_view text, i32 cursor)
        -> result<void>;

    [[nodiscard]] auto send_text_input_delete(i32 before, u32 after) -> result<void>;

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

    auto set_dma_buf_device(std::span<const std::byte> device) -> void;

    [[nodiscard]] auto send_relative_motion(u32 time_hi, u32 time_lo, f64 dx, f64 dy,
                                            f64 dx_unaccelerated, f64 dy_unaccelerated)
        -> result<void>;

    auto set_defer_frame_callbacks(bool value) noexcept -> void;

    [[nodiscard]] auto flush_frame_callbacks() -> result<void>;

    [[nodiscard]] auto flush_buffer_releases() -> result<void>;

    [[nodiscard]] auto viewport_destination(object_id surface) const -> std::optional<base::recti>;

    [[nodiscard]] auto surface_buffer_scale(object_id surface) const noexcept -> i32;

    struct subsurface_placement {
        object_id surface = 0;
        object_id parent = 0;
        i32 x = 0;
        i32 y = 0;
    };

    [[nodiscard]] auto subsurface_placement_for(object_id surface) const
        -> std::optional<subsurface_placement>;

    [[nodiscard]] auto subsurface_children(object_id parent) const
        -> std::vector<subsurface_placement>;

    [[nodiscard]] auto all_subsurfaces() const -> std::vector<subsurface_placement>;

    using subsurface_position_callback = auto (*)(void* context, object_id surface,
                                                  object_id parent, i32 x, i32 y) -> void;

    auto set_subsurface_position_callback(subsurface_position_callback callback,
                                          void* context) noexcept -> void;

    auto notify_subsurface_position(object_id surface, object_id parent, i32 x, i32 y) -> void;

    [[nodiscard]] auto surface_popup_geometry(object_id surface) const
        -> std::optional<popup_geometry>;

    auto set_toplevel_interaction_callback(toplevel_interaction_callback callback,
                                           void* context) noexcept -> void;

    [[nodiscard]] auto toplevel_bounds(object_id surface, u32 output_width, u32 output_height) const
        -> std::optional<base::recti>;

    [[nodiscard]] auto toplevel_minimized(object_id surface) const noexcept -> bool;

    auto dismiss_grabbed_popups(object_id hit_surface) -> void;

    [[nodiscard]] auto layer_geometry(object_id surface, u32 output_width, u32 output_height,
                                      i32 buffer_width, i32 buffer_height) const
        -> std::optional<layer_surface_geometry>;

    [[nodiscard]] auto receive_data_offer(object_id offer, u32 source_client,
                                          object_id source_object, std::string_view mime_type,
                                          handle_t fd) -> result<void>;

    [[nodiscard]] auto accept_data_offer(object_id offer, u32 source_client,
                                         object_id source_object, u32 serial,
                                         std::string_view mime_type) -> result<void>;

    [[nodiscard]] auto send_data_source_send(object_id source, std::string_view mime, handle_t fd)
        -> result<void>;

    [[nodiscard]] auto send_data_source_target(object_id source, std::string_view mime)
        -> result<void>;

    [[nodiscard]] auto send_data_source_cancelled(object_id source) -> result<void>;

    auto set_primary_source_callback(primary_source_callback callback, void* context) noexcept
        -> void;

    auto set_primary_source_destroyed_callback(primary_source_destroyed_callback callback,
                                               void* context) noexcept -> void;

    auto set_primary_offer_receive_callback(primary_offer_receive_callback callback,
                                            void* context) noexcept -> void;

    [[nodiscard]] auto notify_primary_selection(object_id source, u32 serial) -> result<void>;

    [[nodiscard]] auto notify_primary_source_destroyed(object_id source) -> void;

    [[nodiscard]] auto primary_source_mime_types(object_id source) const
        -> std::span<const std::string>;

    [[nodiscard]] auto create_primary_offer(u32 source_client, object_id source_object,
                                            std::span<const std::string> mime_types)
        -> result<object_id>;

    [[nodiscard]] auto send_primary_selection(object_id offer) -> result<void>;

    [[nodiscard]] auto receive_primary_offer(object_id offer, u32 source_client,
                                             object_id source_object, std::string_view mime_type,
                                             handle_t fd) -> result<void>;

    [[nodiscard]] auto send_primary_source_send(object_id source, std::string_view mime,
                                                handle_t fd) -> result<void>;

    [[nodiscard]] auto send_primary_source_cancelled(object_id source) -> result<void>;

    auto set_data_drag_callback(data_drag_callback callback, void* context) noexcept -> void;

    auto set_data_offer_actions_callback(data_offer_actions_callback callback,
                                         void* context) noexcept -> void;

    auto set_data_offer_finished_callback(data_offer_finished_callback callback,
                                          void* context) noexcept -> void;

    [[nodiscard]] auto start_data_drag(object_id source, object_id origin, object_id icon,
                                       u32 serial) -> result<void>;

    [[nodiscard]] auto data_offer_actions(object_id offer, u32 source_client,
                                          object_id source_object, u32 source_actions, u32 action)
        -> result<void>;

    [[nodiscard]] auto finish_data_offer(object_id offer, u32 source_client,
                                         object_id source_object) -> result<void>;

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

  private:
    friend struct display_object;
    friend struct registry_object;

    static auto on_xdg_toplevel_event(void* context, const toplevel_event& event) -> void;

    connection* connection_;
    display_object display_;
    core_protocol core_;
    xdg_shell_protocol xdg_;
    cursor_callback cursor_callback_ = nullptr;
    void* cursor_context_ = nullptr;
    presentation_feedback_callback presentation_callback_ = nullptr;
    void* presentation_context_ = nullptr;
    data_source_callback data_source_callback_ = nullptr;
    void* data_source_context_ = nullptr;
    data_source_destroyed_callback data_source_destroyed_callback_ = nullptr;
    void* data_source_destroyed_context_ = nullptr;
    data_offer_receive_callback data_offer_receive_callback_ = nullptr;
    void* data_offer_receive_context_ = nullptr;
    data_offer_accept_callback data_offer_accept_callback_ = nullptr;
    void* data_offer_accept_context_ = nullptr;
    data_drag_callback data_drag_callback_ = nullptr;
    void* data_drag_context_ = nullptr;
    data_offer_actions_callback data_offer_actions_callback_ = nullptr;
    void* data_offer_actions_context_ = nullptr;
    data_offer_finished_callback data_offer_finished_callback_ = nullptr;
    void* data_offer_finished_context_ = nullptr;
    primary_source_callback primary_source_callback_ = nullptr;
    void* primary_source_context_ = nullptr;
    primary_source_destroyed_callback primary_source_destroyed_callback_ = nullptr;
    void* primary_source_destroyed_context_ = nullptr;
    primary_offer_receive_callback primary_offer_receive_callback_ = nullptr;
    void* primary_offer_receive_context_ = nullptr;
    subsurface_position_callback subsurface_position_callback_ = nullptr;
    void* subsurface_position_context_ = nullptr;
    std::vector<std::unique_ptr<registry_object>> registries_;
    std::vector<registry_global> globals_;
    u32 next_global_name_ = 1;
    u32 next_serial_ = 1;
    std::vector<object_id> pending_discards_;
};

}
