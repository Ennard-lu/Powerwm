// SPDX-License-Identifier: Apache-2.0

#include <base/fatal.hpp>
#include <base/raii.hpp>
#include <base/result.hpp>
#include <base/task.hpp>
#include <platform/drm/device.hpp>
#include <platform/drm/lookup.hpp>
#include <platform/drm/properties.hpp>
#include <platform/event/event_loop.hpp>
#include <platform/event/timer_fd.hpp>
#include <platform/input/context.hpp>
#include <platform/seat/seat.hpp>
#include <platform/wayland/socket.hpp>
#include <render/vulkanpp/device.hpp>
#include <render/vulkanpp/dma_buf_image.hpp>
#include <render/vulkanpp/instance.hpp>
#include <render/vulkanpp/scene_renderer.hpp>
#include <scene/scene.hpp>
#include <wayland/connection.hpp>
#include <wayland/display.hpp>
#include <wayland/surface_scene.hpp>

#include <spawn.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <linux/dma-buf.h>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <system_error>
#include <utility>
#include <vector>
#include <xkbcommon/xkbcommon.h>

extern char** environ;

namespace {

volatile std::sig_atomic_t exit_requested = 0;
volatile std::sig_atomic_t terminal_requested = 0;
volatile std::sig_atomic_t screenshot_requested = 0;

auto on_control_signal(int signal) -> void {
    if (signal == SIGUSR1) {
        exit_requested = 1;
    } else if (signal == SIGUSR2) {
        terminal_requested = 1;
    } else if (signal == SIGWINCH) {
        screenshot_requested = 1;
    }
}

namespace drm = pwm::platform::drm;
namespace event = pwm::platform::event;
namespace seat = pwm::platform::seat;
namespace vk = pwm::vulkanpp;
namespace render = pwm::render;
namespace base = pwm::base;
namespace wayland = pwm::wayland;
namespace transport = pwm::platform::wayland;
namespace input = pwm::platform::input;

constexpr pwm::u32 buffer_count = 2;

struct output_properties {
    drm::prop::id::crtc crtc;
    drm::prop::id::connector connector;
    drm::prop::id::plane plane;
};

struct compositor_state;
struct client_session;

auto place_subsurface(client_session& session, wayland::object_id surface,
                      wayland::object_id parent, pwm::i32 x, pwm::i32 y) -> void;
auto fit_parent_bounds(client_session& session, wayland::object_id parent) -> void;

struct pending_feedback {
    pwm::u32 client = 0;
    wayland::object_id feedback = 0;
};

struct clipboard_source {
    pwm::u32 client = 0;
    wayland::object_id source = 0;
    pwm::u32 actions = 0;
    std::vector<std::string> mime_types;
};

struct primary_source {
    pwm::u32 client = 0;
    wayland::object_id source = 0;
    std::vector<std::string> mime_types;
};

struct drag_source {
    pwm::u32 client = 0;
    wayland::object_id source = 0;
    pwm::u32 actions = 0;
    pwm::u32 action = 0;
    std::vector<std::string> mime_types;
    pwm::u64 focus_surface = 0;
    wayland::object_id focus_offer = 0;
    bool dropped = false;
};

struct output_runtime {
    drm::output_target target;
    output_properties ids;
    pwm::raii<drm::property_blob> blob;
    std::array<pwm::raii<vk::dma_buf_image>, buffer_count> images;
    std::array<pwm::raii<drm::dma_buf_framebuffer>, buffer_count> framebuffers;
    std::array<const drm::dma_buf_framebuffer*, buffer_count> framebuffer_ptrs{};
    std::array<const vk::dma_buf_image*, buffer_count> image_ptrs{};
    pwm::u32 next_buffer = 0;
    pwm::u32 last_presented = 0;
    pwm::i32 viewport_x = 0;
    pwm::i32 viewport_y = 0;
    bool waiting = false;
    bool allow_modeset = true;
    pwm::u32 waiting_ticks = 0;
};

struct compositor_state {
    drm::device* device = nullptr;
    seat::session* session = nullptr;
    const drm::output_target* output = nullptr;
    const output_properties* properties = nullptr;
    const drm::property_blob* mode_blob = nullptr;
    std::array<const drm::dma_buf_framebuffer*, buffer_count>* framebuffers = nullptr;
    render::scene_renderer* renderer = nullptr;
    wayland::surface_scene* scene = nullptr;
    std::array<const vk::dma_buf_image*, buffer_count>* images = nullptr;
    event::timer_fd* timer = nullptr;
    event::event_loop* loop = nullptr;
    transport::listener* listener = nullptr;
    input::context* input = nullptr;
    std::vector<std::unique_ptr<output_runtime>> output_runtimes;
    vk::device* vulkan_device = nullptr;
    std::vector<wayland::output_descriptor> output_descriptors;
    pwm::u32 hotplug_check_ticks = 0;
    std::vector<std::unique_ptr<client_session>> clients;
    std::vector<pending_feedback> pending_presentations;
    struct interaction_state {
        pwm::u32 client = 0;
        wayland::object_id surface = 0;
        bool resize = false;
        pwm::u32 edges = 0;
        pwm::f64 last_x = 0.0;
        pwm::f64 last_y = 0.0;
    };
    std::optional<interaction_state> interaction;
    std::chrono::steady_clock::time_point last_input = std::chrono::steady_clock::now();
    struct session_lock_state {
        bool active = false;
        pwm::u64 lock_surface = 0;
        std::vector<pwm::u64> hidden;
    };
    session_lock_state session_lock;
    std::optional<clipboard_source> clipboard;
    std::optional<primary_source> primary;
    std::optional<drag_source> drag;
    std::string socket_path;
    std::string screenshot_path;
    bool screenshot_sequence = false;
    pwm::u32 screenshot_counter = 0;
    std::array<std::byte, 8> dma_buf_device{};
    std::string flip_capture_dir;
    pwm::u32 flip_capture_counter = 0;
    pwm::u32 flip_capture_limit = 0;
    std::string keyboard_keymap;
    xkb_context* xkb_context_ = nullptr;
    xkb_keymap* xkb_keymap_ = nullptr;
    xkb_state* xkb_state_ = nullptr;
    pwm::u32 modifiers_signature = ~0U;
    std::chrono::steady_clock::time_point deadline{};
    bool has_deadline = false;
    std::optional<pwm::u32> connector_filter;
    bool super_pressed = false;
    std::chrono::steady_clock::time_point last_terminal{};
    struct repeat_key {
        pwm::u32 code = 0;
        std::chrono::steady_clock::time_point next{};
    };
    std::vector<repeat_key> repeat_keys;
    pwm::u32 next_client = 1;
    bool session_enabled = false;
    bool waiting_for_flip = false;
    bool allow_modeset = true;
    bool running = true;
    pwm::f64 cursor_x = 0.0;
    pwm::f64 cursor_y = 0.0;
    pwm::u64 pointer_focus = 0;
    pwm::u32 gesture_serial = 1;
    pwm::u64 tablet_focus = 0;
    pwm::u32 tablet_serial = 1;
    std::array<pwm::u64, 32> touch_focus{};
    pwm::u32 frame = 0;
    pwm::u32 frame_count = 180;
    pwm::u32 waiting_ticks = 0;
    pwm::u32 commit_attempts = 0;
    pwm::u32 next_buffer = 0;
};

struct client_session {
    client_session(compositor_state& compositor, pwm::u32 index, transport::stream stream) noexcept
        : compositor(&compositor), index(index), connection(std::move(stream)),
          display(connection) {
    }

    compositor_state* compositor = nullptr;
    pwm::u32 index = 0;
    [[nodiscard]] auto run() -> pwm::task<void>;

