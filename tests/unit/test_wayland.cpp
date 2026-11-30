// SPDX-License-Identifier: Apache-2.0

#include <base/result.hpp>
#include <base/types.hpp>
#include <platform/wayland/mapped_region.hpp>
#include <platform/wayland/socket.hpp>
#include <wayland/connection.hpp>
#include <wayland/display.hpp>
#include <wayland/object_table.hpp>
#include <wayland/protocol.hpp>
#include <wayland/wire.hpp>
#include <wayland/xml.hpp>

#include <array>
#include <background_effect_bindings.hpp>
#include <capture_source_bindings.hpp>
#include <chrono>
#include <color_management_bindings.hpp>
#include <color_representation_bindings.hpp>
#include <copy_capture_bindings.hpp>
#include <cstdlib>
#include <cursor_shape_bindings.hpp>
#include <data_control_bindings.hpp>
#include <explicit_sync_bindings.hpp>
#include <filesystem>
#include <foreign_toplevel_list_bindings.hpp>
#include <fractional_scale_bindings.hpp>
#include <fullscreen_shell_bindings.hpp>
#include <idle_inhibit_bindings.hpp>
#include <idle_notify_bindings.hpp>
#include <input_timestamps_bindings.hpp>
#include <keyboard_grab_bindings.hpp>
#include <keyboard_shortcuts_inhibit_bindings.hpp>
#include <layer_shell_bindings.hpp>
#include <lease_bindings.hpp>
#include <linux_dmabuf_bindings.hpp>
#include <pointer_constraints_bindings.hpp>
#include <pointer_gestures_bindings.hpp>
#include <presentation_time_bindings.hpp>
#include <primary_selection_bindings.hpp>
#include <print>
#include <relative_pointer_bindings.hpp>
#include <security_context_bindings.hpp>
#include <session_lock_bindings.hpp>
#include <session_management_bindings.hpp>
#include <span>
#include <string_view>
#include <syncobj_bindings.hpp>
#include <system_bell_bindings.hpp>
#include <tablet_bindings.hpp>
#include <text_input_bindings.hpp>
#include <thread>
#include <toplevel_drag_bindings.hpp>
#include <toplevel_icon_bindings.hpp>
#include <toplevel_tag_bindings.hpp>
#include <transient_seat_bindings.hpp>
#include <tuple>
#include <vector>
#include <viewporter_bindings.hpp>
#include <wayland_bindings.hpp>
#include <workspace_bindings.hpp>
#include <xdg_decoration_bindings.hpp>
#include <xdg_foreign_bindings.hpp>
#include <xdg_output_bindings.hpp>
#include <xdg_shell_bindings.hpp>
#include <xwayland_shell_bindings.hpp>

namespace {

namespace wayland = pwm::wayland;
namespace generated = pwm::wayland::generated;
namespace transport = pwm::platform::wayland;

using pwm::i32;
using pwm::u16;
using pwm::u32;
using wayland::object_id;

auto drain_client(transport::stream& client, std::vector<std::byte>& input,
                  std::vector<pwm::handle_t>& fds) -> bool;

struct viewport_probe {
    object_id surface = 0;
    pwm::f64 x = 0.0;
    pwm::f64 y = 0.0;
    pwm::f64 width = 0.0;
    pwm::f64 height = 0.0;
    u32 calls = 0;
};

auto probe_viewport(void* context, object_id surface, pwm::f64 x, pwm::f64 y, pwm::f64 width,
                    pwm::f64 height) -> void {
    auto& probe = *static_cast<viewport_probe*>(context);
    probe.surface = surface;
    probe.x = x;
    probe.y = y;
    probe.width = width;
    probe.height = height;
    ++probe.calls;
}

struct display_implementation {
    u32 sync_callback = 0;
    u32 registry_id = 0;

    auto request_sync(u32 callback) -> pwm::result<void> {
        sync_callback = callback;
        return {};
    }

    auto request_get_registry(u32 registry) -> pwm::result<void> {
        registry_id = registry;
        return {};
    }
};

struct wm_base_implementation {
    object_id surface_id = 0;
    object_id xdg_surface_id = 0;

    auto request_destroy() -> pwm::result<void> {
        return {};
    }

    auto request_create_positioner(object_id) -> pwm::result<void> {
        return {};
    }

    auto request_get_xdg_surface(object_id id, object_id surface) -> pwm::result<void> {
        xdg_surface_id = id;
        surface_id = surface;
        return {};
    }

    auto request_pong(u32) -> pwm::result<void> {
        return {};
    }
};

auto test_xml_parser() -> bool {
    constexpr std::string_view input = R"(<?xml version="1.0"?>
<protocol name="sample">
  <interface name="sample_object" version="3">
    <request name="do_thing" since="2">
      <arg name="value" type="uint"/>
      <arg name="name" type="string"/>
    </request>
    <event name="done">
      <arg name="result" type="int"/>
    </event>
    <enum name="error">
      <entry name="bad" value="1"/>
    </enum>
  </interface>
</protocol>)";

    auto tree = wayland::parse_xml(input);
    if (!tree) {
        return false;
    }
    auto protocol = wayland::build_protocol(*tree);
    if (!protocol || protocol->interfaces.size() != 1) {
        return false;
    }
    const auto& interface = protocol->interfaces.front();
    return interface.name == "sample_object" && interface.version == 3 &&
           interface.requests.size() == 1 && interface.requests.front().name == "do_thing" &&
           interface.requests.front().since == 2 &&
           interface.requests.front().arguments.size() == 2 && interface.events.size() == 1 &&
           interface.events.front().name == "done" && interface.enums.size() == 1 &&
           interface.enums.front().entries.front().value == 1;
}

auto test_wire_roundtrip() -> bool {
    wayland::protocol_writer writer;
    if (!writer.begin_message(7, 3)) {
        return false;
    }
    if (!writer.write_i32(-42) || !writer.write_u32(9) || !writer.write_fixed(1.5) ||
        !writer.write_string("powerwm") || !writer.write_new_id(11) || !writer.write_fd(23)) {
        return false;
    }
    const std::array<std::byte, 4> array{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    if (!writer.write_array(array)) {
        return false;
    }
    if (!writer.end_message()) {
        return false;
    }

    auto header = wayland::decode_header(writer.bytes());
    if (!header || header->object != 7 || header->opcode != 3) {
        return false;
    }

    const std::array<pwm::handle_t, 1> fds{23};
    wayland::protocol_reader reader{writer.bytes().subspan(sizeof(wayland::message_header)), fds};
    auto integer = reader.read_i32();
    auto unsigned_value = reader.read_u32();
    auto fixed = reader.read_fixed();
    auto text = reader.read_string();
    auto new_id = reader.read_new_id();
    auto fd = reader.read_fd();
    auto bytes = reader.read_array();
    if (!integer || *integer != -42 || !unsigned_value || *unsigned_value != 9 || !fixed ||
        *fixed != 1.5 || !text || *text != "powerwm" || !new_id || *new_id != 11 || !fd ||
        *fd != 23 || !bytes || bytes->size() != 4) {
        return false;
    }
    return reader.remaining() == 0;
}

auto make_request(object_id object, u16 opcode, u32 argument) -> wayland::protocol_writer {
    wayland::protocol_writer writer;
    static_cast<void>(writer.begin_message(object, opcode));
    static_cast<void>(writer.write_new_id(argument));
    static_cast<void>(writer.end_message());
    return writer;
}

auto test_generated_dispatch() -> bool {
    auto writer = make_request(1, 0, 42);
    wayland::protocol_reader sync_reader{writer.bytes().subspan(sizeof(wayland::message_header)),
                                         std::span<const pwm::handle_t>{}};
    display_implementation implementation;
    auto dispatched = generated::wl_display::dispatch(implementation, 0, sync_reader);
    if (!dispatched || implementation.sync_callback != 42) {
        return false;
    }

    auto registry_writer = make_request(1, 1, 77);
    wayland::protocol_reader registry_reader{
        registry_writer.bytes().subspan(sizeof(wayland::message_header)),
        std::span<const pwm::handle_t>{}};
    auto registry_dispatched = generated::wl_display::dispatch(implementation, 1, registry_reader);
    if (!registry_dispatched || implementation.registry_id != 77) {
        return false;
    }

    auto invalid_writer = make_request(1, 9, 88);
    wayland::protocol_reader invalid_reader{
        invalid_writer.bytes().subspan(sizeof(wayland::message_header)),
        std::span<const pwm::handle_t>{}};
    auto invalid = generated::wl_display::dispatch(implementation, 9, invalid_reader);
    return !invalid && invalid.error().code == pwm::error_code::protocol;
}

auto test_xdg_shell_dispatch() -> bool {
    wayland::protocol_writer writer;
    static_cast<void>(writer.begin_message(10, 2));
    static_cast<void>(writer.write_new_id(51));
    static_cast<void>(writer.write_object(52));
    static_cast<void>(writer.end_message());

    wayland::protocol_reader reader{writer.bytes().subspan(sizeof(wayland::message_header)),
                                    std::span<const pwm::handle_t>{}};
    wm_base_implementation implementation;
    auto dispatched = generated::xdg_wm_base::dispatch(implementation, 2, reader);
    return dispatched && implementation.xdg_surface_id == 51 && implementation.surface_id == 52;
}

auto test_object_table() -> bool {
    wayland::object_table table;
    display_implementation implementation;
    if (!wayland::add_object<display_implementation, generated::wl_display>(table, 1,
                                                                            implementation)) {
        return false;
    }
    if (table.size() != 1 || table.find(1) == nullptr || table.find(2) != nullptr) {
        return false;
    }

    auto writer = make_request(1, 0, 64);
    wayland::protocol_reader reader{writer.bytes().subspan(sizeof(wayland::message_header)),
                                    std::span<const pwm::handle_t>{}};
    auto dispatched = table.dispatch(1, 0, reader);
    if (!dispatched || implementation.sync_callback != 64) {
        return false;
    }

    wayland::protocol_reader missing_reader{std::span<const std::byte>{},
                                            std::span<const pwm::handle_t>{}};
    if (table.dispatch(2, 0, missing_reader)) {
        return false;
    }
    return table.remove(1) && table.size() == 0;
}

auto test_socket_transport() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-transport.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }

    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    display.add_global("wl_demo", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(1, 0));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(1, 0));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    const auto encoded = requests.bytes();
    auto partial = client.send(encoded.first(sizeof(wayland::message_header)), {});
    if (!partial || partial->bytes != sizeof(wayland::message_header)) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto incomplete = server.dispatch_available();
    if (!incomplete || *incomplete != 0) {
        return false;
    }

    auto sent = client.send(encoded.subspan(sizeof(wayland::message_header)), {});
    if (!sent || sent->bytes != encoded.size() - sizeof(wayland::message_header)) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched || *dispatched != 3) {
        return false;
    }
    if (!server.flush()) {
        return false;
    }

    std::array<std::byte, 4096> received{};
    std::vector<std::byte> input;
    for (pwm::i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(received, std::span<pwm::handle_t>{});
        if (!result) {
            return false;
        }
        input.insert(input.end(), received.begin(), received.begin() + result->bytes);
        if (result->would_block || result->closed || !input.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    if (input.empty()) {
        return false;
    }

    pwm::usize offset = 0;
    pwm::usize messages = 0;
    bool saw_global = false;
    bool saw_callback = false;
    bool saw_delete = false;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 2 && header->opcode == 0) {
            auto event = generated::wl_registry::event_global::decode(reader);
            if (!event || std::get<0>(event->arguments) != 1 ||
                std::get<1>(event->arguments) != "wl_demo" || std::get<2>(event->arguments) != 1) {
                return false;
            }
            saw_global = true;
        } else if ((header->object == 3 || header->object == 4) && header->opcode == 0) {
            auto event = generated::wl_callback::event_done::decode(reader);
            if (!event) {
                return false;
            }
            saw_callback = true;
        } else if (header->object == 1 && header->opcode == 1) {
            auto event = generated::wl_display::event_delete_id::decode(reader);
            if (!event) {
                return false;
            }
            saw_delete = true;
        } else {
            return false;
        }
        offset += header->size;
        ++messages;
    }
    return offset == input.size() && messages == 5 && saw_global && saw_callback && saw_delete;
}

auto test_core_objects() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-core.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 shm_global = display.add_global("wl_shm", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(compositor_global));
    static_cast<void>(requests.write_string("wl_compositor"));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(shm_global));
    static_cast<void>(requests.write_string("wl_shm"));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 0));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 1));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(100));
    static_cast<void>(requests.write_i32(100));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 1));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 2));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(100));
    static_cast<void>(requests.write_i32(100));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 3));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 0));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), {});
    if (!sent || sent->bytes != requests.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        std::println(stderr, "core receive failed");
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched) {
        std::println(stderr, "core dispatch failed: {}", dispatched.error().message);
        return false;
    }
    if (*dispatched != 11) {
        std::println(stderr, "core dispatch count {}", *dispatched);
        return false;
    }
    if (!server.flush()) {
        return false;
    }

    std::array<std::byte, 4096> received{};
    std::vector<std::byte> input;
    for (pwm::i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(received, std::span<pwm::handle_t>{});
        if (!result) {
            return false;
        }
        input.insert(input.end(), received.begin(), received.begin() + result->bytes);
        if (result->would_block || result->closed || !input.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }

    pwm::usize offset = 0;
    pwm::u32 globals = 0;
    pwm::u32 formats = 0;
    bool saw_callback = false;
    bool saw_callback_delete = false;
    bool saw_surface_delete = false;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 2 && header->opcode == 0) {
            auto event = generated::wl_registry::event_global::decode(reader);
            if (!event) {
                return false;
            }
            ++globals;
        } else if (header->object == 6 && header->opcode == 0) {
            auto event = generated::wl_shm::event_format::decode(reader);
            if (!event) {
                return false;
            }
            ++formats;
        } else if (header->object == 9 && header->opcode == 0) {
            auto event = generated::wl_callback::event_done::decode(reader);
            if (!event) {
                return false;
            }
            saw_callback = true;
        } else if (header->object == 1 && header->opcode == 1) {
            auto event = generated::wl_display::event_delete_id::decode(reader);
            if (!event) {
                return false;
            }
            if (std::get<0>(event->arguments) == 9) {
                saw_callback_delete = true;
            } else if (std::get<0>(event->arguments) == 7) {
                saw_surface_delete = true;
            }
        } else {
            return false;
        }
        offset += header->size;
    }
    return offset == input.size() && globals == 2 && formats == 2 && saw_callback &&
           saw_callback_delete && saw_surface_delete && server.objects().find(7) == nullptr;
}

auto test_xdg_shell_transport() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-xdg.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 xdg_global = display.add_global("xdg_wm_base", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(compositor_global));
    static_cast<void>(requests.write_string("wl_compositor"));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(xdg_global));
    static_cast<void>(requests.write_string("xdg_wm_base"));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.write_object(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 7));
    static_cast<void>(requests.write_i32(800));
    static_cast<void>(requests.write_i32(600));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 8));
    static_cast<void>(requests.write_i32(100));
    static_cast<void>(requests.write_i32(80));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), {});
    if (!sent || sent->bytes != requests.bytes().size()) {
        std::println(stderr, "xdg send failed");
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched || *dispatched != 9) {
        return false;
    }
    if (!server.flush()) {
        return false;
    }

    std::array<std::byte, 4096> received{};
    std::vector<std::byte> input;
    for (pwm::i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(received, std::span<pwm::handle_t>{});
        if (!result) {
            return false;
        }
        input.insert(input.end(), received.begin(), received.begin() + result->bytes);
        if (result->would_block || result->closed || !input.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }

    u32 configure_serial = 0;
    bool saw_toplevel_configure = false;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 8 && header->opcode == 0) {
            auto event = generated::xdg_toplevel::event_configure::decode(reader);
            if (!event) {
                return false;
            }
            saw_toplevel_configure = true;
        } else if (header->object == 6 && header->opcode == 0) {
            auto event = generated::xdg_surface::event_configure::decode(reader);
            if (!event) {
                return false;
            }
            configure_serial = std::get<0>(event->arguments);
        } else if (header->object == 2 && header->opcode == 0) {
            if (!generated::wl_registry::event_global::decode(reader)) {
                return false;
            }
        } else {
            return false;
        }
        offset += header->size;
    }
    if (!saw_toplevel_configure || configure_serial == 0) {
        return false;
    }
    const auto limits = display.toplevel_size_limits(8);
    if (!limits || (*limits)[0] != 100 || (*limits)[1] != 80 || (*limits)[2] != 800 ||
        (*limits)[3] != 600) {
        return false;
    }

    wayland::protocol_writer second;
    static_cast<void>(second.begin_message(6, 4));
    static_cast<void>(second.write_u32(configure_serial));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(8, 2));
    static_cast<void>(second.write_string("powerwm"));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(8, 3));
    static_cast<void>(second.write_string("powerwm.test"));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(8, 0));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(6, 0));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(7, 0));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(4, 0));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(5, 0));
    static_cast<void>(second.end_message());

    auto second_sent = client.send(second.bytes(), {});
    if (!second_sent || second_sent->bytes != second.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto second_dispatched = server.dispatch_available();
    if (!second_dispatched || *second_dispatched != 8) {
        return false;
    }
    if (!server.flush()) {
        return false;
    }

    std::vector<std::byte> deletes;
    for (pwm::i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(received, std::span<pwm::handle_t>{});
        if (!result) {
            return false;
        }
        deletes.insert(deletes.end(), received.begin(), received.begin() + result->bytes);
        if (result->would_block || result->closed || !deletes.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }

    pwm::u32 delete_count = 0;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= deletes.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{deletes}.subspan(offset));
        if (!header || header->object != 1 || header->opcode != 1) {
            return false;
        }
        const auto payload = std::span<const std::byte>{deletes}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (!generated::wl_display::event_delete_id::decode(reader)) {
            return false;
        }
        offset += header->size;
        ++delete_count;
    }
    return delete_count == 5 && server.objects().find(8) == nullptr;
}

