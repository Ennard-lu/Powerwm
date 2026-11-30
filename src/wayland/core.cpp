// SPDX-License-Identifier: Apache-2.0

#include <wayland/core.hpp>
#include <wayland/display.hpp>

#include <algorithm>
#include <alpha_modifier_bindings.hpp>
#include <atomic>
#include <background_effect_bindings.hpp>
#include <capture_source_bindings.hpp>
#include <chrono>
#include <color_management_bindings.hpp>
#include <color_representation_bindings.hpp>
#include <commit_timing_bindings.hpp>
#include <content_type_bindings.hpp>
#include <copy_capture_bindings.hpp>
#include <cstring>
#include <cursor_shape_bindings.hpp>
#include <data_control_bindings.hpp>
#include <explicit_sync_bindings.hpp>
#include <fifo_bindings.hpp>
#include <foreign_toplevel_list_bindings.hpp>
#include <fractional_scale_bindings.hpp>
#include <fullscreen_shell_bindings.hpp>
#include <idle_inhibit_bindings.hpp>
#include <idle_notify_bindings.hpp>
#include <input_method_bindings.hpp>
#include <input_timestamps_bindings.hpp>
#include <keyboard_grab_bindings.hpp>
#include <keyboard_shortcuts_inhibit_bindings.hpp>
#include <layer_shell_bindings.hpp>
#include <lease_bindings.hpp>
#include <linux_dmabuf_bindings.hpp>
#include <pointer_constraints_bindings.hpp>
#include <pointer_gestures_bindings.hpp>
#include <pointer_warp_bindings.hpp>
#include <presentation_time_bindings.hpp>
#include <primary_selection_bindings.hpp>
#include <relative_pointer_bindings.hpp>
#include <security_context_bindings.hpp>
#include <session_lock_bindings.hpp>
#include <session_management_bindings.hpp>
#include <single_pixel_buffer_bindings.hpp>
#include <string_view>
#include <syncobj_bindings.hpp>
#include <system_bell_bindings.hpp>
#include <tablet_bindings.hpp>
#include <tearing_control_bindings.hpp>
#include <text_input_bindings.hpp>
#include <toplevel_drag_bindings.hpp>
#include <toplevel_icon_bindings.hpp>
#include <toplevel_tag_bindings.hpp>
#include <transient_seat_bindings.hpp>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <viewporter_bindings.hpp>
#include <wayland_bindings.hpp>
#include <workspace_bindings.hpp>
#include <xdg_activation_bindings.hpp>
#include <xdg_decoration_bindings.hpp>
#include <xdg_dialog_bindings.hpp>
#include <xdg_foreign_bindings.hpp>
#include <xdg_output_bindings.hpp>
#include <xwayland_shell_bindings.hpp>