    wayland::connection connection;
    wayland::display_service display;
    pwm::u32 advertised_outputs = 0;
    std::vector<pwm::u32> output_global_names;
    pwm::task<void> loop;
    bool closed = false;
};

auto on_presentation_feedback(void* context, const wayland::presentation_feedback_event& feedback)
    -> void {
    auto& session = *static_cast<client_session*>(context);
    session.compositor->pending_presentations.push_back(
        {.client = session.index, .feedback = feedback.feedback});
}

auto on_toplevel_interaction(void* context, const wayland::toplevel_interaction_event& event)
    -> void {
    auto& session = *static_cast<client_session*>(context);
    session.compositor->interaction = compositor_state::interaction_state{
        .client = session.index,
        .surface = event.surface,
        .resize = event.resize,
        .edges = event.edges,
        .last_x = session.compositor->cursor_x,
        .last_y = session.compositor->cursor_y,
    };
}

auto on_subsurface_order(void* context, wayland::object_id parent_surface,
                         wayland::object_id surface, wayland::object_id sibling, bool above)
    -> void {
    auto& session = *static_cast<client_session*>(context);
    static_cast<void>(parent_surface);
    const pwm::u64 child_key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(surface);
    const pwm::u64 sibling_key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(sibling);
    session.compositor->scene->place_surface(child_key, sibling_key, above);
}

auto on_viewport_source(void* context, wayland::object_id surface, pwm::f64 x, pwm::f64 y,
                        pwm::f64 width, pwm::f64 height) -> void {
    auto& session = *static_cast<client_session*>(context);
    const pwm::u64 key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(surface);
    session.compositor->scene->set_source_rect(key, x, y, width, height);
}

auto on_activation(void* context, wayland::object_id surface) -> void {
    auto& session = *static_cast<client_session*>(context);
    static_cast<void>(session.display.send_keyboard_enter(surface));
    static_cast<void>(session.connection.flush());
}

auto on_session_lock(void* context, const wayland::session_lock_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (!event.locked) {
        for (const pwm::u64 key : state.session_lock.hidden) {
            state.scene->show_surface(key);
        }
        state.session_lock = compositor_state::session_lock_state{};
        return;
    }
    if (event.surface == 0) {
        state.session_lock.active = true;
        return;
    }
    const pwm::u64 key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(event.surface);
    state.session_lock.active = true;
    state.session_lock.lock_surface = key;
    for (const pwm::u64 candidate : state.scene->surface_keys()) {
        if (candidate == key) {
            continue;
        }
        state.scene->hide_surface(candidate);
        state.session_lock.hidden.push_back(candidate);
    }
}

auto on_pointer_warp(void* context, const wayland::pointer_warp_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    const pwm::u64 key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(event.surface);
    if (auto bounds = session.compositor->scene->surface_bounds(key); bounds) {
        session.compositor->cursor_x = static_cast<pwm::f64>(bounds->x) + event.x;
        session.compositor->cursor_y = static_cast<pwm::f64>(bounds->y) + event.y;
    }
}

auto on_cursor(void* context, const wayland::cursor_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    if (std::getenv("POWERWM_DEBUG_INPUT") != nullptr) {
        std::println("set_cursor surface={} hotspot=({},{})", event.surface, event.hotspot_x,
                     event.hotspot_y);
    }
    if (event.surface == 0) {
        session.compositor->scene->hide_cursor();
        return;
    }
    const auto cursor_key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(event.surface);
    session.compositor->scene->hide_surface(cursor_key);
}

auto on_capture_pixels(void* context, wayland::object_id buffer, pwm::u32 width, pwm::u32 height)
    -> bool;

auto on_client_commit(void* context, const wayland::surface_commit_event& commit) -> void {
    auto& session = *static_cast<client_session*>(context);
    pwm::i32 hotspot_x = 0;
    pwm::i32 hotspot_y = 0;
    if (session.display.cursor_hotspot(commit.surface, hotspot_x, hotspot_y)) {
        if (std::getenv("POWERWM_DEBUG_INPUT") != nullptr) {
            std::println("cursor commit surface={} {}x{} dmabuf={}", commit.surface, commit.width,
                         commit.height, commit.is_dmabuf);
        }
        if (auto applied = session.compositor->scene->set_cursor(commit, hotspot_x, hotspot_y);
            !applied) {
            std::println(stderr, "cursor commit error: {}", applied.error().message);
        }
        static_cast<void>(session.connection.flush());
        return;
    }
    const pwm::u64 key = (static_cast<pwm::u64>(session.index) << 32U) | commit.surface;
    if (auto applied = session.compositor->scene->on_commit(key, commit); !applied) {
        std::println(stderr, "client {} commit error: {}", session.index, applied.error().message);
        return;
    }
    std::println("client {} surface {} committed {}x{}{}", session.index, commit.surface,
                 commit.width, commit.height, commit.is_dmabuf ? " dmabuf" : " shm");
    const auto layer = session.display.layer_geometry(
        commit.surface, session.compositor->output->mode.width_px(),
        session.compositor->output->mode.height_px(), commit.width, commit.height);
    if (layer) {
        static_cast<void>(session.compositor->scene->set_surface_bounds(key, layer->bounds));
    } else {
        auto bounds = session.compositor->scene->surface_bounds(key);
        if (const auto popup = session.display.surface_popup_geometry(commit.surface);
            popup && bounds) {
            const pwm::u64 parent_key = (static_cast<pwm::u64>(session.index) << 32U) |
                                        static_cast<pwm::u64>(popup->parent_surface);
            const auto parent = session.compositor->scene->surface_bounds(parent_key);
            if (parent) {
                bounds->x = parent->x + popup->bounds.x;
                bounds->y = parent->y + popup->bounds.y;
                bounds->width = popup->bounds.width > 0 ? popup->bounds.width : commit.width;
                bounds->height = popup->bounds.height > 0 ? popup->bounds.height : commit.height;
            }
            static_cast<void>(session.compositor->scene->set_surface_bounds(key, *bounds));
        } else if (bounds) {
            if (const auto destination = session.display.viewport_destination(commit.surface);
                destination) {
                bounds->width = destination->width;
                bounds->height = destination->height;
            } else {
                const pwm::i32 scale = session.display.surface_buffer_scale(commit.surface);
                if (scale > 1) {
                    bounds->width = (bounds->width + scale - 1) / scale;
                    bounds->height = (bounds->height + scale - 1) / scale;
                }
            }
            static_cast<void>(session.compositor->scene->set_surface_bounds(key, *bounds));
        }
    }
    for (const auto& child : session.display.all_subsurfaces()) {
        place_subsurface(session, child.surface, child.parent, child.x, child.y);
    }
    if (!layer && session.display.all_subsurfaces().size() > 0) {
        fit_parent_bounds(session, commit.surface);
    }
    if (std::getenv("POWERWM_DEBUG_BOUNDS") != nullptr) {
        if (const auto bounds = session.compositor->scene->surface_bounds(key); bounds) {
            std::println("bounds surface={} x={} y={} w={} h={}", commit.surface, bounds->x,
                         bounds->y, bounds->width, bounds->height);
        }
    }
    if (session.display.toplevel_minimized(commit.surface)) {
        session.compositor->scene->hide_surface(key);
    } else if (const auto toplevel = session.display.toplevel_bounds(
                   commit.surface, session.compositor->output->mode.width_px(),
                   session.compositor->output->mode.height_px());
               toplevel) {
        static_cast<void>(session.compositor->scene->set_surface_bounds(key, *toplevel));
    }
    if (!layer || layer->keyboard_interactive) {
        static_cast<void>(session.display.send_keyboard_enter(commit.surface));
    }
    static_cast<void>(session.connection.flush());
}

auto find_client(compositor_state& state, pwm::u32 index) -> client_session*;
auto end_drag(compositor_state& state) -> void;
auto cancel_drag(compositor_state& state) -> void;

auto broadcast_selection(compositor_state& state) -> void {
    for (const auto& session : state.clients) {
        if (session->closed) {
            continue;
        }
        if (!state.clipboard) {
            static_cast<void>(session->display.send_selection(0));
            static_cast<void>(session->connection.flush());
            continue;
        }
        if (session->index == state.clipboard->client) {
            continue;
        }
        auto offer = session->display.create_data_offer(
            state.clipboard->client, state.clipboard->source, state.clipboard->mime_types,
            state.clipboard->actions);
        if (!offer) {
            continue;
        }
        static_cast<void>(session->display.send_selection(*offer));
        static_cast<void>(session->connection.flush());
    }
}

auto broadcast_primary(compositor_state& state) -> void {
    for (const auto& session : state.clients) {
        if (session->closed) {
            continue;
        }
        if (!state.primary) {
            static_cast<void>(session->display.send_primary_selection(0));
            static_cast<void>(session->connection.flush());
            continue;
        }
        if (session->index == state.primary->client) {
            continue;
        }
        auto offer = session->display.create_primary_offer(
            state.primary->client, state.primary->source, state.primary->mime_types);
        if (!offer) {
            continue;
        }
        static_cast<void>(session->display.send_primary_selection(*offer));
        static_cast<void>(session->connection.flush());
    }
}

auto cancel_primary(compositor_state& state) -> void {
    if (!state.primary) {
        return;
    }
    const primary_source source = std::move(*state.primary);
    state.primary.reset();
    auto* client = find_client(state, source.client);
    if (client != nullptr && !client->closed) {
        static_cast<void>(client->display.send_primary_source_cancelled(source.source));
        static_cast<void>(client->connection.flush());
    }
}

auto cancel_clipboard(compositor_state& state) -> void {
    if (!state.clipboard) {
        return;
    }
    const clipboard_source source = std::move(*state.clipboard);
    state.clipboard.reset();
    auto* client = find_client(state, source.client);
    if (client != nullptr && !client->closed) {
        static_cast<void>(client->display.send_data_source_cancelled(source.source));
        static_cast<void>(client->connection.flush());
    }
}

auto on_data_source(void* context, const wayland::data_source_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (event.source == 0) {
        if (state.clipboard && state.clipboard->client == session.index) {
            state.clipboard.reset();
            broadcast_selection(state);
        }
        return;
    }
    if (state.clipboard &&
        (state.clipboard->client != session.index || state.clipboard->source != event.source)) {
        cancel_clipboard(state);
    }
    state.clipboard = clipboard_source{
        .client = session.index,
        .source = event.source,
        .actions = event.actions,
        .mime_types = std::vector<std::string>{event.mime_types.begin(), event.mime_types.end()},
    };
    broadcast_selection(state);
}

auto on_primary_source(void* context, const wayland::primary_source_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (event.source == 0) {
        if (state.primary && state.primary->client == session.index) {
            state.primary.reset();
            broadcast_primary(state);
        }
        return;
    }
    if (state.primary &&
        (state.primary->client != session.index || state.primary->source != event.source)) {
        cancel_primary(state);
    }
    state.primary = primary_source{
        .client = session.index,
        .source = event.source,
        .mime_types = std::vector<std::string>{event.mime_types.begin(), event.mime_types.end()},
    };
    broadcast_primary(state);
}

auto on_primary_source_destroyed(void* context, wayland::object_id source) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (state.primary && state.primary->client == session.index &&
        state.primary->source == source) {
        state.primary.reset();
        broadcast_primary(state);
    }
}

auto on_primary_offer_receive(void* context, const wayland::primary_offer_receive_event& event)
    -> void {
    auto& session = *static_cast<client_session*>(context);
    auto* source = find_client(*session.compositor, event.source_client);
    if (source == nullptr || source->closed) {
        return;
    }
    static_cast<void>(
        source->display.send_primary_source_send(event.source_object, event.mime_type, event.fd));
}

auto on_data_source_destroyed(void* context, wayland::object_id source) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (state.clipboard && state.clipboard->client == session.index &&
        state.clipboard->source == source) {
        state.clipboard.reset();
        broadcast_selection(state);
    }
    if (state.drag && state.drag->client == session.index && state.drag->source == source) {
        end_drag(state);
    }
}

auto on_data_offer_receive(void* context, const wayland::data_offer_receive_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto* source = find_client(*session.compositor, event.source_client);
    if (source == nullptr || source->closed) {
        return;
    }
    static_cast<void>(
        source->display.send_data_source_send(event.source_object, event.mime_type, event.fd));
}

auto send_drag_leave(compositor_state& state) -> void {
    if (!state.drag || state.drag->focus_surface == 0) {
        return;
    }
    auto* client = find_client(state, static_cast<pwm::u32>(state.drag->focus_surface >> 32U));
    if (client != nullptr && !client->closed) {
        static_cast<void>(client->display.send_data_device_leave());
        client->display.destroy_data_offer(state.drag->focus_offer);
        static_cast<void>(client->connection.flush());
    }
    state.drag->focus_surface = 0;
    state.drag->focus_offer = 0;
}

auto end_drag(compositor_state& state) -> void {
    send_drag_leave(state);
    state.drag.reset();
}

auto cancel_drag(compositor_state& state) -> void {
    if (!state.drag) {
        return;
    }
    auto* source = find_client(state, state.drag->client);
    if (source != nullptr && !source->closed && !state.drag->dropped) {
        static_cast<void>(source->display.send_data_source_cancelled(state.drag->source));
        static_cast<void>(source->connection.flush());
    }
    end_drag(state);
}

auto update_drag_focus(compositor_state& state) -> void {
    if (!state.drag) {
        return;
    }
    const pwm::u64 focus = state.scene->hit_test(state.cursor_x, state.cursor_y).value_or(0);
    if (focus == state.drag->focus_surface) {
        return;
    }
    send_drag_leave(state);
    if (focus == 0) {
        return;
    }
    auto* client = find_client(state, static_cast<pwm::u32>(focus >> 32U));
    const auto bounds = state.scene->surface_bounds(focus);
    if (client == nullptr || client->closed || !bounds) {
        return;
    }
    auto offer = client->display.create_data_offer(state.drag->client, state.drag->source,
                                                   state.drag->mime_types, state.drag->actions);
    if (!offer) {
        return;
    }
    state.drag->focus_surface = focus;
    state.drag->focus_offer = *offer;
    static_cast<void>(client->display.send_data_offer_event(*offer));
    static_cast<void>(client->display.send_data_device_enter(
        client->display.next_serial(), static_cast<wayland::object_id>(focus),
        state.cursor_x - bounds->x, state.cursor_y - bounds->y, *offer));
    static_cast<void>(client->connection.flush());
}

auto motion_drag(compositor_state& state, pwm::u32 time_ms) -> void {
    if (!state.drag || state.drag->focus_surface == 0) {
        return;
    }
    auto* client = find_client(state, static_cast<pwm::u32>(state.drag->focus_surface >> 32U));
    const auto bounds = state.scene->surface_bounds(state.drag->focus_surface);
    if (client == nullptr || client->closed || !bounds) {
        return;
    }
    static_cast<void>(client->display.send_data_device_motion(time_ms, state.cursor_x - bounds->x,
                                                              state.cursor_y - bounds->y));
    static_cast<void>(client->connection.flush());
}