struct commit_capture {
    object_id surface = 0;
    object_id buffer = 0;
    u32 width = 0;
    u32 height = 0;
    u32 stride = 0;
    u32 format = 0;
    std::vector<std::byte> pixels;
};

auto capture_commit(void* context, const wayland::surface_commit_event& event) -> void {
    auto& capture = *static_cast<commit_capture*>(context);
    capture.surface = event.surface;
    capture.buffer = event.buffer;
    capture.width = static_cast<u32>(event.width);
    capture.height = static_cast<u32>(event.height);
    capture.stride = static_cast<u32>(event.stride);
    capture.format = event.format;
    capture.pixels.assign(event.pixels.begin(), event.pixels.end());
}

auto test_shm_commit() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-shm.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    commit_capture capture;
    display.set_surface_commit_callback(capture_commit, &capture);
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 shm_global = display.add_global("wl_shm", 1);
    const u32 output_global = display.add_global("wl_output", 4);

    constexpr pwm::u32 width = 8;
    constexpr pwm::u32 height = 8;
    constexpr pwm::u32 stride = width * 4;
    constexpr pwm::usize pool_size = stride * height;
    auto file = transport::create_anonymous_file("powerwm-test-shm", pool_size);
    if (!file) {
        return false;
    }
    auto mapping = transport::mapped_region::create(file->fd(), 0, pool_size, true);
    if (!mapping) {
        return false;
    }
    auto pixels = mapping->writable_data();
    for (pwm::usize index = 0; index < pixels.size(); ++index) {
        pixels[index] = static_cast<std::byte>(index & 0xFFU);
    }

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(compositor_global));
    static_cast<void>(requests.write_string("wl_compositor"));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(shm_global));
    static_cast<void>(requests.write_string("wl_shm"));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(output_global));
    static_cast<void>(requests.write_string("wl_output"));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.write_fd(file->fd()));
    static_cast<void>(requests.write_i32(static_cast<i32>(pool_size)));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 0));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(static_cast<i32>(width)));
    static_cast<void>(requests.write_i32(static_cast<i32>(height)));
    static_cast<void>(requests.write_i32(static_cast<i32>(stride)));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || sent->bytes != requests.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched || *dispatched != 7 || capture.surface != 0) {
        return false;
    }

    wayland::protocol_writer commit;
    static_cast<void>(commit.begin_message(5, 1));
    static_cast<void>(commit.write_object(7));
    static_cast<void>(commit.write_i32(0));
    static_cast<void>(commit.write_i32(0));
    static_cast<void>(commit.end_message());
    static_cast<void>(commit.begin_message(5, 3));
    static_cast<void>(commit.write_new_id(8));
    static_cast<void>(commit.end_message());
    static_cast<void>(commit.begin_message(5, 6));
    static_cast<void>(commit.end_message());

    auto committed = client.send(commit.bytes(), commit.fds());
    if (!committed || committed->bytes != commit.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto commit_dispatched = server.dispatch_available();
    if (!commit_dispatched || *commit_dispatched != 3) {
        return false;
    }
    if (!server.flush()) {
        return false;
    }

    std::vector<std::byte> events;
    std::vector<pwm::handle_t> event_fds;
    if (!drain_client(client, events, event_fds)) {
        return false;
    }
    bool saw_enter = false;
    pwm::usize event_offset = 0;
    while (event_offset + sizeof(wayland::message_header) <= events.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{events}.subspan(event_offset));
        if (!header) {
            return false;
        }
        if (header->object == 5 && header->opcode == 0) {
            const auto payload = std::span<const std::byte>{events}.subspan(
                event_offset + sizeof(wayland::message_header),
                header->size - sizeof(wayland::message_header));
            wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
            auto event = generated::wl_surface::event_enter::decode(reader);
            if (!event) {
                return false;
            }
            saw_enter = std::get<0>(event->arguments) == 9;
        }
        event_offset += header->size;
    }

    return saw_enter && capture.surface == 5 && capture.buffer == 7 && capture.width == width &&
           capture.height == height && capture.stride == stride && capture.format == 0 &&
           capture.pixels.size() == pool_size && capture.pixels[0] == std::byte{0} &&
           capture.pixels[1] == std::byte{1} && capture.pixels[255] == std::byte{255};
}

auto test_output_and_seat() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-seat.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 output_global = display.add_global("wl_output", 4);
    const u32 seat_global = display.add_global("wl_seat", 2);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(output_global));
    static_cast<void>(requests.write_string("wl_output"));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(seat_global));
    static_cast<void>(requests.write_string("wl_seat"));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), {});
    if (!sent || sent->bytes != requests.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched || *dispatched != 6) {
        return false;
    }
    if (!server.flush()) {
        return false;
    }

    std::array<std::byte, 4096> received{};
    std::array<pwm::handle_t, 4> received_fds{};
    pwm::u32 received_fd_count = 0;
    std::vector<std::byte> input;
    for (pwm::i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(received, received_fds);
        if (!result) {
            return false;
        }
        received_fd_count = static_cast<pwm::u32>(result->fds);
        input.insert(input.end(), received.begin(), received.begin() + result->bytes);
        if (result->would_block || result->closed || !input.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }

    pwm::u32 output_events = 0;
    pwm::u32 seat_events = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{
            payload, std::span<const pwm::handle_t>{received_fds.data(), received_fd_count}};
        if (header->object == 3) {
            switch (header->opcode) {
            case 0:
                if (!generated::wl_output::event_geometry::decode(reader)) {
                    return false;
                }
                break;
            case 1:
                if (!generated::wl_output::event_mode::decode(reader)) {
                    return false;
                }
                break;
            case 2:
                if (!generated::wl_output::event_done::decode(reader)) {
                    return false;
                }
                break;
            case 3:
                if (!generated::wl_output::event_scale::decode(reader)) {
                    return false;
                }
                break;
            case 4:
                if (!generated::wl_output::event_name::decode(reader)) {
                    return false;
                }
                break;
            case 5:
                if (!generated::wl_output::event_description::decode(reader)) {
                    return false;
                }
                break;
            default:
                return false;
            }
            ++output_events;
        } else if (header->object == 4) {
            if (header->opcode == 0) {
                if (!generated::wl_seat::event_capabilities::decode(reader)) {
                    return false;
                }
            } else if (header->opcode == 1) {
                if (!generated::wl_seat::event_name::decode(reader)) {
                    return false;
                }
            } else {
                return false;
            }
            ++seat_events;
        } else if (header->object == 6 && header->opcode == 0) {
            auto event = generated::wl_keyboard::event_keymap::decode(reader);
            if (!event) {
                return false;
            }
            auto owned = transport::file_descriptor::adopt(std::get<1>(event->arguments));
            static_cast<void>(owned);
        } else if (header->object == 2 && header->opcode == 0) {
            if (!generated::wl_registry::event_global::decode(reader)) {
                return false;
            }
        } else {
            return false;
        }
        offset += header->size;
    }
    if (output_events != 6 || seat_events != 2 || server.objects().find(5) == nullptr ||
        server.objects().find(6) == nullptr || server.objects().find(7) == nullptr) {
        std::println(stderr, "seat phase2 output={} seat={} p={} k={} t={}", output_events,
                     seat_events, server.objects().find(5) != nullptr,
                     server.objects().find(6) != nullptr, server.objects().find(7) != nullptr);
        return false;
    }

    if (!display.send_keyboard_enter(5) || !display.send_keyboard_modifiers(0, 0, 0, 0) ||
        !display.send_keyboard_key(1, 30, true) || !server.flush()) {
        return false;
    }
    std::array<std::byte, 1024> keyboard_bytes{};
    auto keyboard_result = client.receive(keyboard_bytes, std::span<pwm::handle_t>{});
    if (!keyboard_result) {
        return false;
    }
    const std::span<const std::byte> keyboard_input{keyboard_bytes.data(), keyboard_result->bytes};
    pwm::usize keyboard_offset = 0;
    pwm::u32 keyboard_events = 0;
    while (keyboard_offset + sizeof(wayland::message_header) <= keyboard_input.size()) {
        auto header = wayland::decode_header(keyboard_input.subspan(keyboard_offset));
        if (!header || header->object != 6) {
            return false;
        }
        const auto payload =
            keyboard_input.subspan(keyboard_offset + sizeof(wayland::message_header),
                                   header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->opcode == 1) {
            if (!generated::wl_keyboard::event_enter::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 3) {
            if (!generated::wl_keyboard::event_key::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 4) {
            if (!generated::wl_keyboard::event_modifiers::decode(reader)) {
                return false;
            }
        } else {
            return false;
        }
        keyboard_offset += header->size;
        ++keyboard_events;
    }
    if (keyboard_events != 3) {
        return false;
    }

    if (!display.send_pointer_enter(5, 1.0, 2.0) || !display.send_pointer_motion(2, 3.0, 4.0) ||
        !display.send_pointer_button(3, 0x110, true) || !display.send_pointer_axis(4, 0, 120.0) ||
        !display.send_pointer_frame() || !server.flush()) {
        return false;
    }
    std::array<std::byte, 1024> pointer_bytes{};
    auto pointer_result = client.receive(pointer_bytes, std::span<pwm::handle_t>{});
    if (!pointer_result) {
        return false;
    }
    const std::span<const std::byte> pointer_input{pointer_bytes.data(), pointer_result->bytes};
    pwm::usize pointer_offset = 0;
    pwm::u32 pointer_events = 0;
    while (pointer_offset + sizeof(wayland::message_header) <= pointer_input.size()) {
        auto header = wayland::decode_header(pointer_input.subspan(pointer_offset));
        if (!header || header->object != 5) {
            return false;
        }
        const auto payload = pointer_input.subspan(pointer_offset + sizeof(wayland::message_header),
                                                   header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->opcode == 0) {
            if (!generated::wl_pointer::event_enter::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 2) {
            if (!generated::wl_pointer::event_motion::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 3) {
            if (!generated::wl_pointer::event_button::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 4) {
            if (!generated::wl_pointer::event_axis::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 5) {
            if (!generated::wl_pointer::event_frame::decode(reader)) {
                return false;
            }
        } else {
            return false;
        }
        pointer_offset += header->size;
        ++pointer_events;
    }
    if (pointer_events != 5) {
        return false;
    }
    if (!display.send_touch_down(7, 5, 0, 1.0, 2.0) || !display.send_touch_motion(6, 0, 3.0, 4.0) ||
        !display.send_touch_up(7, 0) || !display.send_touch_frame() || !server.flush()) {
        return false;
    }
    std::array<std::byte, 1024> touch_bytes{};
    auto touch_result = client.receive(touch_bytes, std::span<pwm::handle_t>{});
    if (!touch_result) {
        return false;
    }
    const std::span<const std::byte> touch_input{touch_bytes.data(), touch_result->bytes};
    pwm::usize touch_offset = 0;
    pwm::u32 touch_events = 0;
    while (touch_offset + sizeof(wayland::message_header) <= touch_input.size()) {
        auto header = wayland::decode_header(touch_input.subspan(touch_offset));
        if (!header || header->object != 7) {
            return false;
        }
        const auto payload = touch_input.subspan(touch_offset + sizeof(wayland::message_header),
                                                 header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->opcode == 0) {
            if (!generated::wl_touch::event_down::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 1) {
            if (!generated::wl_touch::event_up::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 2) {
            if (!generated::wl_touch::event_motion::decode(reader)) {
                return false;
            }
        } else if (header->opcode == 3) {
            if (!generated::wl_touch::event_frame::decode(reader)) {
                return false;
            }
        } else {
            return false;
        }
        touch_offset += header->size;
        ++touch_events;
    }
    return touch_events == 4;
}

auto test_xdg_output() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-xdg-output.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 output_global = display.add_global("wl_output", 4);
    const u32 manager_global = display.add_global("zxdg_output_manager_v1", 3);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(output_global));
    static_cast<void>(requests.write_string("wl_output"));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(manager_global));
    static_cast<void>(requests.write_string("zxdg_output_manager_v1"));
    static_cast<void>(requests.write_u32(3));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.write_object(3));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), {});
    if (!sent || sent->bytes != requests.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched) {
        return false;
    }
    if (*dispatched != 4) {
        return false;
    }
    if (!server.flush()) {
        return false;
    }

    std::array<std::byte, 4096> received{};
    std::vector<std::byte> input;
    for (pwm::i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(received, std::span<pwm::handle_t>{});
        if (!result) {
            return false;
        }
        input.insert(input.end(), received.begin(), received.begin() + result->bytes);
        if (result->would_block || result->closed || !input.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }

    pwm::u32 xdg_events = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 5) {
            switch (header->opcode) {
            case 0:
                if (!generated::zxdg_output_v1::event_logical_position::decode(reader)) {
                    return false;
                }
                break;
            case 1:
                if (!generated::zxdg_output_v1::event_logical_size::decode(reader)) {
                    return false;
                }
                break;
            case 2:
                if (!generated::zxdg_output_v1::event_done::decode(reader)) {
                    return false;
                }
                break;
            case 3:
                if (!generated::zxdg_output_v1::event_name::decode(reader)) {
                    return false;
                }
                break;
            case 4:
                if (!generated::zxdg_output_v1::event_description::decode(reader)) {
                    return false;
                }
                break;
            default:
                return false;
            }
            ++xdg_events;
        } else if ((header->object == 2 && header->opcode == 0) || header->object == 3) {
            static_cast<void>(reader);
        } else {
            return false;
        }
        offset += header->size;
    }
    return xdg_events == 5 && server.objects().find(5) != nullptr;
}

auto test_viewport_fractional_decoration() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-extra.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 viewporter_global = display.add_global("wp_viewporter", 1);
    const u32 fractional_global = display.add_global("wp_fractional_scale_manager_v1", 1);
    const u32 decoration_global = display.add_global("zxdg_decoration_manager_v1", 1);

    viewport_probe viewport;
    display.set_viewport_source_callback(probe_viewport, &viewport);
    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view name, u32 version, u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(name));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(viewporter_global, "wp_viewporter", 1, 3);
    bind_global(fractional_global, "wp_fractional_scale_manager_v1", 1, 4);
    bind_global(decoration_global, "zxdg_decoration_manager_v1", 1, 5);
    static_cast<void>(requests.begin_message(3, 1));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.write_object(100));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.write_object(100));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.write_object(100));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_fixed(4.0));
    static_cast<void>(requests.write_fixed(6.0));
    static_cast<void>(requests.write_fixed(8.0));
    static_cast<void>(requests.write_fixed(10.0));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), {});
    if (!sent || sent->bytes != requests.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched || *dispatched != 8 || !server.flush()) {
        return false;
    }
    if (viewport.calls != 1 || viewport.surface != 100 || viewport.x != 4.0 || viewport.y != 6.0 ||
        viewport.width != 8.0 || viewport.height != 10.0) {
        return false;
    }

    std::array<std::byte, 4096> received{};
    std::vector<std::byte> input;
    for (pwm::i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(received, std::span<pwm::handle_t>{});
        if (!result) {
            return false;
        }
        input.insert(input.end(), received.begin(), received.begin() + result->bytes);
        if (result->would_block || result->closed || !input.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }

    pwm::u32 fractional_events = 0;
    pwm::u32 decoration_events = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 7) {
            if (!generated::wp_fractional_scale_v1::event_preferred_scale::decode(reader)) {
                return false;
            }
            ++fractional_events;
        } else if (header->object == 8) {
            if (!generated::zxdg_toplevel_decoration_v1::event_configure::decode(reader)) {
                return false;
            }
            ++decoration_events;
        } else if (header->object == 2 && header->opcode == 0) {
            static_cast<void>(reader);
        } else {
            return false;
        }
        offset += header->size;
    }
    return fractional_events == 1 && decoration_events == 1 &&
           server.objects().find(6) != nullptr && server.objects().find(7) != nullptr &&
           server.objects().find(8) != nullptr;
}

auto test_presentation() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-presentation.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 presentation_global = display.add_global("wp_presentation", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(presentation_global));
    static_cast<void>(requests.write_string("wp_presentation"));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 1));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.write_object(100));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), {});
    if (!sent || sent->bytes != requests.bytes().size()) {
        return false;
    }
    if (!server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    if (!dispatched || *dispatched != 3 || !server.flush()) {
        return false;
    }

    std::array<std::byte, 1024> received{};
    auto result = client.receive(received, std::span<pwm::handle_t>{});
    if (!result) {
        return false;
    }
    const std::span<const std::byte> input{received.data(), result->bytes};
    pwm::usize offset = 0;
    pwm::u32 clock_events = 0;
    pwm::u32 presented_events = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(input.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = input.subspan(offset + sizeof(wayland::message_header),
                                           header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 3 && header->opcode == 0) {
            if (!generated::wp_presentation::event_clock_id::decode(reader)) {
                return false;
            }
            ++clock_events;
        } else if (header->object == 4 && header->opcode == 1) {
            if (!generated::wp_presentation_feedback::event_presented::decode(reader)) {
                return false;
            }
            ++presented_events;
        } else if (header->object == 2 && header->opcode == 0) {
            static_cast<void>(reader);
        } else {
            return false;
        }
        offset += header->size;
    }
    return clock_events == 1 && presented_events == 1;
}

struct clipboard_harness {
    wayland::display_service* source_display = nullptr;
    wayland::display_service* destination_display = nullptr;
    u32 offer = 0;
    bool selected = false;
    bool forwarded = false;
    bool accepted = false;
};