namespace pwm::wayland {

namespace {

struct foreign_entry {
    core_protocol* source = nullptr;
    object_id surface = 0;
    std::vector<imported_object*> imported;
};

std::unordered_map<std::string, foreign_entry> foreign_handles;
std::atomic<u64> foreign_counter{1};

template <typename T>
auto discard_entry(std::vector<std::unique_ptr<T>>& objects, object_id id) -> bool {
    const auto iterator = std::ranges::find_if(
        objects, [id](const std::unique_ptr<T>& object) { return object->id == id; });
    if (iterator == objects.end()) {
        return false;
    }
    objects.erase(iterator);
    return true;
}

auto valid_buffer_size(const shm_pool_object& pool, i32 offset, i32 width, i32 height, i32 stride)
    -> bool {
    if (width <= 0 || height <= 0 || offset < 0 ||
        static_cast<i64>(stride) < static_cast<i64>(width) * 4) {
        return false;
    }
    const i64 end = static_cast<i64>(offset) + static_cast<i64>(stride) * height;
    return end <= pool.size;
}

}

auto primary_source_object::request_offer(std::string_view mime) -> result<void> {
    mime_types.emplace_back(mime);
    return {};
}

auto primary_source_object::request_destroy() -> result<void> {
    core->service().notify_primary_source_destroyed(id);
    core->service().connection_ref().objects().remove(id);
    core->service().queue_discard(id);
    return {};
}

auto primary_offer_object::request_receive(std::string_view mime, handle_t fd) -> result<void> {
    if (std::find(mime_types.begin(), mime_types.end(), mime) == mime_types.end()) {
        return std::unexpected(
            make_error(error_code::protocol, "primary offer does not provide the mime type"));
    }
    auto owned = platform::wayland::file_descriptor::adopt(fd);
    return core->service().receive_primary_offer(id, source_client, source_object, mime,
                                                 owned.fd());
}

auto primary_offer_object::request_destroy() -> result<void> {
    core->service().connection_ref().objects().remove(id);
    core->service().queue_discard(id);
    return {};
}

auto primary_device_object::request_set_selection(object_id source, u32 serial) -> result<void> {
    selection = source;
    return core->service().notify_primary_selection(source, serial);
}

auto primary_device_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto primary_manager_object::request_create_source(object_id source) -> result<void> {
    auto* object = core->store(core->primary_sources_, primary_source_object{core, source});
    return add_object<primary_source_object, generated::zwp_primary_selection_source_v1>(
        core->service().connection_ref().objects(), source, *object);
}

auto primary_manager_object::request_get_device(object_id device, object_id seat) -> result<void> {
    static_cast<void>(seat);
    auto* object = core->store(core->primary_devices_, primary_device_object{core, device});
    return add_object<primary_device_object, generated::zwp_primary_selection_device_v1>(
        core->service().connection_ref().objects(), device, *object);
}

auto primary_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto linux_dmabuf_feedback_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto core_protocol::set_dma_buf_device(std::span<const std::byte> device) -> void {
    dma_buf_device_.fill(std::byte{0});
    const usize count = std::min(device.size(), dma_buf_device_.size());
    std::copy_n(device.begin(), count, dma_buf_device_.begin());
}

auto core_protocol::create_dmabuf_feedback(object_id id) -> result<void> {
    auto* object = store(dmabuf_feedbacks_, linux_dmabuf_feedback_object{this, id});
    if (auto added =
            add_object<linux_dmabuf_feedback_object, generated::zwp_linux_dmabuf_feedback_v1>(
                service_->connection_ref().objects(), id, *object);
        !added) {
        return std::unexpected(added.error());
    }
    constexpr u32 argb8888 = 0x34325241;
    constexpr u32 xrgb8888 = 0x34325258;
    std::array<std::byte, 32> table{};
    const u32 formats[2]{argb8888, xrgb8888};
    for (usize index = 0; index < 2; ++index) {
        std::memcpy(table.data() + index * 16, &formats[index], sizeof(u32));
    }
    auto file = platform::wayland::create_anonymous_file("powerwm-dmabuf-formats", table.size());
    if (!file) {
        return std::unexpected(file.error());
    }
    auto mapping = platform::wayland::mapped_region::create(file->fd(), 0, table.size(), true);
    if (!mapping) {
        return std::unexpected(mapping.error());
    }
    std::copy(table.begin(), table.end(), mapping->writable_data().begin());

    generated::zwp_linux_dmabuf_feedback_v1::event_format_table format_event{};
    std::get<0>(format_event.arguments) = file->fd();
    std::get<1>(format_event.arguments) = static_cast<u32>(table.size());
    protocol_writer writer;
    if (auto encoded = generated::zwp_linux_dmabuf_feedback_v1::event_format_table::encode(
            writer, id, format_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::zwp_linux_dmabuf_feedback_v1::event_main_device main_event{};
    std::get<0>(main_event.arguments) =
        std::span<const std::byte>{dma_buf_device_.data(), dma_buf_device_.size()};
    protocol_writer main_writer;
    if (auto encoded = generated::zwp_linux_dmabuf_feedback_v1::event_main_device::encode(
            main_writer, id, main_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(main_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_linux_dmabuf_feedback_v1::event_tranche_target_device device_event{};
    std::get<0>(device_event.arguments) =
        std::span<const std::byte>{dma_buf_device_.data(), dma_buf_device_.size()};
    protocol_writer device_writer;
    if (auto encoded = generated::zwp_linux_dmabuf_feedback_v1::event_tranche_target_device::encode(
            device_writer, id, device_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(device_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_linux_dmabuf_feedback_v1::event_tranche_formats formats_event{};
    const std::array<u16, 2> indices{0, 1};
    std::get<0>(formats_event.arguments) = std::span<const std::byte>{
        reinterpret_cast<const std::byte*>(indices.data()), indices.size() * sizeof(u16)};
    protocol_writer formats_writer;
    if (auto encoded = generated::zwp_linux_dmabuf_feedback_v1::event_tranche_formats::encode(
            formats_writer, id, formats_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(formats_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_linux_dmabuf_feedback_v1::event_tranche_flags flags_event{};
    std::get<0>(flags_event.arguments) = 0;
    protocol_writer flags_writer;
    if (auto encoded = generated::zwp_linux_dmabuf_feedback_v1::event_tranche_flags::encode(
            flags_writer, id, flags_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(flags_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_linux_dmabuf_feedback_v1::event_tranche_done tranche_done{};
    protocol_writer tranche_writer;
    if (auto encoded = generated::zwp_linux_dmabuf_feedback_v1::event_tranche_done::encode(
            tranche_writer, id, tranche_done);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(tranche_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_linux_dmabuf_feedback_v1::event_done done_event{};
    protocol_writer done_writer;
    if (auto encoded = generated::zwp_linux_dmabuf_feedback_v1::event_done::encode(done_writer, id,
                                                                                   done_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(done_writer);
}

auto linux_buffer_params_object::request_destroy() -> result<void> {
    fd.destroy();
    return core->service().destroy_object(id);
}

auto linux_buffer_params_object::request_add(handle_t fd, u32 plane, u32 offset, u32 stride,
                                             u32 modifier_hi, u32 modifier_lo) -> result<void> {
    if (plane != 0 || this->fd.valid()) {
        return std::unexpected(
            make_error(error_code::protocol, "only a single DMA-BUF plane is supported"));
    }
    if (offset > stride) {
        return std::unexpected(make_error(error_code::protocol, "DMA-BUF offset is invalid"));
    }
    this->fd = platform::wayland::file_descriptor::adopt(fd);
    this->offset = offset;
    this->stride = stride;
    modifier = (static_cast<u64>(modifier_hi) << 32U) | static_cast<u64>(modifier_lo);
    plane_count = 1;
    return {};
}

auto linux_buffer_params_object::request_create(i32 width, i32 height, u32 format, u32 flags)
    -> result<void> {
    static_cast<void>(flags);
    if (!fd.valid() || width <= 0 || height <= 0) {
        return core->send_linux_buffer_failed(id);
    }
    const object_id buffer = core->allocate_server_object_id();
    auto created = core->create_dmabuf_buffer(buffer, std::move(fd), width, height, stride, format,
                                              modifier, true);
    if (!created) {
        return core->send_linux_buffer_failed(id);
    }
    return core->send_linux_buffer_created(id, buffer);
}

auto linux_buffer_params_object::request_create_immed(object_id buffer, i32 width, i32 height,
                                                      u32 format, u32 flags) -> result<void> {
    static_cast<void>(flags);
    if (!fd.valid() || width <= 0 || height <= 0) {
        return core->send_linux_buffer_failed(id);
    }
    return core->create_dmabuf_buffer(buffer, std::move(fd), width, height, stride, format,
                                      modifier, false);
}

auto linux_buffer_params_object::request_set_sampling_device(std::span<const std::byte> device)
    -> result<void> {
    static_cast<void>(device);
    return {};
}

auto linux_dmabuf_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto linux_dmabuf_object::request_create_params(object_id params) -> result<void> {
    return core->create_linux_buffer_params(params);
}

auto linux_dmabuf_object::request_get_default_feedback(object_id feedback) -> result<void> {
    return core->create_dmabuf_feedback(feedback);
}

auto linux_dmabuf_object::request_get_surface_feedback(object_id feedback, object_id surface)
    -> result<void> {
    static_cast<void>(surface);
    return core->create_dmabuf_feedback(feedback);
}

auto layer_surface_object::request_set_size(u32 width, u32 height) -> result<void> {
    this->width = width;
    this->height = height;
    return {};
}

auto layer_surface_object::request_set_anchor(u32 value) -> result<void> {
    if ((value & ~0xFU) != 0) {
        return std::unexpected(make_error(error_code::protocol, "layer anchor is invalid"));
    }
    anchor = value;
    return {};
}

auto layer_surface_object::request_set_exclusive_zone(i32 zone) -> result<void> {
    if (zone < -1) {
        return std::unexpected(make_error(error_code::protocol, "layer exclusive zone is invalid"));
    }
    exclusive = zone;
    return {};
}

auto layer_surface_object::request_set_margin(i32 top, i32 right, i32 bottom, i32 left)
    -> result<void> {
    margin_top = top;
    margin_right = right;
    margin_bottom = bottom;
    margin_left = left;
    return {};
}

auto layer_surface_object::request_set_keyboard_interactivity(u32 value) -> result<void> {
    if (value > 2) {
        return std::unexpected(
            make_error(error_code::protocol, "layer keyboard interactivity is invalid"));
    }
    keyboard = value;
    return {};
}

auto layer_surface_object::request_get_popup(object_id popup) -> result<void> {
    return core->service().assign_popup_parent(popup, surface, static_cast<i32>(width),
                                               static_cast<i32>(height));
}

auto layer_surface_object::request_ack_configure(u32 serial) -> result<void> {
    if (!configured || serial != configure_serial) {
        return std::unexpected(
            make_error(error_code::protocol, "layer configure serial is unknown"));
    }
    return {};
}

auto layer_surface_object::request_destroy() -> result<void> {
    surface = 0;
    return core->service().destroy_object(id);
}

auto layer_surface_object::request_set_layer(u32 value) -> result<void> {
    if (value > 3) {
        return std::unexpected(make_error(error_code::protocol, "layer value is invalid"));
    }
    layer = value;
    return {};
}

auto layer_shell_object::request_get_layer_surface(object_id layer_surface, object_id surface,
                                                   object_id output, u32 layer,
                                                   std::string_view space) -> result<void> {
    if (layer > 3) {
        return std::unexpected(make_error(error_code::protocol, "layer value is invalid"));
    }
    return core->create_layer_surface(layer_surface, surface, output, layer, space);
}

auto layer_shell_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto input_method_context_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto input_method_context_object::request_commit_string(u32 serial, std::string_view text)
    -> result<void> {
    static_cast<void>(serial);
    if (core->input_method_commit_callback_ != nullptr) {
        core->input_method_commit_callback_(core->input_method_text_context_, text);
        return {};
    }
    return core->send_text_input_commit(text);
}

auto input_method_context_object::request_preedit_string(u32 serial, std::string_view text,
                                                         std::string_view commit) -> result<void> {
    static_cast<void>(serial);
    preedit_text = text;
    const i32 cursor = has_preedit_cursor ? preedit_cursor : static_cast<i32>(text.size());
    if (!commit.empty()) {
        if (core->input_method_commit_callback_ != nullptr) {
            core->input_method_commit_callback_(core->input_method_text_context_, commit);
        } else {
            static_cast<void>(core->send_text_input_commit(commit));
        }
    }
    if (core->input_method_preedit_callback_ != nullptr) {
        core->input_method_preedit_callback_(core->input_method_text_context_, text, cursor);
        return {};
    }
    return core->send_text_input_preedit_at(text, cursor);
}

auto input_method_context_object::request_preedit_styling(u32 index, u32 length, u32 style)
    -> result<void> {
    static_cast<void>(index);
    static_cast<void>(length);
    static_cast<void>(style);
    return {};
}

auto input_method_context_object::request_preedit_cursor(i32 index) -> result<void> {
    if (index < 0 || static_cast<usize>(index) > preedit_text.size()) {
        return std::unexpected(make_error(error_code::protocol, "preedit cursor is invalid"));
    }
    preedit_cursor = index;
    has_preedit_cursor = true;
    if (preedit_text.empty()) {
        return {};
    }
    if (core->input_method_preedit_callback_ != nullptr) {
        core->input_method_preedit_callback_(core->input_method_text_context_, preedit_text, index);
        return {};
    }
    return core->send_text_input_preedit_at(preedit_text, index);
}

auto input_method_context_object::request_cursor_position(i32 x, i32 y) -> result<void> {
    static_cast<void>(x);
    static_cast<void>(y);
    return {};
}

auto input_method_context_object::request_modifiers_map(std::span<const std::byte> map)
    -> result<void> {
    static_cast<void>(map);
    return {};
}

auto input_method_context_object::request_keysym(u32 serial, u32 time, u32 sym, u32 state,
                                                 u32 modifiers) -> result<void> {
    static_cast<void>(serial);
    static_cast<void>(time);
    static_cast<void>(sym);
    static_cast<void>(state);
    static_cast<void>(modifiers);
    return {};
}

auto send_ime_keyboard_enter(core_protocol& core, object_id keyboard, object_id surface)
    -> result<void> {
    generated::wl_keyboard::event_enter enter{};
    std::get<0>(enter.arguments) = core.service().next_serial();
    std::get<1>(enter.arguments) = surface;
    std::get<2>(enter.arguments) = std::span<const std::byte>{};
    protocol_writer writer;
    if (auto encoded = generated::wl_keyboard::event_enter::encode(writer, keyboard, enter);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core.service().queue_event(writer);
}

auto input_method_context_object::request_grab_keyboard(object_id keyboard) -> result<void> {
    this->keyboard = keyboard;
    if (auto keymap = core->send_keyboard_keymap(keyboard); !keymap) {
        return keymap;
    }
    if (core->input_panel_surface_ != 0) {
        if (auto entered = send_ime_keyboard_enter(*core, keyboard, core->input_panel_surface_);
            !entered) {
            return entered;
        }
    }
    generated::wl_keyboard::event_modifiers modifiers{};
    std::get<0>(modifiers.arguments) = core->service().next_serial();
    std::get<1>(modifiers.arguments) = 0U;
    std::get<2>(modifiers.arguments) = 0U;
    std::get<3>(modifiers.arguments) = 0U;
    std::get<4>(modifiers.arguments) = 0U;
    protocol_writer writer;
    if (auto encoded = generated::wl_keyboard::event_modifiers::encode(writer, keyboard, modifiers);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto input_method_context_object::request_key(u32 serial, u32 time, u32 key, u32 state)
    -> result<void> {
    static_cast<void>(serial);
    if (core->input_method_key_callback_ != nullptr) {
        core->input_method_key_callback_(core->input_method_text_context_, time, key, state != 0);
        return {};
    }
    for (const object_id keyboard_id : core->keyboards()) {
        generated::wl_keyboard::event_key event{};
        std::get<0>(event.arguments) = serial;
        std::get<1>(event.arguments) = time;
        std::get<2>(event.arguments) = key;
        std::get<3>(event.arguments) = state;
        protocol_writer writer;
        if (auto encoded = generated::wl_keyboard::event_key::encode(writer, keyboard_id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = core->service().queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto input_method_context_object::request_modifiers(u32 serial, u32 depressed, u32 latched,
                                                    u32 locked, u32 group) -> result<void> {
    static_cast<void>(serial);
    if (core->input_method_modifiers_callback_ != nullptr) {
        core->input_method_modifiers_callback_(core->input_method_text_context_, depressed, latched,
                                               locked, group);
        return {};
    }
    for (const object_id keyboard_id : core->keyboards()) {
        generated::wl_keyboard::event_modifiers event{};
        std::get<0>(event.arguments) = serial;
        std::get<1>(event.arguments) = depressed;
        std::get<2>(event.arguments) = latched;
        std::get<3>(event.arguments) = locked;
        std::get<4>(event.arguments) = group;
        protocol_writer writer;
        if (auto encoded =
                generated::wl_keyboard::event_modifiers::encode(writer, keyboard_id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = core->service().queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto input_method_context_object::request_language(u32 serial, std::string_view language)
    -> result<void> {
    static_cast<void>(serial);
    static_cast<void>(language);
    return {};
}

auto input_method_context_object::request_text_direction(u32 serial, u32 direction)
    -> result<void> {
    static_cast<void>(serial);
    static_cast<void>(direction);
    return {};
}

auto input_method_context_object::request_delete_surrounding_text(i32 before, u32 after)
    -> result<void> {
    if (core->input_method_delete_callback_ != nullptr) {
        core->input_method_delete_callback_(core->input_method_text_context_, before, after);
        return {};
    }
    return core->send_text_input_delete(before, after);
}

auto input_panel_surface_object::request_set_toplevel(object_id output, u32 position)
    -> result<void> {
    this->output = output;
    static_cast<void>(position);
    return {};
}

auto input_panel_surface_object::request_set_overlay_panel() -> result<void> {
    return {};
}

auto input_panel_manager_object::request_get_input_panel_surface(object_id panel_surface,
                                                                 object_id surface)
    -> result<void> {
    core->input_panel_surface_ = surface;
    for (const auto& context : core->input_method_contexts_) {
        if (context->keyboard != 0) {
            static_cast<void>(send_ime_keyboard_enter(*core, context->keyboard, surface));
        }
    }
    auto* object = core->store(core->input_panel_surfaces_,
                               input_panel_surface_object{core, panel_surface, surface});
    if (auto added = add_object<input_panel_surface_object, generated::zwp_input_panel_surface_v1>(
            core->service().connection_ref().objects(), panel_surface, *object);
        !added) {
        return std::unexpected(added.error());
    }
    return {};
}

auto cursor_shape_device_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto cursor_shape_device_object::request_set_shape(u32 serial, u32 shape) -> result<void> {
    static_cast<void>(serial);
    this->shape = shape;
    return {};
}

auto cursor_shape_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto cursor_shape_manager_object::request_get_pointer(object_id device, object_id pointer)
    -> result<void> {
    static_cast<void>(pointer);
    auto* object =
        core->store(core->cursor_shape_devices_, cursor_shape_device_object{core, device});
    return add_object<cursor_shape_device_object, generated::wp_cursor_shape_device_v1>(
        core->service().connection_ref().objects(), device, *object);
}

auto cursor_shape_manager_object::request_get_tablet_tool_v2(object_id device, object_id tool)
    -> result<void> {
    static_cast<void>(tool);
    auto* object =
        core->store(core->cursor_shape_devices_, cursor_shape_device_object{core, device});
    return add_object<cursor_shape_device_object, generated::wp_cursor_shape_device_v1>(
        core->service().connection_ref().objects(), device, *object);
}

auto single_pixel_buffer_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto single_pixel_buffer_manager_object::request_create_u32_rgba_buffer(object_id buffer, u32 r,
                                                                        u32 g, u32 b, u32 a)
    -> result<void> {
    auto* object = core->store(core->buffers_, buffer_object{core, buffer, 0, 0, 1, 1, 4, 0});
    object->owned_pixels = {static_cast<std::byte>(r), static_cast<std::byte>(g),
                            static_cast<std::byte>(b), static_cast<std::byte>(a)};
    return add_object<buffer_object, generated::wl_buffer>(
        core->service().connection_ref().objects(), buffer, *object);
}

auto commit_timer_object::request_set_timestamp(u32 hi, u32 lo, u32 flags) -> result<void> {
    timestamp_hi = hi;
    timestamp_lo = lo;
    this->flags = flags;
    return {};
}

auto commit_timer_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto commit_timing_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto commit_timing_manager_object::request_get_timer(object_id timer, object_id surface)
    -> result<void> {
    static_cast<void>(surface);
    auto* object = core->store(core->commit_timers_, commit_timer_object{core, timer});
    return add_object<commit_timer_object, generated::wp_commit_timer_v1>(
        core->service().connection_ref().objects(), timer, *object);
}

auto tearing_control_object::request_set_presentation_hint(u32 hint) -> result<void> {
    this->hint = hint;
    return {};
}

auto tearing_control_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto tearing_control_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto tearing_control_manager_object::request_get_tearing_control(object_id control,
                                                                 object_id surface)
    -> result<void> {
    static_cast<void>(surface);
    auto* object = core->store(core->tearing_controls_, tearing_control_object{core, control});
    return add_object<tearing_control_object, generated::wp_tearing_control_v1>(
        core->service().connection_ref().objects(), control, *object);
}

auto gesture_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto gesture_manager_object::request_get_swipe_gesture(object_id gesture, object_id pointer)
    -> result<void> {
    static_cast<void>(pointer);
    auto* object = core->store(core->gestures_, gesture_object{core, gesture, 0});
    return add_object<gesture_object, generated::zwp_pointer_gesture_swipe_v1>(
        core->service().connection_ref().objects(), gesture, *object);
}

auto gesture_manager_object::request_get_pinch_gesture(object_id gesture, object_id pointer)
    -> result<void> {
    static_cast<void>(pointer);
    auto* object = core->store(core->gestures_, gesture_object{core, gesture, 1});
    return add_object<gesture_object, generated::zwp_pointer_gesture_pinch_v1>(
        core->service().connection_ref().objects(), gesture, *object);
}

auto gesture_manager_object::request_get_hold_gesture(object_id gesture, object_id pointer)
    -> result<void> {
    static_cast<void>(pointer);
    auto* object = core->store(core->gestures_, gesture_object{core, gesture, 2});
    return add_object<gesture_object, generated::zwp_pointer_gesture_hold_v1>(
        core->service().connection_ref().objects(), gesture, *object);
}

auto gesture_manager_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto idle_notification_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto idle_notifier_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto idle_notifier_object::request_get_idle_notification(object_id notification, u32 timeout,
                                                         object_id seat) -> result<void> {
    static_cast<void>(seat);
    auto* object = core->store(core->idle_notifications_,
                               idle_notification_object{core, notification, timeout});
    return add_object<idle_notification_object, generated::ext_idle_notification_v1>(
        core->service().connection_ref().objects(), notification, *object);
}

auto idle_notifier_object::request_get_input_idle_notification(object_id notification, u32 timeout,
                                                               object_id seat) -> result<void> {
    return request_get_idle_notification(notification, timeout, seat);
}

auto session_lock_surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto session_lock_surface_object::request_ack_configure(u32 serial) -> result<void> {
    static_cast<void>(serial);
    return {};
}

auto session_lock_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto session_lock_object::request_get_lock_surface(object_id lock_surface, object_id surface,
                                                   object_id output) -> result<void> {
    static_cast<void>(output);
    auto* object = core->store(core->session_lock_surfaces_,
                               session_lock_surface_object{core, lock_surface, surface});
    if (auto added =
            add_object<session_lock_surface_object, generated::ext_session_lock_surface_v1>(
                core->service().connection_ref().objects(), lock_surface, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::ext_session_lock_surface_v1::event_configure event{};
    std::get<0>(event.arguments) = core->service().next_serial();
    std::get<1>(event.arguments) = core->output_width_;
    std::get<2>(event.arguments) = core->output_height_;
    protocol_writer writer;
    if (auto encoded = generated::ext_session_lock_surface_v1::event_configure::encode(
            writer, lock_surface, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (core->session_lock_callback_ != nullptr) {
        core->session_lock_callback_(core->session_lock_context_,
                                     {.surface = surface, .locked = true});
    }
    return core->service().queue_event(writer);
}

auto session_lock_object::request_unlock_and_destroy() -> result<void> {
    locked = false;
    if (core->session_lock_callback_ != nullptr) {
        core->session_lock_callback_(core->session_lock_context_, {.locked = false});
    }
    generated::ext_session_lock_v1::event_finished event{};
    protocol_writer writer;
    if (auto encoded = generated::ext_session_lock_v1::event_finished::encode(writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }
    return core->service().destroy_object(id);
}

auto session_lock_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto session_lock_manager_object::request_lock(object_id lock) -> result<void> {
    auto* object = core->store(core->session_locks_, session_lock_object{core, lock});
    if (auto added = add_object<session_lock_object, generated::ext_session_lock_v1>(
            core->service().connection_ref().objects(), lock, *object);
        !added) {
        return std::unexpected(added.error());
    }
    object->locked = true;
    generated::ext_session_lock_v1::event_locked event{};
    protocol_writer writer;
    if (auto encoded = generated::ext_session_lock_v1::event_locked::encode(writer, lock, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (core->session_lock_callback_ != nullptr) {
        core->session_lock_callback_(core->session_lock_context_, {.locked = true});
    }
    return core->service().queue_event(writer);
}

auto color_description_object::request_get_information(object_id information) -> result<void> {
    auto* object =
        core->store(core->color_informations_, color_information_object{core, information});
    if (auto added = add_object<color_information_object, generated::wp_image_description_info_v1>(
            core->service().connection_ref().objects(), information, *object, true);
        !added) {
        return std::unexpected(added.error());
    }
    generated::wp_image_description_info_v1::event_primaries_named primaries{};
    std::get<0>(primaries.arguments) = 1U;
    protocol_writer primaries_writer;
    if (auto encoded = generated::wp_image_description_info_v1::event_primaries_named::encode(
            primaries_writer, information, primaries);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(primaries_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::wp_image_description_info_v1::event_tf_named tf{};
    std::get<0>(tf.arguments) = 1U;
    protocol_writer tf_writer;
    if (auto encoded = generated::wp_image_description_info_v1::event_tf_named::encode(
            tf_writer, information, tf);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(tf_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::wp_image_description_info_v1::event_luminances luminances{};
    std::get<0>(luminances.arguments) = 2000U;
    std::get<1>(luminances.arguments) = 500U;
    std::get<2>(luminances.arguments) = 100U;
    protocol_writer luminances_writer;
    if (auto encoded = generated::wp_image_description_info_v1::event_luminances::encode(
            luminances_writer, information, luminances);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(luminances_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::wp_image_description_info_v1::event_done done{};
    protocol_writer done_writer;
    if (auto encoded = generated::wp_image_description_info_v1::event_done::encode(
            done_writer, information, done);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(done_writer);
}

auto color_description_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_icc_creator_object::request_set_icc_file(handle_t fd, u32 icc_offset, u32 icc_size)
    -> result<void> {
    icc_file = platform::wayland::file_descriptor::adopt(fd);
    offset = icc_offset;
    size = icc_size;
    return {};
}

auto color_icc_creator_object::request_create(object_id description) -> result<void> {
    return core->create_color_description(description);
}

auto color_params_creator_object::request_set_tf_named(u32 value) -> result<void> {
    tf_named = value;
    return {};
}

auto color_params_creator_object::request_set_tf_power(u32 value) -> result<void> {
    tf_power_value = value;
    return {};
}

auto color_params_creator_object::request_set_primaries_named(u32 value) -> result<void> {
    primaries_named = value;
    return {};
}

auto color_params_creator_object::request_set_primaries(i32 x1, i32 y1, i32 x2, i32 y2, i32 x3,
                                                        i32 y3, i32 white_x, i32 white_y)
    -> result<void> {
    primaries = {x1, y1, x2, y2, x3, y3, white_x, white_y};
    return {};
}

auto color_params_creator_object::request_set_luminances(u32 min, u32 max, u32 reference)
    -> result<void> {
    min_luminance = min;
    max_luminance = max;
    reference_luminance = reference;
    return {};
}

auto color_params_creator_object::request_set_mastering_display_primaries(i32 x1, i32 y1, i32 x2,
                                                                          i32 y2, i32 x3, i32 y3,
                                                                          i32 white_x, i32 white_y)
    -> result<void> {
    static_cast<void>(x1);
    static_cast<void>(y1);
    static_cast<void>(x2);
    static_cast<void>(y2);
    static_cast<void>(x3);
    static_cast<void>(y3);
    static_cast<void>(white_x);
    static_cast<void>(white_y);
    return {};
}

auto color_params_creator_object::request_set_mastering_luminance(u32 min, u32 max)
    -> result<void> {
    mastering_min_luminance = min;
    mastering_max_luminance = max;
    return {};
}

auto color_params_creator_object::request_set_max_cll(u32 value) -> result<void> {
    max_cll = value;
    return {};
}

auto color_params_creator_object::request_set_max_fall(u32 value) -> result<void> {
    max_fall = value;
    return {};
}

auto color_params_creator_object::request_create(object_id description) -> result<void> {
    return core->create_color_description(description);
}

auto color_output_object::request_get_image_description(object_id description) -> result<void> {
    return core->create_color_description(description);
}

auto color_output_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_surface_object::request_set_image_description(object_id image_description, u32 value)
    -> result<void> {
    description = image_description;
    intent = value;
    return {};
}

auto color_surface_object::request_unset_image_description() -> result<void> {
    description = 0;
    intent = 0;
    return {};
}

auto color_surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_feedback_object::request_get_preferred(object_id description) -> result<void> {
    return core->create_color_description(description);
}

auto color_feedback_object::request_get_preferred_parametric(object_id creator) -> result<void> {
    auto* object =
        core->store(core->color_params_creators_, color_params_creator_object{core, creator});
    return add_object<color_params_creator_object,
                      generated::wp_image_description_creator_params_v1>(
        core->service().connection_ref().objects(), creator, *object);
}

auto color_feedback_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_manager_object::request_get_output(object_id color_output, object_id output)
    -> result<void> {
    auto* object =
        core->store(core->color_outputs_, color_output_object{core, color_output, output});
    return add_object<color_output_object, generated::wp_color_management_output_v1>(
        core->service().connection_ref().objects(), color_output, *object);
}

auto color_manager_object::request_get_surface(object_id color_surface, object_id surface)
    -> result<void> {
    auto* object =
        core->store(core->color_surfaces_, color_surface_object{core, color_surface, surface});
    return add_object<color_surface_object, generated::wp_color_management_surface_v1>(
        core->service().connection_ref().objects(), color_surface, *object);
}

auto color_manager_object::request_get_surface_feedback(object_id feedback, object_id surface)
    -> result<void> {
    auto* object =
        core->store(core->color_feedbacks_, color_feedback_object{core, feedback, surface});
    return add_object<color_feedback_object, generated::wp_color_management_surface_feedback_v1>(
        core->service().connection_ref().objects(), feedback, *object);
}

auto color_manager_object::request_create_icc_creator(object_id creator) -> result<void> {
    auto* object = core->store(core->color_icc_creators_, color_icc_creator_object{core, creator});
    return add_object<color_icc_creator_object, generated::wp_image_description_creator_icc_v1>(
        core->service().connection_ref().objects(), creator, *object);
}

auto color_manager_object::request_create_parametric_creator(object_id creator) -> result<void> {
    auto* object =
        core->store(core->color_params_creators_, color_params_creator_object{core, creator});
    return add_object<color_params_creator_object,
                      generated::wp_image_description_creator_params_v1>(
        core->service().connection_ref().objects(), creator, *object);
}

auto color_manager_object::request_create_windows_scrgb(object_id description) -> result<void> {
    return core->create_color_description(description);
}

auto color_manager_object::request_get_image_description(object_id description, object_id reference)
    -> result<void> {
    static_cast<void>(reference);
    return core->create_color_description(description);
}

auto color_manager_object::request_create_windows_bt2100(object_id description) -> result<void> {
    return core->create_color_description(description);
}

auto color_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_reference_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto capture_source_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto output_capture_source_manager_object::request_create_source(object_id source, object_id output)
    -> result<void> {
    auto* object = core->store(core->capture_sources_, capture_source_object{core, source, output});
    return add_object<capture_source_object, generated::ext_image_capture_source_v1>(
        core->service().connection_ref().objects(), source, *object);
}

auto output_capture_source_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_capture_source_manager_object::request_create_source(object_id source,
                                                                   object_id toplevel)
    -> result<void> {
    auto* object =
        core->store(core->capture_sources_, capture_source_object{core, source, 0, toplevel});
    return add_object<capture_source_object, generated::ext_image_capture_source_v1>(
        core->service().connection_ref().objects(), source, *object);
}

auto toplevel_capture_source_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto capture_frame_object::request_attach_buffer(object_id value) -> result<void> {
    buffer = value;
    return {};
}

auto capture_frame_object::request_damage_buffer(i32 x, i32 y, i32 width, i32 height)
    -> result<void> {
    damage_x = x;
    damage_y = y;
    damage_width = width;
    damage_height = height;
    return {};
}

auto capture_frame_object::request_capture() -> result<void> {
    if (buffer != 0) {
        buffer_object* destination = core->buffer(buffer);
        if (destination != nullptr) {
            auto pixels = core->buffer_pixels_writable(buffer);
            if (pixels) {
                object_id source_surface = 0;
                for (const auto& session : core->capture_sessions_) {
                    if (session->id != this->session) {
                        continue;
                    }
                    for (const auto& source : core->capture_sources_) {
                        if (source->id != session->source || source->toplevel == 0) {
                            continue;
                        }
                        for (const auto& listing : core->service().toplevel_listings()) {
                            if (listing.id == source->toplevel) {
                                source_surface = listing.surface;
                            }
                        }
                    }
                }
                bool filled = false;
                object_id output_source = 0;
                for (const auto& session : core->capture_sessions_) {
                    if (session->id != this->session) {
                        continue;
                    }
                    for (const auto& source : core->capture_sources_) {
                        if (source->id == session->source && source->output != 0) {
                            output_source = source->output;
                        }
                    }
                }
                if (output_source != 0 && core->capture_pixels_callback_ != nullptr) {
                    filled = core->capture_pixels_callback_(core->capture_pixels_context_, buffer,
                                                            static_cast<u32>(destination->width),
                                                            static_cast<u32>(destination->height));
                }
                const buffer_object* origin = nullptr;
                if (source_surface != 0) {
                    if (auto* surface = core->surface(source_surface); surface != nullptr) {
                        origin = core->buffer(surface->current_buffer);
                    }
                }
                auto source_pixels =
                    origin != nullptr
                        ? core->buffer_pixels(origin->id)
                        : result<std::span<const std::byte>>{std::span<const std::byte>{}};
                const i32 width = destination->width;
                const i32 height = destination->height;
                for (i32 y = 0; y < height && !filled; ++y) {
                    for (i32 x = 0; x < width; ++x) {
                        const usize target_index =
                            (static_cast<usize>(y) * static_cast<usize>(destination->stride) +
                             static_cast<usize>(x) * 4U);
                        if (target_index + 4U > pixels->size()) {
                            break;
                        }
                        if (origin != nullptr && source_pixels && !source_pixels->empty()) {
                            const i32 sx = origin->width > 0 ? x * origin->width / width : 0;
                            const i32 sy = origin->height > 0 ? y * origin->height / height : 0;
                            const usize source_index =
                                static_cast<usize>(sy) * static_cast<usize>(origin->stride) +
                                static_cast<usize>(sx) * 4U;
                            if (source_index + 4U <= source_pixels->size()) {
                                (*pixels)[target_index] = (*source_pixels)[source_index];
                                (*pixels)[target_index + 1U] = (*source_pixels)[source_index + 1U];
                                (*pixels)[target_index + 2U] = (*source_pixels)[source_index + 2U];
                                (*pixels)[target_index + 3U] = (*source_pixels)[source_index + 3U];
                                continue;
                            }
                        }
                        const auto shade = static_cast<std::byte>((x + y) & 0xff);
                        (*pixels)[target_index] = shade;
                        (*pixels)[target_index + 1U] = shade;
                        (*pixels)[target_index + 2U] = shade;
                        (*pixels)[target_index + 3U] = std::byte{0xff};
                    }
                }
            }
        }
    }
    if (buffer == 0) {
        generated::ext_image_copy_capture_frame_v1::event_failed event{};
        std::get<0>(event.arguments) = 1U;
        protocol_writer writer;
        if (auto encoded =
                generated::ext_image_copy_capture_frame_v1::event_failed::encode(writer, id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return core->service().queue_event(writer);
    }
    generated::ext_image_copy_capture_frame_v1::event_transform transform{};
    std::get<0>(transform.arguments) = 0U;
    protocol_writer transform_writer;
    if (auto encoded = generated::ext_image_copy_capture_frame_v1::event_transform::encode(
            transform_writer, id, transform);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(transform_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::ext_image_copy_capture_frame_v1::event_damage damage{};
    std::get<0>(damage.arguments) = damage_x;
    std::get<1>(damage.arguments) = damage_y;
    std::get<2>(damage.arguments) = damage_width;
    std::get<3>(damage.arguments) = damage_height;
    protocol_writer damage_writer;
    if (auto encoded = generated::ext_image_copy_capture_frame_v1::event_damage::encode(
            damage_writer, id, damage);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(damage_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::ext_image_copy_capture_frame_v1::event_presentation_time time{};
    std::get<0>(time.arguments) = 0U;
    std::get<1>(time.arguments) = 0U;
    std::get<2>(time.arguments) = 0U;
    protocol_writer time_writer;
    if (auto encoded = generated::ext_image_copy_capture_frame_v1::event_presentation_time::encode(
            time_writer, id, time);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(time_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::ext_image_copy_capture_frame_v1::event_ready ready{};
    protocol_writer ready_writer;
    if (auto encoded = generated::ext_image_copy_capture_frame_v1::event_ready::encode(ready_writer,
                                                                                       id, ready);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(ready_writer);
}

auto capture_frame_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto capture_session_object::request_create_frame(object_id frame) -> result<void> {
    auto* object = core->store(core->capture_frames_, capture_frame_object{core, frame, id});
    return add_object<capture_frame_object, generated::ext_image_copy_capture_frame_v1>(
        core->service().connection_ref().objects(), frame, *object);
}

auto capture_session_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto capture_cursor_session_object::request_get_capture_session(object_id session) -> result<void> {
    auto* object =
        core->store(core->capture_sessions_, capture_session_object{core, session, source});
    if (auto added =
            add_object<capture_session_object, generated::ext_image_copy_capture_session_v1>(
                core->service().connection_ref().objects(), session, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::ext_image_copy_capture_cursor_session_v1::event_enter enter{};
    protocol_writer enter_writer;
    if (auto encoded = generated::ext_image_copy_capture_cursor_session_v1::event_enter::encode(
            enter_writer, id, enter);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(enter_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::ext_image_copy_capture_cursor_session_v1::event_position position{};
    std::get<0>(position.arguments) = 0;
    std::get<1>(position.arguments) = 0;
    protocol_writer position_writer;
    if (auto encoded = generated::ext_image_copy_capture_cursor_session_v1::event_position::encode(
            position_writer, id, position);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(position_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::ext_image_copy_capture_cursor_session_v1::event_hotspot hotspot{};
    std::get<0>(hotspot.arguments) = 0;
    std::get<1>(hotspot.arguments) = 0;
    protocol_writer hotspot_writer;
    if (auto encoded = generated::ext_image_copy_capture_cursor_session_v1::event_hotspot::encode(
            hotspot_writer, id, hotspot);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(hotspot_writer);
}

auto capture_cursor_session_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto capture_manager_object::request_create_session(object_id session, object_id source,
                                                    u32 options) -> result<void> {
    auto* object = core->store(core->capture_sessions_,
                               capture_session_object{core, session, source, options});
    if (auto added =
            add_object<capture_session_object, generated::ext_image_copy_capture_session_v1>(
                core->service().connection_ref().objects(), session, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::ext_image_copy_capture_session_v1::event_buffer_size size{};
    std::get<0>(size.arguments) = 1280U;
    std::get<1>(size.arguments) = 720U;
    protocol_writer size_writer;
    if (auto encoded = generated::ext_image_copy_capture_session_v1::event_buffer_size::encode(
            size_writer, session, size);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(size_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::ext_image_copy_capture_session_v1::event_shm_format format{};
    std::get<0>(format.arguments) = 0U;
    protocol_writer format_writer;
    if (auto encoded = generated::ext_image_copy_capture_session_v1::event_shm_format::encode(
            format_writer, session, format);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(format_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::ext_image_copy_capture_session_v1::event_done done{};
    protocol_writer done_writer;
    if (auto encoded = generated::ext_image_copy_capture_session_v1::event_done::encode(
            done_writer, session, done);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(done_writer);
}

auto capture_manager_object::request_create_pointer_cursor_session(object_id cursor_session,
                                                                   object_id source,
                                                                   object_id pointer)
    -> result<void> {
    auto* object =
        core->store(core->capture_cursor_sessions_,
                    capture_cursor_session_object{core, cursor_session, source, pointer});
    return add_object<capture_cursor_session_object,
                      generated::ext_image_copy_capture_cursor_session_v1>(
        core->service().connection_ref().objects(), cursor_session, *object);
}

auto capture_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto surface_synchronization_object::request_set_acquire_fence(handle_t fd) -> result<void> {
    acquire_fence = platform::wayland::file_descriptor::adopt(fd);
    return {};
}

auto surface_synchronization_object::request_get_release(object_id release) -> result<void> {
    auto* object = core->store(core->buffer_releases_, buffer_release_object{core, release});
    if (auto added = add_object<buffer_release_object, generated::zwp_linux_buffer_release_v1>(
            core->service().connection_ref().objects(), release, *object, true);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_linux_buffer_release_v1::event_immediate_release event{};
    protocol_writer writer;
    if (auto encoded = generated::zwp_linux_buffer_release_v1::event_immediate_release::encode(
            writer, release, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto surface_synchronization_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto explicit_synchronization_object::request_get_synchronization(object_id synchronization,
                                                                  object_id surface)
    -> result<void> {
    auto* object = core->store(core->surface_synchronizations_,
                               surface_synchronization_object{core, synchronization, surface});
    return add_object<surface_synchronization_object,
                      generated::zwp_linux_surface_synchronization_v1>(
        core->service().connection_ref().objects(), synchronization, *object);
}

auto explicit_synchronization_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto data_control_source_object::request_offer(std::string_view mime) -> result<void> {
    if (std::ranges::find(mime_types, mime) == mime_types.end()) {
        mime_types.emplace_back(mime);
    }
    return {};
}

auto data_control_source_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto data_control_offer_object::request_receive(std::string_view mime, handle_t fd)
    -> result<void> {
    for (const auto& source : core->data_control_sources_) {
        if (source->id != this->source) {
            continue;
        }
        generated::ext_data_control_source_v1::event_send event{};
        std::get<0>(event.arguments) = mime;
        std::get<1>(event.arguments) = fd;
        protocol_writer writer;
        if (auto encoded = generated::ext_data_control_source_v1::event_send::encode(
                writer, source->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return core->service().queue_event(writer);
    }
    platform::wayland::close_fd(fd);
    return {};
}

auto data_control_offer_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto data_control_device_object::request_set_selection(object_id source_id) -> result<void> {
    data_control_source_object* source = nullptr;
    for (const auto& entry : core->data_control_sources_) {
        if (entry->id == source_id) {
            source = entry.get();
            break;
        }
    }
    return core->broadcast_data_control_selection(*this, source, false);
}

auto data_control_device_object::request_set_primary_selection(object_id source_id)
    -> result<void> {
    data_control_source_object* source = nullptr;
    for (const auto& entry : core->data_control_sources_) {
        if (entry->id == source_id) {
            source = entry.get();
            break;
        }
    }
    return core->broadcast_data_control_selection(*this, source, true);
}

auto data_control_device_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto data_control_manager_object::request_create_data_source(object_id source) -> result<void> {
    auto* object =
        core->store(core->data_control_sources_, data_control_source_object{core, source});
    return add_object<data_control_source_object, generated::ext_data_control_source_v1>(
        core->service().connection_ref().objects(), source, *object);
}

auto data_control_manager_object::request_get_data_device(object_id device, object_id seat)
    -> result<void> {
    auto* object =
        core->store(core->data_control_devices_, data_control_device_object{core, device, seat});
    return add_object<data_control_device_object, generated::ext_data_control_device_v1>(
        core->service().connection_ref().objects(), device, *object);
}

auto data_control_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto fullscreen_shell_object::request_present_surface(object_id surface, u32 method,
                                                      object_id output) -> result<void> {
    presented_surface = surface;
    presented_output = output;
    present_method = method;
    return {};
}

auto fullscreen_shell_object::request_present_surface_for_mode(object_id surface, object_id output,
                                                               i32 framerate, object_id feedback)
    -> result<void> {
    static_cast<void>(framerate);
    presented_surface = surface;
    presented_output = output;
    auto* object =
        core->store(core->fullscreen_feedbacks_, fullscreen_feedback_object{core, feedback});
    if (auto added = add_object<fullscreen_feedback_object,
                                generated::zwp_fullscreen_shell_mode_feedback_v1>(
            core->service().connection_ref().objects(), feedback, *object, true);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_fullscreen_shell_mode_feedback_v1::event_mode_successful event{};
    protocol_writer writer;
    if (auto encoded =
            generated::zwp_fullscreen_shell_mode_feedback_v1::event_mode_successful::encode(
                writer, feedback, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto fullscreen_shell_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto keyboard_grab_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto keyboard_grab_manager_object::request_grab_keyboard(object_id grab, object_id seat,
                                                         object_id surface) -> result<void> {
    auto* object =
        core->store(core->keyboard_grabs_, keyboard_grab_object{core, grab, seat, surface});
    return add_object<keyboard_grab_object, generated::zwp_xwayland_keyboard_grab_v1>(
        core->service().connection_ref().objects(), grab, *object);
}

auto keyboard_grab_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto syncobj_timeline_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto syncobj_surface_object::request_set_acquire_point(object_id timeline, u32 point_hi,
                                                       u32 point_lo) -> result<void> {
    acquire_timeline = timeline;
    acquire_point = (static_cast<u64>(point_hi) << 32U) | point_lo;
    return {};
}

auto syncobj_surface_object::request_set_release_point(object_id timeline, u32 point_hi,
                                                       u32 point_lo) -> result<void> {
    release_timeline = timeline;
    release_point = (static_cast<u64>(point_hi) << 32U) | point_lo;
    return {};
}

auto syncobj_surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto syncobj_manager_object::request_get_surface(object_id syncobj_surface, object_id surface)
    -> result<void> {
    auto* object = core->store(core->syncobj_surfaces_,
                               syncobj_surface_object{core, syncobj_surface, surface});
    return add_object<syncobj_surface_object, generated::wp_linux_drm_syncobj_surface_v1>(
        core->service().connection_ref().objects(), syncobj_surface, *object);
}

auto syncobj_manager_object::request_import_timeline(object_id timeline, handle_t fd)
    -> result<void> {
    auto* object = core->store(
        core->syncobj_timelines_,
        syncobj_timeline_object{core, timeline, platform::wayland::file_descriptor::adopt(fd)});
    return add_object<syncobj_timeline_object, generated::wp_linux_drm_syncobj_timeline_v1>(
        core->service().connection_ref().objects(), timeline, *object);
}

auto syncobj_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto security_context_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto security_context_object::request_set_sandbox_engine(std::string_view engine) -> result<void> {
    sandbox_engine = engine;
    return {};
}

auto security_context_object::request_set_app_id(std::string_view value) -> result<void> {
    app_id = value;
    return {};
}

auto security_context_object::request_set_instance_id(std::string_view value) -> result<void> {
    instance_id = value;
    return {};
}

auto security_context_object::request_commit() -> result<void> {
    committed = true;
    return {};
}

auto security_context_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto security_context_manager_object::request_create_listener(object_id context, handle_t listen_fd,
                                                              handle_t close_fd) -> result<void> {
    auto* object = core->store(
        core->security_contexts_,
        security_context_object{core, context, platform::wayland::file_descriptor::adopt(listen_fd),
                                platform::wayland::file_descriptor::adopt(close_fd)});
    return add_object<security_context_object, generated::wp_security_context_v1>(
        core->service().connection_ref().objects(), context, *object);
}

auto drm_lease_request_object::request_request_connector(object_id connector) -> result<void> {
    connectors.push_back(connector);
    return {};
}

auto drm_lease_request_object::request_submit(object_id lease) -> result<void> {
    auto* object = core->store(core->drm_leases_, drm_lease_object{core, lease});
    if (auto added = add_object<drm_lease_object, generated::wp_drm_lease_v1>(
            core->service().connection_ref().objects(), lease, *object);
        !added) {
        return std::unexpected(added.error());
    }
    auto pipe_result = platform::wayland::create_pipe();
    if (!pipe_result) {
        return std::unexpected(pipe_result.error());
    }
    generated::wp_drm_lease_v1::event_lease_fd event{};
    std::get<0>(event.arguments) = pipe_result->read.fd();
    protocol_writer writer;
    if (auto encoded = generated::wp_drm_lease_v1::event_lease_fd::encode(writer, lease, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }
    object->lease_fd = std::move(pipe_result->read);
    return {};
}

auto drm_lease_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto drm_lease_device_object::request_create_lease_request(object_id request) -> result<void> {
    auto* object = core->store(core->drm_lease_requests_, drm_lease_request_object{core, request});
    return add_object<drm_lease_request_object, generated::wp_drm_lease_request_v1>(
        core->service().connection_ref().objects(), request, *object);
}

auto drm_lease_device_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_representation_surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_representation_surface_object::request_set_alpha_mode(u32 mode) -> result<void> {
    alpha_mode = mode;
    return {};
}

auto color_representation_surface_object::request_set_coefficients_and_range(u32 value, u32 mode)
    -> result<void> {
    coefficients = value;
    range = mode;
    return {};
}

auto color_representation_surface_object::request_set_chroma_location(u32 location)
    -> result<void> {
    chroma_location = location;
    return {};
}

auto color_representation_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto color_representation_manager_object::request_get_surface(object_id surface,
                                                              object_id wl_surface)
    -> result<void> {
    auto* object = core->store(core->color_representation_surfaces_,
                               color_representation_surface_object{core, surface, wl_surface});
    return add_object<color_representation_surface_object,
                      generated::wp_color_representation_surface_v1>(
        core->service().connection_ref().objects(), surface, *object);
}

auto toplevel_tag_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_tag_manager_object::request_set_toplevel_tag(object_id toplevel, std::string_view tag)
    -> result<void> {
    std::erase_if(tags, [toplevel](const std::pair<object_id, std::string>& entry) {
        return entry.first == toplevel;
    });
    tags.emplace_back(toplevel, std::string{tag});
    return {};
}

auto toplevel_tag_manager_object::request_set_toplevel_description(object_id toplevel,
                                                                   std::string_view description)
    -> result<void> {
    std::erase_if(descriptions, [toplevel](const std::pair<object_id, std::string>& entry) {
        return entry.first == toplevel;
    });
    descriptions.emplace_back(toplevel, std::string{description});
    return {};
}

auto xwayland_surface_object::request_set_serial(u32 serial_lo, u32 serial_hi) -> result<void> {
    this->serial_lo = serial_lo;
    this->serial_hi = serial_hi;
    return {};
}

auto xwayland_surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto xwayland_shell_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto xwayland_shell_object::request_get_xwayland_surface(object_id xwayland_surface,
                                                         object_id surface) -> result<void> {
    auto* object = core->store(core->xwayland_surfaces_,
                               xwayland_surface_object{core, xwayland_surface, surface});
    return add_object<xwayland_surface_object, generated::xwayland_surface_v1>(
        core->service().connection_ref().objects(), xwayland_surface, *object);
}

auto input_timestamps_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto input_timestamps_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto input_timestamps_manager_object::request_get_keyboard_timestamps(object_id timestamps,
                                                                      object_id keyboard)
    -> result<void> {
    static_cast<void>(keyboard);
    auto* object = core->store(core->input_timestamps_, input_timestamps_object{core, timestamps});
    return add_object<input_timestamps_object, generated::zwp_input_timestamps_v1>(
        core->service().connection_ref().objects(), timestamps, *object);
}

auto input_timestamps_manager_object::request_get_pointer_timestamps(object_id timestamps,
                                                                     object_id pointer)
    -> result<void> {
    return request_get_keyboard_timestamps(timestamps, pointer);
}

auto input_timestamps_manager_object::request_get_touch_timestamps(object_id timestamps,
                                                                   object_id touch)
    -> result<void> {
    return request_get_keyboard_timestamps(timestamps, touch);
}

auto background_effect_surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto background_effect_surface_object::request_set_blur_region(object_id blur_region)
    -> result<void> {
    region = blur_region;
    return {};
}

auto background_effect_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto background_effect_manager_object::request_get_background_effect(object_id effect,
                                                                     object_id surface)
    -> result<void> {
    auto* object = core->store(core->background_effect_surfaces_,
                               background_effect_surface_object{core, effect, surface});
    return add_object<background_effect_surface_object,
                      generated::ext_background_effect_surface_v1>(
        core->service().connection_ref().objects(), effect, *object);
}

auto pointer_warp_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto pointer_warp_object::request_warp_pointer(object_id surface, object_id pointer, f64 x, f64 y,
                                               u32 serial) -> result<void> {
    if (core->pointer_warp_callback_ != nullptr) {
        core->pointer_warp_callback_(
            core->pointer_warp_context_,
            {.surface = surface, .pointer = pointer, .x = x, .y = y, .serial = serial});
    }
    return {};
}

auto system_bell_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto system_bell_object::request_ring(object_id surface) -> result<void> {
    if (core->bell_callback_ != nullptr) {
        core->bell_callback_(core->bell_context_, surface);
    }
    return {};
}

auto transient_seat_object::request_destroy() -> result<void> {
    if (global_name != 0) {
        static_cast<void>(core->service().withdraw_global(global_name));
    }
    return core->service().destroy_object(id);
}

auto transient_seat_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto transient_seat_manager_object::request_create(object_id seat) -> result<void> {
    const u32 global_name = core->service().add_global("wl_seat", 7);
    auto* object =
        core->store(core->transient_seats_, transient_seat_object{core, seat, global_name});
    if (auto added = add_object<transient_seat_object, generated::ext_transient_seat_v1>(
            core->service().connection_ref().objects(), seat, *object);
        !added) {
        return std::unexpected(added.error());
    }
    if (auto announced = core->service().announce_global(global_name); !announced) {
        return announced;
    }
    generated::ext_transient_seat_v1::event_ready event{};
    std::get<0>(event.arguments) = global_name;
    protocol_writer writer;
    if (auto encoded = generated::ext_transient_seat_v1::event_ready::encode(writer, seat, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto alpha_modifier_surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto alpha_modifier_surface_object::request_set_multiplier(u32 value) -> result<void> {
    multiplier = value;
    return {};
}

auto alpha_modifier_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto alpha_modifier_object::request_get_surface(object_id surface, object_id wl_surface)
    -> result<void> {
    auto* object = core->store(core->alpha_modifier_surfaces_,
                               alpha_modifier_surface_object{core, surface, wl_surface});
    return add_object<alpha_modifier_surface_object, generated::wp_alpha_modifier_surface_v1>(
        core->service().connection_ref().objects(), surface, *object);
}

auto fifo_object::request_set_barrier() -> result<void> {
    barrier = true;
    return {};
}

auto fifo_object::request_wait_barrier() -> result<void> {
    waiting = true;
    return {};
}

auto fifo_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto fifo_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto fifo_manager_object::request_get_fifo(object_id fifo, object_id surface) -> result<void> {
    auto* object = core->store(core->fifos_, fifo_object{core, fifo, surface});
    return add_object<fifo_object, generated::wp_fifo_v1>(
        core->service().connection_ref().objects(), fifo, *object);
}

auto toplevel_icon_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_icon_object::request_set_name(std::string_view value) -> result<void> {
    name = value;
    return {};
}

auto toplevel_icon_object::request_add_buffer(object_id buffer, i32 scale) -> result<void> {
    std::erase_if(
        buffers, [scale](const std::pair<object_id, i32>& entry) { return entry.second == scale; });
    buffers.emplace_back(buffer, scale);
    return {};
}

auto toplevel_icon_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_icon_manager_object::request_create_icon(object_id icon) -> result<void> {
    auto* object = core->store(core->toplevel_icons_, toplevel_icon_object{core, icon});
    return add_object<toplevel_icon_object, generated::xdg_toplevel_icon_v1>(
        core->service().connection_ref().objects(), icon, *object);
}

auto toplevel_icon_manager_object::request_set_icon(object_id icon, object_id toplevel)
    -> result<void> {
    std::erase_if(assignments, [toplevel](const std::pair<object_id, object_id>& entry) {
        return entry.first == toplevel;
    });
    if (icon != 0) {
        assignments.emplace_back(toplevel, icon);
    }
    return {};
}

auto content_type_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto content_type_object::request_set_content_type(u32 value) -> result<void> {
    content_type = value;
    return {};
}

auto content_type_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto content_type_manager_object::request_get_surface_content_type(object_id content_type,
                                                                   object_id surface)
    -> result<void> {
    auto* object =
        core->store(core->content_types_, content_type_object{core, content_type, surface});
    return add_object<content_type_object, generated::wp_content_type_v1>(
        core->service().connection_ref().objects(), content_type, *object);
}

auto toplevel_drag_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_drag_object::request_attach(object_id surface, i32 x, i32 y) -> result<void> {
    std::erase_if(attachments,
                  [surface](const attachment& entry) { return entry.surface == surface; });
    attachments.push_back({.surface = surface, .x = x, .y = y});
    return {};
}

auto toplevel_drag_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_drag_manager_object::request_get_xdg_toplevel_drag(object_id drag, object_id toplevel)
    -> result<void> {
    auto* object = core->store(core->toplevel_drags_, toplevel_drag_object{core, drag, toplevel});
    return add_object<toplevel_drag_object, generated::xdg_toplevel_drag_v1>(
        core->service().connection_ref().objects(), drag, *object);
}

auto workspace_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto workspace_object::request_activate() -> result<void> {
    active = true;
    return {};
}

auto workspace_object::request_deactivate() -> result<void> {
    active = false;
    return {};
}

auto workspace_object::request_assign(object_id output) -> result<void> {
    this->output = output;
    return {};
}

auto workspace_object::request_remove() -> result<void> {
    generated::ext_workspace_handle_v1::event_removed event{};
    protocol_writer writer;
    if (auto encoded = generated::ext_workspace_handle_v1::event_removed::encode(writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }
    return core->service().destroy_object(id);
}

auto workspace_manager_object::request_commit() -> result<void> {
    return {};
}

auto workspace_manager_object::request_stop() -> result<void> {
    stopped = true;
    return {};
}

auto xdg_dialog_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto xdg_dialog_object::request_set_modal() -> result<void> {
    modal = true;
    return {};
}

auto xdg_dialog_object::request_unset_modal() -> result<void> {
    modal = false;
    return {};
}

auto xdg_wm_dialog_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto xdg_wm_dialog_object::request_get_xdg_dialog(object_id dialog, object_id toplevel)
    -> result<void> {
    for (const auto& entry : core->xdg_dialogs_) {
        if (entry->toplevel == toplevel) {
            return std::unexpected(
                make_error(error_code::protocol, "toplevel already has an xdg dialog"));
        }
    }
    auto* object = core->store(core->xdg_dialogs_, xdg_dialog_object{core, dialog, toplevel});
    return add_object<xdg_dialog_object, generated::xdg_dialog_v1>(
        core->service().connection_ref().objects(), dialog, *object);
}

auto foreign_toplevel_handle_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto foreign_toplevel_list_object::request_stop() -> result<void> {
    stopped = true;
    return {};
}

auto foreign_toplevel_list_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_session_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_session_object::request_rename(std::string_view value) -> result<void> {
    name = value;
    return {};
}

auto session_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto session_object::request_remove() -> result<void> {
    return core->service().destroy_object(id);
}

auto session_object::request_add_toplevel(object_id toplevel_session, object_id toplevel,
                                          std::string_view name) -> result<void> {
    if (std::ranges::find(names, name) != names.end()) {
        return std::unexpected(make_error(error_code::protocol, "session name is in use"));
    }
    names.emplace_back(name);
    auto* object =
        core->store(core->toplevel_sessions_,
                    toplevel_session_object{core, toplevel_session, toplevel, std::string{name}});
    return add_object<toplevel_session_object, generated::xdg_toplevel_session_v1>(
        core->service().connection_ref().objects(), toplevel_session, *object);
}

auto session_object::request_restore_toplevel(object_id toplevel_session, object_id toplevel,
                                              std::string_view name) -> result<void> {
    if (auto added = request_add_toplevel(toplevel_session, toplevel, name); !added) {
        return added;
    }
    generated::xdg_toplevel_session_v1::event_restored event{};
    protocol_writer writer;
    if (auto encoded = generated::xdg_toplevel_session_v1::event_restored::encode(
            writer, toplevel_session, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto session_object::request_remove_toplevel(std::string_view name) -> result<void> {
    std::erase_if(names, [name](const std::string& entry) { return entry == name; });
    return {};
}

auto session_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto session_manager_object::request_get_session(object_id session, u32 reason,
                                                 std::string_view session_id) -> result<void> {
    static_cast<void>(reason);
    static_cast<void>(session_id);
    auto* object = core->store(core->sessions_, session_object{core, session});
    if (auto added = add_object<session_object, generated::xdg_session_v1>(
            core->service().connection_ref().objects(), session, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::xdg_session_v1::event_created event{};
    const std::string identifier = "powerwm-session-" + std::to_string(session);
    std::get<0>(event.arguments) = std::string_view{identifier};
    protocol_writer writer;
    if (auto encoded = generated::xdg_session_v1::event_created::encode(writer, session, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto core_protocol::send_foreign_handle(foreign_toplevel_list_object& list, object_id toplevel,
                                        object_id surface) -> result<void> {
    const object_id handle = next_server_id_++;
    auto* entry = store(foreign_toplevel_handles_,
                        foreign_toplevel_handle_object{this, handle, toplevel, surface});
    if (auto added =
            add_object<foreign_toplevel_handle_object, generated::ext_foreign_toplevel_handle_v1>(
                service_->connection_ref().objects(), handle, *entry, true);
        !added) {
        return std::unexpected(added.error());
    }

    generated::ext_foreign_toplevel_list_v1::event_toplevel added_event{};
    std::get<0>(added_event.arguments) = handle;
    protocol_writer added_writer;
    if (auto encoded = generated::ext_foreign_toplevel_list_v1::event_toplevel::encode(
            added_writer, list.id, added_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(added_writer); !queued) {
        return std::unexpected(queued.error());
    }

    std::string title;
    std::string app_id;
    for (const auto& listing : service_->toplevel_listings()) {
        if (listing.id == toplevel) {
            title = listing.title;
            app_id = listing.app_id;
            break;
        }
    }
    generated::ext_foreign_toplevel_handle_v1::event_title title_event{};
    std::get<0>(title_event.arguments) = std::string_view{title};
    protocol_writer title_writer;
    if (auto encoded = generated::ext_foreign_toplevel_handle_v1::event_title::encode(
            title_writer, handle, title_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(title_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::ext_foreign_toplevel_handle_v1::event_app_id app_id_event{};
    std::get<0>(app_id_event.arguments) = std::string_view{app_id};
    protocol_writer app_id_writer;
    if (auto encoded = generated::ext_foreign_toplevel_handle_v1::event_app_id::encode(
            app_id_writer, handle, app_id_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(app_id_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::ext_foreign_toplevel_handle_v1::event_identifier identifier_event{};
    const std::string identifier = "powerwm-toplevel-" + std::to_string(toplevel);
    std::get<0>(identifier_event.arguments) = std::string_view{identifier};
    protocol_writer identifier_writer;
    if (auto encoded = generated::ext_foreign_toplevel_handle_v1::event_identifier::encode(
            identifier_writer, handle, identifier_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(identifier_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::ext_foreign_toplevel_handle_v1::event_done done_event{};
    protocol_writer done_writer;
    if (auto encoded = generated::ext_foreign_toplevel_handle_v1::event_done::encode(
            done_writer, handle, done_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(done_writer);
}

auto workspace_group_object::request_create_workspace(std::string_view name) -> result<void> {
    workspace_manager_object* owner = core->find_workspace_manager(manager);
    if (owner == nullptr) {
        return std::unexpected(make_error(error_code::protocol, "workspace manager is unknown"));
    }
    const object_id workspace = core->next_server_id_++;
    auto* object = core->store(core->workspaces_, workspace_object{core, workspace, owner->id, id});
    object->name = name;
    if (auto added = add_object<workspace_object, generated::ext_workspace_handle_v1>(
            core->service().connection_ref().objects(), workspace, *object, true);
        !added) {
        return std::unexpected(added.error());
    }
    owner->workspaces.push_back(workspace);
    if (auto sent = core->send_workspace_events(*owner, *object); !sent) {
        return sent;
    }
    generated::ext_workspace_manager_v1::event_done done{};
    protocol_writer writer;
    if (auto encoded =
            generated::ext_workspace_manager_v1::event_done::encode(writer, owner->id, done);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto workspace_group_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto core_protocol::find_workspace_manager(object_id manager_id) noexcept
    -> workspace_manager_object* {
    for (const auto& entry : workspace_managers_) {
        if (entry->id == manager_id) {
            return entry.get();
        }
    }
    return nullptr;
}

auto core_protocol::send_workspace_events(workspace_manager_object& manager,
                                          workspace_object& workspace) -> result<void> {
    generated::ext_workspace_manager_v1::event_workspace added{};
    std::get<0>(added.arguments) = workspace.id;
    protocol_writer added_writer;
    if (auto encoded = generated::ext_workspace_manager_v1::event_workspace::encode(
            added_writer, manager.id, added);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(added_writer); !queued) {
        return std::unexpected(queued.error());
    }

    const std::string identifier = "powerwm-workspace-" + std::to_string(workspace.id);
    generated::ext_workspace_handle_v1::event_id id_event{};
    std::get<0>(id_event.arguments) = std::string_view{identifier};
    protocol_writer id_writer;
    if (auto encoded =
            generated::ext_workspace_handle_v1::event_id::encode(id_writer, workspace.id, id_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(id_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::ext_workspace_handle_v1::event_name name_event{};
    std::get<0>(name_event.arguments) = std::string_view{workspace.name};
    protocol_writer name_writer;
    if (auto encoded = generated::ext_workspace_handle_v1::event_name::encode(
            name_writer, workspace.id, name_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(name_writer); !queued) {
        return std::unexpected(queued.error());
    }

    const std::array<std::byte, 8> coordinates{std::byte{0}, std::byte{0}, std::byte{0},
                                               std::byte{0}, std::byte{0}, std::byte{0},
                                               std::byte{0}, std::byte{0}};
    generated::ext_workspace_handle_v1::event_coordinates coordinates_event{};
    std::get<0>(coordinates_event.arguments) = std::span<const std::byte>{coordinates};
    protocol_writer coordinates_writer;
    if (auto encoded = generated::ext_workspace_handle_v1::event_coordinates::encode(
            coordinates_writer, workspace.id, coordinates_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(coordinates_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::ext_workspace_handle_v1::event_state state_event{};
    std::get<0>(state_event.arguments) = workspace.active ? 1U : 0U;
    protocol_writer state_writer;
    if (auto encoded = generated::ext_workspace_handle_v1::event_state::encode(
            state_writer, workspace.id, state_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(state_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::ext_workspace_handle_v1::event_capabilities capabilities_event{};
    std::get<0>(capabilities_event.arguments) = 1U;
    protocol_writer capabilities_writer;
    if (auto encoded = generated::ext_workspace_handle_v1::event_capabilities::encode(
            capabilities_writer, workspace.id, capabilities_event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(capabilities_writer);
}

auto core_protocol::announce_foreign_toplevel(object_id toplevel, object_id surface)
    -> result<void> {
    for (const auto& list : foreign_toplevel_lists_) {
        if (list->stopped) {
            continue;
        }
        if (auto sent = send_foreign_handle(*list, toplevel, surface); !sent) {
            return sent;
        }
    }
    return {};
}

auto core_protocol::close_foreign_toplevel(object_id toplevel) noexcept -> void {
    std::vector<object_id> handles;
    for (const auto& handle : foreign_toplevel_handles_) {
        if (handle->toplevel == toplevel) {
            handles.push_back(handle->id);
        }
    }
    for (const object_id handle : handles) {
        generated::ext_foreign_toplevel_handle_v1::event_closed event{};
        protocol_writer writer;
        if (auto encoded = generated::ext_foreign_toplevel_handle_v1::event_closed::encode(
                writer, handle, event);
            encoded) {
            static_cast<void>(service_->queue_event(writer));
        }
        static_cast<void>(service_->destroy_object(handle));
        static_cast<void>(discard_entry(foreign_toplevel_handles_, handle));
    }
}

auto tablet_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto tablet_tool_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto tablet_tool_object::request_set_cursor(u32 serial, object_id surface, i32 hotspot_x,
                                            i32 hotspot_y) -> result<void> {
    static_cast<void>(serial);
    core->service().notify_cursor(surface, hotspot_x, hotspot_y);
    return {};
}

auto tablet_pad_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto tablet_pad_object::request_set_feedback(u32 button, std::string_view description, u32 serial)
    -> result<void> {
    static_cast<void>(button);
    static_cast<void>(description);
    static_cast<void>(serial);
    return {};
}

auto tablet_seat_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto tablet_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto tablet_manager_object::request_get_tablet_seat(object_id tablet_seat, object_id seat)
    -> result<void> {
    static_cast<void>(seat);
    auto* object = core->store(core->tablet_seats_, tablet_seat_object{core, tablet_seat});
    if (auto added = add_object<tablet_seat_object, generated::zwp_tablet_seat_v2>(
            core->service().connection_ref().objects(), tablet_seat, *object);
        !added) {
        return std::unexpected(added.error());
    }

    const object_id tablet = core->next_server_id_++;
    auto* tablet_entry = core->store(core->tablets_, tablet_object{core, tablet});
    if (auto added = add_object<tablet_object, generated::zwp_tablet_v2>(
            core->service().connection_ref().objects(), tablet, *tablet_entry, true);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_tablet_seat_v2::event_tablet_added tablet_added{};
    std::get<0>(tablet_added.arguments) = tablet;
    protocol_writer tablet_writer;
    if (auto encoded = generated::zwp_tablet_seat_v2::event_tablet_added::encode(
            tablet_writer, tablet_seat, tablet_added);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(tablet_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_tablet_v2::event_name tablet_name{};
    std::get<0>(tablet_name.arguments) = std::string_view{"powerwm tablet"};
    protocol_writer name_writer;
    if (auto encoded =
            generated::zwp_tablet_v2::event_name::encode(name_writer, tablet, tablet_name);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(name_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_tablet_v2::event_done tablet_done{};
    protocol_writer tablet_done_writer;
    if (auto encoded =
            generated::zwp_tablet_v2::event_done::encode(tablet_done_writer, tablet, tablet_done);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(tablet_done_writer); !queued) {
        return std::unexpected(queued.error());
    }

    const object_id tool = core->next_server_id_++;
    auto* tool_object = core->store(core->tablet_tools_, tablet_tool_object{core, tool, tablet});
    if (auto added = add_object<tablet_tool_object, generated::zwp_tablet_tool_v2>(
            core->service().connection_ref().objects(), tool, *tool_object, true);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_tablet_seat_v2::event_tool_added tool_added{};
    std::get<0>(tool_added.arguments) = tool;
    protocol_writer tool_writer;
    if (auto encoded = generated::zwp_tablet_seat_v2::event_tool_added::encode(
            tool_writer, tablet_seat, tool_added);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(tool_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_tablet_tool_v2::event_type tool_type{};
    std::get<0>(tool_type.arguments) = 0;
    protocol_writer tool_type_writer;
    if (auto encoded =
            generated::zwp_tablet_tool_v2::event_type::encode(tool_type_writer, tool, tool_type);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(tool_type_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_tablet_tool_v2::event_capability capability{};
    std::get<0>(capability.arguments) = 0;
    protocol_writer capability_writer;
    if (auto encoded = generated::zwp_tablet_tool_v2::event_capability::encode(capability_writer,
                                                                               tool, capability);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(capability_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_tablet_tool_v2::event_done tool_done{};
    protocol_writer tool_done_writer;
    if (auto encoded =
            generated::zwp_tablet_tool_v2::event_done::encode(tool_done_writer, tool, tool_done);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(tool_done_writer); !queued) {
        return std::unexpected(queued.error());
    }

    const object_id pad = core->next_server_id_++;
    auto* pad_object = core->store(core->tablet_pads_, tablet_pad_object{core, pad});
    if (auto added = add_object<tablet_pad_object, generated::zwp_tablet_pad_v2>(
            core->service().connection_ref().objects(), pad, *pad_object, true);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_tablet_seat_v2::event_pad_added pad_added{};
    std::get<0>(pad_added.arguments) = pad;
    protocol_writer pad_writer;
    if (auto encoded = generated::zwp_tablet_seat_v2::event_pad_added::encode(
            pad_writer, tablet_seat, pad_added);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(pad_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_tablet_pad_v2::event_path pad_path{};
    std::get<0>(pad_path.arguments) = std::string_view{"/dev/input/powerwm-pad"};
    protocol_writer pad_path_writer;
    if (auto encoded =
            generated::zwp_tablet_pad_v2::event_path::encode(pad_path_writer, pad, pad_path);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(pad_path_writer); !queued) {
        return std::unexpected(queued.error());
    }
    generated::zwp_tablet_pad_v2::event_done pad_done{};
    protocol_writer pad_done_writer;
    if (auto encoded =
            generated::zwp_tablet_pad_v2::event_done::encode(pad_done_writer, pad, pad_done);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(pad_done_writer);
}

auto text_input_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto text_input_object::request_enable() -> result<void> {
    enabled = true;
    if (core->text_input_activation_callback_ != nullptr) {
        core->text_input_activation_callback_(core->text_input_activation_context_,
                                              core->text_input_focus_);
    }
    if (core->text_input_state_callback_ != nullptr) {
        core->text_input_state_callback_(core->text_input_state_context_, surrounding_text,
                                         surrounding_cursor, surrounding_anchor, content_hint,
                                         content_type);
    }
    if (core->text_input_focus_ == 0) {
        return {};
    }
    return core->activate_input_methods(core->text_input_focus_);
}

auto text_input_object::request_disable() -> result<void> {
    enabled = false;
    generated::zwp_text_input_v3::event_leave event{};
    std::get<0>(event.arguments) = core->text_input_focus_;
    protocol_writer writer;
    if (auto encoded = generated::zwp_text_input_v3::event_leave::encode(writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto text_input_object::request_set_surrounding_text(std::string_view text, i32 cursor, i32 anchor)
    -> result<void> {
    surrounding_text = std::string{text};
    surrounding_cursor = cursor;
    surrounding_anchor = anchor;
    if (core->text_input_state_callback_ != nullptr) {
        core->text_input_state_callback_(core->text_input_state_context_, surrounding_text,
                                         surrounding_cursor, surrounding_anchor, content_hint,
                                         content_type);
    }
    for (const auto& method : core->input_methods_) {
        if (method->context != 0) {
            static_cast<void>(core->forward_text_input_state(method->context));
        }
    }
    return {};
}

auto text_input_object::request_set_text_change_cause(u32 cause) -> result<void> {
    change_cause = cause;
    return {};
}

auto text_input_object::request_set_content_type(u32 hint, u32 purpose) -> result<void> {
    content_hint = hint;
    content_type = purpose;
    if (core->text_input_state_callback_ != nullptr) {
        core->text_input_state_callback_(core->text_input_state_context_, surrounding_text,
                                         surrounding_cursor, surrounding_anchor, content_hint,
                                         content_type);
    }
    for (const auto& method : core->input_methods_) {
        if (method->context != 0) {
            static_cast<void>(core->forward_text_input_state(method->context));
        }
    }
    return {};
}

auto text_input_object::request_set_cursor_rectangle(i32 x, i32 y, i32 width, i32 height)
    -> result<void> {
    cursor_x = x;
    cursor_y = y;
    cursor_width = width;
    cursor_height = height;
    return {};
}

auto text_input_object::request_commit() -> result<void> {
    generated::zwp_text_input_v3::event_done event{};
    protocol_writer writer;
    if (auto encoded = generated::zwp_text_input_v3::event_done::encode(writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto text_input_object::request_set_available_actions(std::span<const std::byte> actions)
    -> result<void> {
    if (actions.size() >= sizeof(u32)) {
        std::memcpy(&available_actions, actions.data(), sizeof(u32));
    }
    return {};
}

auto text_input_object::request_show_input_panel() -> result<void> {
    return {};
}

auto text_input_object::request_hide_input_panel() -> result<void> {
    return {};
}

auto text_input_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto text_input_manager_object::request_get_text_input(object_id text_input, object_id seat)
    -> result<void> {
    static_cast<void>(seat);
    auto* object = core->store(core->text_inputs_, text_input_object{core, text_input});
    if (auto added = add_object<text_input_object, generated::zwp_text_input_v3>(
            core->service().connection_ref().objects(), text_input, *object);
        !added) {
        return std::unexpected(added.error());
    }
    if (core->text_input_focus_ == 0) {
        return {};
    }
    generated::zwp_text_input_v3::event_enter event{};
    std::get<0>(event.arguments) = core->text_input_focus_;
    protocol_writer writer;
    if (auto encoded = generated::zwp_text_input_v3::event_enter::encode(writer, text_input, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto core_protocol::input_method_count() const noexcept -> usize {
    return input_methods_.size();
}

auto core_protocol::set_viewport_source_callback(viewport_source_callback callback,
                                                 void* context) noexcept -> void {
    viewport_source_callback_ = callback;
    viewport_source_context_ = context;
}

auto core_protocol::set_capture_pixels_callback(capture_pixels_callback callback,
                                                void* context) noexcept -> void {
    capture_pixels_callback_ = callback;
    capture_pixels_context_ = context;
}

auto core_protocol::set_subsurface_order_callback(subsurface_order_callback callback,
                                                  void* context) noexcept -> void {
    subsurface_order_callback_ = callback;
    subsurface_order_context_ = context;
}

auto core_protocol::send_input_method_context_state(std::string_view text, i32 cursor, i32 anchor,
                                                    u32 hint, u32 purpose) -> result<void> {
    for (const auto& context : input_method_contexts_) {
        generated::zwp_input_method_context_v1::event_surrounding_text surrounding{};
        std::get<0>(surrounding.arguments) = text;
        std::get<1>(surrounding.arguments) = static_cast<u32>(cursor);
        std::get<2>(surrounding.arguments) = static_cast<u32>(anchor);
        protocol_writer surrounding_writer;
        if (auto encoded = generated::zwp_input_method_context_v1::event_surrounding_text::encode(
                surrounding_writer, context->id, surrounding);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(surrounding_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::zwp_input_method_context_v1::event_content_type content{};
        std::get<0>(content.arguments) = hint;
        std::get<1>(content.arguments) = purpose;
        protocol_writer content_writer;
        if (auto encoded = generated::zwp_input_method_context_v1::event_content_type::encode(
                content_writer, context->id, content);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(content_writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::forward_text_input_state(object_id context) -> result<void> {
    for (const auto& input : text_inputs_) {
        if (!input->enabled) {
            continue;
        }
        generated::zwp_input_method_context_v1::event_surrounding_text surrounding{};
        std::get<0>(surrounding.arguments) = std::string_view{input->surrounding_text};
        std::get<1>(surrounding.arguments) = static_cast<u32>(input->surrounding_cursor);
        std::get<2>(surrounding.arguments) = static_cast<u32>(input->surrounding_anchor);
        protocol_writer surrounding_writer;
        if (auto encoded = generated::zwp_input_method_context_v1::event_surrounding_text::encode(
                surrounding_writer, context, surrounding);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(surrounding_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::zwp_input_method_context_v1::event_content_type content{};
        std::get<0>(content.arguments) = input->content_hint;
        std::get<1>(content.arguments) = input->content_type;
        protocol_writer content_writer;
        if (auto encoded = generated::zwp_input_method_context_v1::event_content_type::encode(
                content_writer, context, content);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(content_writer); !queued) {
            return std::unexpected(queued.error());
        }
        return {};
    }
    return {};
}

auto core_protocol::activate_input_methods(object_id surface) -> result<void> {
    if (surface == 0) {
        for (const auto& method : input_methods_) {
            if (method->context == 0) {
                continue;
            }
            generated::zwp_input_method_v1::event_deactivate event{};
            std::get<0>(event.arguments) = method->context;
            protocol_writer writer;
            if (auto encoded = generated::zwp_input_method_v1::event_deactivate::encode(
                    writer, method->id, event);
                encoded) {
                static_cast<void>(service_->queue_event(writer));
            }
            method->context = 0;
        }
        return {};
    }
    for (const auto& method : input_methods_) {
        if (method->context != 0) {
            continue;
        }
        const object_id context = next_server_id_++;
        auto* object = store(input_method_contexts_, input_method_context_object{this, context});
        if (auto added =
                add_object<input_method_context_object, generated::zwp_input_method_context_v1>(
                    service_->connection_ref().objects(), context, *object, true);
            !added) {
            return std::unexpected(added.error());
        }
        method->context = context;
        generated::zwp_input_method_v1::event_activate event{};
        std::get<0>(event.arguments) = context;
        protocol_writer writer;
        if (auto encoded =
                generated::zwp_input_method_v1::event_activate::encode(writer, method->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
        if (auto forwarded = forward_text_input_state(context); !forwarded) {
            return forwarded;
        }
    }
    return {};
}

auto core_protocol::send_text_input_commit(std::string_view text) -> result<void> {
    for (const auto& input : text_inputs_) {
        if (!input->enabled) {
            continue;
        }
        generated::zwp_text_input_v3::event_commit_string commit{};
        std::get<0>(commit.arguments) = text;
        protocol_writer writer;
        if (auto encoded = generated::zwp_text_input_v3::event_commit_string::encode(
                writer, input->id, commit);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::zwp_text_input_v3::event_done done{};
        protocol_writer done_writer;
        if (auto encoded =
                generated::zwp_text_input_v3::event_done::encode(done_writer, input->id, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(done_writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_text_input_preedit(std::string_view text) -> result<void> {
    return send_text_input_preedit_at(text, static_cast<i32>(text.size()));
}

auto core_protocol::send_text_input_preedit_at(std::string_view text, i32 cursor) -> result<void> {
    for (const auto& input : text_inputs_) {
        if (!input->enabled) {
            continue;
        }
        generated::zwp_text_input_v3::event_preedit_string preedit{};
        std::get<0>(preedit.arguments) = text;
        std::get<1>(preedit.arguments) = cursor;
        std::get<2>(preedit.arguments) = cursor;
        protocol_writer writer;
        if (auto encoded = generated::zwp_text_input_v3::event_preedit_string::encode(
                writer, input->id, preedit);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::zwp_text_input_v3::event_done done{};
        protocol_writer done_writer;
        if (auto encoded =
                generated::zwp_text_input_v3::event_done::encode(done_writer, input->id, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(done_writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_text_input_delete(i32 before, u32 after) -> result<void> {
    for (const auto& input : text_inputs_) {
        if (!input->enabled) {
            continue;
        }
        generated::zwp_text_input_v3::event_delete_surrounding_text event{};
        std::get<0>(event.arguments) = static_cast<u32>(before);
        std::get<1>(event.arguments) = after;
        protocol_writer writer;
        if (auto encoded = generated::zwp_text_input_v3::event_delete_surrounding_text::encode(
                writer, input->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::set_text_input_focus(object_id surface) -> void {
    text_input_focus_ = surface;
    for (const auto& input : text_inputs_) {
        protocol_writer writer;
        if (surface == 0) {
            generated::zwp_text_input_v3::event_leave event{};
            if (auto encoded =
                    generated::zwp_text_input_v3::event_leave::encode(writer, input->id, event);
                encoded) {
                static_cast<void>(service_->queue_event(writer));
            }
        } else {
            generated::zwp_text_input_v3::event_enter event{};
            std::get<0>(event.arguments) = surface;
            if (auto encoded =
                    generated::zwp_text_input_v3::event_enter::encode(writer, input->id, event);
                encoded) {
                static_cast<void>(service_->queue_event(writer));
            }
        }
    }
}

auto idle_inhibitor_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto idle_inhibit_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto idle_inhibit_manager_object::request_create_inhibitor(object_id inhibitor, object_id surface)
    -> result<void> {
    if (surface == 0 || core->surface(surface) == nullptr) {
        return std::unexpected(
            make_error(error_code::protocol, "idle inhibitor surface is unknown"));
    }
    auto* object =
        core->store(core->idle_inhibitors_, idle_inhibitor_object{core, inhibitor, surface});
    return add_object<idle_inhibitor_object, generated::zwp_idle_inhibitor_v1>(
        core->service().connection_ref().objects(), inhibitor, *object);
}

auto shortcuts_inhibitor_object::request_destroy() -> result<void> {
    generated::zwp_keyboard_shortcuts_inhibitor_v1::event_inactive event{};
    protocol_writer writer;
    if (auto encoded = generated::zwp_keyboard_shortcuts_inhibitor_v1::event_inactive::encode(
            writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }
    return core->service().destroy_object(id);
}

auto shortcuts_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto shortcuts_manager_object::request_inhibit_shortcuts(object_id inhibitor, object_id seat,
                                                         object_id surface) -> result<void> {
    static_cast<void>(seat);
    if (surface == 0 || core->surface(surface) == nullptr) {
        return std::unexpected(
            make_error(error_code::protocol, "shortcut inhibitor surface is unknown"));
    }
    auto* object =
        core->store(core->shortcuts_inhibitors_, shortcuts_inhibitor_object{core, inhibitor});
    if (auto added =
            add_object<shortcuts_inhibitor_object, generated::zwp_keyboard_shortcuts_inhibitor_v1>(
                core->service().connection_ref().objects(), inhibitor, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_keyboard_shortcuts_inhibitor_v1::event_active event{};
    protocol_writer writer;
    if (auto encoded = generated::zwp_keyboard_shortcuts_inhibitor_v1::event_active::encode(
            writer, inhibitor, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto relative_pointer_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto relative_pointer_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto relative_pointer_manager_object::request_get_relative_pointer(object_id relative_pointer,
                                                                   object_id pointer)
    -> result<void> {
    static_cast<void>(pointer);
    auto* object =
        core->store(core->relative_pointers_, relative_pointer_object{core, relative_pointer});
    return add_object<relative_pointer_object, generated::zwp_relative_pointer_v1>(
        core->service().connection_ref().objects(), relative_pointer, *object);
}

auto locked_pointer_object::request_destroy() -> result<void> {
    generated::zwp_locked_pointer_v1::event_unlocked event{};
    protocol_writer writer;
    if (auto encoded = generated::zwp_locked_pointer_v1::event_unlocked::encode(writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }
    return core->service().destroy_object(id);
}

auto locked_pointer_object::request_set_cursor_position_hint(f64 x, f64 y) -> result<void> {
    static_cast<void>(x);
    static_cast<void>(y);
    return {};
}

auto locked_pointer_object::request_set_region(object_id value) -> result<void> {
    region = value;
    return {};
}

auto confined_pointer_object::request_destroy() -> result<void> {
    generated::zwp_confined_pointer_v1::event_unconfined event{};
    protocol_writer writer;
    if (auto encoded =
            generated::zwp_confined_pointer_v1::event_unconfined::encode(writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }
    return core->service().destroy_object(id);
}

auto confined_pointer_object::request_set_region(object_id value) -> result<void> {
    region = value;
    return {};
}

auto pointer_constraints_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto pointer_constraints_object::request_lock_pointer(object_id constraint, object_id surface,
                                                      object_id pointer, object_id region,
                                                      u32 lifetime) -> result<void> {
    static_cast<void>(pointer);
    static_cast<void>(region);
    static_cast<void>(lifetime);
    if (surface == 0 || core->surface(surface) == nullptr) {
        return std::unexpected(
            make_error(error_code::protocol, "locked pointer surface is unknown"));
    }
    auto* object =
        core->store(core->locked_pointers_, locked_pointer_object{core, constraint, surface});
    if (auto added = add_object<locked_pointer_object, generated::zwp_locked_pointer_v1>(
            core->service().connection_ref().objects(), constraint, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_locked_pointer_v1::event_locked event{};
    protocol_writer writer;
    if (auto encoded =
            generated::zwp_locked_pointer_v1::event_locked::encode(writer, constraint, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto pointer_constraints_object::request_confine_pointer(object_id constraint, object_id surface,
                                                         object_id pointer, object_id region,
                                                         u32 lifetime) -> result<void> {
    static_cast<void>(pointer);
    static_cast<void>(region);
    static_cast<void>(lifetime);
    if (surface == 0 || core->surface(surface) == nullptr) {
        return std::unexpected(
            make_error(error_code::protocol, "confined pointer surface is unknown"));
    }
    auto* object =
        core->store(core->confined_pointers_, confined_pointer_object{core, constraint, surface});
    if (auto added = add_object<confined_pointer_object, generated::zwp_confined_pointer_v1>(
            core->service().connection_ref().objects(), constraint, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zwp_confined_pointer_v1::event_confined event{};
    protocol_writer writer;
    if (auto encoded =
            generated::zwp_confined_pointer_v1::event_confined::encode(writer, constraint, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto exported_object::request_destroy() -> result<void> {
    if (auto iterator = foreign_handles.find(handle); iterator != foreign_handles.end()) {
        for (imported_object* imported : iterator->second.imported) {
            generated::zxdg_imported_v1::event_destroyed event{};
            protocol_writer writer;
            if (auto encoded = generated::zxdg_imported_v1::event_destroyed::encode(
                    writer, imported->id, event);
                encoded) {
                static_cast<void>(imported->core->service().queue_event(writer));
            }
        }
        foreign_handles.erase(iterator);
    }
    return core->service().destroy_object(id);
}

auto imported_object::request_destroy() -> result<void> {
    for (auto& [key, entry] : foreign_handles) {
        std::erase(entry.imported, this);
    }
    return core->service().destroy_object(id);
}

auto imported_object::request_set_parent_of(object_id surface) -> result<void> {
    parent_surface = surface;
    return {};
}

auto exporter_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto exporter_object::request_export(object_id exported, object_id surface) -> result<void> {
    if (surface == 0 || core->surface(surface) == nullptr) {
        return std::unexpected(make_error(error_code::protocol, "exported surface is unknown"));
    }
    const std::string handle = "powerwm-foreign-" + std::to_string(foreign_counter.fetch_add(1));
    auto* object =
        core->store(core->exported_surfaces_, exported_object{core, exported, surface, handle});
    if (auto added = add_object<exported_object, generated::zxdg_exported_v1>(
            core->service().connection_ref().objects(), exported, *object);
        !added) {
        return std::unexpected(added.error());
    }
    foreign_handles[handle] = foreign_entry{.source = core, .surface = surface};
    generated::zxdg_exported_v1::event_handle event{};
    std::get<0>(event.arguments) = handle;
    protocol_writer writer;
    if (auto encoded = generated::zxdg_exported_v1::event_handle::encode(writer, exported, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto importer_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto importer_object::request_import(object_id imported, std::string_view handle) -> result<void> {
    auto* object = core->store(core->imported_surfaces_, imported_object{core, imported});
    if (auto added = add_object<imported_object, generated::zxdg_imported_v1>(
            core->service().connection_ref().objects(), imported, *object);
        !added) {
        return std::unexpected(added.error());
    }
    const auto iterator = foreign_handles.find(std::string{handle});
    if (iterator != foreign_handles.end()) {
        iterator->second.imported.push_back(object);
        return {};
    }
    generated::zxdg_imported_v1::event_destroyed event{};
    protocol_writer writer;
    if (auto encoded =
            generated::zxdg_imported_v1::event_destroyed::encode(writer, imported, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto output_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto pointer_object::request_set_cursor(u32 serial, object_id surface, i32 hotspot_x, i32 hotspot_y)
    -> result<void> {
    static_cast<void>(serial);
    cursor_surface = surface;
    this->hotspot_x = hotspot_x;
    this->hotspot_y = hotspot_y;
    core->service().notify_cursor(surface, hotspot_x, hotspot_y);
    return {};
}

auto pointer_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto keyboard_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto touch_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto seat_object::request_get_pointer(object_id pointer) -> result<void> {
    auto* object = core->store(core->pointers_, pointer_object{core, pointer});
    auto added = add_object<pointer_object, generated::wl_pointer>(
        core->service().connection_ref().objects(), pointer, *object);
    if (added) {
        core->pointer_ids_.push_back(pointer);
    }
    return added;
}

auto seat_object::request_get_keyboard(object_id keyboard) -> result<void> {
    auto* object = core->store(core->keyboards_, keyboard_object{core, keyboard});
    auto added = add_object<keyboard_object, generated::wl_keyboard>(
        core->service().connection_ref().objects(), keyboard, *object);
    if (added) {
        core->keyboard_ids_.push_back(keyboard);
        return core->send_keyboard_keymap(keyboard);
    }
    return added;
}

auto seat_object::request_get_touch(object_id touch) -> result<void> {
    auto* object = core->store(core->touches_, touch_object{core, touch});
    auto added = add_object<touch_object, generated::wl_touch>(
        core->service().connection_ref().objects(), touch, *object);
    if (added) {
        core->touch_ids_.push_back(touch);
    }
    return added;
}

auto seat_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto presentation_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto presentation_object::request_feedback(object_id feedback, object_id surface) -> result<void> {
    return core->service().request_presentation_feedback(feedback, surface);
}

auto activation_token_object::request_set_serial(u32 value, object_id seat) -> result<void> {
    static_cast<void>(seat);
    serial = value;
    return {};
}

auto activation_token_object::request_set_app_id(std::string_view value) -> result<void> {
    app_id = std::string{value};
    return {};
}

auto activation_token_object::request_set_surface(object_id surface) -> result<void> {
    this->surface = surface;
    return {};
}

auto activation_token_object::request_commit() -> result<void> {
    const std::string token = "powerwm-token-" + std::to_string(serial);
    generated::xdg_activation_token_v1::event_done event{};
    std::get<0>(event.arguments) = token;
    protocol_writer writer;
    if (auto encoded = generated::xdg_activation_token_v1::event_done::encode(writer, id, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto activation_token_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto activation_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto activation_object::request_get_activation_token(object_id token) -> result<void> {
    auto* object = core->store(core->activation_tokens_, activation_token_object{core, token});
    return add_object<activation_token_object, generated::xdg_activation_token_v1>(
        core->service().connection_ref().objects(), token, *object);
}

auto activation_object::request_activate(std::string_view token, object_id surface)
    -> result<void> {
    static_cast<void>(token);
    if (core->activation_callback_ != nullptr) {
        core->activation_callback_(core->activation_context_, surface);
    }
    return {};
}

auto viewport_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto viewport_object::request_set_source(f64 x, f64 y, f64 width, f64 height) -> result<void> {
    if (width < 0.0 || height < 0.0) {
        return std::unexpected(make_error(error_code::protocol, "viewport source is invalid"));
    }
    source_x = x;
    source_y = y;
    source_width = width;
    source_height = height;
    has_source = width > 0.0 && height > 0.0;
    if (has_source && core->viewport_source_callback_ != nullptr) {
        core->viewport_source_callback_(core->viewport_source_context_, surface, x, y, width,
                                        height);
    }
    return {};
}

auto viewport_object::request_set_destination(i32 width, i32 height) -> result<void> {
    if (width < 0 || height < 0) {
        return std::unexpected(make_error(error_code::protocol, "viewport destination is invalid"));
    }
    destination_width = width;
    destination_height = height;
    return {};
}

auto viewporter_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto viewporter_object::request_get_viewport(object_id viewport, object_id surface)
    -> result<void> {
    auto* object = core->store(core->viewports_, viewport_object{core, viewport, surface});
    return add_object<viewport_object, generated::wp_viewport>(
        core->service().connection_ref().objects(), viewport, *object);
}

auto fractional_scale_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto fractional_scale_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto fractional_scale_manager_object::request_get_fractional_scale(object_id fractional_scale,
                                                                   object_id surface)
    -> result<void> {
    static_cast<void>(surface);
    auto* object =
        core->store(core->fractional_scales_, fractional_scale_object{core, fractional_scale});
    if (auto added = add_object<fractional_scale_object, generated::wp_fractional_scale_v1>(
            core->service().connection_ref().objects(), fractional_scale, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::wp_fractional_scale_v1::event_preferred_scale event{};
    std::get<0>(event.arguments) = 120;
    protocol_writer writer;
    if (auto encoded = generated::wp_fractional_scale_v1::event_preferred_scale::encode(
            writer, fractional_scale, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto toplevel_decoration_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto toplevel_decoration_object::request_set_mode(u32 value) -> result<void> {
    mode = value;
    return {};
}

auto toplevel_decoration_object::request_unset_mode() -> result<void> {
    mode = 1;
    return {};
}

auto decoration_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto decoration_manager_object::request_get_toplevel_decoration(object_id decoration,
                                                                object_id toplevel)
    -> result<void> {
    auto* object = core->store(core->toplevel_decorations_,
                               toplevel_decoration_object{core, decoration, toplevel});
    if (auto added = add_object<toplevel_decoration_object, generated::zxdg_toplevel_decoration_v1>(
            core->service().connection_ref().objects(), decoration, *object);
        !added) {
        return std::unexpected(added.error());
    }
    generated::zxdg_toplevel_decoration_v1::event_configure event{};
    std::get<0>(event.arguments) = 1;
    protocol_writer writer;
    if (auto encoded = generated::zxdg_toplevel_decoration_v1::event_configure::encode(
            writer, decoration, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return core->service().queue_event(writer);
}

auto xdg_output_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto xdg_output_manager_object::request_get_xdg_output(object_id xdg_output, object_id output)
    -> result<void> {
    const output_descriptor descriptor =
        core->output_descriptor_for(output).value_or(output_descriptor{});
    auto* object = core->store(core->xdg_outputs_, xdg_output_object{core, xdg_output, version});
    if (auto added = add_object<xdg_output_object, generated::zxdg_output_v1>(
            core->service().connection_ref().objects(), xdg_output, *object);
        !added) {
        return std::unexpected(added.error());
    }

    generated::zxdg_output_v1::event_logical_position position{};
    std::get<0>(position.arguments) = descriptor.x;
    std::get<1>(position.arguments) = descriptor.y;
    protocol_writer position_writer;
    if (auto encoded = generated::zxdg_output_v1::event_logical_position::encode(
            position_writer, xdg_output, position);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(position_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::zxdg_output_v1::event_logical_size size{};
    std::get<0>(size.arguments) = static_cast<i32>(descriptor.width);
    std::get<1>(size.arguments) = static_cast<i32>(descriptor.height);
    protocol_writer size_writer;
    if (auto encoded =
            generated::zxdg_output_v1::event_logical_size::encode(size_writer, xdg_output, size);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = core->service().queue_event(size_writer); !queued) {
        return std::unexpected(queued.error());
    }

    if (version >= 2) {
        generated::zxdg_output_v1::event_name name{};
        std::get<0>(name.arguments) = descriptor.name;
        protocol_writer name_writer;
        if (auto encoded =
                generated::zxdg_output_v1::event_name::encode(name_writer, xdg_output, name);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = core->service().queue_event(name_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::zxdg_output_v1::event_description description{};
        std::get<0>(description.arguments) = descriptor.description;
        protocol_writer description_writer;
        if (auto encoded = generated::zxdg_output_v1::event_description::encode(
                description_writer, xdg_output, description);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = core->service().queue_event(description_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::zxdg_output_v1::event_done done{};
        protocol_writer done_writer;
        if (auto encoded =
                generated::zxdg_output_v1::event_done::encode(done_writer, xdg_output, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return core->service().queue_event(done_writer);
    }
    return {};
}

auto xdg_output_manager_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto subsurface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto subsurface_object::request_set_position(i32 new_x, i32 new_y) -> result<void> {
    x = new_x;
    y = new_y;
    core->service().notify_subsurface_position(surface, parent, x, y);
    return {};
}

auto subsurface_object::request_place_above(object_id sibling) -> result<void> {
    if (core->subsurface_order_callback_ != nullptr) {
        core->subsurface_order_callback_(core->subsurface_order_context_, parent, surface, sibling,
                                         true);
    }
    return {};
}

auto subsurface_object::request_place_below(object_id sibling) -> result<void> {
    if (core->subsurface_order_callback_ != nullptr) {
        core->subsurface_order_callback_(core->subsurface_order_context_, parent, surface, sibling,
                                         false);
    }
    return {};
}

auto subsurface_object::request_set_sync() -> result<void> {
    sync = true;
    return {};
}

auto subsurface_object::request_set_desync() -> result<void> {
    sync = false;
    return {};
}

auto subcompositor_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto subcompositor_object::request_get_subsurface(object_id subsurface, object_id surface,
                                                  object_id parent) -> result<void> {
    auto* object =
        core->store(core->subsurfaces_, subsurface_object{core, subsurface, surface, parent});
    return add_object<subsurface_object, generated::wl_subsurface>(
        core->service().connection_ref().objects(), subsurface, *object);
}

auto data_offer_object::request_accept(u32 serial, std::string_view mime) -> result<void> {
    if (mime.empty()) {
        return {};
    }
    if (std::find(mime_types.begin(), mime_types.end(), mime) == mime_types.end()) {
        return std::unexpected(
            make_error(error_code::protocol, "data offer does not provide the mime type"));
    }
    return core->service().accept_data_offer(id, source_client, source_object, serial, mime);
}

auto data_offer_object::request_receive(std::string_view mime, handle_t fd) -> result<void> {
    if (std::find(mime_types.begin(), mime_types.end(), mime) == mime_types.end()) {
        return std::unexpected(
            make_error(error_code::protocol, "data offer does not provide the mime type"));
    }
    auto owned = platform::wayland::file_descriptor::adopt(fd);
    return core->service().receive_data_offer(id, source_client, source_object, mime, owned.fd());
}

auto data_offer_object::request_destroy() -> result<void> {
    core->service().connection_ref().objects().remove(id);
    core->service().queue_discard(id);
    return {};
}

auto data_offer_object::request_finish() -> result<void> {
    return core->service().finish_data_offer(id, source_client, source_object);
}

auto data_offer_object::request_set_actions(u32 source_actions, u32 action) -> result<void> {
    constexpr u32 action_mask = 0x7;
    if ((source_actions & ~action_mask) != 0 || (action & ~action_mask) != 0 ||
        (action & (action - 1)) != 0) {
        return std::unexpected(make_error(error_code::protocol, "drag action mask is invalid"));
    }
    if (action != 0 && (action & source_actions) == 0) {
        return std::unexpected(
            make_error(error_code::protocol, "drag action is not offered by the source"));
    }
    return core->service().data_offer_actions(id, source_client, source_object, source_actions,
                                              action);
}

auto data_source_object::request_offer(std::string_view mime) -> result<void> {
    mime_types.emplace_back(mime);
    return {};
}

auto data_source_object::request_destroy() -> result<void> {
    core->service().notify_data_source_destroyed(id);
    core->service().connection_ref().objects().remove(id);
    core->service().queue_discard(id);
    return {};
}

auto data_source_object::request_set_actions(u32 value) -> result<void> {
    actions = value;
    return {};
}

auto data_device_object::request_start_drag(object_id source, object_id origin, object_id icon,
                                            u32 serial) -> result<void> {
    if (source == 0) {
        return {};
    }
    return core->service().start_data_drag(source, origin, icon, serial);
}

auto data_device_object::request_set_selection(object_id source, u32 serial) -> result<void> {
    selection = source;
    return core->service().notify_data_source(source, serial);
}

auto data_device_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto data_device_manager_object::request_create_data_source(object_id source) -> result<void> {
    auto* object = core->store(core->data_sources_, data_source_object{core, source});
    return add_object<data_source_object, generated::wl_data_source>(
        core->service().connection_ref().objects(), source, *object);
}

auto data_device_manager_object::request_get_data_device(object_id device, object_id seat)
    -> result<void> {
    auto* object = core->store(core->data_devices_, data_device_object{core, device, seat});
    return add_object<data_device_object, generated::wl_data_device>(
        core->service().connection_ref().objects(), device, *object);
}

auto data_device_manager_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto compositor_object::request_create_surface(object_id surface) -> result<void> {
    return core->create_surface(surface);
}

auto compositor_object::request_create_region(object_id region) -> result<void> {
    return core->create_region(region);
}

auto compositor_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto region_object::request_add(i32 x, i32 y, i32 width, i32 height) -> result<void> {
    if (width > 0 && height > 0) {
        rectangles.push_back({x, y, width, height});
    }
    return {};
}

auto region_object::request_subtract(i32 x, i32 y, i32 width, i32 height) -> result<void> {
    const base::recti target{x, y, width, height};
    std::erase(rectangles, target);
    return {};
}

auto region_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto buffer_object::request_destroy() -> result<void> {
    core->forget_buffer(id);
    if (server_created) {
        core->service().connection_ref().objects().remove(id);
        core->service().queue_discard(id);
        return {};
    }
    return core->service().destroy_object(id);
}

auto shm_pool_object::request_create_buffer(object_id buffer, i32 offset, i32 width, i32 height,
                                            i32 stride, u32 format) -> result<void> {
    if (!valid_buffer_size(*this, offset, width, height, stride)) {
        return std::unexpected(make_error(error_code::protocol, "shm buffer is out of bounds"));
    }
    return core->create_buffer(buffer, id, offset, width, height, stride, format);
}

auto shm_pool_object::request_destroy() -> result<void> {
    fd.destroy();
    return core->service().destroy_object(id);
}

auto shm_pool_object::request_resize(i32 size) -> result<void> {
    if (size <= 0) {
        return std::unexpected(make_error(error_code::protocol, "shm pool size is invalid"));
    }
    auto resized = platform::wayland::mapped_region::create(fd.fd(), 0, size);
    if (!resized) {
        return std::unexpected(resized.error());
    }
    mapping = std::make_shared<platform::wayland::mapped_region>(std::move(*resized));
    this->size = size;
    return {};
}

auto shm_object::request_create_pool(object_id pool, handle_t fd, i32 size) -> result<void> {
    return core->create_pool(pool, fd, size);
}

auto shm_object::request_release() -> result<void> {
    return core->service().destroy_object(id);
}

auto surface_object::request_destroy() -> result<void> {
    return core->service().destroy_object(id);
}

auto surface_object::request_attach(object_id new_buffer, i32 x, i32 y) -> result<void> {
    pending_buffer = new_buffer;
    pending_offset_x = x;
    pending_offset_y = y;
    buffer_pending = true;
    return {};
}

auto surface_object::request_damage(i32 x, i32 y, i32 width, i32 height) -> result<void> {
    if (width > 0 && height > 0) {
        pending_damage.push_back({x, y, width, height});
    }
    return {};
}

auto surface_object::request_frame(object_id callback) -> result<void> {
    if (callback == 0) {
        return std::unexpected(make_error(error_code::protocol, "frame callback id is zero"));
    }
    pending_frame_callbacks.push_back(callback);
    return {};
}

auto surface_object::request_set_opaque_region(object_id region) -> result<void> {
    pending_opaque_region = region;
    return {};
}

auto surface_object::request_set_input_region(object_id region) -> result<void> {
    pending_input_region = region;
    return {};
}

auto surface_object::request_commit() -> result<void> {
    if (auto configured = core->configure_layer_surface(id); !configured) {
        return std::unexpected(configured.error());
    }
    if (buffer_pending) {
        buffer = pending_buffer;
        buffer_pending = false;
    }
    offset_x = pending_offset_x;
    offset_y = pending_offset_y;
    buffer_scale = pending_buffer_scale;
    buffer_transform = pending_buffer_transform;
    opaque_region = pending_opaque_region;
    input_region = pending_input_region;
    if (core->synced_subsurface(id)) {
        pending_sync_commit = true;
    } else {
        if (auto notified = core->notify_surface(*this); !notified) {
            return std::unexpected(notified.error());
        }
        if (auto applied = core->apply_synced_children(id); !applied) {
            return std::unexpected(applied.error());
        }
    }
    if (current_buffer != 0 && current_buffer != buffer) {
        if (std::find(buffers_to_release.begin(), buffers_to_release.end(), current_buffer) ==
            buffers_to_release.end()) {
            buffers_to_release.push_back(current_buffer);
        }
    }
    current_buffer = buffer;
    if ((buffer != 0) != mapped_outputs) {
        mapped_outputs = buffer != 0;
        if (auto sent = core->send_surface_output_state(id, mapped_outputs); !sent) {
            return std::unexpected(sent.error());
        }
    }

    for (const object_id callback : pending_frame_callbacks) {
        auto deferred = core->queue_frame_callback(callback);
        if (!deferred) {
            return std::unexpected(deferred.error());
        }
        if (*deferred) {
            continue;
        }
        if (auto sent = core->service().send_callback_done(callback, core->service().next_serial());
            !sent) {
            return std::unexpected(sent.error());
        }
    }
    pending_frame_callbacks.clear();
    pending_damage.clear();
    return {};
}

auto surface_object::request_set_buffer_transform(i32 transform) -> result<void> {
    pending_buffer_transform = transform;
    return {};
}

auto surface_object::request_set_buffer_scale(i32 scale) -> result<void> {
    if (scale <= 0) {
        return std::unexpected(make_error(error_code::protocol, "buffer scale is invalid"));
    }
    pending_buffer_scale = scale;
    return {};
}

auto surface_object::request_damage_buffer(i32 x, i32 y, i32 width, i32 height) -> result<void> {
    return request_damage(x, y, width, height);
}

auto surface_object::request_offset(i32 x, i32 y) -> result<void> {
    pending_offset_x = x;
    pending_offset_y = y;
    return {};
}

auto surface_object::request_get_release(object_id callback) -> result<void> {
    return core->service().send_callback_done(callback, core->service().next_serial());
}

core_protocol::core_protocol(display_service& service) noexcept : service_(&service) {
}

auto core_protocol::bind_global(std::string_view interface, object_id id, u32 version)
    -> result<void> {
    static_cast<void>(version);
    if (interface == generated::wp_presentation::name) {
        auto* object = store(presentations_, presentation_object{this, id});
        if (auto added = add_object<presentation_object, generated::wp_presentation>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        generated::wp_presentation::event_clock_id event{};
        std::get<0>(event.arguments) = 0;
        protocol_writer writer;
        if (auto encoded = generated::wp_presentation::event_clock_id::encode(writer, id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    if (interface == generated::xdg_activation_v1::name) {
        auto* object = store(activations_, activation_object{this, id});
        return add_object<activation_object, generated::xdg_activation_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_viewporter::name) {
        auto* object = store(viewporters_, viewporter_object{this, id});
        return add_object<viewporter_object, generated::wp_viewporter>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_fractional_scale_manager_v1::name) {
        auto* object = store(fractional_scale_managers_, fractional_scale_manager_object{this, id});
        return add_object<fractional_scale_manager_object,
                          generated::wp_fractional_scale_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zxdg_decoration_manager_v1::name) {
        auto* object = store(decoration_managers_, decoration_manager_object{this, id});
        return add_object<decoration_manager_object, generated::zxdg_decoration_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zxdg_output_manager_v1::name) {
        auto* object = store(xdg_output_managers_, xdg_output_manager_object{this, id, version});
        return add_object<xdg_output_manager_object, generated::zxdg_output_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wl_subcompositor::name) {
        auto* object = store(subcompositors_, subcompositor_object{this, id});
        return add_object<subcompositor_object, generated::wl_subcompositor>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_input_method_v1::name) {
        auto* object = store(input_methods_, input_method_object{this, id});
        return add_object<input_method_object, generated::zwp_input_method_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_input_panel_v1::name) {
        auto* object = store(input_panel_managers_, input_panel_manager_object{this, id});
        return add_object<input_panel_manager_object, generated::zwp_input_panel_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_color_manager_v1::name) {
        auto* object = store(color_managers_, color_manager_object{this, id});
        if (auto added = add_object<color_manager_object, generated::wp_color_manager_v1>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        const std::array<std::pair<u16, u32>, 4> supported{
            {{generated::wp_color_manager_v1::event_supported_intent::opcode, 0U},
             {generated::wp_color_manager_v1::event_supported_feature::opcode, 1U},
             {generated::wp_color_manager_v1::event_supported_tf_named::opcode, 1U},
             {generated::wp_color_manager_v1::event_supported_primaries_named::opcode, 1U}}};
        generated::wp_color_manager_v1::event_supported_intent intent{};
        std::get<0>(intent.arguments) = supported[0].second;
        protocol_writer intent_writer;
        if (auto encoded = generated::wp_color_manager_v1::event_supported_intent::encode(
                intent_writer, id, intent);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(intent_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::wp_color_manager_v1::event_supported_feature feature{};
        std::get<0>(feature.arguments) = supported[1].second;
        protocol_writer feature_writer;
        if (auto encoded = generated::wp_color_manager_v1::event_supported_feature::encode(
                feature_writer, id, feature);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(feature_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::wp_color_manager_v1::event_supported_tf_named tf{};
        std::get<0>(tf.arguments) = supported[2].second;
        protocol_writer tf_writer;
        if (auto encoded =
                generated::wp_color_manager_v1::event_supported_tf_named::encode(tf_writer, id, tf);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(tf_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::wp_color_manager_v1::event_supported_primaries_named primaries{};
        std::get<0>(primaries.arguments) = supported[3].second;
        protocol_writer primaries_writer;
        if (auto encoded = generated::wp_color_manager_v1::event_supported_primaries_named::encode(
                primaries_writer, id, primaries);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(primaries_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::wp_color_manager_v1::event_done done{};
        protocol_writer done_writer;
        if (auto encoded =
                generated::wp_color_manager_v1::event_done::encode(done_writer, id, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(done_writer);
    }
    if (interface == generated::ext_output_image_capture_source_manager_v1::name) {
        auto* object =
            store(capture_source_managers_, output_capture_source_manager_object{this, id});
        return add_object<output_capture_source_manager_object,
                          generated::ext_output_image_capture_source_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_foreign_toplevel_image_capture_source_manager_v1::name) {
        auto* object = store(toplevel_capture_source_managers_,
                             toplevel_capture_source_manager_object{this, id});
        return add_object<toplevel_capture_source_manager_object,
                          generated::ext_foreign_toplevel_image_capture_source_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_image_copy_capture_manager_v1::name) {
        auto* object = store(capture_managers_, capture_manager_object{this, id});
        return add_object<capture_manager_object, generated::ext_image_copy_capture_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_linux_explicit_synchronization_v1::name) {
        auto* object = store(explicit_synchronizations_, explicit_synchronization_object{this, id});
        return add_object<explicit_synchronization_object,
                          generated::zwp_linux_explicit_synchronization_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_data_control_manager_v1::name) {
        auto* object = store(data_control_managers_, data_control_manager_object{this, id});
        return add_object<data_control_manager_object, generated::ext_data_control_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_fullscreen_shell_v1::name) {
        auto* object = store(fullscreen_shells_, fullscreen_shell_object{this, id});
        if (auto added = add_object<fullscreen_shell_object, generated::zwp_fullscreen_shell_v1>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        generated::zwp_fullscreen_shell_v1::event_capability caps{};
        std::get<0>(caps.arguments) = 3U;
        protocol_writer writer;
        if (auto encoded =
                generated::zwp_fullscreen_shell_v1::event_capability::encode(writer, id, caps);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    if (interface == generated::zwp_xwayland_keyboard_grab_manager_v1::name) {
        auto* object = store(keyboard_grab_managers_, keyboard_grab_manager_object{this, id});
        return add_object<keyboard_grab_manager_object,
                          generated::zwp_xwayland_keyboard_grab_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_linux_drm_syncobj_manager_v1::name) {
        auto* object = store(syncobj_managers_, syncobj_manager_object{this, id});
        return add_object<syncobj_manager_object, generated::wp_linux_drm_syncobj_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_security_context_manager_v1::name) {
        auto* object = store(security_context_managers_, security_context_manager_object{this, id});
        return add_object<security_context_manager_object,
                          generated::wp_security_context_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_drm_lease_device_v1::name) {
        auto* object = store(drm_lease_devices_, drm_lease_device_object{this, id});
        if (auto added = add_object<drm_lease_device_object, generated::wp_drm_lease_device_v1>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        auto pipe_result = platform::wayland::create_pipe();
        if (!pipe_result) {
            return std::unexpected(pipe_result.error());
        }
        generated::wp_drm_lease_device_v1::event_drm_fd fd_event{};
        std::get<0>(fd_event.arguments) = pipe_result->read.fd();
        protocol_writer fd_writer;
        if (auto encoded =
                generated::wp_drm_lease_device_v1::event_drm_fd::encode(fd_writer, id, fd_event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(fd_writer); !queued) {
            return std::unexpected(queued.error());
        }
        object->drm_fd = std::move(pipe_result->read);
        generated::wp_drm_lease_device_v1::event_done done{};
        protocol_writer done_writer;
        if (auto encoded =
                generated::wp_drm_lease_device_v1::event_done::encode(done_writer, id, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(done_writer);
    }
    if (interface == generated::wp_color_representation_manager_v1::name) {
        auto* object =
            store(color_representation_managers_, color_representation_manager_object{this, id});
        if (auto added = add_object<color_representation_manager_object,
                                    generated::wp_color_representation_manager_v1>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        generated::wp_color_representation_manager_v1::event_supported_alpha_mode alpha{};
        std::get<0>(alpha.arguments) = 0U;
        protocol_writer alpha_writer;
        if (auto encoded =
                generated::wp_color_representation_manager_v1::event_supported_alpha_mode::encode(
                    alpha_writer, id, alpha);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(alpha_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::wp_color_representation_manager_v1::event_supported_coefficients_and_ranges
            ranges{};
        std::get<0>(ranges.arguments) = 1U;
        std::get<1>(ranges.arguments) = 1U;
        protocol_writer ranges_writer;
        if (auto encoded = generated::wp_color_representation_manager_v1::
                event_supported_coefficients_and_ranges::encode(ranges_writer, id, ranges);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(ranges_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::wp_color_representation_manager_v1::event_done done{};
        protocol_writer done_writer;
        if (auto encoded = generated::wp_color_representation_manager_v1::event_done::encode(
                done_writer, id, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(done_writer);
    }
    if (interface == generated::xdg_toplevel_tag_manager_v1::name) {
        auto* object = store(toplevel_tag_managers_, toplevel_tag_manager_object{this, id});
        return add_object<toplevel_tag_manager_object, generated::xdg_toplevel_tag_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::xwayland_shell_v1::name) {
        auto* object = store(xwayland_shells_, xwayland_shell_object{this, id});
        return add_object<xwayland_shell_object, generated::xwayland_shell_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_input_timestamps_manager_v1::name) {
        auto* object = store(input_timestamps_managers_, input_timestamps_manager_object{this, id});
        return add_object<input_timestamps_manager_object,
                          generated::zwp_input_timestamps_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_background_effect_manager_v1::name) {
        auto* object =
            store(background_effect_managers_, background_effect_manager_object{this, id});
        if (auto added = add_object<background_effect_manager_object,
                                    generated::ext_background_effect_manager_v1>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        generated::ext_background_effect_manager_v1::event_capabilities caps{};
        std::get<0>(caps.arguments) = 1U;
        protocol_writer writer;
        if (auto encoded = generated::ext_background_effect_manager_v1::event_capabilities::encode(
                writer, id, caps);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    if (interface == generated::wp_pointer_warp_v1::name) {
        auto* object = store(pointer_warps_, pointer_warp_object{this, id});
        return add_object<pointer_warp_object, generated::wp_pointer_warp_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::xdg_system_bell_v1::name) {
        auto* object = store(system_bells_, system_bell_object{this, id});
        return add_object<system_bell_object, generated::xdg_system_bell_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_transient_seat_manager_v1::name) {
        auto* object = store(transient_seat_managers_, transient_seat_manager_object{this, id});
        return add_object<transient_seat_manager_object, generated::ext_transient_seat_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_alpha_modifier_v1::name) {
        auto* object = store(alpha_modifiers_, alpha_modifier_object{this, id});
        return add_object<alpha_modifier_object, generated::wp_alpha_modifier_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_fifo_manager_v1::name) {
        auto* object = store(fifo_managers_, fifo_manager_object{this, id});
        return add_object<fifo_manager_object, generated::wp_fifo_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::xdg_toplevel_icon_manager_v1::name) {
        auto* object = store(toplevel_icon_managers_, toplevel_icon_manager_object{this, id});
        if (auto added =
                add_object<toplevel_icon_manager_object, generated::xdg_toplevel_icon_manager_v1>(
                    service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        generated::xdg_toplevel_icon_manager_v1::event_icon_size size_event{};
        std::get<0>(size_event.arguments) = 32;
        protocol_writer size_writer;
        if (auto encoded = generated::xdg_toplevel_icon_manager_v1::event_icon_size::encode(
                size_writer, id, size_event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(size_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::xdg_toplevel_icon_manager_v1::event_done done{};
        protocol_writer done_writer;
        if (auto encoded =
                generated::xdg_toplevel_icon_manager_v1::event_done::encode(done_writer, id, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(done_writer);
    }
    if (interface == generated::wp_content_type_manager_v1::name) {
        auto* object = store(content_type_managers_, content_type_manager_object{this, id});
        return add_object<content_type_manager_object, generated::wp_content_type_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::xdg_toplevel_drag_manager_v1::name) {
        auto* object = store(toplevel_drag_managers_, toplevel_drag_manager_object{this, id});
        return add_object<toplevel_drag_manager_object, generated::xdg_toplevel_drag_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_workspace_manager_v1::name) {
        auto* manager = store(workspace_managers_, workspace_manager_object{this, id});
        if (auto added = add_object<workspace_manager_object, generated::ext_workspace_manager_v1>(
                service_->connection_ref().objects(), id, *manager);
            !added) {
            return std::unexpected(added.error());
        }
        const object_id group_id = next_server_id_++;
        auto* group = store(workspace_groups_, workspace_group_object{this, group_id, id});
        if (auto added =
                add_object<workspace_group_object, generated::ext_workspace_group_handle_v1>(
                    service_->connection_ref().objects(), group_id, *group, true);
            !added) {
            return std::unexpected(added.error());
        }
        manager->groups.push_back(group_id);
        generated::ext_workspace_manager_v1::event_workspace_group group_event{};
        std::get<0>(group_event.arguments) = group_id;
        protocol_writer group_writer;
        if (auto encoded = generated::ext_workspace_manager_v1::event_workspace_group::encode(
                group_writer, id, group_event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(group_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::ext_workspace_group_handle_v1::event_capabilities group_capabilities{};
        std::get<0>(group_capabilities.arguments) = 1U;
        protocol_writer group_capabilities_writer;
        if (auto encoded = generated::ext_workspace_group_handle_v1::event_capabilities::encode(
                group_capabilities_writer, group_id, group_capabilities);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(group_capabilities_writer); !queued) {
            return std::unexpected(queued.error());
        }
        const object_id workspace_id = next_server_id_++;
        auto* workspace = store(workspaces_, workspace_object{this, workspace_id, id, group_id});
        workspace->name = "Workspace 1";
        workspace->active = true;
        if (auto added = add_object<workspace_object, generated::ext_workspace_handle_v1>(
                service_->connection_ref().objects(), workspace_id, *workspace, true);
            !added) {
            return std::unexpected(added.error());
        }
        manager->workspaces.push_back(workspace_id);
        if (auto sent = send_workspace_events(*manager, *workspace); !sent) {
            return sent;
        }
        generated::ext_workspace_manager_v1::event_done done{};
        protocol_writer done_writer;
        if (auto encoded =
                generated::ext_workspace_manager_v1::event_done::encode(done_writer, id, done);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(done_writer);
    }
    if (interface == generated::xdg_wm_dialog_v1::name) {
        auto* object = store(xdg_wm_dialogs_, xdg_wm_dialog_object{this, id});
        return add_object<xdg_wm_dialog_object, generated::xdg_wm_dialog_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_foreign_toplevel_list_v1::name) {
        auto* object = store(foreign_toplevel_lists_, foreign_toplevel_list_object{this, id});
        if (auto added =
                add_object<foreign_toplevel_list_object, generated::ext_foreign_toplevel_list_v1>(
                    service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        for (const auto& listing : service_->toplevel_listings()) {
            if (auto sent = send_foreign_handle(*object, listing.id, listing.surface); !sent) {
                return sent;
            }
        }
        return {};
    }
    if (interface == generated::xdg_session_manager_v1::name) {
        auto* object = store(session_managers_, session_manager_object{this, id});
        return add_object<session_manager_object, generated::xdg_session_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_cursor_shape_manager_v1::name) {
        auto* object = store(cursor_shape_managers_, cursor_shape_manager_object{this, id});
        return add_object<cursor_shape_manager_object, generated::wp_cursor_shape_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_single_pixel_buffer_manager_v1::name) {
        auto* object = store(single_pixel_managers_, single_pixel_buffer_manager_object{this, id});
        return add_object<single_pixel_buffer_manager_object,
                          generated::wp_single_pixel_buffer_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_commit_timing_manager_v1::name) {
        auto* object = store(commit_timing_managers_, commit_timing_manager_object{this, id});
        return add_object<commit_timing_manager_object, generated::wp_commit_timing_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wp_tearing_control_manager_v1::name) {
        auto* object = store(tearing_managers_, tearing_control_manager_object{this, id});
        return add_object<tearing_control_manager_object, generated::wp_tearing_control_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_pointer_gestures_v1::name) {
        auto* object = store(gesture_managers_, gesture_manager_object{this, id});
        return add_object<gesture_manager_object, generated::zwp_pointer_gestures_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_idle_notifier_v1::name) {
        auto* object = store(idle_notifiers_, idle_notifier_object{this, id});
        return add_object<idle_notifier_object, generated::ext_idle_notifier_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::ext_session_lock_manager_v1::name) {
        auto* object = store(session_lock_managers_, session_lock_manager_object{this, id});
        return add_object<session_lock_manager_object, generated::ext_session_lock_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_tablet_manager_v2::name) {
        auto* object = store(tablet_managers_, tablet_manager_object{this, id});
        return add_object<tablet_manager_object, generated::zwp_tablet_manager_v2>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_text_input_manager_v3::name) {
        auto* object = store(text_input_managers_, text_input_manager_object{this, id});
        return add_object<text_input_manager_object, generated::zwp_text_input_manager_v3>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zxdg_exporter_v1::name) {
        auto* object = store(exporters_, exporter_object{this, id});
        return add_object<exporter_object, generated::zxdg_exporter_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zxdg_importer_v1::name) {
        auto* object = store(importers_, importer_object{this, id});
        return add_object<importer_object, generated::zxdg_importer_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_idle_inhibit_manager_v1::name) {
        auto* object = store(idle_managers_, idle_inhibit_manager_object{this, id});
        return add_object<idle_inhibit_manager_object, generated::zwp_idle_inhibit_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_keyboard_shortcuts_inhibit_manager_v1::name) {
        auto* object = store(shortcuts_managers_, shortcuts_manager_object{this, id});
        return add_object<shortcuts_manager_object,
                          generated::zwp_keyboard_shortcuts_inhibit_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_relative_pointer_manager_v1::name) {
        auto* object = store(relative_pointer_managers_, relative_pointer_manager_object{this, id});
        return add_object<relative_pointer_manager_object,
                          generated::zwp_relative_pointer_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_pointer_constraints_v1::name) {
        auto* object = store(pointer_constraint_managers_, pointer_constraints_object{this, id});
        return add_object<pointer_constraints_object, generated::zwp_pointer_constraints_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwp_primary_selection_device_manager_v1::name) {
        auto* object = store(primary_managers_, primary_manager_object{this, id});
        return add_object<primary_manager_object,
                          generated::zwp_primary_selection_device_manager_v1>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::zwlr_layer_shell_v1::name) {
        return create_layer_shell(id, version);
    }
    if (interface == generated::zwp_linux_dmabuf_v1::name) {
        auto* object = store(linux_dmabufs_, linux_dmabuf_object{this, id, version});
        if (auto added = add_object<linux_dmabuf_object, generated::zwp_linux_dmabuf_v1>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        constexpr u32 argb8888 = 0x34325241;
        constexpr u32 xrgb8888 = 0x34325258;
        for (const u32 format : {argb8888, xrgb8888}) {
            generated::zwp_linux_dmabuf_v1::event_format event{};
            std::get<0>(event.arguments) = format;
            protocol_writer writer;
            if (auto encoded =
                    generated::zwp_linux_dmabuf_v1::event_format::encode(writer, id, event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
            if (auto queued = service_->queue_event(writer); !queued) {
                return std::unexpected(queued.error());
            }
        }
        if (version >= 3) {
            generated::zwp_linux_dmabuf_v1::event_modifier event{};
            std::get<0>(event.arguments) = 0;
            std::get<1>(event.arguments) = 0;
            std::get<2>(event.arguments) = 0;
            protocol_writer writer;
            if (auto encoded =
                    generated::zwp_linux_dmabuf_v1::event_modifier::encode(writer, id, event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
            return service_->queue_event(writer);
        }
        return {};
    }
    if (interface == generated::wl_data_device_manager::name) {
        auto* object = store(data_managers_, data_device_manager_object{this, id});
        return add_object<data_device_manager_object, generated::wl_data_device_manager>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wl_output::name) {
        return create_output(id, version);
    }
    if (interface == generated::wl_seat::name) {
        return create_seat(id, version);
    }
    if (interface == generated::wl_compositor::name) {
        auto* object = store(compositors_, compositor_object{this, id});
        return add_object<compositor_object, generated::wl_compositor>(
            service_->connection_ref().objects(), id, *object);
    }
    if (interface == generated::wl_shm::name) {
        auto* object = store(shms_, shm_object{this, id});
        if (auto added = add_object<shm_object, generated::wl_shm>(
                service_->connection_ref().objects(), id, *object);
            !added) {
            return std::unexpected(added.error());
        }
        return send_shm_formats(id);
    }
    return std::unexpected(
        make_error(error_code::unsupported, "global interface is not supported"));
}

auto core_protocol::configure_output(u32 width, u32 height, u32 refresh_hz) noexcept -> void {
    output_width_ = width;
    output_height_ = height;
    output_refresh_hz_ = refresh_hz;
}

auto core_protocol::configure_outputs(std::span<const output_descriptor> outputs) noexcept -> void {
    output_descriptors_.assign(outputs.begin(), outputs.end());
}

auto core_protocol::output_descriptor_for(object_id id) const -> std::optional<output_descriptor> {
    for (const auto& output : outputs_) {
        if (output->id != id) {
            continue;
        }
        if (output->descriptor_index < output_descriptors_.size()) {
            return output_descriptors_[output->descriptor_index];
        }
        output_descriptor fallback;
        fallback.width = output_width_;
        fallback.height = output_height_;
        fallback.refresh_hz = output_refresh_hz_;
        return fallback;
    }
    return std::nullopt;
}

auto core_protocol::create_output(object_id id, u32 version) -> result<void> {
    auto* object = store(outputs_, output_object{this, id, version, next_output_index_++});
    if (auto added = add_object<output_object, generated::wl_output>(
            service_->connection_ref().objects(), id, *object);
        !added) {
        return std::unexpected(added.error());
    }
    return send_output_events(id, version);
}

auto core_protocol::create_seat(object_id id, u32 version) -> result<void> {
    auto* object = store(seats_, seat_object{this, id, version});
    if (auto added = add_object<seat_object, generated::wl_seat>(
            service_->connection_ref().objects(), id, *object);
        !added) {
        return std::unexpected(added.error());
    }
    return send_seat_events(id, version);
}

auto core_protocol::create_surface(object_id id) -> result<void> {
    auto* object = store(surfaces_, surface_object{this, id});
    return add_object<surface_object, generated::wl_surface>(service_->connection_ref().objects(),
                                                             id, *object);
}

auto core_protocol::create_region(object_id id) -> result<void> {
    auto* object = store(regions_, region_object{this, id});
    return add_object<region_object, generated::wl_region>(service_->connection_ref().objects(), id,
                                                           *object);
}

auto core_protocol::create_pool(object_id id, handle_t fd, i32 size) -> result<void> {
    if (size <= 0) {
        return std::unexpected(make_error(error_code::protocol, "shm pool size is invalid"));
    }
    auto owned = platform::wayland::file_descriptor::adopt(fd);
    auto mapping = platform::wayland::mapped_region::create(owned.fd(), 0, size, true);
    if (!mapping) {
        mapping = platform::wayland::mapped_region::create(owned.fd(), 0, size);
    }
    if (!mapping) {
        return std::unexpected(mapping.error());
    }
    auto* object = store(pools_, shm_pool_object{this, id, std::move(owned), size,
                                                 std::make_shared<platform::wayland::mapped_region>(
                                                     std::move(*mapping))});
    return add_object<shm_pool_object, generated::wl_shm_pool>(service_->connection_ref().objects(),
                                                               id, *object);
}

auto core_protocol::forget_buffer(object_id buffer) noexcept -> void {
    for (const auto& surface : surfaces_) {
        std::erase(surface->buffers_to_release, buffer);
    }
}

auto core_protocol::flush_buffer_releases() -> result<void> {
    for (const auto& surface : surfaces_) {
        for (const object_id buffer : surface->buffers_to_release) {
            if (auto released = send_buffer_release(buffer); !released) {
                return std::unexpected(released.error());
            }
        }
        surface->buffers_to_release.clear();
    }
    return {};
}

auto core_protocol::send_surface_output_state(object_id surface, bool enter) -> result<void> {
    for (const auto& output : outputs_) {
        protocol_writer writer;
        if (enter) {
            generated::wl_surface::event_enter event{};
            std::get<0>(event.arguments) = output->id;
            if (auto encoded = generated::wl_surface::event_enter::encode(writer, surface, event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
        } else {
            generated::wl_surface::event_leave event{};
            std::get<0>(event.arguments) = output->id;
            if (auto encoded = generated::wl_surface::event_leave::encode(writer, surface, event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_buffer_release(object_id buffer) -> result<void> {
    if (buffer == 0 || this->buffer(buffer) == nullptr) {
        return {};
    }
    generated::wl_buffer::event_release event{};
    protocol_writer writer;
    if (auto encoded = generated::wl_buffer::event_release::encode(writer, buffer, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::discard_object(object_id id) noexcept -> void {
    static_cast<void>(discard_entry(compositors_, id));
    static_cast<void>(discard_entry(regions_, id));
    static_cast<void>(discard_entry(buffers_, id));
    static_cast<void>(discard_entry(pools_, id));
    static_cast<void>(discard_entry(shms_, id));
    static_cast<void>(discard_entry(surfaces_, id));
    static_cast<void>(discard_entry(outputs_, id));
    static_cast<void>(discard_entry(seats_, id));
    static_cast<void>(discard_entry(pointers_, id));
    static_cast<void>(discard_entry(keyboards_, id));
    static_cast<void>(discard_entry(touches_, id));
    static_cast<void>(discard_entry(presentations_, id));
    static_cast<void>(discard_entry(presentation_feedbacks_, id));
    static_cast<void>(discard_entry(activations_, id));
    static_cast<void>(discard_entry(activation_tokens_, id));
    static_cast<void>(discard_entry(viewporters_, id));
    static_cast<void>(discard_entry(viewports_, id));
    static_cast<void>(discard_entry(fractional_scale_managers_, id));
    static_cast<void>(discard_entry(fractional_scales_, id));
    static_cast<void>(discard_entry(decoration_managers_, id));
    static_cast<void>(discard_entry(toplevel_decorations_, id));
    static_cast<void>(discard_entry(xdg_output_managers_, id));
    static_cast<void>(discard_entry(xdg_outputs_, id));
    static_cast<void>(discard_entry(subcompositors_, id));
    static_cast<void>(discard_entry(subsurfaces_, id));
    static_cast<void>(discard_entry(data_managers_, id));
    static_cast<void>(discard_entry(data_devices_, id));
    static_cast<void>(discard_entry(data_sources_, id));
    static_cast<void>(discard_entry(data_offers_, id));
    static_cast<void>(discard_entry(linux_dmabufs_, id));
    static_cast<void>(discard_entry(linux_buffer_params_, id));
    static_cast<void>(discard_entry(dmabuf_feedbacks_, id));
    static_cast<void>(discard_entry(layer_shells_, id));
    static_cast<void>(discard_entry(layer_surfaces_, id));
    static_cast<void>(discard_entry(primary_managers_, id));
    static_cast<void>(discard_entry(primary_devices_, id));
    static_cast<void>(discard_entry(primary_sources_, id));
    static_cast<void>(discard_entry(primary_offers_, id));
    static_cast<void>(discard_entry(idle_managers_, id));
    static_cast<void>(discard_entry(idle_inhibitors_, id));
    static_cast<void>(discard_entry(shortcuts_managers_, id));
    static_cast<void>(discard_entry(shortcuts_inhibitors_, id));
    static_cast<void>(discard_entry(relative_pointer_managers_, id));
    static_cast<void>(discard_entry(relative_pointers_, id));
    static_cast<void>(discard_entry(pointer_constraint_managers_, id));
    static_cast<void>(discard_entry(locked_pointers_, id));
    static_cast<void>(discard_entry(confined_pointers_, id));
    static_cast<void>(discard_entry(exporters_, id));
    static_cast<void>(discard_entry(importers_, id));
    static_cast<void>(discard_entry(exported_surfaces_, id));
    static_cast<void>(discard_entry(imported_surfaces_, id));
    static_cast<void>(discard_entry(tablet_managers_, id));
    static_cast<void>(discard_entry(tablet_seats_, id));
    static_cast<void>(discard_entry(tablets_, id));
    static_cast<void>(discard_entry(tablet_tools_, id));
    static_cast<void>(discard_entry(tablet_pads_, id));
    static_cast<void>(discard_entry(gesture_managers_, id));
    static_cast<void>(discard_entry(gestures_, id));
    static_cast<void>(discard_entry(cursor_shape_managers_, id));
    static_cast<void>(discard_entry(cursor_shape_devices_, id));
    static_cast<void>(discard_entry(single_pixel_managers_, id));
    static_cast<void>(discard_entry(commit_timing_managers_, id));
    static_cast<void>(discard_entry(commit_timers_, id));
    static_cast<void>(discard_entry(tearing_managers_, id));
    static_cast<void>(discard_entry(tearing_controls_, id));
    static_cast<void>(discard_entry(xdg_wm_dialogs_, id));
    static_cast<void>(discard_entry(xdg_dialogs_, id));
    static_cast<void>(discard_entry(foreign_toplevel_lists_, id));
    static_cast<void>(discard_entry(foreign_toplevel_handles_, id));
    static_cast<void>(discard_entry(session_managers_, id));
    static_cast<void>(discard_entry(sessions_, id));
    static_cast<void>(discard_entry(toplevel_sessions_, id));
    static_cast<void>(discard_entry(content_type_managers_, id));
    static_cast<void>(discard_entry(content_types_, id));
    static_cast<void>(discard_entry(toplevel_drag_managers_, id));
    static_cast<void>(discard_entry(toplevel_drags_, id));
    static_cast<void>(discard_entry(workspace_managers_, id));
    static_cast<void>(discard_entry(workspace_groups_, id));
    static_cast<void>(discard_entry(workspaces_, id));
    static_cast<void>(discard_entry(alpha_modifiers_, id));
    static_cast<void>(discard_entry(alpha_modifier_surfaces_, id));
    static_cast<void>(discard_entry(fifo_managers_, id));
    static_cast<void>(discard_entry(fifos_, id));
    static_cast<void>(discard_entry(toplevel_icon_managers_, id));
    static_cast<void>(discard_entry(toplevel_icons_, id));
    static_cast<void>(discard_entry(background_effect_managers_, id));
    static_cast<void>(discard_entry(background_effect_surfaces_, id));
    static_cast<void>(discard_entry(pointer_warps_, id));
    static_cast<void>(discard_entry(system_bells_, id));
    static_cast<void>(discard_entry(transient_seat_managers_, id));
    static_cast<void>(discard_entry(transient_seats_, id));
    static_cast<void>(discard_entry(color_representation_managers_, id));
    static_cast<void>(discard_entry(color_representation_surfaces_, id));
    static_cast<void>(discard_entry(toplevel_tag_managers_, id));
    static_cast<void>(discard_entry(xwayland_shells_, id));
    static_cast<void>(discard_entry(xwayland_surfaces_, id));
    static_cast<void>(discard_entry(input_timestamps_managers_, id));
    static_cast<void>(discard_entry(input_timestamps_, id));
    static_cast<void>(discard_entry(security_context_managers_, id));
    static_cast<void>(discard_entry(security_contexts_, id));
    static_cast<void>(discard_entry(drm_lease_devices_, id));
    static_cast<void>(discard_entry(drm_lease_requests_, id));
    static_cast<void>(discard_entry(drm_leases_, id));
    static_cast<void>(discard_entry(data_control_managers_, id));
    static_cast<void>(discard_entry(data_control_devices_, id));
    static_cast<void>(discard_entry(data_control_sources_, id));
    static_cast<void>(discard_entry(data_control_offers_, id));
    static_cast<void>(discard_entry(fullscreen_shells_, id));
    static_cast<void>(discard_entry(fullscreen_feedbacks_, id));
    static_cast<void>(discard_entry(keyboard_grab_managers_, id));
    static_cast<void>(discard_entry(keyboard_grabs_, id));
    static_cast<void>(discard_entry(syncobj_managers_, id));
    static_cast<void>(discard_entry(syncobj_timelines_, id));
    static_cast<void>(discard_entry(syncobj_surfaces_, id));
    static_cast<void>(discard_entry(capture_source_managers_, id));
    static_cast<void>(discard_entry(toplevel_capture_source_managers_, id));
    static_cast<void>(discard_entry(capture_sources_, id));
    static_cast<void>(discard_entry(capture_managers_, id));
    static_cast<void>(discard_entry(capture_sessions_, id));
    static_cast<void>(discard_entry(capture_cursor_sessions_, id));
    static_cast<void>(discard_entry(capture_frames_, id));
    static_cast<void>(discard_entry(explicit_synchronizations_, id));
    static_cast<void>(discard_entry(surface_synchronizations_, id));
    static_cast<void>(discard_entry(buffer_releases_, id));
    static_cast<void>(discard_entry(color_managers_, id));
    static_cast<void>(discard_entry(color_outputs_, id));
    static_cast<void>(discard_entry(color_surfaces_, id));
    static_cast<void>(discard_entry(color_feedbacks_, id));
    static_cast<void>(discard_entry(color_icc_creators_, id));
    static_cast<void>(discard_entry(color_params_creators_, id));
    static_cast<void>(discard_entry(color_descriptions_, id));
    static_cast<void>(discard_entry(color_informations_, id));
    static_cast<void>(discard_entry(color_references_, id));
    static_cast<void>(discard_entry(idle_notifiers_, id));
    static_cast<void>(discard_entry(idle_notifications_, id));
    static_cast<void>(discard_entry(session_lock_managers_, id));
    static_cast<void>(discard_entry(session_locks_, id));
    static_cast<void>(discard_entry(session_lock_surfaces_, id));
    static_cast<void>(discard_entry(text_input_managers_, id));
    static_cast<void>(discard_entry(text_inputs_, id));
    static_cast<void>(discard_entry(input_methods_, id));
    static_cast<void>(discard_entry(input_method_contexts_, id));
    static_cast<void>(discard_entry(input_panel_managers_, id));
    static_cast<void>(discard_entry(input_panel_surfaces_, id));
}

auto core_protocol::set_defer_frame_callbacks(bool value) noexcept -> void {
    defer_frame_callbacks_ = value;
}

auto core_protocol::queue_frame_callback(object_id callback) -> result<bool> {
    if (!defer_frame_callbacks_) {
        return false;
    }
    deferred_frame_callbacks_.push_back(callback);
    return true;
}

auto core_protocol::flush_frame_callbacks() -> result<void> {
    if (deferred_frame_callbacks_.empty()) {
        return {};
    }
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    for (const object_id callback : deferred_frame_callbacks_) {
        if (auto sent = service_->send_callback_done(callback, static_cast<u32>(now)); !sent) {
            return std::unexpected(sent.error());
        }
    }
    deferred_frame_callbacks_.clear();
    return {};
}

auto core_protocol::allocate_server_object_id() noexcept -> object_id {
    return next_server_id_++;
}

auto core_protocol::viewport_destination(object_id surface) const -> std::optional<base::recti> {
    for (const auto& viewport : viewports_) {
        if (viewport->surface == surface && viewport->destination_width > 0 &&
            viewport->destination_height > 0) {
            return base::recti{0, 0, viewport->destination_width, viewport->destination_height};
        }
    }
    return std::nullopt;
}

auto core_protocol::surface_buffer_scale(object_id surface) const noexcept -> i32 {
    for (const auto& entry : surfaces_) {
        if (entry->id == surface) {
            return entry->buffer_scale;
        }
    }
    return 1;
}

auto core_protocol::create_layer_shell(object_id id, u32 version) -> result<void> {
    auto* object = store(layer_shells_, layer_shell_object{this, id, version});
    return add_object<layer_shell_object, generated::zwlr_layer_shell_v1>(
        service_->connection_ref().objects(), id, *object);
}

auto core_protocol::create_layer_surface(object_id id, object_id surface, object_id output,
                                         u32 layer, std::string_view space) -> result<void> {
    if (surface == 0 || this->surface(surface) == nullptr) {
        return std::unexpected(make_error(error_code::protocol, "layer surface is unknown"));
    }
    for (const auto& existing : layer_surfaces_) {
        if (existing->surface == surface) {
            return std::unexpected(
                make_error(error_code::protocol, "surface already has a layer role"));
        }
    }
    auto* object = store(layer_surfaces_, layer_surface_object{.core = this,
                                                               .id = id,
                                                               .surface = surface,
                                                               .output = output,
                                                               .layer = layer,
                                                               .space = std::string{space}});
    return add_object<layer_surface_object, generated::zwlr_layer_surface_v1>(
        service_->connection_ref().objects(), id, *object);
}

auto core_protocol::subsurface(object_id surface) const noexcept -> const subsurface_object* {
    for (const auto& object : subsurfaces_) {
        if (object->surface == surface) {
            return object.get();
        }
    }
    return nullptr;
}

auto core_protocol::synced_subsurface(object_id surface) const noexcept -> bool {
    for (const auto& object : subsurfaces_) {
        if (object->surface == surface) {
            return object->sync;
        }
    }
    return false;
}

auto core_protocol::cursor_hotspot(object_id surface, i32& x, i32& y) const noexcept -> bool {
    for (const auto& pointer : pointers_) {
        if (pointer->cursor_surface == surface && surface != 0) {
            x = pointer->hotspot_x;
            y = pointer->hotspot_y;
            return true;
        }
    }
    return false;
}

auto core_protocol::pointer_constraint(object_id surface) const -> std::optional<bool> {
    for (const auto& locked : locked_pointers_) {
        if (locked->surface == surface) {
            return true;
        }
    }
    for (const auto& confined : confined_pointers_) {
        if (confined->surface == surface) {
            return false;
        }
    }
    return std::nullopt;
}

auto core_protocol::cursor_shape(object_id device) const -> std::optional<u32> {
    for (const auto& entry : cursor_shape_devices_) {
        if (entry->id == device) {
            return entry->shape;
        }
    }
    return std::nullopt;
}

auto core_protocol::tearing_hint(object_id control) const -> std::optional<u32> {
    for (const auto& entry : tearing_controls_) {
        if (entry->id == control) {
            return entry->hint;
        }
    }
    return std::nullopt;
}

auto core_protocol::broadcast_data_control_selection(data_control_device_object& device,
                                                     data_control_source_object* source,
                                                     bool primary) -> result<void> {
    static_cast<void>(device);
    for (const auto& target : data_control_devices_) {
        object_id offer_id = 0;
        if (source != nullptr) {
            offer_id = next_server_id_++;
            auto* offer =
                store(data_control_offers_,
                      data_control_offer_object{this, offer_id, source->id, source->mime_types});
            if (auto added =
                    add_object<data_control_offer_object, generated::ext_data_control_offer_v1>(
                        service_->connection_ref().objects(), offer_id, *offer, true);
                !added) {
                return std::unexpected(added.error());
            }
            generated::ext_data_control_device_v1::event_data_offer offer_event{};
            std::get<0>(offer_event.arguments) = offer_id;
            protocol_writer offer_writer;
            if (auto encoded = generated::ext_data_control_device_v1::event_data_offer::encode(
                    offer_writer, target->id, offer_event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
            if (auto queued = service_->queue_event(offer_writer); !queued) {
                return std::unexpected(queued.error());
            }
            for (const auto& mime : source->mime_types) {
                generated::ext_data_control_offer_v1::event_offer mime_event{};
                std::get<0>(mime_event.arguments) = std::string_view{mime};
                protocol_writer mime_writer;
                if (auto encoded = generated::ext_data_control_offer_v1::event_offer::encode(
                        mime_writer, offer_id, mime_event);
                    !encoded) {
                    return std::unexpected(encoded.error());
                }
                if (auto queued = service_->queue_event(mime_writer); !queued) {
                    return std::unexpected(queued.error());
                }
            }
        }
        protocol_writer selection_writer;
        if (primary) {
            target->primary_selection = offer_id;
            generated::ext_data_control_device_v1::event_primary_selection event{};
            std::get<0>(event.arguments) = offer_id;
            if (auto encoded =
                    generated::ext_data_control_device_v1::event_primary_selection::encode(
                        selection_writer, target->id, event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
        } else {
            target->selection = offer_id;
            generated::ext_data_control_device_v1::event_selection event{};
            std::get<0>(event.arguments) = offer_id;
            if (auto encoded = generated::ext_data_control_device_v1::event_selection::encode(
                    selection_writer, target->id, event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
        }
        if (auto queued = service_->queue_event(selection_writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    if (source == nullptr) {
        return {};
    }
    return service_->notify_data_source(source->id, 0);
}

auto core_protocol::create_color_description(object_id description) -> result<void> {
    auto* object = store(color_descriptions_, color_description_object{this, description});
    object->ready = true;
    if (auto added = add_object<color_description_object, generated::wp_image_description_v1>(
            service_->connection_ref().objects(), description, *object, true);
        !added) {
        return std::unexpected(added.error());
    }
    generated::wp_image_description_v1::event_ready2 event{};
    std::get<0>(event.arguments) = 0U;
    std::get<1>(event.arguments) = next_color_identity_++;
    protocol_writer writer;
    if (auto encoded =
            generated::wp_image_description_v1::event_ready2::encode(writer, description, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::color_surface_description(object_id surface) const
    -> std::optional<std::pair<object_id, u32>> {
    for (const auto& entry : color_surfaces_) {
        if (entry->surface == surface && entry->description != 0) {
            return std::pair{entry->description, entry->intent};
        }
    }
    return std::nullopt;
}

auto core_protocol::color_description_ready(object_id description) const -> std::optional<bool> {
    for (const auto& entry : color_descriptions_) {
        if (entry->id == description) {
            return entry->ready;
        }
    }
    return std::nullopt;
}

auto core_protocol::color_icc_size(object_id creator) const -> std::optional<u32> {
    for (const auto& entry : color_icc_creators_) {
        if (entry->id == creator) {
            return entry->size;
        }
    }
    return std::nullopt;
}

auto core_protocol::capture_source(object_id source) const -> std::optional<object_id> {
    for (const auto& entry : capture_sources_) {
        if (entry->id != source) {
            continue;
        }
        if (entry->output != 0) {
            return entry->output;
        }
        return entry->toplevel;
    }
    return std::nullopt;
}

auto core_protocol::explicit_acquire_fence(object_id surface) const -> std::optional<bool> {
    for (const auto& entry : surface_synchronizations_) {
        if (entry->surface == surface) {
            return entry->acquire_fence.valid();
        }
    }
    return std::nullopt;
}

auto core_protocol::data_control_selection(object_id device) const -> std::optional<object_id> {
    for (const auto& entry : data_control_devices_) {
        if (entry->id == device) {
            return entry->selection;
        }
    }
    return std::nullopt;
}

auto core_protocol::fullscreen_surface() const -> std::optional<object_id> {
    for (const auto& entry : fullscreen_shells_) {
        if (entry->presented_surface != 0) {
            return entry->presented_surface;
        }
    }
    return std::nullopt;
}

auto core_protocol::keyboard_grab(object_id surface) const -> std::optional<bool> {
    for (const auto& entry : keyboard_grabs_) {
        if (entry->surface == surface) {
            return true;
        }
    }
    return std::nullopt;
}

auto core_protocol::syncobj_acquire(object_id surface) const
    -> std::optional<std::pair<object_id, u64>> {
    for (const auto& entry : syncobj_surfaces_) {
        if (entry->surface == surface && entry->acquire_timeline != 0) {
            return std::pair{entry->acquire_timeline, entry->acquire_point};
        }
    }
    return std::nullopt;
}

auto core_protocol::syncobj_release(object_id surface) const
    -> std::optional<std::pair<object_id, u64>> {
    for (const auto& entry : syncobj_surfaces_) {
        if (entry->surface == surface && entry->release_timeline != 0) {
            return std::pair{entry->release_timeline, entry->release_point};
        }
    }
    return std::nullopt;
}

auto core_protocol::security_context_committed(object_id context) const -> std::optional<bool> {
    for (const auto& entry : security_contexts_) {
        if (entry->id == context) {
            return entry->committed;
        }
    }
    return std::nullopt;
}

auto core_protocol::security_context_app_id(object_id context) const -> std::optional<std::string> {
    for (const auto& entry : security_contexts_) {
        if (entry->id == context) {
            return entry->app_id;
        }
    }
    return std::nullopt;
}

auto core_protocol::alpha_mode(object_id surface) const -> std::optional<u32> {
    for (const auto& entry : color_representation_surfaces_) {
        if (entry->surface == surface) {
            return entry->alpha_mode;
        }
    }
    return std::nullopt;
}

auto core_protocol::coefficients_and_range(object_id surface) const
    -> std::optional<std::pair<u32, u32>> {
    for (const auto& entry : color_representation_surfaces_) {
        if (entry->surface == surface) {
            return std::pair{entry->coefficients, entry->range};
        }
    }
    return std::nullopt;
}

auto core_protocol::toplevel_tag(object_id toplevel) const -> std::optional<std::string> {
    for (const auto& manager : toplevel_tag_managers_) {
        for (const auto& entry : manager->tags) {
            if (entry.first == toplevel) {
                return entry.second;
            }
        }
    }
    return std::nullopt;
}

auto core_protocol::toplevel_description(object_id toplevel) const -> std::optional<std::string> {
    for (const auto& manager : toplevel_tag_managers_) {
        for (const auto& entry : manager->descriptions) {
            if (entry.first == toplevel) {
                return entry.second;
            }
        }
    }
    return std::nullopt;
}

auto core_protocol::xwayland_serial(object_id surface) const -> std::optional<std::pair<u32, u32>> {
    for (const auto& entry : xwayland_surfaces_) {
        if (entry->surface == surface) {
            return std::pair{entry->serial_lo, entry->serial_hi};
        }
    }
    return std::nullopt;
}

auto core_protocol::send_input_timestamps(u32 seconds_hi, u32 seconds_lo, u32 nanoseconds)
    -> result<void> {
    for (const auto& entry : input_timestamps_) {
        generated::zwp_input_timestamps_v1::event_timestamp event{};
        std::get<0>(event.arguments) = seconds_hi;
        std::get<1>(event.arguments) = seconds_lo;
        std::get<2>(event.arguments) = nanoseconds;
        protocol_writer writer;
        if (auto encoded = generated::zwp_input_timestamps_v1::event_timestamp::encode(
                writer, entry->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::set_input_method_key_callbacks(input_method_key_callback key,
                                                   input_method_modifiers_callback modifiers,
                                                   void* context) noexcept -> void {
    input_method_key_callback_ = key;
    input_method_modifiers_callback_ = modifiers;
    input_method_text_context_ = context;
}

auto core_protocol::set_activation_callback(activation_callback callback, void* context) noexcept
    -> void {
    activation_callback_ = callback;
    activation_context_ = context;
}

auto core_protocol::set_text_input_state_callback(text_input_state_callback callback,
                                                  void* context) noexcept -> void {
    text_input_state_callback_ = callback;
    text_input_state_context_ = context;
}

auto core_protocol::set_session_lock_callback(session_lock_callback callback,
                                              void* context) noexcept -> void {
    session_lock_callback_ = callback;
    session_lock_context_ = context;
}

auto core_protocol::set_text_input_activation_callback(text_input_activation_callback callback,
                                                       void* context) noexcept -> void {
    text_input_activation_callback_ = callback;
    text_input_activation_context_ = context;
}

auto core_protocol::set_input_method_text_callbacks(input_method_text_callback commit,
                                                    input_method_preedit_callback preedit,
                                                    input_method_delete_callback deletion,
                                                    void* context) noexcept -> void {
    input_method_commit_callback_ = commit;
    input_method_preedit_callback_ = preedit;
    input_method_delete_callback_ = deletion;
    input_method_text_context_ = context;
}

auto core_protocol::update_idle(u64 idle_ms) -> result<void> {
    for (const auto& entry : idle_notifications_) {
        const bool should_idle = idle_ms >= entry->timeout;
        if (should_idle == entry->idle) {
            continue;
        }
        entry->idle = should_idle;
        protocol_writer writer;
        result<void> encoded = std::unexpected(make_error(error_code::protocol, "idle encode"));
        if (should_idle) {
            generated::ext_idle_notification_v1::event_idled event{};
            encoded =
                generated::ext_idle_notification_v1::event_idled::encode(writer, entry->id, event);
        } else {
            generated::ext_idle_notification_v1::event_resumed event{};
            encoded = generated::ext_idle_notification_v1::event_resumed::encode(writer, entry->id,
                                                                                 event);
        }
        if (!encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_gesture_begin(gesture_kind kind, u32 serial, u32 time, object_id surface,
                                       u32 fingers) -> result<void> {
    for (const auto& entry : gestures_) {
        if (entry->kind != static_cast<u32>(kind)) {
            continue;
        }
        protocol_writer writer;
        result<void> encoded = std::unexpected(make_error(error_code::protocol, "gesture"));
        if (kind == gesture_kind::swipe) {
            generated::zwp_pointer_gesture_swipe_v1::event_begin event{};
            std::get<0>(event.arguments) = serial;
            std::get<1>(event.arguments) = time;
            std::get<2>(event.arguments) = surface;
            std::get<3>(event.arguments) = fingers;
            encoded = generated::zwp_pointer_gesture_swipe_v1::event_begin::encode(
                writer, entry->id, event);
        } else if (kind == gesture_kind::pinch) {
            generated::zwp_pointer_gesture_pinch_v1::event_begin event{};
            std::get<0>(event.arguments) = serial;
            std::get<1>(event.arguments) = time;
            std::get<2>(event.arguments) = surface;
            std::get<3>(event.arguments) = fingers;
            encoded = generated::zwp_pointer_gesture_pinch_v1::event_begin::encode(
                writer, entry->id, event);
        } else {
            generated::zwp_pointer_gesture_hold_v1::event_begin event{};
            std::get<0>(event.arguments) = serial;
            std::get<1>(event.arguments) = time;
            std::get<2>(event.arguments) = surface;
            std::get<3>(event.arguments) = fingers;
            encoded = generated::zwp_pointer_gesture_hold_v1::event_begin::encode(writer, entry->id,
                                                                                  event);
        }
        if (!encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_gesture_update(gesture_kind kind, u32 time, f64 dx, f64 dy, f64 scale,
                                        f64 rotation) -> result<void> {
    for (const auto& entry : gestures_) {
        if (entry->kind != static_cast<u32>(kind)) {
            continue;
        }
        protocol_writer writer;
        result<void> encoded = std::unexpected(make_error(error_code::protocol, "gesture"));
        if (kind == gesture_kind::swipe) {
            generated::zwp_pointer_gesture_swipe_v1::event_update event{};
            std::get<0>(event.arguments) = time;
            std::get<1>(event.arguments) = dx;
            std::get<2>(event.arguments) = dy;
            encoded = generated::zwp_pointer_gesture_swipe_v1::event_update::encode(
                writer, entry->id, event);
        } else if (kind == gesture_kind::pinch) {
            generated::zwp_pointer_gesture_pinch_v1::event_update event{};
            std::get<0>(event.arguments) = time;
            std::get<1>(event.arguments) = dx;
            std::get<2>(event.arguments) = dy;
            std::get<3>(event.arguments) = scale;
            std::get<4>(event.arguments) = rotation;
            encoded = generated::zwp_pointer_gesture_pinch_v1::event_update::encode(
                writer, entry->id, event);
        } else {
            continue;
        }
        if (!encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_gesture_end(gesture_kind kind, u32 serial, u32 time, bool cancelled)
    -> result<void> {
    for (const auto& entry : gestures_) {
        if (entry->kind != static_cast<u32>(kind)) {
            continue;
        }
        protocol_writer writer;
        result<void> encoded = std::unexpected(make_error(error_code::protocol, "gesture"));
        const i32 flag = cancelled ? 1 : 0;
        if (kind == gesture_kind::swipe) {
            generated::zwp_pointer_gesture_swipe_v1::event_end event{};
            std::get<0>(event.arguments) = serial;
            std::get<1>(event.arguments) = time;
            std::get<2>(event.arguments) = flag;
            encoded = generated::zwp_pointer_gesture_swipe_v1::event_end::encode(writer, entry->id,
                                                                                 event);
        } else if (kind == gesture_kind::pinch) {
            generated::zwp_pointer_gesture_pinch_v1::event_end event{};
            std::get<0>(event.arguments) = serial;
            std::get<1>(event.arguments) = time;
            std::get<2>(event.arguments) = flag;
            encoded = generated::zwp_pointer_gesture_pinch_v1::event_end::encode(writer, entry->id,
                                                                                 event);
        } else {
            generated::zwp_pointer_gesture_hold_v1::event_end event{};
            std::get<0>(event.arguments) = serial;
            std::get<1>(event.arguments) = time;
            std::get<2>(event.arguments) = flag;
            encoded =
                generated::zwp_pointer_gesture_hold_v1::event_end::encode(writer, entry->id, event);
        }
        if (!encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::input_method_grab_active() const noexcept -> bool {
    for (const auto& context : input_method_contexts_) {
        if (context->keyboard != 0) {
            return true;
        }
    }
    return false;
}

auto core_protocol::first_tablet_tool() const noexcept -> object_id {
    if (tablet_tools_.empty()) {
        return 0;
    }
    return tablet_tools_.front()->id;
}

auto core_protocol::send_tablet_proximity_in(object_id tool, u32 serial, object_id tablet,
                                             object_id surface) -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_proximity_in event{};
        std::get<0>(event.arguments) = serial;
        std::get<1>(event.arguments) = tablet != 0 ? tablet : entry->tablet;
        std::get<2>(event.arguments) = surface;
        protocol_writer writer;
        if (auto encoded =
                generated::zwp_tablet_tool_v2::event_proximity_in::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::send_tablet_proximity_out(object_id tool) -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_proximity_out event{};
        protocol_writer writer;
        if (auto encoded =
                generated::zwp_tablet_tool_v2::event_proximity_out::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::send_tablet_down(object_id tool, u32 serial) -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_down event{};
        std::get<0>(event.arguments) = serial;
        protocol_writer writer;
        if (auto encoded = generated::zwp_tablet_tool_v2::event_down::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::send_tablet_up(object_id tool) -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_up event{};
        protocol_writer writer;
        if (auto encoded = generated::zwp_tablet_tool_v2::event_up::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::send_tablet_motion(object_id tool, f64 x, f64 y) -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_motion event{};
        std::get<0>(event.arguments) = x;
        std::get<1>(event.arguments) = y;
        protocol_writer writer;
        if (auto encoded = generated::zwp_tablet_tool_v2::event_motion::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::send_tablet_pressure(object_id tool, u32 pressure) -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_pressure event{};
        std::get<0>(event.arguments) = pressure;
        protocol_writer writer;
        if (auto encoded =
                generated::zwp_tablet_tool_v2::event_pressure::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::send_tablet_button(object_id tool, u32 serial, u32 button, bool pressed)
    -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_button event{};
        std::get<0>(event.arguments) = serial;
        std::get<1>(event.arguments) = button;
        std::get<2>(event.arguments) = pressed ? 1U : 0U;
        protocol_writer writer;
        if (auto encoded = generated::zwp_tablet_tool_v2::event_button::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::send_tablet_frame(object_id tool, u32 time) -> result<void> {
    for (const auto& entry : tablet_tools_) {
        if (entry->id != tool) {
            continue;
        }
        generated::zwp_tablet_tool_v2::event_frame event{};
        std::get<0>(event.arguments) = time;
        protocol_writer writer;
        if (auto encoded = generated::zwp_tablet_tool_v2::event_frame::encode(writer, tool, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        return service_->queue_event(writer);
    }
    return std::unexpected(make_error(error_code::not_found, "tablet tool is unknown"));
}

auto core_protocol::set_pointer_warp_callback(pointer_warp_callback callback,
                                              void* context) noexcept -> void {
    pointer_warp_callback_ = callback;
    pointer_warp_context_ = context;
}

auto core_protocol::set_bell_callback(bell_callback callback, void* context) noexcept -> void {
    bell_callback_ = callback;
    bell_context_ = context;
}

auto core_protocol::blur_region(object_id surface) const -> std::optional<object_id> {
    for (const auto& entry : background_effect_surfaces_) {
        if (entry->surface == surface) {
            return entry->region;
        }
    }
    return std::nullopt;
}

auto core_protocol::alpha_multiplier(object_id surface) const -> std::optional<u32> {
    for (const auto& entry : alpha_modifier_surfaces_) {
        if (entry->surface == surface) {
            return entry->multiplier;
        }
    }
    return std::nullopt;
}

auto core_protocol::fifo_barrier(object_id surface) const -> std::optional<std::pair<bool, bool>> {
    for (const auto& entry : fifos_) {
        if (entry->surface == surface) {
            return std::pair{entry->barrier, entry->waiting};
        }
    }
    return std::nullopt;
}

auto core_protocol::icon_name(object_id icon) const -> std::optional<std::string> {
    for (const auto& entry : toplevel_icons_) {
        if (entry->id == icon) {
            return entry->name;
        }
    }
    return std::nullopt;
}

auto core_protocol::icon_buffer_scale(object_id icon) const -> std::optional<i32> {
    for (const auto& entry : toplevel_icons_) {
        if (entry->id == icon && !entry->buffers.empty()) {
            return entry->buffers.front().second;
        }
    }
    return std::nullopt;
}

auto core_protocol::toplevel_icon(object_id toplevel) const -> std::optional<object_id> {
    for (const auto& manager : toplevel_icon_managers_) {
        for (const auto& entry : manager->assignments) {
            if (entry.first == toplevel) {
                return entry.second;
            }
        }
    }
    return std::nullopt;
}

auto core_protocol::content_type(object_id content_type) const -> std::optional<u32> {
    for (const auto& entry : content_types_) {
        if (entry->id == content_type) {
            return entry->content_type;
        }
    }
    return std::nullopt;
}

auto core_protocol::toplevel_drag_attachment(object_id drag, object_id surface) const
    -> std::optional<std::pair<i32, i32>> {
    for (const auto& entry : toplevel_drags_) {
        if (entry->id != drag) {
            continue;
        }
        for (const auto& attachment : entry->attachments) {
            if (attachment.surface == surface) {
                return std::pair{attachment.x, attachment.y};
            }
        }
    }
    return std::nullopt;
}

auto core_protocol::workspace_output(object_id workspace) const -> std::optional<object_id> {
    for (const auto& entry : workspaces_) {
        if (entry->id == workspace && entry->output != 0) {
            return entry->output;
        }
    }
    return std::nullopt;
}

auto core_protocol::pointer_region(object_id surface) const -> std::optional<object_id> {
    for (const auto& entry : locked_pointers_) {
        if (entry->surface == surface) {
            return entry->region;
        }
    }
    for (const auto& entry : confined_pointers_) {
        if (entry->surface == surface) {
            return entry->region;
        }
    }
    return std::nullopt;
}

auto core_protocol::workspace_active(object_id workspace) const -> std::optional<bool> {
    for (const auto& entry : workspaces_) {
        if (entry->id == workspace) {
            return entry->active;
        }
    }
    return std::nullopt;
}

auto core_protocol::dialog_modal(object_id dialog) const -> std::optional<bool> {
    for (const auto& entry : xdg_dialogs_) {
        if (entry->id == dialog) {
            return entry->modal;
        }
    }
    return std::nullopt;
}

auto core_protocol::commit_timer(object_id timer) const -> std::optional<u64> {
    for (const auto& entry : commit_timers_) {
        if (entry->id == timer) {
            return (static_cast<u64>(entry->timestamp_hi) << 32U) | entry->timestamp_lo;
        }
    }
    return std::nullopt;
}

auto core_protocol::send_relative_motion(u32 time_hi, u32 time_lo, f64 dx, f64 dy,
                                         f64 dx_unaccelerated, f64 dy_unaccelerated)
    -> result<void> {
    for (const auto& relative : relative_pointers_) {
        generated::zwp_relative_pointer_v1::event_relative_motion event{};
        std::get<0>(event.arguments) = time_hi;
        std::get<1>(event.arguments) = time_lo;
        std::get<2>(event.arguments) = dx;
        std::get<3>(event.arguments) = dy;
        std::get<4>(event.arguments) = dx_unaccelerated;
        std::get<5>(event.arguments) = dy_unaccelerated;
        protocol_writer writer;
        if (auto encoded = generated::zwp_relative_pointer_v1::event_relative_motion::encode(
                writer, relative->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::notify_surface(surface_object& surface) -> result<void> {
    surface_commit_event event{.surface = surface.id, .buffer = surface.buffer};
    if (surface.buffer != 0) {
        const buffer_object* committed = buffer(surface.buffer);
        if (committed == nullptr) {
            return std::unexpected(make_error(error_code::protocol, "surface buffer is unknown"));
        }
        std::span<const std::byte> committed_pixels;
        if (!committed->is_dmabuf) {
            auto pixels = buffer_pixels(surface.buffer);
            if (!pixels) {
                return std::unexpected(pixels.error());
            }
            committed_pixels = *pixels;
        }
        event.width = committed->width;
        event.height = committed->height;
        event.stride = committed->stride;
        event.format = committed->format;
        event.pixels = committed_pixels;
        if (committed->is_dmabuf) {
            event.is_dmabuf = true;
            event.fd = committed->dmabuf_fd.fd();
            event.modifier = committed->modifier;
        }
    }
    notify_commit(event);
    return {};
}

auto core_protocol::apply_synced_children(object_id parent) -> result<void> {
    for (const auto& child : subsurfaces_) {
        if (child->parent != parent || !child->sync) {
            continue;
        }
        surface_object* surface = this->surface(child->surface);
        if (surface == nullptr || !surface->pending_sync_commit) {
            continue;
        }
        surface->pending_sync_commit = false;
        if (auto notified = notify_surface(*surface); !notified) {
            return std::unexpected(notified.error());
        }
    }
    return {};
}

auto core_protocol::subsurface_objects() const -> std::vector<const subsurface_object*> {
    std::vector<const subsurface_object*> result;
    for (const auto& object : subsurfaces_) {
        result.push_back(object.get());
    }
    return result;
}

auto core_protocol::subsurface_children(object_id parent) const
    -> std::vector<const subsurface_object*> {
    std::vector<const subsurface_object*> children;
    for (const auto& object : subsurfaces_) {
        if (object->parent == parent) {
            children.push_back(object.get());
        }
    }
    return children;
}

auto core_protocol::layer_geometry(object_id surface, u32 output_width, u32 output_height,
                                   i32 buffer_width, i32 buffer_height) const
    -> std::optional<layer_surface_geometry> {
    constexpr u32 anchor_top = 1;
    constexpr u32 anchor_bottom = 2;
    constexpr u32 anchor_left = 4;
    constexpr u32 anchor_right = 8;
    for (const auto& layer : layer_surfaces_) {
        if (layer->surface != surface || layer->surface == 0) {
            continue;
        }
        const bool left = (layer->anchor & anchor_left) != 0;
        const bool right = (layer->anchor & anchor_right) != 0;
        const bool top = (layer->anchor & anchor_top) != 0;
        const bool bottom = (layer->anchor & anchor_bottom) != 0;
        i32 width = layer->width != 0 ? static_cast<i32>(layer->width) : buffer_width;
        i32 height = layer->height != 0 ? static_cast<i32>(layer->height) : buffer_height;
        if (layer->width == 0 && left && right) {
            width = static_cast<i32>(output_width) - layer->margin_left - layer->margin_right;
        }
        if (layer->height == 0 && top && bottom) {
            height = static_cast<i32>(output_height) - layer->margin_top - layer->margin_bottom;
        }
        width = std::max(1, width);
        height = std::max(1, height);
        i32 x = (static_cast<i32>(output_width) - width) / 2;
        i32 y = (static_cast<i32>(output_height) - height) / 2;
        if (left) {
            x = layer->margin_left;
        } else if (right) {
            x = static_cast<i32>(output_width) - width - layer->margin_right;
        }
        if (top) {
            y = layer->margin_top;
        } else if (bottom) {
            y = static_cast<i32>(output_height) - height - layer->margin_bottom;
        }
        return layer_surface_geometry{
            .bounds = {x, y, width, height},
            .layer = layer->layer,
            .exclusive = layer->exclusive,
            .keyboard_interactive = layer->keyboard != 0,
        };
    }
    return std::nullopt;
}

auto core_protocol::configure_layer_surface(object_id surface) -> result<void> {
    for (const auto& layer : layer_surfaces_) {
        if (layer->surface != surface || layer->configured) {
            continue;
        }
        generated::zwlr_layer_surface_v1::event_configure event{};
        const u32 serial = service_->next_serial();
        std::get<0>(event.arguments) = serial;
        std::get<1>(event.arguments) = layer->width;
        std::get<2>(event.arguments) = layer->height;
        protocol_writer writer;
        if (auto encoded =
                generated::zwlr_layer_surface_v1::event_configure::encode(writer, layer->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
        layer->configured = true;
        layer->configure_serial = serial;
        return {};
    }
    return {};
}

auto core_protocol::create_primary_offer(u32 source_client, object_id source_object,
                                         std::span<const std::string> mime_types)
    -> result<object_id> {
    const object_id offer = next_server_id_++;
    auto* object =
        store(primary_offers_, primary_offer_object{this, offer, source_client, source_object});
    object->mime_types.assign(mime_types.begin(), mime_types.end());
    if (auto added = add_object<primary_offer_object, generated::zwp_primary_selection_offer_v1>(
            service_->connection_ref().objects(), offer, *object, true);
        !added) {
        return std::unexpected(added.error());
    }
    for (const std::string& mime : object->mime_types) {
        generated::zwp_primary_selection_offer_v1::event_offer event{};
        std::get<0>(event.arguments) = mime;
        protocol_writer writer;
        if (auto encoded = generated::zwp_primary_selection_offer_v1::event_offer::encode(
                writer, offer, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return offer;
}

auto core_protocol::primary_source_mime_types(object_id source) const
    -> std::span<const std::string> {
    for (const auto& object : primary_sources_) {
        if (object->id == source) {
            return object->mime_types;
        }
    }
    return {};
}

auto core_protocol::send_primary_selection(object_id offer) -> result<void> {
    for (const auto& device : primary_devices_) {
        generated::zwp_primary_selection_device_v1::event_selection event{};
        std::get<0>(event.arguments) = offer;
        protocol_writer writer;
        if (auto encoded = generated::zwp_primary_selection_device_v1::event_selection::encode(
                writer, device->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_primary_source_send(object_id source, std::string_view mime, handle_t fd)
    -> result<void> {
    bool found = false;
    for (const auto& object : primary_sources_) {
        if (object->id != source) {
            continue;
        }
        found = true;
        generated::zwp_primary_selection_source_v1::event_send event{};
        std::get<0>(event.arguments) = mime;
        std::get<1>(event.arguments) = fd;
        protocol_writer writer;
        if (auto encoded = generated::zwp_primary_selection_source_v1::event_send::encode(
                writer, source, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
        break;
    }
    if (!found) {
        return std::unexpected(make_error(error_code::protocol, "primary source no longer exists"));
    }
    return service_->connection_ref().flush();
}

auto core_protocol::send_primary_source_cancelled(object_id source) -> result<void> {
    generated::zwp_primary_selection_source_v1::event_cancelled event{};
    protocol_writer writer;
    if (auto encoded = generated::zwp_primary_selection_source_v1::event_cancelled::encode(
            writer, source, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::create_linux_buffer_params(object_id id) -> result<void> {
    auto* object = store(linux_buffer_params_, linux_buffer_params_object{this, id});
    return add_object<linux_buffer_params_object, generated::zwp_linux_buffer_params_v1>(
        service_->connection_ref().objects(), id, *object);
}

auto core_protocol::send_linux_buffer_created(object_id params, object_id buffer) -> result<void> {
    generated::zwp_linux_buffer_params_v1::event_created event{};
    std::get<0>(event.arguments) = buffer;
    protocol_writer writer;
    if (auto encoded =
            generated::zwp_linux_buffer_params_v1::event_created::encode(writer, params, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_linux_buffer_failed(object_id params) -> result<void> {
    generated::zwp_linux_buffer_params_v1::event_failed event{};
    protocol_writer writer;
    if (auto encoded =
            generated::zwp_linux_buffer_params_v1::event_failed::encode(writer, params, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::create_dmabuf_buffer(object_id id, platform::wayland::file_descriptor fd,
                                         i32 width, i32 height, u32 stride, u32 format,
                                         u64 modifier, bool server_created) -> result<void> {
    if (width <= 0 || height <= 0 || stride < static_cast<u32>(width) * 4) {
        return std::unexpected(
            make_error(error_code::invalid_argument, "DMA-BUF dimensions are invalid"));
    }
    auto* object = store(
        buffers_, buffer_object{this, id, 0, 0, width, height, static_cast<i32>(stride), format});
    object->is_dmabuf = true;
    object->server_created = server_created;
    object->dmabuf_fd = std::move(fd);
    object->modifier = modifier;
    return add_object<buffer_object, generated::wl_buffer>(service_->connection_ref().objects(), id,
                                                           *object, server_created);
}

auto core_protocol::create_buffer(object_id id, object_id pool, i32 offset, i32 width, i32 height,
                                  i32 stride, u32 format) -> result<void> {
    auto* object =
        store(buffers_, buffer_object{this, id, pool, offset, width, height, stride, format});
    for (const auto& candidate : pools_) {
        if (candidate->id == pool) {
            object->mapping = candidate->mapping;
            break;
        }
    }
    return add_object<buffer_object, generated::wl_buffer>(service_->connection_ref().objects(), id,
                                                           *object);
}

auto core_protocol::buffer_stride(object_id id) const noexcept -> u32 {
    for (const auto& entry : buffers_) {
        if (entry->id == id && entry->stride > 0) {
            return static_cast<u32>(entry->stride);
        }
    }
    return 0;
}

auto core_protocol::buffer_pixels_writable(object_id id) noexcept -> result<std::span<std::byte>> {
    buffer_object* target = buffer(id);
    if (target == nullptr) {
        return std::unexpected(make_error(error_code::protocol, "buffer is unknown"));
    }
    if (!target->owned_pixels.empty()) {
        return std::span<std::byte>{target->owned_pixels};
    }
    if (target->mapping == nullptr) {
        return std::unexpected(make_error(error_code::protocol, "buffer pool is unknown"));
    }
    const usize start = static_cast<usize>(target->offset);
    const usize length = static_cast<usize>(target->stride) * static_cast<usize>(target->height);
    auto data = target->mapping->writable_data();
    if (start > data.size() || length > data.size() - start) {
        return std::unexpected(make_error(error_code::protocol, "buffer is out of bounds"));
    }
    return data.subspan(start, length);
}

auto core_protocol::surface(object_id id) noexcept -> surface_object* {
    const auto iterator =
        std::ranges::find_if(surfaces_, [id](const std::unique_ptr<surface_object>& object) {
            return object->id == id;
        });
    return iterator == surfaces_.end() ? nullptr : iterator->get();
}

auto core_protocol::buffer(object_id id) noexcept -> buffer_object* {
    const auto iterator = std::ranges::find_if(
        buffers_, [id](const std::unique_ptr<buffer_object>& object) { return object->id == id; });
    return iterator == buffers_.end() ? nullptr : iterator->get();
}

auto core_protocol::buffer_pixels(object_id id) noexcept -> result<std::span<const std::byte>> {
    buffer_object* target = buffer(id);
    if (target == nullptr) {
        return std::unexpected(make_error(error_code::protocol, "buffer is unknown"));
    }
    if (!target->owned_pixels.empty()) {
        return std::span<const std::byte>{target->owned_pixels};
    }
    if (target->mapping == nullptr) {
        return std::unexpected(make_error(error_code::protocol, "buffer pool is unknown"));
    }
    const usize start = static_cast<usize>(target->offset);
    const usize length = static_cast<usize>(target->stride) * static_cast<usize>(target->height);
    const auto data = target->mapping->data();
    if (start > data.size() || length > data.size() - start) {
        return std::unexpected(make_error(error_code::protocol, "buffer is outside its pool"));
    }
    return data.subspan(start, length);
}

auto core_protocol::keyboards() const noexcept -> std::span<const object_id> {
    return keyboard_ids_;
}

auto core_protocol::pointers() const noexcept -> std::span<const object_id> {
    return pointer_ids_;
}

auto core_protocol::touches() const noexcept -> std::span<const object_id> {
    return touch_ids_;
}

auto core_protocol::create_data_offer(u32 source_client, object_id source_object,
                                      std::span<const std::string> mime_types, u32 actions)
    -> result<object_id> {
    const object_id offer = next_server_id_++;
    auto* object =
        store(data_offers_, data_offer_object{this, offer, source_client, source_object});
    object->mime_types.assign(mime_types.begin(), mime_types.end());
    if (auto added = add_object<data_offer_object, generated::wl_data_offer>(
            service_->connection_ref().objects(), offer, *object, true);
        !added) {
        return std::unexpected(added.error());
    }
    for (const std::string& mime : object->mime_types) {
        generated::wl_data_offer::event_offer event{};
        std::get<0>(event.arguments) = mime;
        protocol_writer writer;
        if (auto encoded = generated::wl_data_offer::event_offer::encode(writer, offer, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    if (actions != 0) {
        generated::wl_data_offer::event_source_actions event{};
        std::get<0>(event.arguments) = actions;
        protocol_writer writer;
        if (auto encoded =
                generated::wl_data_offer::event_source_actions::encode(writer, offer, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return offer;
}

auto core_protocol::data_source_mime_types(object_id source) const -> std::span<const std::string> {
    for (const auto& object : data_sources_) {
        if (object->id == source) {
            return object->mime_types;
        }
    }
    for (const auto& object : data_control_sources_) {
        if (object->id == source) {
            return object->mime_types;
        }
    }
    return {};
}

auto core_protocol::data_source_actions(object_id source) const noexcept -> u32 {
    for (const auto& object : data_sources_) {
        if (object->id == source) {
            return object->actions;
        }
    }
    for (const auto& object : data_control_sources_) {
        if (object->id == source) {
            return 0;
        }
    }
    return 0;
}

auto core_protocol::send_selection(object_id offer) -> result<void> {
    for (const auto& device : data_devices_) {
        generated::wl_data_device::event_selection event{};
        std::get<0>(event.arguments) = offer;
        protocol_writer writer;
        if (auto encoded =
                generated::wl_data_device::event_selection::encode(writer, device->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_data_source_send(object_id source, std::string_view mime, handle_t fd)
    -> result<void> {
    bool found = false;
    for (const auto& object : data_sources_) {
        if (object->id != source) {
            continue;
        }
        found = true;
        generated::wl_data_source::event_send event{};
        std::get<0>(event.arguments) = mime;
        std::get<1>(event.arguments) = fd;
        protocol_writer writer;
        if (auto encoded = generated::wl_data_source::event_send::encode(writer, source, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
        break;
    }
    if (!found) {
        return std::unexpected(make_error(error_code::protocol, "data source no longer exists"));
    }
    return service_->connection_ref().flush();
}

auto core_protocol::send_data_source_target(object_id source, std::string_view mime)
    -> result<void> {
    generated::wl_data_source::event_target event{};
    std::get<0>(event.arguments) = mime;
    protocol_writer writer;
    if (auto encoded = generated::wl_data_source::event_target::encode(writer, source, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_data_source_cancelled(object_id source) -> result<void> {
    generated::wl_data_source::event_cancelled event{};
    protocol_writer writer;
    if (auto encoded = generated::wl_data_source::event_cancelled::encode(writer, source, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_data_source_action(object_id source, u32 action) -> result<void> {
    generated::wl_data_source::event_action event{};
    std::get<0>(event.arguments) = action;
    protocol_writer writer;
    if (auto encoded = generated::wl_data_source::event_action::encode(writer, source, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_data_source_dnd_drop_performed(object_id source) -> result<void> {
    generated::wl_data_source::event_dnd_drop_performed event{};
    protocol_writer writer;
    if (auto encoded =
            generated::wl_data_source::event_dnd_drop_performed::encode(writer, source, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_data_source_dnd_finished(object_id source) -> result<void> {
    generated::wl_data_source::event_dnd_finished event{};
    protocol_writer writer;
    if (auto encoded = generated::wl_data_source::event_dnd_finished::encode(writer, source, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_data_offer_event(object_id offer) -> result<void> {
    for (const auto& device : data_devices_) {
        generated::wl_data_device::event_data_offer event{};
        std::get<0>(event.arguments) = offer;
        protocol_writer writer;
        if (auto encoded =
                generated::wl_data_device::event_data_offer::encode(writer, device->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_data_device_enter(u32 serial, object_id surface, f64 x, f64 y,
                                           object_id offer) -> result<void> {
    for (const auto& device : data_devices_) {
        generated::wl_data_device::event_enter event{};
        std::get<0>(event.arguments) = serial;
        std::get<1>(event.arguments) = surface;
        std::get<2>(event.arguments) = x;
        std::get<3>(event.arguments) = y;
        std::get<4>(event.arguments) = offer;
        protocol_writer writer;
        if (auto encoded =
                generated::wl_data_device::event_enter::encode(writer, device->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_data_device_leave() -> result<void> {
    for (const auto& device : data_devices_) {
        generated::wl_data_device::event_leave event{};
        protocol_writer writer;
        if (auto encoded =
                generated::wl_data_device::event_leave::encode(writer, device->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_data_device_motion(u32 time_ms, f64 x, f64 y) -> result<void> {
    for (const auto& device : data_devices_) {
        generated::wl_data_device::event_motion event{};
        std::get<0>(event.arguments) = time_ms;
        std::get<1>(event.arguments) = x;
        std::get<2>(event.arguments) = y;
        protocol_writer writer;
        if (auto encoded =
                generated::wl_data_device::event_motion::encode(writer, device->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::send_data_device_drop() -> result<void> {
    for (const auto& device : data_devices_) {
        generated::wl_data_device::event_drop event{};
        protocol_writer writer;
        if (auto encoded = generated::wl_data_device::event_drop::encode(writer, device->id, event);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

auto core_protocol::destroy_data_offer(object_id offer) -> void {
    service_->connection_ref().objects().remove(offer);
}

auto core_protocol::set_keyboard_keymap(std::string_view keymap) -> void {
    keyboard_keymap_ = std::string{keymap};
}

auto core_protocol::send_ime_key(u32 time_ms, u32 key, bool pressed) -> result<void> {
    object_id grabbed = 0;
    for (const auto& context : input_method_contexts_) {
        if (context->keyboard != 0) {
            grabbed = context->keyboard;
            break;
        }
    }
    if (grabbed == 0) {
        for (const object_id keyboard : keyboards()) {
            generated::wl_keyboard::event_key event{};
            std::get<0>(event.arguments) = service_->next_serial();
            std::get<1>(event.arguments) = time_ms;
            std::get<2>(event.arguments) = key;
            std::get<3>(event.arguments) = pressed ? 1U : 0U;
            protocol_writer writer;
            if (auto encoded = generated::wl_keyboard::event_key::encode(writer, keyboard, event);
                !encoded) {
                return std::unexpected(encoded.error());
            }
            if (auto queued = service_->queue_event(writer); !queued) {
                return std::unexpected(queued.error());
            }
        }
        return {};
    }
    generated::wl_keyboard::event_key event{};
    std::get<0>(event.arguments) = service_->next_serial();
    std::get<1>(event.arguments) = time_ms;
    std::get<2>(event.arguments) = key;
    std::get<3>(event.arguments) = pressed ? 1U : 0U;
    protocol_writer writer;
    if (auto encoded = generated::wl_keyboard::event_key::encode(writer, grabbed, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_ime_modifiers(u32 depressed, u32 latched, u32 locked, u32 group)
    -> result<void> {
    object_id grabbed = 0;
    for (const auto& context : input_method_contexts_) {
        if (context->keyboard != 0) {
            grabbed = context->keyboard;
            break;
        }
    }
    if (grabbed == 0) {
        return {};
    }
    generated::wl_keyboard::event_modifiers event{};
    std::get<0>(event.arguments) = service_->next_serial();
    std::get<1>(event.arguments) = depressed;
    std::get<2>(event.arguments) = latched;
    std::get<3>(event.arguments) = locked;
    std::get<4>(event.arguments) = group;
    protocol_writer writer;
    if (auto encoded = generated::wl_keyboard::event_modifiers::encode(writer, grabbed, event);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(writer);
}

auto core_protocol::send_keyboard_keymap(object_id id) -> result<void> {
    constexpr std::string_view default_keymap =
        "xkb_keymap {\n"
        "  xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
        "  xkb_types { include \"complete\" };\n"
        "  xkb_compat { include \"complete\" };\n"
        "  xkb_symbols { include \"pc+us+inet(evdev)\" };\n"
        "  xkb_geometry { include \"pc(pc105)\" };\n"
        "};\n";
    const std::string_view keymap =
        keyboard_keymap_.empty() ? default_keymap : std::string_view{keyboard_keymap_};
    auto file = platform::wayland::create_anonymous_file("powerwm-keymap", keymap.size() + 1);
    if (!file) {
        return std::unexpected(file.error());
    }
    auto mapping = platform::wayland::mapped_region::create(file->fd(), 0, keymap.size() + 1, true);
    if (!mapping) {
        return std::unexpected(mapping.error());
    }
    auto writable = mapping->writable_data();
    std::memcpy(writable.data(), keymap.data(), keymap.size());
    writable[keymap.size()] = std::byte{0};

    generated::wl_keyboard::event_keymap event{};
    std::get<0>(event.arguments) = 1;
    std::get<1>(event.arguments) = file->fd();
    std::get<2>(event.arguments) = static_cast<u32>(keymap.size() + 1);

    protocol_writer writer;
    if (auto encoded = generated::wl_keyboard::event_keymap::encode(writer, id, event); !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(writer); !queued) {
        return std::unexpected(queued.error());
    }
    return service_->connection_ref().flush();
}

auto core_protocol::service() noexcept -> display_service& {
    return *service_;
}

auto core_protocol::set_surface_commit_callback(surface_commit_callback callback,
                                                void* context) noexcept -> void {
    commit_callback_ = callback;
    commit_context_ = context;
}

auto core_protocol::notify_commit(const surface_commit_event& event) noexcept -> void {
    if (commit_callback_ != nullptr) {
        commit_callback_(commit_context_, event);
    }
}

auto core_protocol::send_output_events(object_id id, u32 version) -> result<void> {
    const output_descriptor descriptor = output_descriptor_for(id).value_or(output_descriptor{});
    generated::wl_output::event_geometry geometry{};
    std::get<0>(geometry.arguments) = descriptor.x;
    std::get<1>(geometry.arguments) = descriptor.y;
    std::get<2>(geometry.arguments) = 0;
    std::get<3>(geometry.arguments) = 0;
    std::get<4>(geometry.arguments) = 0;
    std::get<5>(geometry.arguments) = std::string_view{"powerwm"};
    std::get<6>(geometry.arguments) = std::string_view{descriptor.name};
    std::get<7>(geometry.arguments) = 0;
    protocol_writer geometry_writer;
    if (auto encoded = generated::wl_output::event_geometry::encode(geometry_writer, id, geometry);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(geometry_writer); !queued) {
        return std::unexpected(queued.error());
    }

    generated::wl_output::event_mode mode{};
    std::get<0>(mode.arguments) = 3;
    std::get<1>(mode.arguments) = static_cast<i32>(descriptor.width);
    std::get<2>(mode.arguments) = static_cast<i32>(descriptor.height);
    std::get<3>(mode.arguments) = static_cast<i32>(descriptor.refresh_hz * 1000U);
    protocol_writer mode_writer;
    if (auto encoded = generated::wl_output::event_mode::encode(mode_writer, id, mode); !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(mode_writer); !queued) {
        return std::unexpected(queued.error());
    }

    if (version < 2) {
        return {};
    }
    generated::wl_output::event_scale scale{};
    std::get<0>(scale.arguments) = static_cast<i32>(descriptor.scale);
    protocol_writer scale_writer;
    if (auto encoded = generated::wl_output::event_scale::encode(scale_writer, id, scale);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(scale_writer); !queued) {
        return std::unexpected(queued.error());
    }

    if (version >= 4) {
        generated::wl_output::event_name name{};
        std::get<0>(name.arguments) = descriptor.name;
        protocol_writer name_writer;
        if (auto encoded = generated::wl_output::event_name::encode(name_writer, id, name);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(name_writer); !queued) {
            return std::unexpected(queued.error());
        }
        generated::wl_output::event_description description{};
        std::get<0>(description.arguments) = descriptor.description;
        protocol_writer description_writer;
        if (auto encoded = generated::wl_output::event_description::encode(description_writer, id,
                                                                           description);
            !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(description_writer); !queued) {
            return std::unexpected(queued.error());
        }
    }

    generated::wl_output::event_done done{};
    protocol_writer done_writer;
    if (auto encoded = generated::wl_output::event_done::encode(done_writer, id, done); !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(done_writer);
}

auto core_protocol::send_seat_events(object_id id, u32 version) -> result<void> {
    generated::wl_seat::event_capabilities capabilities{};
    std::get<0>(capabilities.arguments) = 3;
    protocol_writer capabilities_writer;
    if (auto encoded =
            generated::wl_seat::event_capabilities::encode(capabilities_writer, id, capabilities);
        !encoded) {
        return std::unexpected(encoded.error());
    }
    if (auto queued = service_->queue_event(capabilities_writer); !queued) {
        return std::unexpected(queued.error());
    }
    if (version < 2) {
        return {};
    }
    generated::wl_seat::event_name name{};
    std::get<0>(name.arguments) = "seat0";
    protocol_writer name_writer;
    if (auto encoded = generated::wl_seat::event_name::encode(name_writer, id, name); !encoded) {
        return std::unexpected(encoded.error());
    }
    return service_->queue_event(name_writer);
}

auto core_protocol::send_shm_formats(object_id id) -> result<void> {
    for (const u32 format : {0U, 1U}) {
        generated::wl_shm::event_format event{};
        std::get<0>(event.arguments) = format;
        protocol_writer writer;
        if (auto encoded = generated::wl_shm::event_format::encode(writer, id, event); !encoded) {
            return std::unexpected(encoded.error());
        }
        if (auto queued = service_->queue_event(writer); !queued) {
            return std::unexpected(queued.error());
        }
    }
    return {};
}

}