auto drop_drag(compositor_state& state) -> void {
    if (!state.drag) {
        return;
    }
    if (state.drag->focus_surface == 0) {
        cancel_drag(state);
        return;
    }
    auto* target = find_client(state, static_cast<pwm::u32>(state.drag->focus_surface >> 32U));
    auto* source = find_client(state, state.drag->client);
    if (target != nullptr && !target->closed) {
        static_cast<void>(target->display.send_data_device_drop());
        static_cast<void>(target->connection.flush());
    }
    if (source != nullptr && !source->closed) {
        static_cast<void>(source->display.send_data_source_dnd_drop_performed(state.drag->source));
        static_cast<void>(source->connection.flush());
    }
    state.drag->dropped = true;
    state.drag->focus_surface = 0;
    state.drag->focus_offer = 0;
}

auto on_data_drag(void* context, const wayland::data_drag_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    cancel_drag(state);
    const auto mime_types = session.display.data_source_mime_types(event.source);
    state.drag = drag_source{
        .client = session.index,
        .source = event.source,
        .actions = session.display.data_source_actions(event.source),
        .mime_types = std::vector<std::string>{mime_types.begin(), mime_types.end()},
    };
}

auto on_data_offer_actions(void* context, const wayland::data_offer_actions_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (!state.drag || state.drag->source != event.source_object) {
        return;
    }
    state.drag->action = event.action;
    auto* source = find_client(state, event.source_client);
    if (source != nullptr && !source->closed && event.action != 0) {
        static_cast<void>(
            source->display.send_data_source_action(event.source_object, event.action));
        static_cast<void>(source->connection.flush());
    }
}

auto on_data_offer_finished(void* context, const wayland::data_offer_finished_event& event)
    -> void {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (!state.drag || state.drag->source != event.source_object) {
        return;
    }
    auto* source = find_client(state, event.source_client);
    if (source != nullptr && !source->closed) {
        if (state.drag->action != 0) {
            static_cast<void>(
                source->display.send_data_source_action(event.source_object, state.drag->action));
        }
        static_cast<void>(source->display.send_data_source_dnd_finished(event.source_object));
        static_cast<void>(source->connection.flush());
    }
    end_drag(state);
}

auto on_data_offer_accept(void* context, const wayland::data_offer_accept_event& event) -> void {
    auto& session = *static_cast<client_session*>(context);
    auto* source = find_client(*session.compositor, event.source_client);
    if (source == nullptr || source->closed || event.mime_type.empty()) {
        return;
    }
    static_cast<void>(
        source->display.send_data_source_target(event.source_object, event.mime_type));
    static_cast<void>(source->connection.flush());
}

auto close_client(client_session& session) -> void {
    if (session.closed) {
        return;
    }
    if (session.compositor->clipboard && session.compositor->clipboard->client == session.index) {
        session.compositor->clipboard.reset();
        broadcast_selection(*session.compositor);
    }
    session.closed = true;
    static_cast<void>(session.compositor->loop->remove(session.connection.fd()));
    session.connection.disconnect();
}

auto client_session::run() -> pwm::task<void> {
    while (!closed) {
        co_await std::suspend_always{};
        if (closed) {
            co_return;
        }
        if (auto received = connection.receive_available(); !received) {
            std::println(stderr, "client {} receive error: {}", index, received.error().message);
            close_client(*this);
            co_return;
        }
        if (auto dispatched = connection.dispatch_available(); !dispatched) {
            std::println(stderr, "client {} dispatch error: {}", index, dispatched.error().message);
            close_client(*this);
            co_return;
        }
        if (auto flushed = connection.flush(); !flushed) {
            std::println(stderr, "client {} flush error: {} (system={})", index,
                         flushed.error().message, flushed.error().system_error);
            close_client(*this);
            co_return;
        }
        if (connection.closed()) {
            close_client(*this);
        }
    }
}

auto on_client(void* context, event::poll_event) -> void {
    auto& session = *static_cast<client_session*>(context);
    session.loop.resume();
}

auto place_subsurface(client_session& session, wayland::object_id surface,
                      wayland::object_id parent, pwm::i32 x, pwm::i32 y) -> void {
    const pwm::u64 parent_key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(parent);
    const pwm::u64 child_key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(surface);
    const auto parent_bounds = session.compositor->scene->surface_bounds(parent_key);
    const auto child_bounds = session.compositor->scene->surface_bounds(child_key);
    if (!parent_bounds || !child_bounds) {
        return;
    }
    base::recti bounds = *child_bounds;
    bounds.x = parent_bounds->x + x;
    bounds.y = parent_bounds->y + y;
    static_cast<void>(session.compositor->scene->set_surface_bounds(child_key, bounds));
}

auto fit_parent_bounds(client_session& session, wayland::object_id parent) -> void {
    const pwm::u64 parent_key =
        (static_cast<pwm::u64>(session.index) << 32U) | static_cast<pwm::u64>(parent);
    const auto bounds = session.compositor->scene->surface_bounds(parent_key);
    if (!bounds) {
        return;
    }
    pwm::i32 min_x = 0;
    pwm::i32 min_y = 0;
    for (const auto& child : session.display.all_subsurfaces()) {
        if (child.parent != parent) {
            continue;
        }
        min_x = std::min(min_x, child.x);
        min_y = std::min(min_y, child.y);
    }
    pwm::i32 shift_x = bounds->x + min_x < 0 ? -(bounds->x + min_x) : 0;
    pwm::i32 shift_y = bounds->y + min_y < 0 ? -(bounds->y + min_y) : 0;
    if (shift_x == 0 && shift_y == 0) {
        return;
    }
    base::recti shifted = *bounds;
    shifted.x += shift_x;
    shifted.y += shift_y;
    static_cast<void>(session.compositor->scene->set_surface_bounds(parent_key, shifted));
    for (const auto& child : session.display.all_subsurfaces()) {
        if (child.parent == parent) {
            place_subsurface(session, child.surface, child.parent, child.x, child.y);
        }
    }
}

auto on_subsurface_position(void* context, wayland::object_id surface, wayland::object_id parent,
                            pwm::i32 x, pwm::i32 y) -> void {
    auto& session = *static_cast<client_session*>(context);
    place_subsurface(session, surface, parent, x, y);
    fit_parent_bounds(session, parent);
}

auto accept_client(compositor_state& state) -> void {
    auto accepted = state.listener->accept();
    if (!accepted) {
        return;
    }
    auto session =
        std::make_unique<client_session>(state, state.next_client++, std::move(*accepted));
    if (auto started = session->display.start(); !started) {
        std::println(stderr, "display start failed: {}", started.error().message);
        return;
    }
    session->display.set_keyboard_keymap(state.keyboard_keymap);
    session->display.set_dma_buf_device(state.dma_buf_device);
    session->display.configure_outputs(state.output_descriptors);
    session->display.advertise_core(state.output->mode.width_px(), state.output->mode.height_px(),
                                    state.output->mode.refresh_hz());
    for (pwm::usize index = 1; index < state.output_descriptors.size(); ++index) {
        session->display.add_global("wl_output", 4);
    }
    session->advertised_outputs = static_cast<pwm::u32>(state.output_descriptors.size());
    for (const auto& global : session->display.globals()) {
        if (global.interface == "wl_output") {
            session->output_global_names.push_back(global.name);
        }
    }
    session->display.set_surface_commit_callback(on_client_commit, session.get());
    session->display.set_presentation_feedback_callback(on_presentation_feedback, session.get());
    session->display.set_toplevel_interaction_callback(on_toplevel_interaction, session.get());
    session->display.set_session_lock_callback(on_session_lock, session.get());
    session->display.set_activation_callback(on_activation, session.get());
    session->display.set_subsurface_order_callback(on_subsurface_order, session.get());
    session->display.set_viewport_source_callback(on_viewport_source, session.get());
    session->display.set_capture_pixels_callback(on_capture_pixels, session.get());
    session->display.set_pointer_warp_callback(on_pointer_warp, session.get());
    session->display.set_cursor_callback(on_cursor, session.get());
    session->display.set_subsurface_position_callback(on_subsurface_position, session.get());
    session->display.set_defer_frame_callbacks(true);
    session->display.set_data_source_callback(on_data_source, session.get());
    session->display.set_data_source_destroyed_callback(on_data_source_destroyed, session.get());
    session->display.set_data_offer_receive_callback(on_data_offer_receive, session.get());
    session->display.set_data_offer_accept_callback(on_data_offer_accept, session.get());
    session->display.set_primary_source_callback(on_primary_source, session.get());
    session->display.set_primary_source_destroyed_callback(on_primary_source_destroyed,
                                                           session.get());
    session->display.set_primary_offer_receive_callback(on_primary_offer_receive, session.get());
    session->display.set_data_drag_callback(on_data_drag, session.get());
    session->display.set_data_offer_actions_callback(on_data_offer_actions, session.get());
    session->display.set_data_offer_finished_callback(on_data_offer_finished, session.get());
    if (auto added = state.loop->add(session->connection.fd(), event::poll_event::readable,
                                     on_client, session.get());
        !added) {
        return;
    }
    session->loop = session->run();
    session->loop.resume();
    std::println("client {} connected", session->index);
    state.clients.push_back(std::move(session));
}

auto on_listener(void* context, event::poll_event) -> void {
    accept_client(*static_cast<compositor_state*>(context));
}

auto find_client(compositor_state& state, pwm::u32 index) -> client_session* {
    for (const auto& session : state.clients) {
        if (session->index == index) {
            return session.get();
        }
    }
    return nullptr;
}

struct input_device_access {
    seat::session* session = nullptr;
    std::vector<seat::seat_device> devices;
};

auto open_input_device(void* context, const char* path) -> pwm::handle_t {
    auto& access = *static_cast<input_device_access*>(context);
    if (access.session == nullptr) {
        return -1;
    }
    auto device = access.session->open_device(path);
    if (!device) {
        return -1;
    }
    const pwm::handle_t fd = device->fd();
    access.devices.push_back(std::move(*device));
    return fd;
}

auto close_input_device(void* context, pwm::handle_t fd) -> void {
    auto& access = *static_cast<input_device_access*>(context);
    auto iterator =
        std::find_if(access.devices.begin(), access.devices.end(),
                     [fd](const seat::seat_device& device) { return device.fd() == fd; });
    if (iterator != access.devices.end()) {
        iterator->destroy();
        access.devices.erase(iterator);
    }
}