auto on_clipboard_selection(void* context, const wayland::data_source_event& event) -> void {
    auto& harness = *static_cast<clipboard_harness*>(context);
    harness.selected = true;
    auto offer = harness.destination_display->create_data_offer(1, event.source, event.mime_types,
                                                                event.actions);
    if (!offer) {
        return;
    }
    harness.offer = *offer;
    static_cast<void>(harness.destination_display->send_selection(*offer));
}

auto on_clipboard_receive(void* context, const wayland::data_offer_receive_event& event) -> void {
    auto& harness = *static_cast<clipboard_harness*>(context);
    harness.forwarded = static_cast<bool>(harness.source_display->send_data_source_send(
        event.source_object, event.mime_type, event.fd));
}

auto on_clipboard_accept(void* context, const wayland::data_offer_accept_event& event) -> void {
    auto& harness = *static_cast<clipboard_harness*>(context);
    harness.accepted = true;
    static_cast<void>(
        harness.source_display->send_data_source_target(event.source_object, event.mime_type));
}

auto drain_client(transport::stream& client, std::vector<std::byte>& input,
                  std::vector<pwm::handle_t>& fds) -> bool {
    std::array<std::byte, 4096> buffer{};
    std::array<pwm::handle_t, 8> fd_buffer{};
    for (i32 attempt = 0; attempt < 100; ++attempt) {
        auto result = client.receive(buffer, fd_buffer);
        if (!result) {
            return false;
        }
        input.insert(input.end(), buffer.begin(), buffer.begin() + result->bytes);
        fds.insert(fds.end(), fd_buffer.begin(), fd_buffer.begin() + result->fds);
        if (result->would_block || result->closed || (result->bytes == 0 && result->fds == 0)) {
            break;
        }
    }
    return true;
}

auto test_clipboard_transfer() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-clipboard.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto source_client_result = transport::connect_stream(path);
    auto destination_client_result = transport::connect_stream(path);
    if (!source_client_result || !destination_client_result) {
        return false;
    }
    auto source_client = std::move(*source_client_result);
    auto destination_client = std::move(*destination_client_result);
    auto source_server_result = listener.accept();
    auto destination_server_result = listener.accept();
    if (!source_server_result || !destination_server_result) {
        return false;
    }

    wayland::connection source_server{std::move(*source_server_result)};
    wayland::connection destination_server{std::move(*destination_server_result)};
    wayland::display_service source_display{source_server};
    wayland::display_service destination_display{destination_server};
    if (!source_display.start() || !destination_display.start()) {
        return false;
    }
    const u32 source_seat = source_display.add_global("wl_seat", 2);
    const u32 source_manager = source_display.add_global("wl_data_device_manager", 3);
    const u32 destination_seat = destination_display.add_global("wl_seat", 2);
    const u32 destination_manager = destination_display.add_global("wl_data_device_manager", 3);

    clipboard_harness harness{
        .source_display = &source_display,
        .destination_display = &destination_display,
    };
    source_display.set_data_source_callback(on_clipboard_selection, &harness);
    destination_display.set_data_offer_receive_callback(on_clipboard_receive, &harness);
    destination_display.set_data_offer_accept_callback(on_clipboard_accept, &harness);

    const auto begin_registry = [](wayland::protocol_writer& writer) {
        static_cast<void>(writer.begin_message(1, 1));
        static_cast<void>(writer.write_new_id(2));
        static_cast<void>(writer.end_message());
    };
    const auto bind_global = [](wayland::protocol_writer& writer, u32 global,
                                std::string_view interface, u32 version, u32 id) {
        static_cast<void>(writer.begin_message(2, 0));
        static_cast<void>(writer.write_u32(global));
        static_cast<void>(writer.write_string(interface));
        static_cast<void>(writer.write_u32(version));
        static_cast<void>(writer.write_new_id(id));
        static_cast<void>(writer.end_message());
    };

    wayland::protocol_writer destination_setup;
    begin_registry(destination_setup);
    bind_global(destination_setup, destination_seat, "wl_seat", 2, 3);
    bind_global(destination_setup, destination_manager, "wl_data_device_manager", 3, 4);
    static_cast<void>(destination_setup.begin_message(4, 1));
    static_cast<void>(destination_setup.write_new_id(6));
    static_cast<void>(destination_setup.write_object(3));
    static_cast<void>(destination_setup.end_message());
    auto destination_sent =
        destination_client.send(destination_setup.bytes(), destination_setup.fds());
    if (!destination_sent || destination_sent->bytes != destination_setup.bytes().size()) {
        return false;
    }
    if (!destination_server.receive_available() || !destination_server.dispatch_available() ||
        !destination_server.flush()) {
        return false;
    }
    std::vector<std::byte> setup_input;
    std::vector<pwm::handle_t> setup_fds;
    if (!drain_client(destination_client, setup_input, setup_fds)) {
        return false;
    }

    wayland::protocol_writer source_setup;
    begin_registry(source_setup);
    bind_global(source_setup, source_seat, "wl_seat", 2, 3);
    bind_global(source_setup, source_manager, "wl_data_device_manager", 3, 4);
    static_cast<void>(source_setup.begin_message(4, 0));
    static_cast<void>(source_setup.write_new_id(5));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(4, 1));
    static_cast<void>(source_setup.write_new_id(7));
    static_cast<void>(source_setup.write_object(3));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(5, 0));
    static_cast<void>(source_setup.write_string("text/plain;charset=utf-8"));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(5, 0));
    static_cast<void>(source_setup.write_string("text/plain"));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(7, 1));
    static_cast<void>(source_setup.write_object(5));
    static_cast<void>(source_setup.write_u32(1));
    static_cast<void>(source_setup.end_message());

    auto source_sent = source_client.send(source_setup.bytes(), source_setup.fds());
    if (!source_sent || source_sent->bytes != source_setup.bytes().size()) {
        return false;
    }
    if (!source_server.receive_available() || !source_server.dispatch_available() ||
        !source_server.flush()) {
        return false;
    }
    std::vector<std::byte> source_setup_input;
    std::vector<pwm::handle_t> source_setup_fds;
    if (!drain_client(source_client, source_setup_input, source_setup_fds)) {
        return false;
    }
    if (!harness.selected || harness.offer == 0 || !destination_server.flush()) {
        return false;
    }

    std::vector<std::byte> destination_input;
    std::vector<pwm::handle_t> destination_fds;
    if (!drain_client(destination_client, destination_input, destination_fds)) {
        return false;
    }

    pwm::u32 offered_mime_types = 0;
    u32 selected_offer = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= destination_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{destination_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{destination_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == harness.offer && header->opcode == 0) {
            if (!generated::wl_data_offer::event_offer::decode(reader)) {
                return false;
            }
            ++offered_mime_types;
        } else if (header->object == 6 && header->opcode == 5) {
            auto message = generated::wl_data_device::event_selection::decode(reader);
            if (!message) {
                return false;
            }
            selected_offer = std::get<0>(message->arguments);
        } else {
            return false;
        }
        offset += header->size;
    }
    if (offered_mime_types != 2 || selected_offer != harness.offer) {
        return false;
    }

    auto pipe_result = transport::create_pipe();
    if (!pipe_result) {
        return false;
    }
    auto pipe = std::move(*pipe_result);
    wayland::protocol_writer transfer;
    static_cast<void>(transfer.begin_message(harness.offer, 0));
    static_cast<void>(transfer.write_u32(2));
    static_cast<void>(transfer.write_string("text/plain"));
    static_cast<void>(transfer.end_message());
    static_cast<void>(transfer.begin_message(harness.offer, 1));
    static_cast<void>(transfer.write_string("text/plain"));
    static_cast<void>(transfer.write_fd(pipe.write.fd()));
    static_cast<void>(transfer.end_message());
    auto transfer_sent = destination_client.send(transfer.bytes(), transfer.fds());
    pipe.write.destroy();
    if (!transfer_sent || transfer_sent->bytes != transfer.bytes().size()) {
        return false;
    }
    if (!destination_server.receive_available() || !destination_server.dispatch_available() ||
        !destination_server.flush()) {
        return false;
    }
    if (!harness.forwarded) {
        return false;
    }

    std::vector<std::byte> source_input;
    std::vector<pwm::handle_t> source_fds;
    if (!drain_client(source_client, source_input, source_fds) || source_fds.size() != 1) {
        return false;
    }

    bool saw_target = false;
    pwm::handle_t transfer_fd = -1;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= source_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{source_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{source_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, source_fds};
        if (header->object == 5 && header->opcode == 0) {
            if (!generated::wl_data_source::event_target::decode(reader)) {
                return false;
            }
            saw_target = true;
        } else if (header->object == 5 && header->opcode == 1) {
            auto message = generated::wl_data_source::event_send::decode(reader);
            if (!message) {
                return false;
            }
            transfer_fd = std::get<1>(message->arguments);
        } else {
            return false;
        }
        offset += header->size;
    }
    if (!harness.accepted || !saw_target || transfer_fd < 0) {
        return false;
    }

    constexpr std::string_view payload_text = "powerwm-clipboard";
    auto transfer_owner = transport::file_descriptor::adopt(transfer_fd);
    const auto written = transfer_owner.write(std::span<const std::byte>{
        reinterpret_cast<const std::byte*>(payload_text.data()), payload_text.size()});
    transfer_owner.destroy();
    if (!written || *written != payload_text.size()) {
        return false;
    }

    std::string received_text;
    std::array<std::byte, 64> pipe_buffer{};
    while (true) {
        auto count = pipe.read.read(pipe_buffer);
        if (!count) {
            return false;
        }
        if (*count == 0) {
            break;
        }
        received_text.append(reinterpret_cast<const char*>(pipe_buffer.data()), *count);
    }
    return received_text == payload_text;
}

struct drag_harness {
    wayland::display_service* source_display = nullptr;
    wayland::display_service* destination_display = nullptr;
    wayland::connection* source_connection = nullptr;
    wayland::connection* destination_connection = nullptr;
    u32 source = 0;
    u32 offer = 0;
    bool started = false;
    bool acted = false;
    bool finished = false;
};

auto on_drag_start(void* context, const wayland::data_drag_event& event) -> void {
    auto& harness = *static_cast<drag_harness*>(context);
    harness.started = true;
    harness.source = event.source;
}

auto on_drag_actions(void* context, const wayland::data_offer_actions_event& event) -> void {
    auto& harness = *static_cast<drag_harness*>(context);
    harness.acted = true;
    static_cast<void>(
        harness.source_display->send_data_source_action(event.source_object, event.action));
}

auto on_drag_finished(void* context, const wayland::data_offer_finished_event& event) -> void {
    auto& harness = *static_cast<drag_harness*>(context);
    harness.finished = true;
    static_cast<void>(harness.source_display->send_data_source_dnd_finished(event.source_object));
}

auto test_drag_transfer() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-drag.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto source_client_result = transport::connect_stream(path);
    auto destination_client_result = transport::connect_stream(path);
    if (!source_client_result || !destination_client_result) {
        return false;
    }
    auto source_client = std::move(*source_client_result);
    auto destination_client = std::move(*destination_client_result);
    auto source_server_result = listener.accept();
    auto destination_server_result = listener.accept();
    if (!source_server_result || !destination_server_result) {
        return false;
    }
    wayland::connection source_server{std::move(*source_server_result)};
    wayland::connection destination_server{std::move(*destination_server_result)};
    wayland::display_service source_display{source_server};
    wayland::display_service destination_display{destination_server};
    if (!source_display.start() || !destination_display.start()) {
        return false;
    }
    source_display.add_global("wl_seat", 2);
    source_display.add_global("wl_data_device_manager", 3);
    destination_display.add_global("wl_seat", 2);
    destination_display.add_global("wl_data_device_manager", 3);

    drag_harness harness{
        .source_display = &source_display,
        .destination_display = &destination_display,
        .source_connection = &source_server,
        .destination_connection = &destination_server,
    };
    source_display.set_data_drag_callback(on_drag_start, &harness);
    destination_display.set_data_offer_actions_callback(on_drag_actions, &harness);
    destination_display.set_data_offer_finished_callback(on_drag_finished, &harness);

    const auto bind_global = [](wayland::protocol_writer& writer, u32 global,
                                std::string_view interface, u32 version, u32 id) {
        static_cast<void>(writer.begin_message(2, 0));
        static_cast<void>(writer.write_u32(global));
        static_cast<void>(writer.write_string(interface));
        static_cast<void>(writer.write_u32(version));
        static_cast<void>(writer.write_new_id(id));
        static_cast<void>(writer.end_message());
    };
    wayland::protocol_writer destination_setup;
    static_cast<void>(destination_setup.begin_message(1, 1));
    static_cast<void>(destination_setup.write_new_id(2));
    static_cast<void>(destination_setup.end_message());
    bind_global(destination_setup, 2, "wl_data_device_manager", 3, 4);
    static_cast<void>(destination_setup.begin_message(4, 1));
    static_cast<void>(destination_setup.write_new_id(6));
    static_cast<void>(destination_setup.write_object(3));
    static_cast<void>(destination_setup.end_message());
    auto destination_sent =
        destination_client.send(destination_setup.bytes(), destination_setup.fds());
    if (!destination_sent || !destination_server.receive_available() ||
        !destination_server.dispatch_available() || !destination_server.flush()) {
        return false;
    }
    std::vector<std::byte> ignored_input;
    std::vector<pwm::handle_t> ignored_fds;
    if (!drain_client(destination_client, ignored_input, ignored_fds)) {
        return false;
    }

    wayland::protocol_writer source_setup;
    static_cast<void>(source_setup.begin_message(1, 1));
    static_cast<void>(source_setup.write_new_id(2));
    static_cast<void>(source_setup.end_message());
    bind_global(source_setup, 2, "wl_data_device_manager", 3, 4);
    static_cast<void>(source_setup.begin_message(4, 0));
    static_cast<void>(source_setup.write_new_id(5));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(4, 1));
    static_cast<void>(source_setup.write_new_id(7));
    static_cast<void>(source_setup.write_object(3));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(5, 0));
    static_cast<void>(source_setup.write_string("text/plain"));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(5, 2));
    static_cast<void>(source_setup.write_u32(3));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(7, 0));
    static_cast<void>(source_setup.write_object(5));
    static_cast<void>(source_setup.write_object(0));
    static_cast<void>(source_setup.write_object(0));
    static_cast<void>(source_setup.write_u32(9));
    static_cast<void>(source_setup.end_message());
    auto source_sent = source_client.send(source_setup.bytes(), source_setup.fds());
    if (!source_sent || !source_server.receive_available() || !source_server.dispatch_available() ||
        !source_server.flush()) {
        return false;
    }
    std::vector<std::byte> source_setup_input;
    std::vector<pwm::handle_t> source_setup_fds;
    if (!drain_client(source_client, source_setup_input, source_setup_fds)) {
        return false;
    }
    if (!harness.started || harness.source != 5) {
        return false;
    }

    const std::array<std::string, 1> drag_mime_types{"text/plain"};
    auto offer = destination_display.create_data_offer(1, 5, drag_mime_types, 3);
    if (!offer) {
        return false;
    }
    harness.offer = *offer;
    if (!destination_display.send_data_offer_event(*offer) ||
        !destination_display.send_data_device_enter(11, 100, 5.0, 6.0, *offer) ||
        !destination_server.flush()) {
        return false;
    }

    std::vector<std::byte> destination_input;
    std::vector<pwm::handle_t> destination_fds;
    if (!drain_client(destination_client, destination_input, destination_fds)) {
        return false;
    }
    pwm::u32 offers = 0;
    pwm::u32 data_offers = 0;
    pwm::u32 enters = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= destination_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{destination_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{destination_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == harness.offer && header->opcode == 0) {
            if (!generated::wl_data_offer::event_offer::decode(reader)) {
                return false;
            }
            ++offers;
        } else if (header->object == harness.offer && header->opcode == 1) {
            if (!generated::wl_data_offer::event_source_actions::decode(reader)) {
                return false;
            }
        } else if (header->object == 6 && header->opcode == 0) {
            if (!generated::wl_data_device::event_data_offer::decode(reader)) {
                return false;
            }
            ++data_offers;
        } else if (header->object == 6 && header->opcode == 1) {
            if (!generated::wl_data_device::event_enter::decode(reader)) {
                return false;
            }
            ++enters;
        } else {
            return false;
        }
        offset += header->size;
    }
    if (offers != 1 || data_offers != 1 || enters != 1) {
        return false;
    }

    wayland::protocol_writer finish;
    static_cast<void>(finish.begin_message(harness.offer, 4));
    static_cast<void>(finish.write_u32(3));
    static_cast<void>(finish.write_u32(1));
    static_cast<void>(finish.end_message());
    static_cast<void>(finish.begin_message(harness.offer, 3));
    static_cast<void>(finish.end_message());
    auto finish_sent = destination_client.send(finish.bytes(), finish.fds());
    if (!finish_sent || !destination_server.receive_available() ||
        !destination_server.dispatch_available() || !destination_server.flush()) {
        return false;
    }
    if (!harness.acted || !harness.finished) {
        return false;
    }
    static_cast<void>(source_display.send_data_source_dnd_drop_performed(5));
    if (!source_server.flush()) {
        return false;
    }

    std::vector<std::byte> source_input;
    std::vector<pwm::handle_t> source_fds;
    if (!drain_client(source_client, source_input, source_fds)) {
        return false;
    }
    pwm::u32 actions = 0;
    pwm::u32 drops = 0;
    pwm::u32 finishes = 0;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= source_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{source_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{source_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 5 && header->opcode == 5) {
            if (!generated::wl_data_source::event_action::decode(reader)) {
                return false;
            }
            ++actions;
        } else if (header->object == 5 && header->opcode == 3) {
            if (!generated::wl_data_source::event_dnd_drop_performed::decode(reader)) {
                return false;
            }
            ++drops;
        } else if (header->object == 5 && header->opcode == 4) {
            if (!generated::wl_data_source::event_dnd_finished::decode(reader)) {
                return false;
            }
            ++finishes;
        } else {
            return false;
        }
        offset += header->size;
    }
    return actions == 1 && drops == 1 && finishes == 1;
}