auto dump_region(compositor_state& state, const output_runtime& runtime, const std::string& path,
                 pwm::u32 max_width, pwm::u32 max_height) -> void {
    const vk::dma_buf_image& image = runtime.images[runtime.last_presented].value();
    const pwm::u32 width = std::min(image.width_px(), max_width);
    const pwm::u32 height = std::min(image.height_px(), max_height);
    const pwm::usize size = static_cast<pwm::usize>(image.pitch_bytes()) * image.height_px();
    dma_buf_sync sync{};
    sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
    static_cast<void>(::ioctl(image.fd(), DMA_BUF_IOCTL_SYNC, &sync));
    void* mapping = ::mmap(nullptr, size, PROT_READ, MAP_SHARED, image.fd(), 0);
    if (mapping == MAP_FAILED) {
        std::println(stderr, "screenshot mmap failed");
        return;
    }
    std::ofstream file{path, std::ios::binary};
    if (!file) {
        ::munmap(mapping, size);
        std::println(stderr, "screenshot open failed");
        return;
    }
    file << "P6\n" << width << " " << height << "\n255\n";
    const auto* bytes = static_cast<const pwm::u8*>(mapping);
    std::vector<char> row(static_cast<pwm::usize>(width) * 3);
    const bool rgba = image.pixel_format() == vk::dma_buf_pixel_format::rgba8888;
    for (pwm::u32 y = 0; y < height; ++y) {
        const pwm::u8* source = bytes + static_cast<pwm::usize>(y) * image.pitch_bytes();
        for (pwm::u32 x = 0; x < width; ++x) {
            row[x * 3] = static_cast<char>(source[x * 4 + (rgba ? 0 : 2)]);
            row[x * 3 + 1] = static_cast<char>(source[x * 4 + 1]);
            row[x * 3 + 2] = static_cast<char>(source[x * 4 + (rgba ? 2 : 0)]);
        }
        file.write(row.data(), static_cast<std::streamsize>(row.size()));
    }
    ::munmap(mapping, size);
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    static_cast<void>(::ioctl(image.fd(), DMA_BUF_IOCTL_SYNC, &sync));
    std::println("screenshot written to {}", path);
}

auto on_capture_pixels(void* context, wayland::object_id buffer, pwm::u32 width, pwm::u32 height)
    -> bool {
    auto& session = *static_cast<client_session*>(context);
    auto& state = *session.compositor;
    if (state.output_runtimes.empty()) {
        return false;
    }
    const auto& runtime = *state.output_runtimes.front();
    const vk::dma_buf_image& image = runtime.images[runtime.last_presented].value();
    auto destination = session.display.buffer_pixels_writable(buffer);
    if (!destination || destination->empty()) {
        return false;
    }
    const pwm::u32 stride = session.display.buffer_stride(buffer);
    if (stride == 0) {
        return false;
    }
    const pwm::usize size = static_cast<pwm::usize>(image.pitch_bytes()) * image.height_px();
    dma_buf_sync sync{};
    sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
    static_cast<void>(::ioctl(image.fd(), DMA_BUF_IOCTL_SYNC, &sync));
    void* mapping = ::mmap(nullptr, size, PROT_READ, MAP_SHARED, image.fd(), 0);
    if (mapping == MAP_FAILED) {
        return false;
    }
    const auto* bytes = static_cast<const pwm::u8*>(mapping);
    const bool rgba = image.pixel_format() == vk::dma_buf_pixel_format::rgba8888;
    for (pwm::u32 y = 0; y < height; ++y) {
        const pwm::u32 source_y = height == 0 ? 0 : y * image.height_px() / height;
        for (pwm::u32 x = 0; x < width; ++x) {
            const pwm::u32 source_x = width == 0 ? 0 : x * image.width_px() / width;
            const pwm::usize source_index =
                static_cast<pwm::usize>(source_y) * image.pitch_bytes() +
                static_cast<pwm::usize>(source_x) * 4U;
            const pwm::usize target_index =
                static_cast<pwm::usize>(y) * stride + static_cast<pwm::usize>(x) * 4U;
            if (source_index + 4U > size || target_index + 4U > destination->size()) {
                continue;
            }
            (*destination)[target_index] = static_cast<std::byte>(bytes[source_index]);
            (*destination)[target_index + 1U] = static_cast<std::byte>(bytes[source_index + 1U]);
            (*destination)[target_index + 2U] = static_cast<std::byte>(bytes[source_index + 2U]);
            (*destination)[target_index + 3U] = std::byte{0xff};
            if (!rgba) {
                std::swap((*destination)[target_index], (*destination)[target_index + 2U]);
            }
        }
    }
    ::munmap(mapping, size);
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    static_cast<void>(::ioctl(image.fd(), DMA_BUF_IOCTL_SYNC, &sync));
    return true;
}

auto dump_frame(compositor_state& state) -> void {
    if (state.screenshot_path.empty() || state.output_runtimes.empty()) {
        return;
    }
    std::string path = state.screenshot_path;
    if (state.screenshot_sequence) {
        const auto dot = path.find_last_of('.');
        const std::string suffix = "-" + std::to_string(state.screenshot_counter++);
        path.insert(dot == std::string::npos ? path.size() : dot, suffix);
    }
    dump_region(state, *state.output_runtimes.front(), path,
                state.output_runtimes.front()->target.mode.width_px(),
                state.output_runtimes.front()->target.mode.height_px());
}

auto launch_terminal(const compositor_state& state) -> void {
    const char* configured = std::getenv("POWERWM_TERMINAL");
    const std::string terminal = configured != nullptr ? configured : "alacritty";
    const char* command = std::getenv("POWERWM_TERMINAL_COMMAND");
    static_cast<void>(::setenv("WAYLAND_DISPLAY", state.socket_path.c_str(), 1));
    if (std::getenv("XDG_RUNTIME_DIR") == nullptr) {
        static_cast<void>(::setenv("XDG_RUNTIME_DIR", "/tmp/powerwm-xdg", 1));
    }
    static_cast<void>(::setenv("WINIT_UNIX_BACKEND", "wayland", 1));

    std::vector<std::string> arguments{terminal};
    if (command != nullptr && command[0] != '\0') {
        arguments.insert(arguments.end(), {"-e", "sh", "-c", command});
    } else {
        arguments.insert(arguments.end(), {"-e", "zsh"});
    }
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (std::string& argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    pid_t pid = -1;
    if (::posix_spawnp(&pid, terminal.c_str(), nullptr, nullptr, argv.data(), environ) != 0) {
        std::println(stderr, "failed to launch terminal {}", terminal);
        return;
    }
    std::println("launched terminal {} pid={}", terminal, pid);
}

auto is_tablet_event(input::input_event_type type) -> bool {
    using input::input_event_type;
    switch (type) {
    case input_event_type::tablet_proximity_in:
    case input_event_type::tablet_proximity_out:
    case input_event_type::tablet_axis:
    case input_event_type::tablet_tip:
    case input_event_type::tablet_button:
        return true;
    default:
        return false;
    }
}

auto is_gesture_event(input::input_event_type type) -> bool {
    using input::input_event_type;
    switch (type) {
    case input_event_type::gesture_swipe_begin:
    case input_event_type::gesture_swipe_update:
    case input_event_type::gesture_swipe_end:
    case input_event_type::gesture_pinch_begin:
    case input_event_type::gesture_pinch_update:
    case input_event_type::gesture_pinch_end:
    case input_event_type::gesture_hold_begin:
    case input_event_type::gesture_hold_end:
        return true;
    default:
        return false;
    }
}

auto gesture_kind_of(input::input_event_type type) -> wayland::gesture_kind {
    using input::input_event_type;
    switch (type) {
    case input_event_type::gesture_pinch_begin:
    case input_event_type::gesture_pinch_update:
    case input_event_type::gesture_pinch_end:
        return wayland::gesture_kind::pinch;
    case input_event_type::gesture_hold_begin:
    case input_event_type::gesture_hold_end:
        return wayland::gesture_kind::hold;
    default:
        return wayland::gesture_kind::swipe;
    }
}

auto on_input_event(void* context, event::poll_event) -> void {
    auto& state = *static_cast<compositor_state*>(context);
    if (auto dispatched = state.input->dispatch(); !dispatched) {
        std::println(stderr, "input error: {}", dispatched.error().message);
        return;
    }
    while (auto input_event = state.input->next_event()) {
        state.last_input = std::chrono::steady_clock::now();
        if (input_event->type == input::input_event_type::keyboard_key) {
            if (state.xkb_state_ != nullptr) {
                const xkb_keycode_t keycode = static_cast<xkb_keycode_t>(input_event->key_code + 8);
                xkb_state_update_key(state.xkb_state_, keycode,
                                     input_event->pressed ? XKB_KEY_DOWN : XKB_KEY_UP);
                const pwm::u32 depressed =
                    xkb_state_serialize_mods(state.xkb_state_, XKB_STATE_MODS_DEPRESSED);
                const pwm::u32 latched =
                    xkb_state_serialize_mods(state.xkb_state_, XKB_STATE_MODS_LATCHED);
                const pwm::u32 locked =
                    xkb_state_serialize_mods(state.xkb_state_, XKB_STATE_MODS_LOCKED);
                const pwm::u32 group =
                    xkb_state_serialize_layout(state.xkb_state_, XKB_STATE_LAYOUT_EFFECTIVE);
                const pwm::u32 signature =
                    depressed | (latched << 8U) | (locked << 16U) | (group << 24U);
                if (std::getenv("POWERWM_DEBUG_INPUT") != nullptr) {
                    const xkb_keysym_t symbol =
                        xkb_state_key_get_one_sym(state.xkb_state_, keycode);
                    char name[64]{};
                    xkb_keysym_get_name(symbol, name, sizeof(name));
                    std::println("key symbol={}", name);
                }
                if (signature != state.modifiers_signature) {
                    state.modifiers_signature = signature;
                    for (const auto& session : state.clients) {
                        if (session->closed) {
                            continue;
                        }
                        static_cast<void>(session->display.send_keyboard_modifiers(
                            depressed, latched, locked, group));
                        static_cast<void>(session->connection.flush());
                    }
                }
            }
            const bool super_key = input_event->key_code == 125 || input_event->key_code == 126 ||
                                   input_event->key_code == 133 || input_event->key_code == 134;
            if (super_key) {
                state.super_pressed = input_event->pressed;
            }
            if (std::getenv("POWERWM_DEBUG_INPUT") != nullptr) {
                std::println("key code={} pressed={} super={}", input_event->key_code,
                             input_event->pressed, state.super_pressed);
            }
            const bool enter_key = input_event->key_code == 28 || input_event->key_code == 36;
            const bool menu_key = input_event->key_code == 50 || input_event->key_code == 58;
            const bool f11_key = input_event->key_code == 87 || input_event->key_code == 95;
            const bool f12_key = input_event->key_code == 88 || input_event->key_code == 96;
            if (input_event->pressed && ((state.super_pressed && enter_key) || f11_key)) {
                launch_terminal(state);
            }
            if (input_event->pressed && ((state.super_pressed && menu_key) || f12_key)) {
                std::println("exit requested via shortcut");
                state.running = false;
            }
            const bool modifier_key = input_event->key_code == 29 || input_event->key_code == 42 ||
                                      input_event->key_code == 54 || input_event->key_code == 56 ||
                                      input_event->key_code == 100 ||
                                      input_event->key_code == 125 ||
                                      input_event->key_code == 126 ||
                                      input_event->key_code == 133 || input_event->key_code == 134;
            const auto repeat_now = std::chrono::steady_clock::now();
            if (input_event->pressed && !modifier_key) {
                const bool held = std::any_of(state.repeat_keys.begin(), state.repeat_keys.end(),
                                              [&](compositor_state::repeat_key const& key) {
                                                  return key.code == input_event->key_code;
                                              });
                if (!held) {
                    state.repeat_keys.push_back(
                        {.code = input_event->key_code,
                         .next = repeat_now + std::chrono::milliseconds{500}});
                }
            } else if (!input_event->pressed) {
                std::erase_if(state.repeat_keys, [&](compositor_state::repeat_key const& key) {
                    return key.code == input_event->key_code;
                });
            }
            for (const auto& session : state.clients) {
                if (session->closed) {
                    continue;
                }
                static_cast<void>(session->display.send_keyboard_key(
                    input_event->time_ms, input_event->key_code, input_event->pressed));
                static_cast<void>(session->connection.flush());
            }
            continue;
        }
        if (input_event->type == input::input_event_type::pointer_motion) {
            if (std::getenv("POWERWM_DEBUG_INPUT") != nullptr) {
                std::println("motion dx={} dy={} cursor=({},{})", input_event->dx, input_event->dy,
                             state.cursor_x, state.cursor_y);
            }
            std::optional<bool> constraint;
            if (state.pointer_focus != 0) {
                auto* focused =
                    find_client(state, static_cast<pwm::u32>(state.pointer_focus >> 32U));
                if (focused != nullptr) {
                    constraint = focused->display.pointer_constraint(
                        static_cast<wayland::object_id>(state.pointer_focus));
                    static_cast<void>(focused->display.send_relative_motion(
                        0, input_event->time_ms, input_event->dx, input_event->dy, input_event->dx,
                        input_event->dy));
                    static_cast<void>(focused->connection.flush());
                }
            }
            if (!constraint || !*constraint) {
                state.cursor_x =
                    std::clamp(state.cursor_x + input_event->dx, 0.0,
                               static_cast<pwm::f64>(state.output->mode.width_px() - 1));
                state.cursor_y =
                    std::clamp(state.cursor_y + input_event->dy, 0.0,
                               static_cast<pwm::f64>(state.output->mode.height_px() - 1));
                if (constraint && !*constraint && state.pointer_focus != 0) {
                    if (const auto bounds = state.scene->surface_bounds(state.pointer_focus);
                        bounds) {
                        state.cursor_x =
                            std::clamp(state.cursor_x, static_cast<pwm::f64>(bounds->x),
                                       static_cast<pwm::f64>(bounds->right() - 1));
                        state.cursor_y =
                            std::clamp(state.cursor_y, static_cast<pwm::f64>(bounds->y),
                                       static_cast<pwm::f64>(bounds->bottom() - 1));
                    }
                }
                state.scene->move_cursor(state.cursor_x, state.cursor_y);
            }
            if (state.interaction) {
                const pwm::u64 interaction_key =
                    (static_cast<pwm::u64>(state.interaction->client) << 32U) |
                    static_cast<pwm::u64>(state.interaction->surface);
                if (auto bounds = state.scene->surface_bounds(interaction_key); bounds) {
                    const pwm::i32 dx =
                        static_cast<pwm::i32>(state.cursor_x - state.interaction->last_x);
                    const pwm::i32 dy =
                        static_cast<pwm::i32>(state.cursor_y - state.interaction->last_y);
                    if (!state.interaction->resize) {
                        bounds->x += dx;
                        bounds->y += dy;
                    } else {
                        constexpr pwm::u32 left = 4;
                        constexpr pwm::u32 right = 8;
                        constexpr pwm::u32 top = 1;
                        constexpr pwm::u32 bottom = 2;
                        if ((state.interaction->edges & left) != 0) {
                            bounds->x += dx;
                            bounds->width -= dx;
                        }
                        if ((state.interaction->edges & right) != 0) {
                            bounds->width += dx;
                        }
                        if ((state.interaction->edges & top) != 0) {
                            bounds->y += dy;
                            bounds->height -= dy;
                        }
                        if ((state.interaction->edges & bottom) != 0) {
                            bounds->height += dy;
                        }
                        bounds->width = std::max(64, bounds->width);
                        bounds->height = std::max(64, bounds->height);
                    }
                    static_cast<void>(state.scene->set_surface_bounds(interaction_key, *bounds));
                }
                state.interaction->last_x = state.cursor_x;
                state.interaction->last_y = state.cursor_y;
            }
            update_drag_focus(state);
            motion_drag(state, input_event->time_ms);
            const auto hit = state.scene->hit_test(state.cursor_x, state.cursor_y);
            const pwm::u64 next_focus = hit.value_or(0);
            if (next_focus != state.pointer_focus) {
                if (state.pointer_focus != 0) {
                    auto* old_client =
                        find_client(state, static_cast<pwm::u32>(state.pointer_focus >> 32U));
                    if (old_client != nullptr) {
                        static_cast<void>(old_client->display.send_pointer_leave(
                            static_cast<wayland::object_id>(state.pointer_focus)));
                        static_cast<void>(old_client->connection.flush());
                    }
                }
                state.pointer_focus = next_focus;
                if (next_focus != 0) {
                    auto* client = find_client(state, static_cast<pwm::u32>(next_focus >> 32U));
                    const auto bounds = state.scene->surface_bounds(next_focus);
                    if (client != nullptr && bounds) {
                        static_cast<void>(client->display.send_pointer_enter(
                            static_cast<wayland::object_id>(next_focus), state.cursor_x - bounds->x,
                            state.cursor_y - bounds->y));
                        static_cast<void>(client->connection.flush());
                    }
                }
            }
            if (state.pointer_focus != 0) {
                auto* client =
                    find_client(state, static_cast<pwm::u32>(state.pointer_focus >> 32U));
                const auto bounds = state.scene->surface_bounds(state.pointer_focus);
                if (client != nullptr && bounds) {
                    static_cast<void>(client->display.send_pointer_motion(
                        input_event->time_ms, state.cursor_x - bounds->x,
                        state.cursor_y - bounds->y));
                    static_cast<void>(client->display.send_pointer_frame());
                    static_cast<void>(client->connection.flush());
                }
            }
        } else if (input_event->type == input::input_event_type::pointer_button &&
                   (state.pointer_focus != 0 || state.interaction)) {
            if (!input_event->pressed && state.interaction) {
                state.interaction.reset();
            }
            if (input_event->pressed) {
                for (const auto& session : state.clients) {
                    if (session->closed) {
                        continue;
                    }
                    const bool owns_focus =
                        static_cast<pwm::u32>(state.pointer_focus >> 32U) == session->index;
                    session->display.dismiss_grabbed_popups(
                        owns_focus ? static_cast<wayland::object_id>(state.pointer_focus) : 0);
                    static_cast<void>(session->connection.flush());
                }
            }
            if (state.drag && !input_event->pressed) {
                drop_drag(state);
            }
            auto* client = find_client(state, static_cast<pwm::u32>(state.pointer_focus >> 32U));
            if (client != nullptr) {
                static_cast<void>(client->display.send_pointer_button(
                    input_event->time_ms, input_event->button, input_event->pressed));
                static_cast<void>(client->display.send_pointer_frame());
                static_cast<void>(client->connection.flush());
            }
        } else if (input_event->type == input::input_event_type::pointer_axis &&
                   state.pointer_focus != 0) {
            auto* client = find_client(state, static_cast<pwm::u32>(state.pointer_focus >> 32U));
            if (client != nullptr) {
                static_cast<void>(client->display.send_pointer_axis(
                    input_event->time_ms, input_event->axis, input_event->axis_value));
                static_cast<void>(client->display.send_pointer_frame());
                static_cast<void>(client->connection.flush());
            }
        } else if (input_event->type == input::input_event_type::touch_down) {
            const auto hit = state.scene->hit_test(input_event->x, input_event->y);
            if (hit && input_event->touch_slot < state.touch_focus.size()) {
                state.touch_focus[input_event->touch_slot] = *hit;
                auto* client = find_client(state, static_cast<pwm::u32>(*hit >> 32U));
                const auto bounds = state.scene->surface_bounds(*hit);
                if (client != nullptr && bounds) {
                    static_cast<void>(client->display.send_touch_down(
                        static_cast<wayland::object_id>(*hit), input_event->time_ms,
                        static_cast<pwm::i32>(input_event->touch_slot), input_event->x - bounds->x,
                        input_event->y - bounds->y));
                    static_cast<void>(client->display.send_touch_frame());
                    static_cast<void>(client->connection.flush());
                }
            }
        } else if (input_event->type == input::input_event_type::touch_motion &&
                   input_event->touch_slot < state.touch_focus.size()) {
            const pwm::u64 focus = state.touch_focus[input_event->touch_slot];
            if (focus != 0) {
                auto* client = find_client(state, static_cast<pwm::u32>(focus >> 32U));
                const auto bounds = state.scene->surface_bounds(focus);
                if (client != nullptr && bounds) {
                    static_cast<void>(client->display.send_touch_motion(
                        input_event->time_ms, static_cast<pwm::i32>(input_event->touch_slot),
                        input_event->x - bounds->x, input_event->y - bounds->y));
                    static_cast<void>(client->display.send_touch_frame());
                    static_cast<void>(client->connection.flush());
                }
            }
        } else if (is_tablet_event(input_event->type)) {
            using input::input_event_type;
            if (input_event->type == input_event_type::tablet_proximity_in) {
                state.tablet_focus = state.pointer_focus;
            }
            if (state.tablet_focus != 0) {
                auto* client = find_client(state, static_cast<pwm::u32>(state.tablet_focus >> 32U));
                const auto surface =
                    static_cast<wayland::object_id>(state.tablet_focus & 0xffffffffULL);
                const auto tool = client != nullptr ? client->display.first_tablet_tool() : 0;
                if (client != nullptr && !client->closed && tool != 0) {
                    switch (input_event->type) {
                    case input_event_type::tablet_proximity_in:
                        static_cast<void>(client->display.send_tablet_proximity_in(
                            tool, state.tablet_serial++, 0, surface));
                        break;
                    case input_event_type::tablet_proximity_out:
                        static_cast<void>(client->display.send_tablet_proximity_out(tool));
                        state.tablet_focus = 0;
                        break;
                    case input_event_type::tablet_axis: {
                        pwm::f64 x = input_event->x;
                        pwm::f64 y = input_event->y;
                        if (const auto bounds = state.scene->surface_bounds(state.tablet_focus);
                            bounds) {
                            x -= static_cast<pwm::f64>(bounds->x);
                            y -= static_cast<pwm::f64>(bounds->y);
                        }
                        static_cast<void>(client->display.send_tablet_motion(tool, x, y));
                        if (input_event->pressure != 0) {
                            static_cast<void>(
                                client->display.send_tablet_pressure(tool, input_event->pressure));
                        }
                        break;
                    }
                    case input_event_type::tablet_tip:
                        if (input_event->pressed) {
                            static_cast<void>(
                                client->display.send_tablet_down(tool, state.tablet_serial++));
                        } else {
                            static_cast<void>(client->display.send_tablet_up(tool));
                        }
                        break;
                    default:
                        static_cast<void>(client->display.send_tablet_button(
                            tool, state.tablet_serial++, input_event->button,
                            input_event->pressed));
                        break;
                    }
                    static_cast<void>(
                        client->display.send_tablet_frame(tool, input_event->time_ms));
                    static_cast<void>(client->connection.flush());
                }
            }
        } else if (is_gesture_event(input_event->type) && state.pointer_focus != 0) {
            using input::input_event_type;
            auto* client = find_client(state, static_cast<pwm::u32>(state.pointer_focus >> 32U));
            const auto surface =
                static_cast<wayland::object_id>(state.pointer_focus & 0xffffffffULL);
            if (client != nullptr && !client->closed) {
                const auto kind = gesture_kind_of(input_event->type);
                switch (input_event->type) {
                case input_event_type::gesture_swipe_begin:
                case input_event_type::gesture_pinch_begin:
                case input_event_type::gesture_hold_begin:
                    static_cast<void>(client->display.send_gesture_begin(
                        kind, state.gesture_serial++, input_event->time_ms, surface,
                        input_event->fingers));
                    break;
                case input_event_type::gesture_swipe_update:
                case input_event_type::gesture_pinch_update:
                    static_cast<void>(client->display.send_gesture_update(
                        kind, input_event->time_ms, input_event->dx, input_event->dy,
                        input_event->scale, input_event->rotation));
                    break;
                default:
                    static_cast<void>(client->display.send_gesture_end(kind, state.gesture_serial++,
                                                                       input_event->time_ms,
                                                                       input_event->cancelled));
                    break;
                }
                static_cast<void>(client->connection.flush());
            }
        } else if (input_event->type == input::input_event_type::touch_up &&
                   input_event->touch_slot < state.touch_focus.size()) {
            const pwm::u64 focus = state.touch_focus[input_event->touch_slot];
            state.touch_focus[input_event->touch_slot] = 0;
            if (focus != 0) {
                auto* client = find_client(state, static_cast<pwm::u32>(focus >> 32U));
                if (client != nullptr) {
                    static_cast<void>(client->display.send_touch_up(
                        input_event->time_ms, static_cast<pwm::i32>(input_event->touch_slot)));
                    static_cast<void>(client->display.send_touch_frame());
                    static_cast<void>(client->connection.flush());
                }
            }
        }
    }
}

auto require_value(pwm::result<void>&& value) -> void {
    if (!value) {
        std::println(stderr, "error: {} (system={})", value.error().message,
                     value.error().system_error);
        std::exit(EXIT_FAILURE);
    }
}

template <typename T>
auto require_value(pwm::result<T>&& value) -> T {
    if (!value) {
        std::println(stderr, "error: {} (system={})", value.error().message,
                     value.error().system_error);
        std::exit(EXIT_FAILURE);
    }
    return std::move(*value);
}

auto load_spirv(const std::string& path) -> pwm::result<std::vector<std::byte>> {
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file) {
        return std::unexpected(pwm::make_error(pwm::error_code::io, "cannot open SPIR-V file"));
    }
    const std::streamsize size = file.tellg();
    if (size <= 0) {
        return std::unexpected(pwm::make_error(pwm::error_code::io, "empty SPIR-V file"));
    }
    std::vector<std::byte> data(static_cast<pwm::usize>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(data.data()), size);
    if (!file) {
        return std::unexpected(pwm::make_error(pwm::error_code::io, "cannot read SPIR-V file"));
    }
    return data;
}