auto test_linux_dmabuf() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-dmabuf.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 dmabuf_global = display.add_global("zwp_linux_dmabuf_v1", 3);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(dmabuf_global));
    static_cast<void>(requests.write_string("zwp_linux_dmabuf_v1"));
    static_cast<void>(requests.write_u32(3));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 1));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }

    std::array<std::byte, 2048> received{};
    auto result = client.receive(received, std::span<pwm::handle_t>{});
    if (!result) {
        return false;
    }
    const std::span<const std::byte> input{received.data(), result->bytes};
    pwm::u32 formats = 0;
    pwm::u32 modifiers = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(input.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = input.subspan(offset + sizeof(wayland::message_header),
                                           header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 3 && header->opcode == 0) {
            if (!generated::zwp_linux_dmabuf_v1::event_format::decode(reader)) {
                return false;
            }
            ++formats;
        } else if (header->object == 3 && header->opcode == 1) {
            if (!generated::zwp_linux_dmabuf_v1::event_modifier::decode(reader)) {
                return false;
            }
            ++modifiers;
        } else if (header->object == 2 && header->opcode == 0) {
            static_cast<void>(reader);
        } else {
            return false;
        }
        offset += header->size;
    }
    if (formats != 2 || modifiers != 1) {
        return false;
    }

    auto file = pwm::platform::wayland::create_anonymous_file("powerwm-dmabuf", 32 * 32 * 4);
    if (!file) {
        return false;
    }
    wayland::protocol_writer create;
    static_cast<void>(create.begin_message(4, 1));
    static_cast<void>(create.write_fd(file->fd()));
    static_cast<void>(create.write_u32(0));
    static_cast<void>(create.write_u32(0));
    static_cast<void>(create.write_u32(128));
    static_cast<void>(create.write_u32(0));
    static_cast<void>(create.write_u32(0));
    static_cast<void>(create.end_message());
    static_cast<void>(create.begin_message(4, 3));
    static_cast<void>(create.write_new_id(5));
    static_cast<void>(create.write_i32(32));
    static_cast<void>(create.write_i32(32));
    static_cast<void>(create.write_u32(0x34325241));
    static_cast<void>(create.write_u32(0));
    static_cast<void>(create.end_message());
    auto created = client.send(create.bytes(), create.fds());
    if (!created || !server.receive_available() || !server.dispatch_available() ||
        !server.flush()) {
        return false;
    }
    if (server.objects().find(4) == nullptr || server.objects().find(5) == nullptr) {
        return false;
    }

    wayland::protocol_writer destroy;
    static_cast<void>(destroy.begin_message(5, 0));
    static_cast<void>(destroy.end_message());
    static_cast<void>(destroy.begin_message(4, 0));
    static_cast<void>(destroy.end_message());
    auto destroyed = client.send(destroy.bytes(), destroy.fds());
    if (!destroyed || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    return server.objects().find(4) == nullptr && server.objects().find(5) == nullptr;
}

auto test_layer_shell() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-layer.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 layer_global = display.add_global("zwlr_layer_shell_v1", 4);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(layer_global, "zwlr_layer_shell_v1", 4, 4);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.write_object(5));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.write_string("powerwm-test"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 0));
    static_cast<void>(requests.write_u32(200));
    static_cast<void>(requests.write_u32(60));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_u32(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 2));
    static_cast<void>(requests.write_i32(50));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 3));
    static_cast<void>(requests.write_i32(4));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 6));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }

    std::array<std::byte, 1024> received{};
    auto result = client.receive(received, std::span<pwm::handle_t>{});
    if (!result) {
        return false;
    }
    const std::span<const std::byte> input{received.data(), result->bytes};
    pwm::u32 serial = 0;
    pwm::u32 width = 0;
    pwm::u32 height = 0;
    pwm::usize offset = 0;
    bool saw_configure = false;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(input.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = input.subspan(offset + sizeof(wayland::message_header),
                                           header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 6 && header->opcode == 0) {
            auto event = generated::zwlr_layer_surface_v1::event_configure::decode(reader);
            if (!event) {
                return false;
            }
            serial = std::get<0>(event->arguments);
            width = std::get<1>(event->arguments);
            height = std::get<2>(event->arguments);
            saw_configure = true;
        } else if (header->object == 2 && header->opcode == 0) {
            static_cast<void>(reader);
        } else {
            return false;
        }
        offset += header->size;
    }
    if (!saw_configure || width != 200 || height != 60 || serial == 0) {
        return false;
    }

    const auto geometry = display.layer_geometry(5, 1280, 720, 0, 0);
    if (!geometry || geometry->bounds.x != 6 || geometry->bounds.y != 4 ||
        geometry->bounds.width != 200 || geometry->bounds.height != 60 ||
        geometry->keyboard_interactive) {
        return false;
    }

    wayland::protocol_writer acknowledge;
    static_cast<void>(acknowledge.begin_message(6, 6));
    static_cast<void>(acknowledge.write_u32(serial));
    static_cast<void>(acknowledge.end_message());
    static_cast<void>(acknowledge.begin_message(6, 7));
    static_cast<void>(acknowledge.end_message());
    auto acknowledged = client.send(acknowledge.bytes(), acknowledge.fds());
    if (!acknowledged || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    return server.objects().find(6) == nullptr;
}

struct warp_probe {
    object_id surface = 0;
    object_id pointer = 0;
    pwm::f64 x = 0.0;
    pwm::f64 y = 0.0;
    u32 serial = 0;
};

auto probe_warp(void* context, const wayland::pointer_warp_event& event) -> void {
    auto& probe = *static_cast<warp_probe*>(context);
    probe.surface = event.surface;
    probe.pointer = event.pointer;
    probe.x = event.x;
    probe.y = event.y;
    probe.serial = event.serial;
}

struct order_probe {
    object_id parent = 0;
    object_id surface = 0;
    object_id sibling = 0;
    bool above = false;
    u32 calls = 0;
};

auto probe_order(void* context, object_id parent, object_id surface, object_id sibling, bool above)
    -> void {
    auto& probe = *static_cast<order_probe*>(context);
    probe.parent = parent;
    probe.surface = surface;
    probe.sibling = sibling;
    probe.above = above;
    ++probe.calls;
}

struct activation_probe {
    object_id surface = 0;
    u32 calls = 0;
};

auto probe_activation(void* context, object_id surface) -> void {
    auto& probe = *static_cast<activation_probe*>(context);
    probe.surface = surface;
    ++probe.calls;
}

struct cursor_probe {
    object_id surface = 0;
    pwm::i32 hotspot_x = 0;
    pwm::i32 hotspot_y = 0;
    u32 calls = 0;
};

auto probe_cursor(void* context, const wayland::cursor_event& event) -> void {
    auto& probe = *static_cast<cursor_probe*>(context);
    probe.surface = event.surface;
    probe.hotspot_x = event.hotspot_x;
    probe.hotspot_y = event.hotspot_y;
    ++probe.calls;
}

struct lock_probe {
    object_id surface = 0;
    bool locked = false;
    u32 calls = 0;
};

auto probe_lock(void* context, const wayland::session_lock_event& event) -> void {
    auto& probe = *static_cast<lock_probe*>(context);
    probe.surface = event.surface;
    probe.locked = event.locked;
    ++probe.calls;
}

struct bell_probe {
    object_id surface = 0;
    u32 rings = 0;
};

auto probe_bell(void* context, object_id surface) -> void {
    auto& probe = *static_cast<bell_probe*>(context);
    probe.surface = surface;
    ++probe.rings;
}

struct interaction_capture {
    object_id surface = 0;
    bool resize = false;
    u32 edges = 0;
};

auto capture_interaction(void* context, const wayland::toplevel_interaction_event& event) -> void {
    auto& capture = *static_cast<interaction_capture*>(context);
    capture.surface = event.surface;
    capture.resize = event.resize;
    capture.edges = event.edges;
}

struct fuzz_region_implementation {
    auto request_add(i32 x, i32 y, i32 width, i32 height) -> pwm::result<void> {
        static_cast<void>(x);
        static_cast<void>(y);
        static_cast<void>(width);
        static_cast<void>(height);
        return {};
    }

    auto request_subtract(i32 x, i32 y, i32 width, i32 height) -> pwm::result<void> {
        static_cast<void>(x);
        static_cast<void>(y);
        static_cast<void>(width);
        static_cast<void>(height);
        return {};
    }

    auto request_destroy() -> pwm::result<void> {
        return {};
    }
};

auto test_wire_fuzz() -> bool {
    wayland::object_table table;
    fuzz_region_implementation region;
    if (!wayland::add_object<fuzz_region_implementation, generated::wl_region>(table, 3, region)) {
        return false;
    }

    u32 state = 0x12345678;
    const auto next = [&state]() {
        state = state * 1664525U + 1013904223U;
        return state;
    };
    std::array<std::byte, 256> storage{};
    for (i32 iteration = 0; iteration < 20000; ++iteration) {
        const auto length = static_cast<pwm::usize>(next() % storage.size());
        for (pwm::usize index = 0; index < length; ++index) {
            storage[index] = static_cast<std::byte>(next() & 0xFFU);
        }
        if (length >= sizeof(wayland::message_header)) {
            static_cast<void>(
                wayland::decode_header(std::span<const std::byte>{storage}.first(length)));
        }
        const auto opcode = static_cast<u16>(next() % 16U);
        wayland::protocol_reader reader{std::span<const std::byte>{storage}.first(length),
                                        std::span<const pwm::handle_t>{}};
        static_cast<void>(table.dispatch(3, opcode, reader));
    }

    constexpr std::string_view base =
        R"(<?xml version="1.0"?><protocol name="fuzz"><interface name="fuzz" version="1"><request name="do"><arg name="v" type="uint"/></request></interface></protocol>)";
    std::string document;
    for (i32 iteration = 0; iteration < 2000; ++iteration) {
        document.assign(base);
        const auto edits = next() % 8U;
        for (u32 edit = 0; edit < edits && !document.empty(); ++edit) {
            const auto index = static_cast<pwm::usize>(next() % document.size());
            document[index] = static_cast<char>(next() & 0x7FU);
        }
        auto tree = wayland::parse_xml(document);
        if (tree) {
            static_cast<void>(wayland::build_protocol(*tree));
        }
    }
    return true;
}

auto test_frame_callback_deferral() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-frame.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    display.set_defer_frame_callbacks(true);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(compositor_global));
    static_cast<void>(requests.write_string("wl_compositor"));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 3));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 6));
    static_cast<void>(requests.end_message());
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }

    std::vector<std::byte> initial_input;
    std::vector<pwm::handle_t> initial_fds;
    if (!drain_client(client, initial_input, initial_fds)) {
        return false;
    }
    std::array<std::byte, 1024> received{};
    auto pending = client.receive(received, std::span<pwm::handle_t>{});
    if (!pending || !pending->would_block || pending->bytes != 0) {
        return false;
    }
    if (auto flushed = display.flush_frame_callbacks(); !flushed || !server.flush()) {
        return false;
    }
    auto result = client.receive(received, std::span<pwm::handle_t>{});
    if (!result || result->bytes == 0) {
        return false;
    }
    const std::span<const std::byte> input{received.data(), result->bytes};
    pwm::usize offset = 0;
    bool saw_done = false;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(input.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = input.subspan(offset + sizeof(wayland::message_header),
                                           header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 5 && header->opcode == 0) {
            if (!generated::wl_callback::event_done::decode(reader)) {
                return false;
            }
            saw_done = true;
        } else if (header->object == 1 && header->opcode == 1) {
            static_cast<void>(reader);
        } else {
            return false;
        }
        offset += header->size;
    }
    return saw_done;
}

struct primary_harness {
    wayland::display_service* source_display = nullptr;
    wayland::display_service* destination_display = nullptr;
    u32 offer = 0;
    bool selected = false;
    bool forwarded = false;
};

auto on_primary_selection(void* context, const wayland::primary_source_event& event) -> void {
    auto& harness = *static_cast<primary_harness*>(context);
    harness.selected = true;
    auto offer =
        harness.destination_display->create_primary_offer(1, event.source, event.mime_types);
    if (!offer) {
        return;
    }
    harness.offer = *offer;
    static_cast<void>(harness.destination_display->send_primary_selection(*offer));
}

auto on_primary_receive(void* context, const wayland::primary_offer_receive_event& event) -> void {
    auto& harness = *static_cast<primary_harness*>(context);
    harness.forwarded = static_cast<bool>(harness.source_display->send_primary_source_send(
        event.source_object, event.mime_type, event.fd));
}

auto test_primary_selection() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-primary.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto source_client_result = transport::connect_stream(path);
    auto destination_client_result = transport::connect_stream(path);
    if (!source_client_result || !destination_client_result) {
        return false;
    }
    auto source_client = std::move(*source_client_result);
    auto destination_client = std::move(*destination_client_result);
    auto source_server_result = listener.accept();
    auto destination_server_result = listener.accept();
    if (!source_server_result || !destination_server_result) {
        return false;
    }
    wayland::connection source_server{std::move(*source_server_result)};
    wayland::connection destination_server{std::move(*destination_server_result)};
    wayland::display_service source_display{source_server};
    wayland::display_service destination_display{destination_server};
    if (!source_display.start() || !destination_display.start()) {
        return false;
    }
    const u32 source_global =
        source_display.add_global("zwp_primary_selection_device_manager_v1", 1);
    const u32 destination_global =
        destination_display.add_global("zwp_primary_selection_device_manager_v1", 1);

    primary_harness harness{
        .source_display = &source_display,
        .destination_display = &destination_display,
    };
    source_display.set_primary_source_callback(on_primary_selection, &harness);
    destination_display.set_primary_offer_receive_callback(on_primary_receive, &harness);

    const auto bind_global = [](wayland::protocol_writer& writer, u32 global,
                                std::string_view interface, u32 version, u32 id) {
        static_cast<void>(writer.begin_message(2, 0));
        static_cast<void>(writer.write_u32(global));
        static_cast<void>(writer.write_string(interface));
        static_cast<void>(writer.write_u32(version));
        static_cast<void>(writer.write_new_id(id));
        static_cast<void>(writer.end_message());
    };

    wayland::protocol_writer destination_setup;
    static_cast<void>(destination_setup.begin_message(1, 1));
    static_cast<void>(destination_setup.write_new_id(2));
    static_cast<void>(destination_setup.end_message());
    bind_global(destination_setup, destination_global, "zwp_primary_selection_device_manager_v1", 1,
                3);
    static_cast<void>(destination_setup.begin_message(3, 1));
    static_cast<void>(destination_setup.write_new_id(5));
    static_cast<void>(destination_setup.write_object(0));
    static_cast<void>(destination_setup.end_message());
    auto destination_sent =
        destination_client.send(destination_setup.bytes(), destination_setup.fds());
    if (!destination_sent || !destination_server.receive_available() ||
        !destination_server.dispatch_available() || !destination_server.flush()) {
        return false;
    }
    std::vector<std::byte> ignored_input;
    std::vector<pwm::handle_t> ignored_fds;
    if (!drain_client(destination_client, ignored_input, ignored_fds)) {
        return false;
    }

    wayland::protocol_writer source_setup;
    static_cast<void>(source_setup.begin_message(1, 1));
    static_cast<void>(source_setup.write_new_id(2));
    static_cast<void>(source_setup.end_message());
    bind_global(source_setup, source_global, "zwp_primary_selection_device_manager_v1", 1, 3);
    static_cast<void>(source_setup.begin_message(3, 0));
    static_cast<void>(source_setup.write_new_id(4));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(4, 0));
    static_cast<void>(source_setup.write_string("text/plain"));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(3, 1));
    static_cast<void>(source_setup.write_new_id(6));
    static_cast<void>(source_setup.write_object(0));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(6, 0));
    static_cast<void>(source_setup.write_object(4));
    static_cast<void>(source_setup.write_u32(1));
    static_cast<void>(source_setup.end_message());
    auto source_sent = source_client.send(source_setup.bytes(), source_setup.fds());
    if (!source_sent || !source_server.receive_available() || !source_server.dispatch_available() ||
        !source_server.flush()) {
        return false;
    }
    std::vector<std::byte> setup_input;
    std::vector<pwm::handle_t> setup_fds;
    if (!drain_client(source_client, setup_input, setup_fds)) {
        return false;
    }
    if (!harness.selected || harness.offer == 0 || !destination_server.flush()) {
        return false;
    }

    std::vector<std::byte> destination_input;
    std::vector<pwm::handle_t> destination_fds;
    if (!drain_client(destination_client, destination_input, destination_fds)) {
        return false;
    }
    pwm::u32 offers = 0;
    u32 selected = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= destination_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{destination_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{destination_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == harness.offer && header->opcode == 0) {
            if (!generated::zwp_primary_selection_offer_v1::event_offer::decode(reader)) {
                return false;
            }
            ++offers;
        } else if (header->object == 5 && header->opcode == 1) {
            auto event =
                generated::zwp_primary_selection_device_v1::event_selection::decode(reader);
            if (!event) {
                return false;
            }
            selected = std::get<0>(event->arguments);
        } else {
            return false;
        }
        offset += header->size;
    }
    if (offers != 1 || selected != harness.offer) {
        return false;
    }

    auto pipe_result = transport::create_pipe();
    if (!pipe_result) {
        return false;
    }
    auto pipe = std::move(*pipe_result);
    wayland::protocol_writer transfer;
    static_cast<void>(transfer.begin_message(harness.offer, 0));
    static_cast<void>(transfer.write_string("text/plain"));
    static_cast<void>(transfer.write_fd(pipe.write.fd()));
    static_cast<void>(transfer.end_message());
    auto transfer_sent = destination_client.send(transfer.bytes(), transfer.fds());
    pipe.write.destroy();
    if (!transfer_sent || !destination_server.receive_available() ||
        !destination_server.dispatch_available() || !destination_server.flush()) {
        return false;
    }
    if (!harness.forwarded) {
        return false;
    }

    std::vector<std::byte> source_input;
    std::vector<pwm::handle_t> source_fds;
    if (!drain_client(source_client, source_input, source_fds) || source_fds.size() != 1) {
        return false;
    }
    pwm::handle_t transfer_fd = -1;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= source_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{source_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{source_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, source_fds};
        if (header->object == 4 && header->opcode == 0) {
            auto event = generated::zwp_primary_selection_source_v1::event_send::decode(reader);
            if (!event) {
                return false;
            }
            transfer_fd = std::get<1>(event->arguments);
        } else {
            return false;
        }
        offset += header->size;
    }
    if (transfer_fd < 0) {
        return false;
    }

    constexpr std::string_view payload_text = "powerwm-primary";
    auto transfer_owner = transport::file_descriptor::adopt(transfer_fd);
    const auto written = transfer_owner.write(std::span<const std::byte>{
        reinterpret_cast<const std::byte*>(payload_text.data()), payload_text.size()});
    transfer_owner.destroy();
    if (!written || *written != payload_text.size()) {
        return false;
    }

    std::string received_text;
    std::array<std::byte, 64> pipe_buffer{};
    while (true) {
        auto count = pipe.read.read(pipe_buffer);
        if (!count) {
            return false;
        }
        if (*count == 0) {
            break;
        }
        received_text.append(reinterpret_cast<const char*>(pipe_buffer.data()), *count);
    }
    return received_text == payload_text;
}