auto find_first_card_device() -> std::string {
    std::error_code error;
    std::filesystem::directory_iterator iterator{"/dev/dri", error};
    if (error) {
        return {};
    }
    for (const auto& entry : iterator) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with("card")) {
            return entry.path().string();
        }
    }
    return {};
}

struct drm_runtime {
    pwm::raii<seat::session> session;
    pwm::raii<seat::seat_device> seat_device;
    pwm::raii<drm::device> device;
    bool has_seat = false;
};

auto open_drm_runtime() -> drm_runtime {
    auto session = seat::session::create();
    if (session) {
        auto session_handle = pwm::raii{std::move(*session)};
        const std::string card = find_first_card_device();
        if (!card.empty()) {
            auto seat_device = session_handle->open_device(card);
            if (seat_device) {
                const pwm::handle_t fd = seat_device->fd();
                auto device = pwm::raii{drm::device::create_borrowed(fd)};
                return drm_runtime{
                    .session = std::move(session_handle),
                    .seat_device = pwm::raii{std::move(*seat_device)},
                    .device = std::move(device),
                    .has_seat = true,
                };
            }
        }
        std::println(stderr, "warning: libseat device open failed; using direct DRM");
    } else {
        std::println(stderr, "warning: libseat unavailable; using direct DRM");
    }

    auto device = pwm::raii{require_value(drm::device::open_first_available())};
    return drm_runtime{
        .session = {},
        .seat_device = {},
        .device = std::move(device),
        .has_seat = false,
    };
}

auto wait_until_enabled(seat::session& session) -> void {
    for (pwm::i32 attempt = 0; attempt < 50 && !session.is_enabled(); ++attempt) {
        require_value(session.dispatch(100));
    }
    if (!session.is_enabled()) {
        pwm::terminate_with_message("seat did not become enabled");
    }
}

auto enable_atomic_features(drm::device& device, bool acquire_master) -> void {
    if (acquire_master && !device.is_master()) {
        require_value(device.set_master());
    }
    require_value(device.set_atomic_enabled(true));
    require_value(device.set_universal_planes_enabled(true));
}

auto lookup_output_properties(drm::device& device, const drm::output_target& output)
    -> output_properties {
    auto crtc_properties = pwm::raii{device.get_crtc_properties(output.crtc_id)};
    auto connector_properties = pwm::raii{device.get_connector_properties(output.connector_id)};
    auto plane_properties = pwm::raii{device.get_plane_properties(output.plane_id)};

    if (!crtc_properties->valid() || !connector_properties->valid() || !plane_properties->valid()) {
        pwm::terminate_with_message("failed to query DRM properties");
    }

    return {
        .crtc = drm::lookup_property_ids<drm::prop::id::crtc>(device, crtc_properties.value()),
        .connector = drm::lookup_property_ids<drm::prop::id::connector>(
            device, connector_properties.value()),
        .plane = drm::lookup_property_ids<drm::prop::id::plane>(device, plane_properties.value()),
    };
}

auto add_required_property(drm::atomic_request& request, pwm::u32 object_id, pwm::u32 property_id,
                           pwm::u64 value) -> void {
    if (request.add_property(object_id, property_id, value) < 0) {
        pwm::terminate_with_message("drmModeAtomicAddProperty failed");
    }
}

auto drm_format_for(vk::dma_buf_pixel_format format) -> pwm::u32 {
    return format == vk::dma_buf_pixel_format::rgba8888 ? drm::format_abgr8888
                                                        : drm::format_xrgb8888;
}

auto add_output_properties(const output_runtime& runtime,
                           const drm::dma_buf_framebuffer& framebuffer,
                           drm::atomic_request& request) -> void {
    const auto& output = runtime.target;
    const auto& ids = runtime.ids;
    add_required_property(request, output.crtc_id, ids.crtc.active, 1);
    add_required_property(request, output.crtc_id, ids.crtc.mode_id, runtime.blob->id());
    add_required_property(request, output.connector_id, ids.connector.crtc_id, output.crtc_id);

    add_required_property(request, output.plane_id, ids.plane.crtc_id, output.crtc_id);
    add_required_property(request, output.plane_id, ids.plane.fb_id, framebuffer.id());
    add_required_property(request, output.plane_id, ids.plane.crtc_x, 0);
    add_required_property(request, output.plane_id, ids.plane.crtc_y, 0);
    add_required_property(request, output.plane_id, ids.plane.crtc_w, output.mode.width_px());
    add_required_property(request, output.plane_id, ids.plane.crtc_h, output.mode.height_px());
    add_required_property(request, output.plane_id, ids.plane.src_x, 0);
    add_required_property(request, output.plane_id, ids.plane.src_y, 0);
    add_required_property(request, output.plane_id, ids.plane.src_w, output.mode.width_px() << 16);
    add_required_property(request, output.plane_id, ids.plane.src_h, output.mode.height_px() << 16);
}

auto present_frame(compositor_state& state, output_runtime& runtime, pwm::u32 index)
    -> pwm::result<bool> {
    auto request = drm::atomic_request::create();
    if (!request) {
        return std::unexpected(request.error());
    }
    auto owned_request = pwm::raii{std::move(*request)};
    add_output_properties(runtime, *runtime.framebuffer_ptrs[index], owned_request.value());

    pwm::u32 flags = drm::atomic_page_flip_event | drm::atomic_nonblock;
    if (runtime.allow_modeset) {
        flags |= drm::atomic_allow_modeset;
    }
    auto committed = state.device->commit_atomic(owned_request.value(), flags);
    if (!committed) {
        if (committed.error().system_error == EBUSY) {
            return false;
        }
        return std::unexpected(committed.error());
    }
    runtime.allow_modeset = false;
    runtime.waiting = true;
    runtime.last_presented = index;
    runtime.waiting_ticks = 0;
    return true;
}

auto render_next_frame(compositor_state& state, output_runtime& runtime, pwm::u32 index)
    -> pwm::result<void> {
    return state.renderer->render(runtime.image_ptrs[index]->native_handle(),
                                  runtime.target.mode.width_px(), runtime.target.mode.height_px(),
                                  state.scene->scene_graph().root(), state.scene->textures(), {},
                                  {.red = 0.03F, .green = 0.04F, .blue = 0.06F, .alpha = 1.0F});
}

auto build_output_descriptors(const std::vector<drm::output_target>& targets)
    -> std::vector<wayland::output_descriptor> {
    std::vector<wayland::output_descriptor> descriptors;
    pwm::i32 x = 0;
    for (pwm::usize index = 0; index < targets.size(); ++index) {
        const auto& target = targets[index];
        descriptors.push_back(wayland::output_descriptor{
            .x = x,
            .y = 0,
            .width = target.mode.width_px(),
            .height = target.mode.height_px(),
            .refresh_hz = target.mode.refresh_hz(),
            .scale = 1,
            .name = "powerwm-" + std::to_string(index),
            .description = "powerwm DRM output",
        });
        x += static_cast<pwm::i32>(target.mode.width_px());
    }
    return descriptors;
}

auto rebuild_output_runtimes(compositor_state& state,
                             const std::vector<drm::output_target>& targets) -> bool {
    if (state.vulkan_device == nullptr) {
        return false;
    }
    std::vector<std::unique_ptr<output_runtime>> runtimes;
    pwm::i32 viewport_x = 0;
    for (const auto& target : targets) {
        if (state.connector_filter && target.connector_id != *state.connector_filter) {
            continue;
        }
        auto runtime = std::make_unique<output_runtime>();
        runtime->target = target;
        runtime->viewport_x = viewport_x;
        viewport_x += static_cast<pwm::i32>(target.mode.width_px());
        runtime->ids = lookup_output_properties(*state.device, target);
        auto blob = state.device->create_property_blob(target.mode.bytes());
        if (!blob) {
            return false;
        }
        runtime->blob = pwm::raii{std::move(*blob)};
        for (pwm::u32 index = 0; index < buffer_count; ++index) {
            auto image = vk::create_dma_buf_image(*state.vulkan_device, target.mode.width_px(),
                                                  target.mode.height_px());
            if (!image) {
                return false;
            }
            runtime->images[index] = pwm::raii{std::move(*image)};
            const auto& created = runtime->images[index].value();
            auto framebuffer = state.device->create_framebuffer_from_dma_buf(
                created.fd(), created.width_px(), created.height_px(), created.pitch_bytes(),
                drm_format_for(created.pixel_format()), created.modifier());
            if (!framebuffer) {
                return false;
            }
            runtime->framebuffers[index] = pwm::raii{std::move(*framebuffer)};
            runtime->framebuffer_ptrs[index] = &runtime->framebuffers[index].value();
            runtime->image_ptrs[index] = &created;
        }
        runtimes.push_back(std::move(runtime));
    }
    state.output_runtimes = std::move(runtimes);
    state.output = &state.output_runtimes.front()->target;
    return true;
}