auto test_object_validation() -> bool {
    wayland::object_table table;
    display_implementation implementation;
    if (wayland::add_object<display_implementation, generated::wl_display>(table, 0,
                                                                           implementation)) {
        return false;
    }
    if (wayland::add_object<display_implementation, generated::wl_display>(table, 0xff000000U,
                                                                           implementation)) {
        return false;
    }
    if (!wayland::add_object<display_implementation, generated::wl_display>(table, 2,
                                                                            implementation)) {
        return false;
    }

    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-validation.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(compositor_global));
    static_cast<void>(requests.write_string("wl_compositor"));
    static_cast<void>(requests.write_u32(5));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available()) {
        return false;
    }
    auto dispatched = server.dispatch_available();
    return !dispatched && dispatched.error().code == pwm::error_code::protocol;
}

auto test_popup_positioning() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-popup.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 xdg_global = display.add_global("xdg_wm_base", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(xdg_global, "xdg_wm_base", 1, 4);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.write_object(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 3));
    static_cast<void>(requests.write_i32(5));
    static_cast<void>(requests.write_i32(6));
    static_cast<void>(requests.write_i32(400));
    static_cast<void>(requests.write_i32(300));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 1));
    static_cast<void>(requests.write_i32(100));
    static_cast<void>(requests.write_i32(50));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 2));
    static_cast<void>(requests.write_i32(10));
    static_cast<void>(requests.write_i32(20));
    static_cast<void>(requests.write_i32(30));
    static_cast<void>(requests.write_i32(40));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 3));
    static_cast<void>(requests.write_u32(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 4));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.write_object(9));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 2));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_object(6));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(11, 1));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }

    display.dismiss_grabbed_popups(9);
    display.dismiss_grabbed_popups(0);
    if (!server.flush()) {
        return false;
    }
    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        std::println(stderr, "desktop debug drain");
        return false;
    }
    bool saw_popup_done = false;
    pwm::i32 x = 0;
    pwm::i32 y = 0;
    pwm::i32 width = 0;
    pwm::i32 height = 0;
    bool saw_popup_configure = false;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 11 && header->opcode == 0) {
            auto event = generated::xdg_popup::event_configure::decode(reader);
            if (!event) {
                return false;
            }
            x = std::get<0>(event->arguments);
            y = std::get<1>(event->arguments);
            width = std::get<2>(event->arguments);
            height = std::get<3>(event->arguments);
            saw_popup_configure = true;
        } else if (header->object == 11 && header->opcode == 1) {
            if (!generated::xdg_popup::event_popup_done::decode(reader)) {
                return false;
            }
            saw_popup_done = true;
        }
        offset += header->size;
    }
    if (!saw_popup_configure || !saw_popup_done || x != 40 || y != 20 || width != 100 ||
        height != 50) {
        return false;
    }
    const auto placement = display.surface_popup_geometry(9);
    if (!placement || placement->parent_surface != 5 || placement->bounds.x != 45 ||
        placement->bounds.y != 26 || placement->bounds.width != 100 ||
        placement->bounds.height != 50) {
        return false;
    }
    wayland::protocol_writer state_requests;
    static_cast<void>(state_requests.begin_message(7, 9));
    static_cast<void>(state_requests.end_message());
    auto state_sent = client.send(state_requests.bytes(), state_requests.fds());
    if (!state_sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    const auto maximized = display.toplevel_bounds(5, 1280, 720);
    if (!maximized || maximized->x != 0 || maximized->y != 0 || maximized->width != 1280 ||
        maximized->height != 720) {
        return false;
    }
    wayland::protocol_writer minimize;
    static_cast<void>(minimize.begin_message(7, 13));
    static_cast<void>(minimize.end_message());
    auto minimize_sent = client.send(minimize.bytes(), minimize.fds());
    if (!minimize_sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    if (!display.toplevel_minimized(5)) {
        return false;
    }
    interaction_capture capture;
    display.set_toplevel_interaction_callback(capture_interaction, &capture);
    wayland::protocol_writer move;
    static_cast<void>(move.begin_message(7, 5));
    static_cast<void>(move.write_object(0));
    static_cast<void>(move.write_u32(1));
    static_cast<void>(move.end_message());
    auto move_sent = client.send(move.bytes(), move.fds());
    if (!move_sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    if (capture.surface != 5 || capture.resize) {
        return false;
    }
    wayland::protocol_writer resize;
    static_cast<void>(resize.begin_message(7, 6));
    static_cast<void>(resize.write_object(0));
    static_cast<void>(resize.write_u32(2));
    static_cast<void>(resize.write_u32(8));
    static_cast<void>(resize.end_message());
    auto resize_sent = client.send(resize.bytes(), resize.fds());
    if (!resize_sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    return capture.surface == 5 && capture.resize && capture.edges == 8;
}

auto test_output_descriptors() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-outputs.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const std::array<wayland::output_descriptor, 2> outputs{{
        {.x = 0,
         .y = 0,
         .width = 800,
         .height = 600,
         .refresh_hz = 60,
         .scale = 1,
         .name = "left",
         .description = "Left output"},
        {.x = 800,
         .y = 0,
         .width = 1024,
         .height = 768,
         .refresh_hz = 75,
         .scale = 2,
         .name = "right",
         .description = "Right output"},
    }};
    display.configure_outputs(outputs);
    const u32 first_global = display.add_global("wl_output", 4);
    const u32 second_global = display.add_global("wl_output", 4);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_output = [&requests](u32 global, u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string("wl_output"));
        static_cast<void>(requests.write_u32(4));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_output(first_global, 3);
    bind_output(second_global, 4);
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }

    std::array<bool, 2> saw_geometry{};
    std::array<bool, 2> saw_mode{};
    pwm::i32 first_x = 0;
    pwm::i32 second_x = 0;
    pwm::i32 second_scale = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if ((header->object == 3 || header->object == 4) && header->opcode == 0) {
            auto event = generated::wl_output::event_geometry::decode(reader);
            if (!event) {
                return false;
            }
            const pwm::usize index = header->object == 3 ? 0 : 1;
            saw_geometry[index] = true;
            if (index == 0) {
                first_x = std::get<0>(event->arguments);
            } else {
                second_x = std::get<0>(event->arguments);
            }
        } else if ((header->object == 3 || header->object == 4) && header->opcode == 1) {
            if (!generated::wl_output::event_mode::decode(reader)) {
                return false;
            }
            saw_mode[header->object == 3 ? 0 : 1] = true;
        } else if (header->object == 4 && header->opcode == 3) {
            auto event = generated::wl_output::event_scale::decode(reader);
            if (!event) {
                return false;
            }
            second_scale = std::get<0>(event->arguments);
        }
        offset += header->size;
    }

    const auto left = display.output_descriptor_for(3);
    const auto right = display.output_descriptor_for(4);
    if (!saw_geometry[0] || !saw_geometry[1] || !saw_mode[0] || !saw_mode[1] || first_x != 0 ||
        second_x != 800 || second_scale != 2 || !left || !right || left->name != "left" ||
        right->width != 1024) {
        return false;
    }

    if (auto withdrawn = display.withdraw_global(second_global); !withdrawn || !server.flush()) {
        return false;
    }
    std::vector<std::byte> removal_input;
    std::vector<pwm::handle_t> removal_fds;
    if (!drain_client(client, removal_input, removal_fds)) {
        return false;
    }
    bool saw_remove = false;
    pwm::usize removal_offset = 0;
    while (removal_offset + sizeof(wayland::message_header) <= removal_input.size()) {
        auto header = wayland::decode_header(
            std::span<const std::byte>{removal_input}.subspan(removal_offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{removal_input}.subspan(
            removal_offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 2 && header->opcode == 1) {
            auto event = generated::wl_registry::event_global_remove::decode(reader);
            if (!event) {
                return false;
            }
            saw_remove = std::get<0>(event->arguments) == second_global;
        }
        removal_offset += header->size;
    }
    return saw_remove;
}

auto test_subsurface_state() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-subsurface.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 subcompositor_global = display.add_global("wl_subcompositor", 1);

    order_probe order;
    display.set_subsurface_order_callback(probe_order, &order);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(subcompositor_global, "wl_subcompositor", 1, 4);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.write_object(6));
    static_cast<void>(requests.write_object(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 1));
    static_cast<void>(requests.write_i32(-4));
    static_cast<void>(requests.write_i32(-5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 2));
    static_cast<void>(requests.write_object(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 3));
    static_cast<void>(requests.write_object(5));
    static_cast<void>(requests.end_message());
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    const auto all = display.all_subsurfaces();
    const auto children = display.subsurface_children(5);
    return all.size() == 1 && children.size() == 1 && all.front().surface == 6 &&
           all.front().parent == 5 && all.front().x == -4 && all.front().y == -5 &&
           order.calls == 2 && order.parent == 5 && order.surface == 6 && order.sibling == 5 &&
           !order.above;
}

auto test_desktop_protocols() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-desktop.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 idle_global = display.add_global("zwp_idle_inhibit_manager_v1", 1);
    const u32 shortcuts_global = display.add_global("zwp_keyboard_shortcuts_inhibit_manager_v1", 1);
    const u32 relative_global = display.add_global("zwp_relative_pointer_manager_v1", 1);
    const u32 constraints_global = display.add_global("zwp_pointer_constraints_v1", 1);
    const u32 tablet_global = display.add_global("zwp_tablet_manager_v2", 1);
    const u32 text_input_global = display.add_global("zwp_text_input_manager_v3", 1);
    const u32 gestures_global = display.add_global("zwp_pointer_gestures_v1", 3);
    const u32 idle_notify_global = display.add_global("ext_idle_notifier_v1", 1);
    const u32 lock_global = display.add_global("ext_session_lock_manager_v1", 1);
    lock_probe lock;
    display.set_session_lock_callback(probe_lock, &lock);
    const u32 cursor_shape_global = display.add_global("wp_cursor_shape_manager_v1", 1);
    const u32 single_pixel_global = display.add_global("wp_single_pixel_buffer_manager_v1", 1);
    const u32 commit_timing_global = display.add_global("wp_commit_timing_manager_v1", 1);
    const u32 tearing_global = display.add_global("wp_tearing_control_manager_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(idle_global, "zwp_idle_inhibit_manager_v1", 1, 4);
    bind_global(shortcuts_global, "zwp_keyboard_shortcuts_inhibit_manager_v1", 1, 5);
    bind_global(relative_global, "zwp_relative_pointer_manager_v1", 1, 6);
    bind_global(constraints_global, "zwp_pointer_constraints_v1", 1, 7);
    bind_global(tablet_global, "zwp_tablet_manager_v2", 1, 14);
    bind_global(text_input_global, "zwp_text_input_manager_v3", 1, 15);
    bind_global(gestures_global, "zwp_pointer_gestures_v1", 3, 18);
    bind_global(idle_notify_global, "ext_idle_notifier_v1", 1, 19);
    bind_global(lock_global, "ext_session_lock_manager_v1", 1, 20);
    bind_global(cursor_shape_global, "wp_cursor_shape_manager_v1", 1, 25);
    bind_global(single_pixel_global, "wp_single_pixel_buffer_manager_v1", 1, 26);
    bind_global(commit_timing_global, "wp_commit_timing_manager_v1", 1, 27);
    bind_global(tearing_global, "wp_tearing_control_manager_v1", 1, 28);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 1));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 2));
    static_cast<void>(requests.write_new_id(13));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(12, 2));
    static_cast<void>(requests.write_object(99));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(14, 0));
    static_cast<void>(requests.write_new_id(16));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(15, 1));
    static_cast<void>(requests.write_new_id(17));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(18, 0));
    static_cast<void>(requests.write_new_id(21));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(19, 1));
    static_cast<void>(requests.write_new_id(22));
    static_cast<void>(requests.write_u32(1000));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(20, 1));
    static_cast<void>(requests.write_new_id(23));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(23, 1));
    static_cast<void>(requests.write_new_id(24));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(25, 1));
    static_cast<void>(requests.write_new_id(33));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(26, 1));
    static_cast<void>(requests.write_new_id(34));
    static_cast<void>(requests.write_u32(0x10));
    static_cast<void>(requests.write_u32(0x20));
    static_cast<void>(requests.write_u32(0x30));
    static_cast<void>(requests.write_u32(0xff));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(27, 1));
    static_cast<void>(requests.write_new_id(35));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(28, 1));
    static_cast<void>(requests.write_new_id(36));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(33, 1));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_u32(9));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(35, 0));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(36, 0));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(17, 1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(17, 7));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(9) == nullptr || server.objects().find(10) == nullptr ||
        server.objects().find(11) == nullptr || server.objects().find(12) == nullptr ||
        server.objects().find(13) == nullptr || server.objects().find(16) == nullptr ||
        server.objects().find(17) == nullptr || server.objects().find(21) == nullptr ||
        server.objects().find(22) == nullptr || server.objects().find(23) == nullptr ||
        server.objects().find(24) == nullptr || server.objects().find(33) == nullptr ||
        server.objects().find(34) == nullptr || server.objects().find(35) == nullptr ||
        server.objects().find(36) == nullptr) {
        return false;
    }
    const auto pixels = display.buffer_pixels(34);
    if (!pixels || pixels->size() != 4 || (*pixels)[0] != std::byte{0x10} ||
        (*pixels)[1] != std::byte{0x20} || (*pixels)[2] != std::byte{0x30} ||
        (*pixels)[3] != std::byte{0xff}) {
        return false;
    }
    if (display.cursor_shape(33) != 9) {
        return false;
    }
    if (display.commit_timer(35) != ((static_cast<pwm::u64>(1) << 32U) | 2U)) {
        return false;
    }
    if (display.tearing_hint(36) != 1) {
        return false;
    }
    const auto constraint = display.pointer_constraint(8);
    if (!constraint || !*constraint) {
        return false;
    }
    if (lock.calls < 1 || !lock.locked || lock.surface != 8) {
        return false;
    }
    if (display.pointer_region(8) != 99) {
        return false;
    }
    wayland::protocol_writer unlock;
    static_cast<void>(unlock.begin_message(23, 2));
    static_cast<void>(unlock.end_message());
    auto unlock_sent = client.send(unlock.bytes(), unlock.fds());
    if (!unlock_sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    if (lock.locked) {
        return false;
    }
    static_cast<void>(display.send_keyboard_enter(8));
    if (auto relative = display.send_relative_motion(1, 2, 3.0, 4.0, 3.0, 4.0);
        !relative || !server.flush()) {
        return false;
    }
    if (!display.send_text_input_preedit_at("abc", 1) || !server.flush()) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 active = 0;
    pwm::u32 locked = 0;
    pwm::u32 confined = 0;
    pwm::u32 relative = 0;
    pwm::u32 text_enter = 0;
    pwm::u32 text_done = 0;
    pwm::u32 text_preedit = 0;
    pwm::u32 locked_event = 0;
    pwm::u32 configure_event = 0;
    pwm::u32 tablet_added = 0;
    pwm::u32 tool_added = 0;
    pwm::u32 pad_added = 0;
    object_id tablet_id = 0;
    object_id tool_id = 0;
    object_id pad_id = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 10 && header->opcode == 0) {
            ++active;
        } else if (header->object == 12 && header->opcode == 0) {
            ++locked;
        } else if (header->object == 13 && header->opcode == 0) {
            ++confined;
        } else if (header->object == 23 && header->opcode == 0) {
            ++locked_event;
        } else if (header->object == 24 && header->opcode == 0) {
            ++configure_event;
        } else if (header->object == 16 && header->opcode == 0) {
            auto event = generated::zwp_tablet_seat_v2::event_tablet_added::decode(reader);
            if (!event) {
                return false;
            }
            tablet_id = std::get<0>(event->arguments);
            ++tablet_added;
        } else if (header->object == 16 && header->opcode == 1) {
            auto event = generated::zwp_tablet_seat_v2::event_tool_added::decode(reader);
            if (!event) {
                return false;
            }
            tool_id = std::get<0>(event->arguments);
            ++tool_added;
        } else if (header->object == 16 && header->opcode == 2) {
            auto event = generated::zwp_tablet_seat_v2::event_pad_added::decode(reader);
            if (!event) {
                return false;
            }
            pad_id = std::get<0>(event->arguments);
            ++pad_added;
        } else if (header->object == 17 && header->opcode == 0) {
            ++text_enter;
        } else if (header->object == 17 && header->opcode == 2) {
            auto event = generated::zwp_text_input_v3::event_preedit_string::decode(reader);
            if (!event) {
                return false;
            }
            if (std::get<0>(event->arguments) != "abc" || std::get<1>(event->arguments) != 1 ||
                std::get<2>(event->arguments) != 1) {
                return false;
            }
            ++text_preedit;
        } else if (header->object == 17 && header->opcode == 5) {
            ++text_done;
        } else if (header->object == 11 && header->opcode == 0) {
            auto event = generated::zwp_relative_pointer_v1::event_relative_motion::decode(reader);
            if (!event) {
                return false;
            }
            ++relative;
        }
        offset += header->size;
    }
    return active == 1 && locked == 1 && confined == 1 && relative == 1 && text_enter == 1 &&
           text_done == 2 && text_preedit == 1;
}