auto flush_frame_callbacks(compositor_state& state) -> void {
    for (const auto& session : state.clients) {
        if (session->closed) {
            continue;
        }
        static_cast<void>(session->display.flush_frame_callbacks());
        static_cast<void>(session->display.flush_buffer_releases());
        static_cast<void>(session->connection.flush());
    }
}

auto flush_presentation_feedback(compositor_state& state) -> void {
    if (state.pending_presentations.empty()) {
        return;
    }
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now).count();
    const auto nanoseconds =
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count() % 1000000000;
    for (const pending_feedback& pending : state.pending_presentations) {
        for (const auto& session : state.clients) {
            if (session->index == pending.client && !session->closed) {
                static_cast<void>(session->display.send_presentation_feedback(
                    pending.feedback, static_cast<pwm::u32>(seconds),
                    static_cast<pwm::u32>(nanoseconds), 16666667));
                static_cast<void>(session->connection.flush());
                break;
            }
        }
    }
    state.pending_presentations.clear();
}

auto on_page_flip(void* context) -> void {
    auto& state = *static_cast<compositor_state*>(context);
    if (std::getenv("POWERWM_DEBUG_FRAMES") != nullptr) {
        std::println("page_flip frame={}", state.frame);
    }
    if (!state.flip_capture_dir.empty() && !state.output_runtimes.empty() &&
        (state.flip_capture_limit == 0 || state.flip_capture_counter < state.flip_capture_limit)) {
        const output_runtime& runtime = *state.output_runtimes.front();
        std::string name = state.flip_capture_dir + "/flip-" +
                           std::to_string(state.flip_capture_counter) + "-buf" +
                           std::to_string(runtime.last_presented) + ".ppm";
        dump_region(state, runtime, name, 720, 200);
        std::println("flip_capture={} buffer={}", state.flip_capture_counter,
                     runtime.last_presented);
        ++state.flip_capture_counter;
    }
    for (const auto& runtime : state.output_runtimes) {
        runtime->waiting = false;
        runtime->waiting_ticks = 0;
    }
    flush_frame_callbacks(state);
    flush_presentation_feedback(state);
}

auto on_drm_event(void* context, event::poll_event) -> void {
    auto& state = *static_cast<compositor_state*>(context);
    auto handled = state.device->handle_events(on_page_flip, &state);
    if (!handled) {
        std::println(stderr, "drm error: {}", handled.error().message);
        state.running = false;
    }
}

auto reset_after_session_change(compositor_state& state, bool enabled) -> void {
    state.session_enabled = enabled;
    for (const auto& runtime : state.output_runtimes) {
        runtime->waiting = false;
        runtime->waiting_ticks = 0;
        if (enabled) {
            runtime->allow_modeset = true;
        }
    }
    state.commit_attempts = 0;
}

auto on_timer(void* context, event::poll_event) -> void {
    auto& state = *static_cast<compositor_state*>(context);
    std::erase_if(state.clients,
                  [](const std::unique_ptr<client_session>& session) { return session->closed; });
    auto expirations = state.timer->read_expirations();
    if (!expirations) {
        std::println(stderr, "timer error: {}", expirations.error().message);
        state.running = false;
        return;
    }

    if (state.session != nullptr) {
        auto dispatched = state.session->dispatch(0);
        if (!dispatched) {
            std::println(stderr, "seat error: {}", dispatched.error().message);
            state.running = false;
            return;
        }
        const bool enabled = state.session->is_enabled();
        if (enabled != state.session_enabled) {
            reset_after_session_change(state, enabled);
            std::println("seat enabled={}", enabled);
        }
    }

    const auto idle_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - state.last_input)
                             .count();
    for (const auto& session : state.clients) {
        if (!session->closed) {
            static_cast<void>(session->display.update_idle(static_cast<pwm::u64>(idle_ms)));
        }
    }

    if (state.has_deadline && std::chrono::steady_clock::now() >= state.deadline) {
        std::println("timeout reached; exiting");
        state.running = false;
        return;
    }
    if (exit_requested != 0) {
        state.running = false;
        return;
    }
    if (terminal_requested != 0) {
        terminal_requested = 0;
        launch_terminal(state);
    }
    if (screenshot_requested != 0) {
        screenshot_requested = 0;
        dump_frame(state);
    }
    const auto repeat_now = std::chrono::steady_clock::now();
    for (auto& key : state.repeat_keys) {
        if (repeat_now < key.next) {
            continue;
        }
        key.next = repeat_now + std::chrono::milliseconds{33};
        if (std::getenv("POWERWM_DEBUG_INPUT") != nullptr) {
            std::println("repeat key={}", key.code);
        }
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(repeat_now.time_since_epoch())
                .count();
        for (const auto& session : state.clients) {
            if (session->closed) {
                continue;
            }
            static_cast<void>(
                session->display.send_keyboard_key(static_cast<pwm::u32>(elapsed), key.code, true));
            static_cast<void>(session->connection.flush());
        }
    }
    if (!state.session_enabled) {
        return;
    }
    ++state.hotplug_check_ticks;
    if (state.hotplug_check_ticks >= 600) {
        state.hotplug_check_ticks = 0;
        if (auto current = state.device->find_outputs(); current) {
            if (current->size() != state.output_runtimes.size()) {
                const pwm::u32 previous = static_cast<pwm::u32>(state.output_runtimes.size());
                if (rebuild_output_runtimes(state, *current)) {
                    auto descriptors = build_output_descriptors(*current);
                    state.output_descriptors = descriptors;
                    for (const auto& session : state.clients) {
                        if (session->closed) {
                            continue;
                        }
                        session->display.set_keyboard_keymap(state.keyboard_keymap);
                        session->display.set_dma_buf_device(state.dma_buf_device);
                        session->display.configure_outputs(state.output_descriptors);
                        while (session->output_global_names.size() < descriptors.size()) {
                            const pwm::u32 name = session->display.add_global("wl_output", 4);
                            static_cast<void>(session->display.announce_global(name));
                            session->output_global_names.push_back(name);
                            ++session->advertised_outputs;
                        }
                        while (session->output_global_names.size() > descriptors.size()) {
                            const pwm::u32 name = session->output_global_names.back();
                            session->output_global_names.pop_back();
                            static_cast<void>(session->display.withdraw_global(name));
                            if (session->advertised_outputs > 0) {
                                --session->advertised_outputs;
                            }
                        }
                        static_cast<void>(session->connection.flush());
                    }
                    std::println("hotplug applied: outputs {} -> {}", previous,
                                 state.output_runtimes.size());
                } else {
                    std::println(stderr, "hotplug rebuild failed");
                }
            }
        }
    }
    bool any_waiting = false;
    for (const auto& runtime : state.output_runtimes) {
        if (!runtime->waiting) {
            continue;
        }
        any_waiting = true;
        ++runtime->waiting_ticks;
        if (runtime->waiting_ticks > 60) {
            std::println(stderr, "page flip timed out");
            state.running = false;
        }
    }
    if (any_waiting) {
        return;
    }
    if (state.frame_count != 0 && state.frame >= state.frame_count) {
        state.running = false;
        return;
    }

    bool rendered_any = false;
    pwm::result<void> rendered{};
    for (const auto& runtime : state.output_runtimes) {
        const pwm::u32 index = runtime->next_buffer;
        rendered = render_next_frame(state, *runtime, index);
        if (!rendered) {
            break;
        }
        auto presented = present_frame(state, *runtime, index);
        if (std::getenv("POWERWM_DEBUG_FRAMES") != nullptr) {
            std::println("frame={} index={} presented={}", state.frame, index,
                         presented ? (*presented ? "yes" : "retry") : "error");
        }
        if (!presented) {
            std::println(stderr, "present error: {} (system={})", presented.error().message,
                         presented.error().system_error);
            runtime->allow_modeset = true;
            continue;
        }
        if (!*presented) {
            continue;
        }
        runtime->next_buffer = (index + 1) % buffer_count;
        rendered_any = true;
    }
    if (!rendered) {
        ++state.commit_attempts;
        for (const auto& runtime : state.output_runtimes) {
            runtime->waiting = false;
            runtime->allow_modeset = true;
        }
        if (state.session != nullptr) {
            auto dispatched = state.session->dispatch(0);
            if (!dispatched) {
                std::println(stderr, "seat error: {}", dispatched.error().message);
                state.running = false;
                return;
            }
            if (!state.session->is_enabled()) {
                reset_after_session_change(state, false);
                return;
            }
        }
        if (state.commit_attempts > 120) {
            std::println(stderr, "present error: {} (system={})", rendered.error().message,
                         rendered.error().system_error);
            state.running = false;
        }
        return;
    }
    if (!rendered_any) {
        return;
    }
    state.commit_attempts = 0;
    ++state.frame;
}

auto parse_frame_count(int argc, char** argv) -> std::optional<pwm::u32> {
    if (argc == 1) {
        return 0;
    }
    if (argc > 3) {
        return std::nullopt;
    }
    const std::string_view text{argv[1]};
    pwm::u32 value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

auto run_loop(compositor_state& state) -> pwm::result<void> {
    event::event_loop loop;
    if (auto added =
            loop.add(state.device->fd(), event::poll_event::readable, on_drm_event, &state);
        !added) {
        return std::unexpected(added.error());
    }
    if (auto added = loop.add(state.timer->fd(), event::poll_event::readable, on_timer, &state);
        !added) {
        return std::unexpected(added.error());
    }
    if (state.listener != nullptr) {
        if (auto added =
                loop.add(state.listener->fd(), event::poll_event::readable, on_listener, &state);
            !added) {
            return std::unexpected(added.error());
        }
    }
    if (state.input != nullptr) {
        if (auto added =
                loop.add(state.input->fd(), event::poll_event::readable, on_input_event, &state);
            !added) {
            return std::unexpected(added.error());
        }
    }
    if (auto armed = state.timer->arm_ms(16); !armed) {
        return std::unexpected(armed.error());
    }
    state.loop = &loop;
    while (state.running) {
        auto dispatched = loop.run_once(100);
        if (!dispatched) {
            return std::unexpected(dispatched.error());
        }
    }
    return {};
}

struct vulkan_runtime {
    pwm::raii<vk::instance> instance;
    pwm::raii<vk::device> device;
    std::array<pwm::raii<vk::dma_buf_image>, buffer_count> images;
    pwm::raii<render::scene_renderer> renderer;
};

auto create_vulkan_runtime(vulkan_runtime& runtime, pwm::u32 width_px, pwm::u32 height_px) -> void {
    const vk::application_info application{
        .name = "powerwm_wayland_kms_compositor",
        .version = 1,
        .engine_name = "powerwm",
        .engine_version = 1,
        .api_version = 0,
    };
    runtime.instance = pwm::raii{require_value(vk::instance::create(application))};
    runtime.device = pwm::raii{require_value(vk::device::create(runtime.instance.value()))};
    if (!runtime.device->supports_dma_buf()) {
        pwm::terminate_with_message("Vulkan DMA-BUF export is unavailable");
    }

    for (pwm::u32 index = 0; index < buffer_count; ++index) {
        runtime.images[index] = pwm::raii{
            require_value(vk::create_dma_buf_image(runtime.device.value(), width_px, height_px))};
        if (runtime.images[index]->pixel_format() != runtime.images[0]->pixel_format()) {
            pwm::terminate_with_message("DMA-BUF pixel formats are inconsistent");
        }
    }

    auto vertex = require_value(load_spirv(std::string{POWERWM_SHADER_DIR} + "/scene.vert.spv"));
    auto fragment = require_value(load_spirv(std::string{POWERWM_SHADER_DIR} + "/scene.frag.spv"));
    const render::target_format format =
        runtime.images[0]->pixel_format() == vk::dma_buf_pixel_format::rgba8888
            ? render::target_format::rgba8
            : render::target_format::bgra8;
    runtime.renderer = pwm::raii{require_value(render::scene_renderer::create(
        runtime.device.value(), format, std::span<const std::byte>{vertex},
        std::span<const std::byte>{fragment}))};
}

}