auto test_staging_extensions() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-staging.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 xdg_global = display.add_global("xdg_wm_base", 1);
    const u32 dialog_global = display.add_global("xdg_wm_dialog_v1", 1);
    const u32 foreign_global = display.add_global("ext_foreign_toplevel_list_v1", 1);
    const u32 session_global = display.add_global("xdg_session_manager_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(xdg_global, "xdg_wm_base", 1, 4);
    bind_global(dialog_global, "xdg_wm_dialog_v1", 1, 5);
    bind_global(foreign_global, "ext_foreign_toplevel_list_v1", 1, 6);
    bind_global(session_global, "xdg_session_manager_v1", 1, 7);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(12, 1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 1));
    static_cast<void>(requests.write_new_id(13));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.write_string(""));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(13, 2));
    static_cast<void>(requests.write_new_id(14));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.write_string("main"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(13, 3));
    static_cast<void>(requests.write_new_id(15));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.write_string("second"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(14, 1));
    static_cast<void>(requests.write_string("renamed"));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    for (const object_id id : {6U, 7U, 8U, 9U, 10U, 12U, 13U, 14U, 15U}) {
        if (server.objects().find(id) == nullptr) {
            return false;
        }
    }
    if (display.dialog_modal(12) != true) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    object_id handle = 0;
    std::string identifier;
    pwm::u32 handle_done = 0;
    pwm::u32 created = 0;
    std::string created_id;
    pwm::u32 restored = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 6 && header->opcode == 0) {
            auto event = generated::ext_foreign_toplevel_list_v1::event_toplevel::decode(reader);
            if (!event) {
                return false;
            }
            handle = std::get<0>(event->arguments);
        } else if (header->object == handle && header->opcode == 4) {
            auto event =
                generated::ext_foreign_toplevel_handle_v1::event_identifier::decode(reader);
            if (!event) {
                return false;
            }
            identifier = std::get<0>(event->arguments);
        } else if (header->object == handle && header->opcode == 1) {
            ++handle_done;
        } else if (header->object == 13 && header->opcode == 0) {
            auto event = generated::xdg_session_v1::event_created::decode(reader);
            if (!event) {
                return false;
            }
            created_id = std::get<0>(event->arguments);
            ++created;
        } else if (header->object == 15 && header->opcode == 0) {
            ++restored;
        }
        offset += header->size;
    }
    return handle != 0 && identifier == "powerwm-toplevel-10" && handle_done == 1 && created == 1 &&
           created_id == "powerwm-session-13" && restored == 1;
}

auto test_workspace_and_drag() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-workspace.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 xdg_global = display.add_global("xdg_wm_base", 1);
    const u32 content_global = display.add_global("wp_content_type_manager_v1", 1);
    const u32 drag_global = display.add_global("xdg_toplevel_drag_manager_v1", 1);
    const u32 workspace_global = display.add_global("ext_workspace_manager_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(xdg_global, "xdg_wm_base", 1, 4);
    bind_global(content_global, "wp_content_type_manager_v1", 1, 5);
    bind_global(drag_global, "xdg_toplevel_drag_manager_v1", 1, 6);
    bind_global(workspace_global, "ext_workspace_manager_v1", 1, 7);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(11, 1));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(12, 1));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.write_i32(7));
    static_cast<void>(requests.write_i32(-3));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(11) == nullptr || server.objects().find(12) == nullptr) {
        return false;
    }
    if (display.content_type(11) != 2) {
        return false;
    }
    const auto attachment = display.toplevel_drag_attachment(12, 8);
    if (!attachment || attachment->first != 7 || attachment->second != -3) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    object_id group_id = 0;
    object_id workspace_id = 0;
    pwm::u32 done_count = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 7 && header->opcode == 0) {
            auto event = generated::ext_workspace_manager_v1::event_workspace_group::decode(reader);
            if (!event) {
                return false;
            }
            group_id = std::get<0>(event->arguments);
        } else if (header->object == 7 && header->opcode == 1) {
            auto event = generated::ext_workspace_manager_v1::event_workspace::decode(reader);
            if (!event) {
                return false;
            }
            workspace_id = std::get<0>(event->arguments);
        } else if (header->object == 7 && header->opcode == 2) {
            ++done_count;
        }
        offset += header->size;
    }
    if (group_id == 0 || workspace_id == 0 || done_count != 1) {
        return false;
    }
    if (server.objects().find(group_id) == nullptr ||
        server.objects().find(workspace_id) == nullptr) {
        return false;
    }
    if (display.workspace_active(workspace_id) != true) {
        return false;
    }

    wayland::protocol_writer second;
    static_cast<void>(second.begin_message(group_id, 0));
    static_cast<void>(second.write_string("extra"));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(workspace_id, 2));
    static_cast<void>(second.end_message());
    static_cast<void>(second.begin_message(workspace_id, 3));
    static_cast<void>(second.write_object(20));
    static_cast<void>(second.end_message());
    auto second_sent = client.send(second.bytes(), second.fds());
    if (!second_sent || !server.receive_available() || !server.dispatch_available() ||
        !server.flush()) {
        return false;
    }
    if (display.workspace_active(workspace_id) != false) {
        return false;
    }
    if (display.workspace_output(workspace_id) != 20) {
        return false;
    }

    std::vector<std::byte> second_input;
    std::vector<pwm::handle_t> second_fds;
    if (!drain_client(client, second_input, second_fds)) {
        return false;
    }
    object_id created_workspace = 0;
    pwm::u32 second_done = 0;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= second_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{second_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{second_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 7 && header->opcode == 1) {
            auto event = generated::ext_workspace_manager_v1::event_workspace::decode(reader);
            if (!event) {
                return false;
            }
            created_workspace = std::get<0>(event->arguments);
        } else if (header->object == 7 && header->opcode == 2) {
            ++second_done;
        }
        offset += header->size;
    }
    return created_workspace != 0 && second_done == 1 &&
           server.objects().find(created_workspace) != nullptr &&
           display.workspace_active(created_workspace) == false;
}

auto test_alpha_fifo_icon() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-alpha.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 alpha_global = display.add_global("wp_alpha_modifier_v1", 1);
    const u32 fifo_global = display.add_global("wp_fifo_manager_v1", 1);
    const u32 icon_global = display.add_global("xdg_toplevel_icon_manager_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(alpha_global, "wp_alpha_modifier_v1", 1, 4);
    bind_global(fifo_global, "wp_fifo_manager_v1", 1, 5);
    bind_global(icon_global, "xdg_toplevel_icon_manager_v1", 1, 6);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 1));
    static_cast<void>(requests.write_u32(0x8000));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 1));
    static_cast<void>(requests.write_string("app"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 2));
    static_cast<void>(requests.write_object(11));
    static_cast<void>(requests.write_i32(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 2));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.write_object(12));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(8) == nullptr || server.objects().find(9) == nullptr ||
        server.objects().find(10) == nullptr) {
        return false;
    }
    if (display.alpha_multiplier(7) != 0x8000) {
        return false;
    }
    const auto barrier = display.fifo_barrier(7);
    if (!barrier || !barrier->first || !barrier->second) {
        return false;
    }
    if (display.icon_name(10) != "app" || display.icon_buffer_scale(10) != 2) {
        return false;
    }
    if (display.toplevel_icon(12) != 10) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 icon_size = 0;
    pwm::i32 reported_size = 0;
    pwm::u32 icon_done = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 6 && header->opcode == 0) {
            auto event = generated::xdg_toplevel_icon_manager_v1::event_icon_size::decode(reader);
            if (!event) {
                return false;
            }
            reported_size = std::get<0>(event->arguments);
            ++icon_size;
        } else if (header->object == 6 && header->opcode == 1) {
            ++icon_done;
        }
        offset += header->size;
    }
    return icon_size == 1 && reported_size == 32 && icon_done == 1;
}

auto test_staging_effects() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-effects.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 transient_global = display.add_global("ext_transient_seat_manager_v1", 1);
    const u32 background_global = display.add_global("ext_background_effect_manager_v1", 1);
    const u32 warp_global = display.add_global("wp_pointer_warp_v1", 1);
    const u32 bell_global = display.add_global("xdg_system_bell_v1", 1);

    warp_probe warp;
    bell_probe bell;
    display.set_pointer_warp_callback(probe_warp, &warp);
    display.set_bell_callback(probe_bell, &bell);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(transient_global, "ext_transient_seat_manager_v1", 1, 4);
    bind_global(background_global, "ext_background_effect_manager_v1", 1, 5);
    bind_global(warp_global, "wp_pointer_warp_v1", 1, 6);
    bind_global(bell_global, "xdg_system_bell_v1", 1, 7);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 1));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.write_object(11));
    static_cast<void>(requests.write_fixed(12.5));
    static_cast<void>(requests.write_fixed(-3.25));
    static_cast<void>(requests.write_u32(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 1));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(9) == nullptr || server.objects().find(12) == nullptr) {
        return false;
    }
    if (display.blur_region(8) != 10) {
        return false;
    }
    if (warp.surface != 8 || warp.pointer != 11 || warp.x != 12.5 || warp.y != -3.25 ||
        warp.serial != 7) {
        return false;
    }
    if (bell.surface != 8 || bell.rings != 1) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    u32 seat_global = 0;
    std::string seat_interface;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 12 && header->opcode == 0) {
            auto event = generated::ext_transient_seat_v1::event_ready::decode(reader);
            if (!event) {
                return false;
            }
            seat_global = std::get<0>(event->arguments);
        } else if (header->object == 2 && header->opcode == 0) {
            auto event = generated::wl_registry::event_global::decode(reader);
            if (!event) {
                return false;
            }
            if (std::get<1>(event->arguments) == "wl_seat") {
                seat_global = std::get<0>(event->arguments);
                seat_interface = std::get<1>(event->arguments);
            }
        }
        offset += header->size;
    }
    if (seat_global == 0 || seat_interface != "wl_seat") {
        return false;
    }

    wayland::protocol_writer bind_seat;
    static_cast<void>(bind_seat.begin_message(2, 0));
    static_cast<void>(bind_seat.write_u32(seat_global));
    static_cast<void>(bind_seat.write_string("wl_seat"));
    static_cast<void>(bind_seat.write_u32(1));
    static_cast<void>(bind_seat.write_new_id(13));
    static_cast<void>(bind_seat.end_message());
    static_cast<void>(bind_seat.begin_message(12, 0));
    static_cast<void>(bind_seat.end_message());
    auto seat_sent = client.send(bind_seat.bytes(), bind_seat.fds());
    if (!seat_sent || !server.receive_available() || !server.dispatch_available() ||
        !server.flush()) {
        return false;
    }
    return server.objects().find(13) != nullptr && server.objects().find(12) == nullptr;
}

auto test_misc_protocols() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-misc.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 color_global = display.add_global("wp_color_representation_manager_v1", 1);
    const u32 tag_global = display.add_global("xdg_toplevel_tag_manager_v1", 1);
    const u32 xwayland_global = display.add_global("xwayland_shell_v1", 1);
    const u32 timestamps_global = display.add_global("zwp_input_timestamps_manager_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(color_global, "wp_color_representation_manager_v1", 1, 4);
    bind_global(tag_global, "xdg_toplevel_tag_manager_v1", 1, 5);
    bind_global(xwayland_global, "xwayland_shell_v1", 1, 6);
    bind_global(timestamps_global, "zwp_input_timestamps_manager_v1", 1, 7);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 1));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 2));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.write_string("tag"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 2));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.write_string("desc"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(11, 0));
    static_cast<void>(requests.write_u32(5));
    static_cast<void>(requests.write_u32(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 2));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.write_object(13));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(9) == nullptr || server.objects().find(11) == nullptr ||
        server.objects().find(12) == nullptr) {
        return false;
    }
    if (display.alpha_mode(8) != 2) {
        return false;
    }
    const auto range = display.coefficients_and_range(8);
    if (!range || range->first != 1 || range->second != 1) {
        return false;
    }
    if (display.toplevel_tag(10) != "tag" || display.toplevel_description(10) != "desc") {
        return false;
    }
    const auto serial = display.xwayland_serial(8);
    if (!serial || serial->first != 5 || serial->second != 6) {
        return false;
    }
    if (!display.send_input_timestamps(1, 2, 3) || !server.flush()) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 alpha_supported = 0;
    pwm::u32 ranges_supported = 0;
    pwm::u32 color_done = 0;
    pwm::u32 timestamp_events = 0;
    pwm::u32 ts_hi = 0;
    pwm::u32 ts_lo = 0;
    pwm::u32 ts_ns = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 4 && header->opcode == 0) {
            ++alpha_supported;
        } else if (header->object == 4 && header->opcode == 1) {
            ++ranges_supported;
        } else if (header->object == 4 && header->opcode == 2) {
            ++color_done;
        } else if (header->object == 12 && header->opcode == 0) {
            auto event = generated::zwp_input_timestamps_v1::event_timestamp::decode(reader);
            if (!event) {
                return false;
            }
            ts_hi = std::get<0>(event->arguments);
            ts_lo = std::get<1>(event->arguments);
            ts_ns = std::get<2>(event->arguments);
            ++timestamp_events;
        }
        offset += header->size;
    }
    return alpha_supported == 1 && ranges_supported == 1 && color_done == 1 &&
           timestamp_events == 1 && ts_hi == 1 && ts_lo == 2 && ts_ns == 3;
}

auto test_security_and_lease() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-security.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 security_global = display.add_global("wp_security_context_manager_v1", 1);
    const u32 lease_global = display.add_global("wp_drm_lease_device_v1", 1);

    auto pipe_result = transport::create_pipe();
    if (!pipe_result) {
        return false;
    }

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(security_global, "wp_security_context_manager_v1", 1, 3);
    bind_global(lease_global, "wp_drm_lease_device_v1", 1, 4);
    static_cast<void>(requests.begin_message(3, 1));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.write_fd(pipe_result->read.fd()));
    static_cast<void>(requests.write_fd(pipe_result->write.fd()));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_string("powerwm-test"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 2));
    static_cast<void>(requests.write_string("demo"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 4));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(5) == nullptr || server.objects().find(6) == nullptr ||
        server.objects().find(7) == nullptr) {
        return false;
    }
    if (display.security_context_committed(5) != true ||
        display.security_context_app_id(5) != "demo") {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 drm_fd_events = 0;
    pwm::u32 device_done = 0;
    pwm::u32 lease_fd_events = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        if (header->object == 4 && header->opcode == 0) {
            ++drm_fd_events;
        } else if (header->object == 4 && header->opcode == 2) {
            ++device_done;
        } else if (header->object == 7 && header->opcode == 0) {
            ++lease_fd_events;
        }
        offset += header->size;
    }
    return drm_fd_events == 1 && device_done == 1 && lease_fd_events == 1 && fds.size() >= 2;
}

auto test_data_control() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-data-control.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 control_global = display.add_global("ext_data_control_manager_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(control_global));
    static_cast<void>(requests.write_string("ext_data_control_manager_v1"));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_string("text/plain"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 1));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 0));
    static_cast<void>(requests.write_object(4));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(4) == nullptr || server.objects().find(5) == nullptr) {
        return false;
    }
    const auto selection = display.data_control_selection(5);
    if (!selection || *selection == 0) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    object_id offer_id = 0;
    object_id selected_offer = 0;
    pwm::u32 mime_count = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 5 && header->opcode == 0) {
            auto event = generated::ext_data_control_device_v1::event_data_offer::decode(reader);
            if (!event) {
                return false;
            }
            offer_id = std::get<0>(event->arguments);
        } else if (header->object == 5 && header->opcode == 1) {
            auto event = generated::ext_data_control_device_v1::event_selection::decode(reader);
            if (!event) {
                return false;
            }
            selected_offer = std::get<0>(event->arguments);
        } else if (header->object == offer_id && header->opcode == 0) {
            auto event = generated::ext_data_control_offer_v1::event_offer::decode(reader);
            if (!event) {
                return false;
            }
            if (std::get<0>(event->arguments) == "text/plain") {
                ++mime_count;
            }
        }
        offset += header->size;
    }
    if (offer_id == 0 || selected_offer != offer_id || mime_count != 1) {
        return false;
    }

    auto pipe_result = transport::create_pipe();
    if (!pipe_result) {
        return false;
    }
    wayland::protocol_writer receive;
    static_cast<void>(receive.begin_message(offer_id, 0));
    static_cast<void>(receive.write_string("text/plain"));
    static_cast<void>(receive.write_fd(pipe_result->read.fd()));
    static_cast<void>(receive.end_message());
    auto receive_sent = client.send(receive.bytes(), receive.fds());
    if (!receive_sent || !server.receive_available() || !server.dispatch_available() ||
        !server.flush()) {
        return false;
    }

    std::vector<std::byte> send_input;
    std::vector<pwm::handle_t> send_fds;
    if (!drain_client(client, send_input, send_fds)) {
        return false;
    }
    bool saw_send = false;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= send_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{send_input}.subspan(offset));
        if (!header) {
            return false;
        }
        if (header->object == 4 && header->opcode == 0) {
            saw_send = true;
        }
        offset += header->size;
    }
    return saw_send && !send_fds.empty();
}

auto test_grab_sync_fullscreen() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-grab.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 grab_global = display.add_global("zwp_xwayland_keyboard_grab_manager_v1", 1);
    const u32 fullscreen_global = display.add_global("zwp_fullscreen_shell_v1", 1);
    const u32 syncobj_global = display.add_global("wp_linux_drm_syncobj_manager_v1", 1);

    auto pipe_result = transport::create_pipe();
    if (!pipe_result) {
        return false;
    }

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(grab_global, "zwp_xwayland_keyboard_grab_manager_v1", 1, 4);
    bind_global(fullscreen_global, "zwp_fullscreen_shell_v1", 1, 5);
    bind_global(syncobj_global, "wp_linux_drm_syncobj_manager_v1", 1, 6);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 1));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 2));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_i32(60));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 2));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_fd(pipe_result->read.fd()));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 1));
    static_cast<void>(requests.write_object(11));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 2));
    static_cast<void>(requests.write_object(11));
    static_cast<void>(requests.write_u32(3));
    static_cast<void>(requests.write_u32(4));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(8) == nullptr || server.objects().find(9) == nullptr ||
        server.objects().find(10) == nullptr || server.objects().find(11) == nullptr) {
        return false;
    }
    if (display.keyboard_grab(7) != true) {
        return false;
    }
    if (display.fullscreen_surface() != 7) {
        return false;
    }
    const auto acquire = display.syncobj_acquire(7);
    const auto release = display.syncobj_release(7);
    if (!acquire || acquire->first != 11 || acquire->second != ((pwm::u64{1} << 32U) | 2U)) {
        return false;
    }
    if (!release || release->first != 11 || release->second != ((pwm::u64{3} << 32U) | 4U)) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 capability = 0;
    pwm::u32 mode_successful = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        if (header->object == 5 && header->opcode == 0) {
            ++capability;
        } else if (header->object == 9 && header->opcode == 0) {
            ++mode_successful;
        }
        offset += header->size;
    }
    return capability == 1 && mode_successful == 1;
}

auto test_capture_and_explicit_sync() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-capture.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 source_global = display.add_global("ext_output_image_capture_source_manager_v1", 1);
    const u32 capture_global = display.add_global("ext_image_copy_capture_manager_v1", 1);
    const u32 explicit_global = display.add_global("zwp_linux_explicit_synchronization_v1", 1);

    auto pipe_result = transport::create_pipe();
    if (!pipe_result) {
        return false;
    }

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(source_global, "ext_output_image_capture_source_manager_v1", 1, 4);
    bind_global(capture_global, "ext_image_copy_capture_manager_v1", 1, 5);
    bind_global(explicit_global, "zwp_linux_explicit_synchronization_v1", 1, 6);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.write_object(14));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 0));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 0));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 1));
    static_cast<void>(requests.write_object(11));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 2));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(64));
    static_cast<void>(requests.write_i32(64));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(12, 1));
    static_cast<void>(requests.write_fd(pipe_result->read.fd()));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(12, 2));
    static_cast<void>(requests.write_new_id(13));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    for (const object_id id : {8U, 9U, 10U, 12U, 13U}) {
        if (server.objects().find(id) == nullptr) {
            return false;
        }
    }
    if (display.capture_source(8) != 14) {
        return false;
    }
    if (display.explicit_acquire_fence(7) != true) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 buffer_size = 0;
    pwm::u32 shm_format = 0;
    pwm::u32 session_done = 0;
    pwm::u32 frame_events = 0;
    pwm::u32 frame_failed = 0;
    pwm::u32 release_events = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        if (header->object == 9 && header->opcode == 0) {
            ++buffer_size;
        } else if (header->object == 9 && header->opcode == 1) {
            ++shm_format;
        } else if (header->object == 9 && header->opcode == 4) {
            ++session_done;
        } else if (header->object == 10 && header->opcode == 4) {
            ++frame_failed;
        } else if (header->object == 10 && header->opcode <= 3) {
            ++frame_events;
        } else if (header->object == 13 && header->opcode == 1) {
            ++release_events;
        }
        offset += header->size;
    }
    return buffer_size == 1 && shm_format == 1 && session_done == 1 && frame_events == 0 &&
           frame_failed == 1 && release_events == 1;
}

auto test_color_management() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-color.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 color_global = display.add_global("wp_color_manager_v1", 3);

    auto pipe_result = transport::create_pipe();
    if (!pipe_result) {
        return false;
    }

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(color_global, "wp_color_manager_v1", 3, 4);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.write_object(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.write_u32(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 5));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 1));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 3));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 5));
    static_cast<void>(requests.write_u32(2000));
    static_cast<void>(requests.write_u32(500));
    static_cast<void>(requests.write_u32(100));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 0));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(11, 1));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 4));
    static_cast<void>(requests.write_new_id(13));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(13, 1));
    static_cast<void>(requests.write_fd(pipe_result->read.fd()));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.write_u32(128));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    for (const object_id id : {6U, 8U, 9U, 10U, 11U, 12U, 13U}) {
        if (server.objects().find(id) == nullptr) {
            return false;
        }
    }
    const auto surface_description = display.color_surface_description(5);
    if (!surface_description || surface_description->first != 7 ||
        surface_description->second != 2) {
        return false;
    }
    if (display.color_description_ready(9) != true || display.color_description_ready(12) != true) {
        return false;
    }
    if (display.color_icc_size(13) != 128) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 manager_supported = 0;
    pwm::u32 manager_done = 0;
    pwm::u32 ready_count = 0;
    pwm::u32 info_primaries = 0;
    pwm::u32 info_tf = 0;
    pwm::u32 info_luminances = 0;
    pwm::u32 info_done = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        if (header->object == 4 && header->opcode <= 3) {
            ++manager_supported;
        } else if (header->object == 4 && header->opcode == 4) {
            ++manager_done;
        } else if ((header->object == 9 || header->object == 12) && header->opcode == 2) {
            ++ready_count;
        } else if (header->object == 10 && header->opcode == 3) {
            ++info_primaries;
        } else if (header->object == 10 && header->opcode == 5) {
            ++info_tf;
        } else if (header->object == 10 && header->opcode == 6) {
            ++info_luminances;
        } else if (header->object == 10 && header->opcode == 0) {
            ++info_done;
        }
        offset += header->size;
    }
    return manager_supported == 4 && manager_done == 1 && ready_count == 2 && info_primaries == 1 &&
           info_tf == 1 && info_luminances == 1 && info_done == 1;
}

auto test_live_events() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-live.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 gestures_global = display.add_global("zwp_pointer_gestures_v1", 3);
    const u32 tablet_global = display.add_global("zwp_tablet_manager_v2", 1);
    const u32 idle_global = display.add_global("ext_idle_notifier_v1", 1);
    const u32 activation_global = display.add_global("xdg_activation_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(gestures_global, "zwp_pointer_gestures_v1", 3, 4);
    bind_global(tablet_global, "zwp_tablet_manager_v2", 1, 5);
    bind_global(idle_global, "ext_idle_notifier_v1", 1, 6);
    bind_global(activation_global, "xdg_activation_v1", 1, 13);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 3));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 1));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.write_u32(50));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(13, 2));
    static_cast<void>(requests.write_string("powerwm-token"));
    static_cast<void>(requests.write_object(7));
    static_cast<void>(requests.end_message());

    activation_probe activation;
    cursor_probe cursor;
    display.set_activation_callback(probe_activation, &activation);
    display.set_cursor_callback(probe_cursor, &cursor);
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    for (const object_id id : {8U, 9U, 10U, 11U, 12U}) {
        if (server.objects().find(id) == nullptr) {
            return false;
        }
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    object_id tool = 0;
    object_id tablet = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 8 && header->opcode == 0) {
            auto event = generated::zwp_tablet_seat_v2::event_tablet_added::decode(reader);
            if (!event) {
                return false;
            }
            tablet = std::get<0>(event->arguments);
        } else if (header->object == 8 && header->opcode == 1) {
            auto event = generated::zwp_tablet_seat_v2::event_tool_added::decode(reader);
            if (!event) {
                return false;
            }
            tool = std::get<0>(event->arguments);
        }
        offset += header->size;
    }
    if (tool == 0 || tablet == 0 || display.first_tablet_tool() != tool) {
        return false;
    }
    wayland::protocol_writer cursor_request;
    static_cast<void>(cursor_request.begin_message(tool, 0));
    static_cast<void>(cursor_request.write_u32(1));
    static_cast<void>(cursor_request.write_object(7));
    static_cast<void>(cursor_request.write_i32(5));
    static_cast<void>(cursor_request.write_i32(6));
    static_cast<void>(cursor_request.end_message());
    auto cursor_sent = client.send(cursor_request.bytes(), cursor_request.fds());
    if (!cursor_sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    if (activation.calls != 1 || activation.surface != 7) {
        return false;
    }
    if (cursor.calls != 1 || cursor.surface != 7 || cursor.hotspot_x != 5 ||
        cursor.hotspot_y != 6) {
        return false;
    }

    const auto swipe = wayland::gesture_kind::swipe;
    const auto pinch = wayland::gesture_kind::pinch;
    const auto hold = wayland::gesture_kind::hold;
    if (!display.send_gesture_begin(swipe, 1, 10, 7, 3) ||
        !display.send_gesture_update(swipe, 20, 5.0, 6.0, 1.0, 0.0) ||
        !display.send_gesture_end(swipe, 2, 30, false)) {
        return false;
    }
    if (!display.send_gesture_begin(pinch, 3, 40, 7, 2) ||
        !display.send_gesture_update(pinch, 50, 1.0, 2.0, 1.5, 0.25) ||
        !display.send_gesture_end(pinch, 4, 60, true)) {
        return false;
    }
    if (!display.send_gesture_begin(hold, 5, 70, 7, 4) ||
        !display.send_gesture_end(hold, 6, 80, false)) {
        return false;
    }
    if (!display.send_tablet_proximity_in(tool, 7, tablet, 7) ||
        !display.send_tablet_down(tool, 8) || !display.send_tablet_motion(tool, 1.5, 2.5) ||
        !display.send_tablet_pressure(tool, 100) ||
        !display.send_tablet_button(tool, 9, 0x110, true) || !display.send_tablet_frame(tool, 40) ||
        !display.send_tablet_up(tool) || !display.send_tablet_proximity_out(tool)) {
        return false;
    }
    if (!display.update_idle(100) || !display.update_idle(0) || !server.flush()) {
        return false;
    }

    std::vector<std::byte> events;
    std::vector<pwm::handle_t> event_fds;
    if (!drain_client(client, events, event_fds)) {
        return false;
    }
    pwm::u32 swipe_events = 0;
    pwm::u32 pinch_events = 0;
    pwm::u32 hold_begin = 0;
    pwm::u32 hold_end = 0;
    pwm::u32 tablet_events = 0;
    pwm::u32 idle_events = 0;
    pwm::u32 resumed_events = 0;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= events.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{events}.subspan(offset));
        if (!header) {
            return false;
        }
        if (header->object == 9) {
            ++swipe_events;
        } else if (header->object == 10) {
            ++pinch_events;
        } else if (header->object == 11 && header->opcode == 0) {
            ++hold_begin;
        } else if (header->object == 11 && header->opcode == 1) {
            ++hold_end;
        } else if (header->object == tool) {
            ++tablet_events;
        } else if (header->object == 12 && header->opcode == 0) {
            ++idle_events;
        } else if (header->object == 12 && header->opcode == 1) {
            ++resumed_events;
        }
        offset += header->size;
    }
    return swipe_events == 3 && pinch_events == 3 && hold_begin == 1 && hold_end == 1 &&
           tablet_events == 8 && idle_events == 1 && resumed_events == 1;
}

auto test_keyboard_delivery() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-keys.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 seat_global = display.add_global("wl_seat", 7);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(seat_global, "wl_seat", 7, 4);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(5));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(6) == nullptr) {
        return false;
    }
    if (!display.send_keyboard_enter(5) || !display.send_keyboard_key(3, 30, true) ||
        !display.send_keyboard_key(4, 30, false) || !server.flush()) {
        return false;
    }

    std::vector<std::byte> input;
    std::vector<pwm::handle_t> fds;
    if (!drain_client(client, input, fds)) {
        return false;
    }
    pwm::u32 keys = 0;
    pwm::u32 pressed = 0;
    pwm::u32 released = 0;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= input.size()) {
        auto header = wayland::decode_header(std::span<const std::byte>{input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 6 && header->opcode == 3) {
            auto event = generated::wl_keyboard::event_key::decode(reader);
            if (!event) {
                return false;
            }
            ++keys;
            if (std::get<3>(event->arguments) == 1) {
                ++pressed;
            } else {
                ++released;
            }
        }
        offset += header->size;
    }
    return keys == 2 && pressed == 1 && released == 1;
}

auto test_image_capture_pixels() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-capture-pixels.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 shm_global = display.add_global("wl_shm", 1);
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 xdg_global = display.add_global("xdg_wm_base", 1);
    const u32 source_global =
        display.add_global("ext_foreign_toplevel_image_capture_source_manager_v1", 1);
    const u32 capture_global = display.add_global("ext_image_copy_capture_manager_v1", 1);

    auto source_file = transport::create_anonymous_file("powerwm-capture-source", 64);
    auto target_file = transport::create_anonymous_file("powerwm-capture-target", 256);
    if (!source_file || !target_file) {
        return false;
    }
    auto source_map = transport::mapped_region::create(source_file->fd(), 0, 64, true);
    auto target_map = transport::mapped_region::create(target_file->fd(), 0, 256, true);
    if (!source_map || !target_map) {
        return false;
    }
    for (pwm::usize index = 0; index < 64; index += 4) {
        source_map->writable_data()[index] = std::byte{0x00};
        source_map->writable_data()[index + 1] = std::byte{0x00};
        source_map->writable_data()[index + 2] = std::byte{0xff};
        source_map->writable_data()[index + 3] = std::byte{0xff};
    }

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(shm_global, "wl_shm", 1, 3);
    bind_global(compositor_global, "wl_compositor", 4, 4);
    bind_global(xdg_global, "xdg_wm_base", 1, 5);
    bind_global(source_global, "ext_foreign_toplevel_image_capture_source_manager_v1", 1, 6);
    bind_global(capture_global, "ext_image_copy_capture_manager_v1", 1, 7);
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 2));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 1));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(11));
    static_cast<void>(requests.write_fd(source_file->fd()));
    static_cast<void>(requests.write_i32(64));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(11, 0));
    static_cast<void>(requests.write_new_id(12));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(4));
    static_cast<void>(requests.write_i32(4));
    static_cast<void>(requests.write_i32(16));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 1));
    static_cast<void>(requests.write_object(12));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(6, 0));
    static_cast<void>(requests.write_new_id(13));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 0));
    static_cast<void>(requests.write_new_id(14));
    static_cast<void>(requests.write_object(13));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(14, 0));
    static_cast<void>(requests.write_new_id(15));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(16));
    static_cast<void>(requests.write_fd(target_file->fd()));
    static_cast<void>(requests.write_i32(256));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(16, 0));
    static_cast<void>(requests.write_new_id(17));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(8));
    static_cast<void>(requests.write_i32(8));
    static_cast<void>(requests.write_i32(32));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(15, 1));
    static_cast<void>(requests.write_object(17));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(15, 2));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(8));
    static_cast<void>(requests.write_i32(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(15, 3));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(15) == nullptr || server.objects().find(17) == nullptr) {
        return false;
    }
    const auto captured = display.buffer_pixels(17);
    if (!captured || captured->size() != 256) {
        return false;
    }
    for (pwm::usize index = 0; index < captured->size(); index += 4) {
        if ((*captured)[index] != std::byte{0x00} || (*captured)[index + 1] != std::byte{0x00} ||
            (*captured)[index + 2] != std::byte{0xff} ||
            (*captured)[index + 3] != std::byte{0xff}) {
            return false;
        }
    }
    return true;
}

struct capture_probe {
    wayland::display_service* display = nullptr;
    bool called = false;
};

auto probe_capture_pixels(void* context, object_id buffer, u32 width, u32 height) -> bool {
    auto& probe = *static_cast<capture_probe*>(context);
    probe.called = true;
    auto pixels = probe.display->buffer_pixels_writable(buffer);
    if (!pixels) {
        return false;
    }
    const pwm::usize stride = probe.display->buffer_stride(buffer);
    if (stride == 0) {
        return false;
    }
    for (pwm::usize y = 0; y < height; ++y) {
        for (pwm::usize x = 0; x < width; ++x) {
            const pwm::usize index = y * stride + x * 4;
            if (index + 4 > pixels->size()) {
                return false;
            }
            (*pixels)[index] = std::byte{0x11};
            (*pixels)[index + 1] = std::byte{0x22};
            (*pixels)[index + 2] = std::byte{0x33};
            (*pixels)[index + 3] = std::byte{0x44};
        }
    }
    return true;
}