int main(int argc, char** argv) {
    const auto frame_count = parse_frame_count(argc, argv);
    if (!frame_count) {
        std::println(stderr, "usage: powerwm_wayland_kms_compositor [frame-count] [socket-path]\n"
                             "       omit frame-count or pass 0 to run until Super+M");
        return EXIT_FAILURE;
    }

    std::signal(SIGUSR1, on_control_signal);
    std::signal(SIGUSR2, on_control_signal);
    std::signal(SIGWINCH, on_control_signal);
    const std::string socket_path = argc >= 3 ? argv[2] : "/tmp/powerwm-kms-wayland.sock";
    auto runtime = open_drm_runtime();
    auto& device = runtime.device.value();
    seat::session* session = runtime.has_seat ? &runtime.session.value() : nullptr;
    if (session != nullptr) {
        wait_until_enabled(*session);
    }
    enable_atomic_features(device, session == nullptr);

    auto outputs = require_value(device.find_outputs());
    if (const char* selected = std::getenv("POWERWM_OUTPUT_CONNECTOR"); selected != nullptr) {
        pwm::u32 connector_id = 0;
        const std::string_view text{selected};
        const auto [end, error] =
            std::from_chars(text.data(), text.data() + text.size(), connector_id);
        if (error != std::errc{} || end != text.data() + text.size()) {
            pwm::terminate_with_message("POWERWM_OUTPUT_CONNECTOR is invalid");
        }
        std::erase_if(outputs, [connector_id](const drm::output_target& target) {
            return target.connector_id != connector_id;
        });
        if (outputs.empty()) {
            pwm::terminate_with_message("POWERWM_OUTPUT_CONNECTOR did not match an output");
        }
    }
    std::optional<pwm::u32> connector_filter;
    if (const char* selected = std::getenv("POWERWM_OUTPUT_CONNECTOR"); selected != nullptr) {
        pwm::u32 connector_id = 0;
        const std::string_view text{selected};
        static_cast<void>(std::from_chars(text.data(), text.data() + text.size(), connector_id));
        connector_filter = connector_id;
    }
    for (const auto& target : outputs) {
        std::println("output connector={} crtc={} {}x{}@{}", target.connector_id, target.crtc_id,
                     target.mode.width_px(), target.mode.height_px(), target.mode.refresh_hz());
    }
    const drm::output_target output = outputs.front();

    vulkan_runtime graphics{};
    create_vulkan_runtime(graphics, output.mode.width_px(), output.mode.height_px());

    input_device_access device_access{.session = session};
    auto input_result = session != nullptr
                            ? input::context::create("seat0", {.open = open_input_device,
                                                               .close = close_input_device,
                                                               .context = &device_access})
                            : input::context::create("seat0");
    pwm::raii<input::context> input_context;
    if (input_result) {
        input_context = pwm::raii{std::move(*input_result)};
        std::println("input: libinput ready");
    } else {
        std::println(stderr, "warning: libinput unavailable; keyboard shortcuts are disabled");
    }

    wayland::surface_scene surface_scene{graphics.device.value(), output.mode.width_px(),
                                         output.mode.height_px()};
    surface_scene.move_cursor(static_cast<pwm::f64>(output.mode.width_px()) / 2.0,
                              static_cast<pwm::f64>(output.mode.height_px()) / 2.0);
    auto listener = pwm::raii{require_value(transport::listener::create(socket_path))};
    auto timer = pwm::raii{require_value(event::timer_fd::create())};

    const char* layout = std::getenv("XKB_DEFAULT_LAYOUT");
    const char* variant = std::getenv("XKB_DEFAULT_VARIANT");
    const char* options = std::getenv("XKB_DEFAULT_OPTIONS");
    xkb_rule_names rules{};
    rules.rules = "evdev";
    rules.model = "pc105";
    rules.layout = layout != nullptr ? layout : "us";
    rules.variant = variant != nullptr ? variant : "";
    rules.options = options != nullptr ? options : "";
    xkb_context* built_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    xkb_keymap* built_keymap = nullptr;
    xkb_state* built_state = nullptr;
    std::string built_keymap_text;
    if (built_context != nullptr) {
        built_keymap =
            xkb_keymap_new_from_names(built_context, &rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
        if (built_keymap != nullptr) {
            char* serialized = xkb_keymap_get_as_string(built_keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
            if (serialized != nullptr) {
                built_keymap_text = serialized;
                std::free(serialized);
            }
            built_state = xkb_state_new(built_keymap);
        }
    }

    std::vector<wayland::output_descriptor> output_descriptors;
    pwm::i32 output_x = 0;
    for (pwm::usize index = 0; index < outputs.size(); ++index) {
        const auto& target = outputs[index];
        output_descriptors.push_back(wayland::output_descriptor{
            .x = output_x,
            .y = 0,
            .width = target.mode.width_px(),
            .height = target.mode.height_px(),
            .refresh_hz = target.mode.refresh_hz(),
            .scale = 1,
            .name = "powerwm-" + std::to_string(index),
            .description = "powerwm DRM output",
        });
        output_x += static_cast<pwm::i32>(target.mode.width_px());
    }

    std::vector<std::unique_ptr<output_runtime>> output_runtimes;
    pwm::i32 viewport_x = 0;
    for (const auto& target : outputs) {
        auto output_runtime_entry = std::make_unique<output_runtime>();
        output_runtime_entry->target = target;
        output_runtime_entry->viewport_x = viewport_x;
        viewport_x += static_cast<pwm::i32>(target.mode.width_px());
        output_runtime_entry->ids = lookup_output_properties(device, target);
        output_runtime_entry->blob =
            pwm::raii{require_value(device.create_property_blob(target.mode.bytes()))};
        for (pwm::u32 index = 0; index < buffer_count; ++index) {
            output_runtime_entry->images[index] = pwm::raii{require_value(vk::create_dma_buf_image(
                graphics.device.value(), target.mode.width_px(), target.mode.height_px()))};
            const auto& image = output_runtime_entry->images[index].value();
            output_runtime_entry->framebuffers[index] =
                pwm::raii{require_value(device.create_framebuffer_from_dma_buf(
                    image.fd(), image.width_px(), image.height_px(), image.pitch_bytes(),
                    drm_format_for(image.pixel_format()), image.modifier()))};
            output_runtime_entry->framebuffer_ptrs[index] =
                &output_runtime_entry->framebuffers[index].value();
            output_runtime_entry->image_ptrs[index] = &image;
        }
        output_runtimes.push_back(std::move(output_runtime_entry));
    }

    compositor_state state{};
    state.device = &device;
    state.vulkan_device = &graphics.device.value();
    state.output_descriptors = std::move(output_descriptors);
    state.session = session;
    state.output_runtimes = std::move(output_runtimes);
    state.output = &state.output_runtimes.front()->target;
    state.renderer = &graphics.renderer.value();
    state.scene = &surface_scene;
    state.listener = &listener.value();
    state.input = input_context.is_owned() ? &input_context.value() : nullptr;
    state.timer = &timer.value();
    state.session_enabled = session == nullptr || session->is_enabled();
    state.frame_count = *frame_count;
    state.socket_path = socket_path;
    struct stat device_stat{};
    if (::fstat(device.fd(), &device_stat) == 0) {
        std::memcpy(state.dma_buf_device.data(), &device_stat.st_rdev,
                    std::min(sizeof(device_stat.st_rdev), state.dma_buf_device.size()));
    }
    state.connector_filter = connector_filter;
    state.keyboard_keymap = std::move(built_keymap_text);
    state.xkb_context_ = built_context;
    state.xkb_keymap_ = built_keymap;
    state.xkb_state_ = built_state;
    if (state.xkb_state_ == nullptr) {
        std::println(stderr, "warning: xkb keymap unavailable");
    }
    if (const char* flip_dir = std::getenv("POWERWM_FLIP_CAPTURE_DIR"); flip_dir != nullptr) {
        state.flip_capture_dir = flip_dir;
        std::filesystem::create_directories(state.flip_capture_dir);
        if (const char* limit = std::getenv("POWERWM_FLIP_CAPTURE_LIMIT"); limit != nullptr) {
            pwm::u32 value = 0;
            const std::string_view text{limit};
            static_cast<void>(std::from_chars(text.data(), text.data() + text.size(), value));
            state.flip_capture_limit = value;
        }
    }
    if (const char* shot = std::getenv("POWERWM_SCREENSHOT_PATH"); shot != nullptr) {
        state.screenshot_path = shot;
        state.screenshot_sequence = std::getenv("POWERWM_SCREENSHOT_SEQUENCE") != nullptr;
    }
    if (const char* raw_timeout = std::getenv("POWERWM_TIMEOUT_SECONDS"); raw_timeout != nullptr) {
        pwm::u32 seconds = 0;
        const std::string_view text{raw_timeout};
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), seconds);
        if (error == std::errc{} && end == text.data() + text.size() && seconds > 0) {
            state.deadline = std::chrono::steady_clock::now() + std::chrono::seconds{seconds};
            state.has_deadline = true;
            std::println("timeout enabled: {} seconds", seconds);
        } else {
            pwm::terminate_with_message("POWERWM_TIMEOUT_SECONDS is invalid");
        }
    }
    state.cursor_x = static_cast<pwm::f64>(output.mode.width_px()) / 2.0;
    state.cursor_y = static_cast<pwm::f64>(output.mode.height_px()) / 2.0;

    if (std::getenv("POWERWM_TERMINAL_ON_START") != nullptr) {
        launch_terminal(state);
    }
    require_value(run_loop(state));
    std::println("presented {} frames", state.frame);
    if (state.xkb_state_ != nullptr) {
        xkb_state_unref(state.xkb_state_);
        xkb_keymap_unref(state.xkb_keymap_);
        xkb_context_unref(state.xkb_context_);
    }

    if (session == nullptr && device.is_master()) {
        require_value(device.drop_master());
    }
    return EXIT_SUCCESS;
}