auto test_output_capture_callback() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-output-capture.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 shm_global = display.add_global("wl_shm", 1);
    const u32 source_global = display.add_global("ext_output_image_capture_source_manager_v1", 1);
    const u32 capture_global = display.add_global("ext_image_copy_capture_manager_v1", 1);

    capture_probe probe{&display};
    display.set_capture_pixels_callback(probe_capture_pixels, &probe);

    auto target_file = transport::create_anonymous_file("powerwm-output-capture", 16);
    if (!target_file) {
        return false;
    }

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(shm_global, "wl_shm", 1, 3);
    bind_global(source_global, "ext_output_image_capture_source_manager_v1", 1, 4);
    bind_global(capture_global, "ext_image_copy_capture_manager_v1", 1, 5);
    static_cast<void>(requests.begin_message(4, 0));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.write_object(11));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 0));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.write_object(6));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 0));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_fd(target_file->fd()));
    static_cast<void>(requests.write_i32(16));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(9, 0));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(2));
    static_cast<void>(requests.write_i32(2));
    static_cast<void>(requests.write_i32(8));
    static_cast<void>(requests.write_u32(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 1));
    static_cast<void>(requests.write_object(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 2));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(0));
    static_cast<void>(requests.write_i32(2));
    static_cast<void>(requests.write_i32(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 3));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (!probe.called) {
        return false;
    }
    const auto captured = display.buffer_pixels(10);
    if (!captured || captured->size() != 16) {
        return false;
    }
    for (pwm::usize index = 0; index < captured->size(); index += 4) {
        if ((*captured)[index] != std::byte{0x11} || (*captured)[index + 1] != std::byte{0x22} ||
            (*captured)[index + 2] != std::byte{0x33} ||
            (*captured)[index + 3] != std::byte{0x44}) {
            return false;
        }
    }
    return true;
}

auto test_input_panel_surface() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-panel.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 panel_global = display.add_global("zwp_input_panel_v1", 1);
    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(2, 0));
    static_cast<void>(requests.write_u32(panel_global));
    static_cast<void>(requests.write_string("zwp_input_panel_v1"));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_new_id(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(4));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.end_message());
    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available()) {
        return false;
    }
    return server.objects().find(3) != nullptr && server.objects().find(4) != nullptr;
}

auto test_layer_popup_assignment() -> bool {
    namespace transport = pwm::platform::wayland;
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-layer-popup.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto client_result = transport::connect_stream(path);
    if (!client_result) {
        return false;
    }
    auto client = std::move(*client_result);
    auto server_result = listener.accept();
    if (!server_result) {
        return false;
    }
    wayland::connection server{std::move(*server_result)};
    wayland::display_service display{server};
    if (!display.start()) {
        return false;
    }
    const u32 compositor_global = display.add_global("wl_compositor", 4);
    const u32 xdg_global = display.add_global("xdg_wm_base", 1);
    const u32 layer_global = display.add_global("zwlr_layer_shell_v1", 1);

    wayland::protocol_writer requests;
    static_cast<void>(requests.begin_message(1, 1));
    static_cast<void>(requests.write_new_id(2));
    static_cast<void>(requests.end_message());
    const auto bind_global = [&requests](u32 global, std::string_view interface, u32 version,
                                         u32 id) {
        static_cast<void>(requests.begin_message(2, 0));
        static_cast<void>(requests.write_u32(global));
        static_cast<void>(requests.write_string(interface));
        static_cast<void>(requests.write_u32(version));
        static_cast<void>(requests.write_new_id(id));
        static_cast<void>(requests.end_message());
    };
    bind_global(compositor_global, "wl_compositor", 4, 3);
    bind_global(xdg_global, "xdg_wm_base", 1, 4);
    bind_global(layer_global, "zwlr_layer_shell_v1", 1, 5);
    static_cast<void>(requests.begin_message(3, 0));
    static_cast<void>(requests.write_new_id(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 2));
    static_cast<void>(requests.write_new_id(7));
    static_cast<void>(requests.write_object(6));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(4, 1));
    static_cast<void>(requests.write_new_id(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 1));
    static_cast<void>(requests.write_i32(20));
    static_cast<void>(requests.write_i32(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 2));
    static_cast<void>(requests.write_i32(95));
    static_cast<void>(requests.write_i32(45));
    static_cast<void>(requests.write_i32(10));
    static_cast<void>(requests.write_i32(10));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(8, 5));
    static_cast<void>(requests.write_u32(3));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(7, 2));
    static_cast<void>(requests.write_new_id(9));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_object(8));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(5, 0));
    static_cast<void>(requests.write_new_id(10));
    static_cast<void>(requests.write_object(6));
    static_cast<void>(requests.write_object(0));
    static_cast<void>(requests.write_u32(1));
    static_cast<void>(requests.write_string("powerwm-test"));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 0));
    static_cast<void>(requests.write_u32(100));
    static_cast<void>(requests.write_u32(50));
    static_cast<void>(requests.end_message());
    static_cast<void>(requests.begin_message(10, 5));
    static_cast<void>(requests.write_object(9));
    static_cast<void>(requests.end_message());

    auto sent = client.send(requests.bytes(), requests.fds());
    if (!sent || !server.receive_available() || !server.dispatch_available() || !server.flush()) {
        return false;
    }
    if (server.objects().find(9) == nullptr || server.objects().find(10) == nullptr) {
        return false;
    }
    const auto bounds = display.popup_bounds(9);
    return display.popup_parent(9) == 6 && bounds && (*bounds)[0] == 80 && (*bounds)[1] == 40 &&
           (*bounds)[2] == 20 && (*bounds)[3] == 10;
}

auto test_xdg_foreign() -> bool {
    const auto path =
        (std::filesystem::temp_directory_path() / "powerwm-wayland-foreign.sock").string();
    auto listener_result = transport::listener::create(path);
    if (!listener_result) {
        return false;
    }
    auto listener = std::move(*listener_result);
    auto source_client_result = transport::connect_stream(path);
    auto destination_client_result = transport::connect_stream(path);
    if (!source_client_result || !destination_client_result) {
        return false;
    }
    auto source_client = std::move(*source_client_result);
    auto destination_client = std::move(*destination_client_result);
    auto source_server_result = listener.accept();
    auto destination_server_result = listener.accept();
    if (!source_server_result || !destination_server_result) {
        return false;
    }
    wayland::connection source_server{std::move(*source_server_result)};
    wayland::connection destination_server{std::move(*destination_server_result)};
    wayland::display_service source_display{source_server};
    wayland::display_service destination_display{destination_server};
    if (!source_display.start() || !destination_display.start()) {
        return false;
    }
    const u32 source_compositor = source_display.add_global("wl_compositor", 4);
    const u32 source_exporter = source_display.add_global("zxdg_exporter_v1", 1);
    const u32 destination_importer = destination_display.add_global("zxdg_importer_v1", 1);

    wayland::protocol_writer source_setup;
    static_cast<void>(source_setup.begin_message(1, 1));
    static_cast<void>(source_setup.write_new_id(2));
    static_cast<void>(source_setup.end_message());
    const auto bind_global = [](wayland::protocol_writer& writer, u32 global,
                                std::string_view interface, u32 version, u32 id) {
        static_cast<void>(writer.begin_message(2, 0));
        static_cast<void>(writer.write_u32(global));
        static_cast<void>(writer.write_string(interface));
        static_cast<void>(writer.write_u32(version));
        static_cast<void>(writer.write_new_id(id));
        static_cast<void>(writer.end_message());
    };
    bind_global(source_setup, source_compositor, "wl_compositor", 4, 3);
    bind_global(source_setup, source_exporter, "zxdg_exporter_v1", 1, 4);
    static_cast<void>(source_setup.begin_message(3, 0));
    static_cast<void>(source_setup.write_new_id(5));
    static_cast<void>(source_setup.end_message());
    static_cast<void>(source_setup.begin_message(4, 1));
    static_cast<void>(source_setup.write_new_id(6));
    static_cast<void>(source_setup.write_object(5));
    static_cast<void>(source_setup.end_message());
    auto source_sent = source_client.send(source_setup.bytes(), source_setup.fds());
    if (!source_sent || !source_server.receive_available() || !source_server.dispatch_available() ||
        !source_server.flush()) {
        return false;
    }
    std::vector<std::byte> source_input;
    std::vector<pwm::handle_t> source_fds;
    if (!drain_client(source_client, source_input, source_fds)) {
        return false;
    }
    std::string handle;
    pwm::usize offset = 0;
    while (offset + sizeof(wayland::message_header) <= source_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{source_input}.subspan(offset));
        if (!header) {
            return false;
        }
        const auto payload = std::span<const std::byte>{source_input}.subspan(
            offset + sizeof(wayland::message_header),
            header->size - sizeof(wayland::message_header));
        wayland::protocol_reader reader{payload, std::span<const pwm::handle_t>{}};
        if (header->object == 6 && header->opcode == 0) {
            auto event = generated::zxdg_exported_v1::event_handle::decode(reader);
            if (!event) {
                return false;
            }
            handle = std::string{std::get<0>(event->arguments)};
        }
        offset += header->size;
    }
    if (handle.empty()) {
        return false;
    }

    wayland::protocol_writer destination_setup;
    static_cast<void>(destination_setup.begin_message(1, 1));
    static_cast<void>(destination_setup.write_new_id(2));
    static_cast<void>(destination_setup.end_message());
    bind_global(destination_setup, destination_importer, "zxdg_importer_v1", 1, 3);
    static_cast<void>(destination_setup.begin_message(3, 1));
    static_cast<void>(destination_setup.write_new_id(4));
    static_cast<void>(destination_setup.write_string(handle));
    static_cast<void>(destination_setup.end_message());
    auto destination_sent =
        destination_client.send(destination_setup.bytes(), destination_setup.fds());
    if (!destination_sent || !destination_server.receive_available() ||
        !destination_server.dispatch_available() || !destination_server.flush()) {
        return false;
    }
    if (destination_server.objects().find(4) == nullptr) {
        return false;
    }

    wayland::protocol_writer destroy;
    static_cast<void>(destroy.begin_message(6, 0));
    static_cast<void>(destroy.end_message());
    auto destroyed = source_client.send(destroy.bytes(), destroy.fds());
    if (!destroyed || !source_server.receive_available() || !source_server.dispatch_available() ||
        !source_server.flush() || !destination_server.flush()) {
        return false;
    }
    std::vector<std::byte> destination_input;
    std::vector<pwm::handle_t> destination_fds;
    if (!drain_client(destination_client, destination_input, destination_fds)) {
        return false;
    }
    bool saw_destroyed = false;
    offset = 0;
    while (offset + sizeof(wayland::message_header) <= destination_input.size()) {
        auto header =
            wayland::decode_header(std::span<const std::byte>{destination_input}.subspan(offset));
        if (!header) {
            return false;
        }
        if (header->object == 4 && header->opcode == 0) {
            saw_destroyed = true;
        }
        offset += header->size;
    }
    return saw_destroyed;
}

auto test_generated_descriptors() -> bool {
    if (generated::wl_display::name != "wl_display" || generated::wl_display::request_count != 2 ||
        generated::wl_display::event_count != 2) {
        return false;
    }
    if (generated::wl_display::request_names[0] != "sync" ||
        generated::wl_display::request_handler_names[0] != "request_sync" ||
        generated::xdg_wm_base::name != "xdg_wm_base" ||
        generated::xdg_wm_base::request_names[2] != "get_xdg_surface") {
        return false;
    }

    generated::wl_display::event_delete_id event{};
    std::get<0>(event.arguments) = 55;
    wayland::protocol_writer writer;
    auto encoded = generated::wl_display::event_delete_id::encode(writer, 1, event);
    if (!encoded) {
        return false;
    }
    wayland::protocol_reader reader{writer.bytes().subspan(sizeof(wayland::message_header)),
                                    std::span<const pwm::handle_t>{}};
    auto decoded = generated::wl_display::event_delete_id::decode(reader);
    return decoded && std::get<0>(decoded->arguments) == 55;
}

}

int main() {
    if (!test_xml_parser()) {
        std::println(stderr, "xml parser test failed");
        return EXIT_FAILURE;
    }
    if (!test_wire_roundtrip()) {
        std::println(stderr, "wire roundtrip test failed");
        return EXIT_FAILURE;
    }
    if (!test_generated_dispatch()) {
        std::println(stderr, "reflection dispatch test failed");
        return EXIT_FAILURE;
    }
    if (!test_object_table()) {
        std::println(stderr, "object table test failed");
        return EXIT_FAILURE;
    }
    if (!test_xdg_shell_dispatch()) {
        std::println(stderr, "xdg-shell dispatch test failed");
        return EXIT_FAILURE;
    }
    if (!test_core_objects()) {
        std::println(stderr, "core object test failed");
        return EXIT_FAILURE;
    }
    if (!test_xdg_foreign()) {
        std::println(stderr, "xdg-foreign test failed");
        return EXIT_FAILURE;
    }
    if (!test_staging_extensions()) {
        std::println(stderr, "staging extension test failed");
        return EXIT_FAILURE;
    }
    if (!test_workspace_and_drag()) {
        std::println(stderr, "workspace and drag test failed");
        return EXIT_FAILURE;
    }
    if (!test_alpha_fifo_icon()) {
        std::println(stderr, "alpha/fifo/icon test failed");
        return EXIT_FAILURE;
    }
    if (!test_staging_effects()) {
        std::println(stderr, "staging effects test failed");
        return EXIT_FAILURE;
    }
    if (!test_misc_protocols()) {
        std::println(stderr, "misc protocol test failed");
        return EXIT_FAILURE;
    }
    if (!test_security_and_lease()) {
        std::println(stderr, "security and lease test failed");
        return EXIT_FAILURE;
    }
    if (!test_data_control()) {
        std::println(stderr, "data control test failed");
        return EXIT_FAILURE;
    }
    if (!test_grab_sync_fullscreen()) {
        std::println(stderr, "grab/sync/fullscreen test failed");
        return EXIT_FAILURE;
    }
    if (!test_capture_and_explicit_sync()) {
        std::println(stderr, "capture and explicit sync test failed");
        return EXIT_FAILURE;
    }
    if (!test_color_management()) {
        std::println(stderr, "color management test failed");
        return EXIT_FAILURE;
    }
    if (!test_live_events()) {
        std::println(stderr, "live events test failed");
        return EXIT_FAILURE;
    }
    if (!test_keyboard_delivery()) {
        std::println(stderr, "keyboard delivery test failed");
        return EXIT_FAILURE;
    }
    if (!test_image_capture_pixels()) {
        std::println(stderr, "image capture pixel test failed");
        return EXIT_FAILURE;
    }
    if (!test_output_capture_callback()) {
        std::println(stderr, "output capture callback test failed");
        return EXIT_FAILURE;
    }
    if (!test_layer_popup_assignment()) {
        std::println(stderr, "layer popup assignment test failed");
        return EXIT_FAILURE;
    }
    if (!test_input_panel_surface()) {
        std::println(stderr, "input panel surface test failed");
        return EXIT_FAILURE;
    }
    if (!test_desktop_protocols()) {
        std::println(stderr, "desktop protocol test failed");
        return EXIT_FAILURE;
    }
    if (!test_subsurface_state()) {
        std::println(stderr, "subsurface state test failed");
        return EXIT_FAILURE;
    }
    if (!test_output_descriptors()) {
        std::println(stderr, "output descriptor test failed");
        return EXIT_FAILURE;
    }
    if (!test_popup_positioning()) {
        std::println(stderr, "popup positioning test failed");
        return EXIT_FAILURE;
    }
    if (!test_object_validation()) {
        std::println(stderr, "object validation test failed");
        return EXIT_FAILURE;
    }
    if (!test_primary_selection()) {
        std::println(stderr, "primary selection test failed");
        return EXIT_FAILURE;
    }
    if (!test_frame_callback_deferral()) {
        std::println(stderr, "frame callback deferral test failed");
        return EXIT_FAILURE;
    }
    if (!test_wire_fuzz()) {
        std::println(stderr, "wire fuzz test failed");
        return EXIT_FAILURE;
    }
    if (!test_layer_shell()) {
        std::println(stderr, "layer shell test failed");
        return EXIT_FAILURE;
    }
    if (!test_linux_dmabuf()) {
        std::println(stderr, "linux-dmabuf test failed");
        return EXIT_FAILURE;
    }
    if (!test_drag_transfer()) {
        std::println(stderr, "drag transfer test failed");
        return EXIT_FAILURE;
    }
    if (!test_clipboard_transfer()) {
        std::println(stderr, "clipboard transfer test failed");
        return EXIT_FAILURE;
    }
    if (!test_presentation()) {
        std::println(stderr, "presentation test failed");
        return EXIT_FAILURE;
    }
    if (!test_viewport_fractional_decoration()) {
        std::println(stderr, "viewport/fractional/decoration test failed");
        return EXIT_FAILURE;
    }
    if (!test_xdg_output()) {
        std::println(stderr, "xdg-output test failed");
        return EXIT_FAILURE;
    }
    if (!test_output_and_seat()) {
        std::println(stderr, "output/seat test failed");
        return EXIT_FAILURE;
    }
    if (!test_shm_commit()) {
        std::println(stderr, "shm commit test failed");
        return EXIT_FAILURE;
    }
    if (!test_xdg_shell_transport()) {
        std::println(stderr, "xdg-shell transport test failed");
        return EXIT_FAILURE;
    }
    if (!test_socket_transport()) {
        std::println(stderr, "socket transport test failed");
        return EXIT_FAILURE;
    }
    if (!test_generated_descriptors()) {
        std::println(stderr, "generated descriptor test failed");
        return EXIT_FAILURE;
    }
    std::println("wayland protocol tests passed");
    return EXIT_SUCCESS;
}
