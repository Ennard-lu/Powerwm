// SPDX-License-Identifier: Apache-2.0

#include <wayland/surface_scene.hpp>

#include <algorithm>
#include <utility>

namespace pwm::wayland {

namespace {

constexpr u32 shm_argb8888 = 0;
constexpr u32 shm_xrgb8888 = 1;

}

surface_scene::surface_scene(const vulkanpp::device& device, u32 output_width,
                             u32 output_height) noexcept
    : device_(&device) {
    background_ = scene::node{1};
    background_.set_bounds({0, 0, static_cast<i32>(output_width), static_cast<i32>(output_height)});
    background_.set_style({.fill = {.red = 0.03F, .green = 0.04F, .blue = 0.06F, .alpha = 1.0F}});
    graph_.root().add_child(background_);
    cursor_node_ = scene::node{0xFFFF'FFFFULL};
    cursor_texture_id_ = next_texture_id_++;
    cursor_node_.set_texture(cursor_texture_id_);
    constexpr u32 cursor_size = 20;
    std::vector<std::byte> arrow(static_cast<usize>(cursor_size) * cursor_size * 4, std::byte{0});
    for (u32 y = 0; y < cursor_size; ++y) {
        const u32 width = std::min<u32>(y + 1, 11);
        for (u32 x = 0; x < width; ++x) {
            const bool outline = x == 0 || x + 1 == width || y == 0;
            const usize index = (static_cast<usize>(y) * cursor_size + x) * 4;
            arrow[index] = std::byte{0xFF};
            arrow[index + 1] = std::byte{0xFF};
            arrow[index + 2] = std::byte{0xFF};
            arrow[index + 3] = std::byte{0xFF};
            if (outline) {
                arrow[index] = std::byte{0x20};
                arrow[index + 1] = std::byte{0x20};
                arrow[index + 2] = std::byte{0x20};
            }
        }
    }
    auto default_cursor = vulkanpp::create_texture(*device_, cursor_size, cursor_size, arrow);
    if (default_cursor) {
        cursor_texture_ = std::make_unique<vulkanpp::texture>(std::move(*default_cursor));
        cursor_node_.set_visible(true);
        rebuild_bindings();
    }
    graph_.root().add_child(cursor_node_);
}

auto surface_scene::find_surface(u64 surface) noexcept -> surface_entry* {
    const auto iterator =
        std::ranges::find_if(surfaces_, [surface](const std::unique_ptr<surface_entry>& entry) {
            return entry->surface == surface;
        });
    return iterator == surfaces_.end() ? nullptr : iterator->get();
}

auto surface_scene::next_cascade() noexcept -> base::recti {
    const usize index = surfaces_.empty() ? 0 : surfaces_.size() - 1;
    return {32 + static_cast<i32>(index % 8) * 40, 32 + static_cast<i32>(index / 8) * 40, 0, 0};
}

auto surface_scene::ensure_surface(u64 surface) -> surface_entry& {
    if (surface_entry* existing = find_surface(surface); existing != nullptr) {
        return *existing;
    }
    auto entry = std::make_unique<surface_entry>();
    entry->surface = surface;
    entry->texture_id = next_texture_id_++;
    entry->node = scene::node{surface + 1000};
    entry->node.set_style({.fill = {.red = 1.0F, .green = 1.0F, .blue = 1.0F, .alpha = 1.0F}});
    entry->node.set_texture(entry->texture_id);
    entry->node.set_visible(false);
    graph_.root().add_child(entry->node);
    surface_entry* pointer = entry.get();
    surfaces_.push_back(std::move(entry));
    return *pointer;
}

auto surface_scene::on_commit(const surface_commit_event& event) -> result<void> {
    return on_commit(event.surface, event);
}

auto surface_scene::on_commit(u64 surface_key, const surface_commit_event& event) -> result<void> {
    surface_entry& entry = ensure_surface(surface_key);
    if (event.buffer == 0) {
        base::recti old_bounds = entry.node.bounds();
        entry.node.set_visible(false);
        graph_.add_damage(old_bounds);
        return {};
    }
    if (event.width <= 0 || event.height <= 0 || event.stride < event.width * 4) {
        return std::unexpected(
            make_error(error_code::invalid_argument, "surface buffer dimensions are invalid"));
    }
    if (event.is_dmabuf) {
        if (event.fd < 0) {
            return std::unexpected(
                make_error(error_code::invalid_argument, "surface DMA-BUF is invalid"));
        }
        const bool recreate = entry.texture == nullptr || entry.buffer != event.buffer ||
                              entry.texture->width_px() != static_cast<u32>(event.width) ||
                              entry.texture->height_px() != static_cast<u32>(event.height);
        if (recreate) {
            auto created = vulkanpp::create_dma_buf_texture(
                *device_, {.fd = event.fd,
                           .width_px = static_cast<u32>(event.width),
                           .height_px = static_cast<u32>(event.height),
                           .stride_bytes = static_cast<u32>(event.stride),
                           .fourcc = event.format,
                           .modifier = event.modifier});
            if (!created) {
                return std::unexpected(created.error());
            }
            entry.texture = std::make_unique<vulkanpp::texture>(std::move(*created));
        }
        entry.buffer = event.buffer;
        const base::recti old_bounds = entry.node.bounds();
        base::recti bounds = entry.bounds;
        if (bounds.is_empty()) {
            bounds = next_cascade();
        }
        bounds.width = event.width;
        bounds.height = event.height;
        entry.bounds = bounds;
        auto transaction = graph_.begin();
        transaction.move(entry.node, bounds);
        transaction.show(entry.node, true);
        graph_.add_damage(transaction.commit());
        graph_.add_damage(old_bounds);
        rebuild_bindings();
        apply_source(entry);
        return {};
    }
    if (event.format != shm_argb8888 && event.format != shm_xrgb8888) {
        return std::unexpected(
            make_error(error_code::unsupported, "surface buffer format is unsupported"));
    }

    const bool opaque = event.format == shm_xrgb8888;
    std::vector<std::byte> converted;
    std::span<const std::byte> pixels = event.pixels;
    if (opaque) {
        converted.assign(event.pixels.begin(), event.pixels.end());
        for (usize index = 3; index < converted.size(); index += 4) {
            converted[index] = std::byte{0xFF};
        }
        pixels = converted;
    }

    const vulkanpp::texture_data data{
        .pixels = pixels,
        .stride_bytes = static_cast<u32>(event.stride),
        .format = vulkanpp::texture_format::bgra8,
    };
    if (entry.texture == nullptr || entry.texture->width_px() != static_cast<u32>(event.width) ||
        entry.texture->height_px() != static_cast<u32>(event.height)) {
        auto created = vulkanpp::create_texture(*device_, static_cast<u32>(event.width),
                                                static_cast<u32>(event.height), data);
        if (!created) {
            return std::unexpected(created.error());
        }
        entry.texture = std::make_unique<vulkanpp::texture>(std::move(*created));
    } else if (auto updated = entry.texture->update(data); !updated) {
        return std::unexpected(updated.error());
    }

    const base::recti old_bounds = entry.node.bounds();
    base::recti bounds = entry.bounds;
    if (bounds.is_empty()) {
        bounds = next_cascade();
    }
    bounds.width = event.width;
    bounds.height = event.height;
    entry.bounds = bounds;
    entry.buffer = event.buffer;
    auto transaction = graph_.begin();
    transaction.move(entry.node, bounds);
    transaction.show(entry.node, true);
    graph_.add_damage(transaction.commit());
    graph_.add_damage(old_bounds);
    rebuild_bindings();
    apply_source(entry);
    return {};
}

auto surface_scene::apply_source(surface_entry& entry) noexcept -> void {
    if (!entry.has_source || entry.texture == nullptr) {
        return;
    }
    const f64 texture_width = static_cast<f64>(entry.texture->width_px());
    const f64 texture_height = static_cast<f64>(entry.texture->height_px());
    if (texture_width <= 0.0 || texture_height <= 0.0) {
        return;
    }
    auto style = entry.node.style();
    style.texture_uv = {static_cast<f32>(entry.source[0] / texture_width),
                        static_cast<f32>(entry.source[1] / texture_height),
                        static_cast<f32>((entry.source[0] + entry.source[2]) / texture_width),
                        static_cast<f32>((entry.source[1] + entry.source[3]) / texture_height)};
    entry.node.set_style(style);
}

auto surface_scene::set_source_rect(u64 surface_key, f64 x, f64 y, f64 width, f64 height) noexcept
    -> void {
    surface_entry* entry = find_surface(surface_key);
    if (entry == nullptr || width <= 0.0 || height <= 0.0) {
        return;
    }
    entry->source = {x, y, width, height};
    entry->has_source = true;
    apply_source(*entry);
}

auto surface_scene::set_surface_bounds(u64 surface_key, base::recti bounds) -> result<void> {
    surface_entry* entry = find_surface(surface_key);
    if (entry == nullptr) {
        return std::unexpected(make_error(error_code::not_found, "surface is unknown"));
    }
    entry->bounds = bounds;
    auto transaction = graph_.begin();
    transaction.move(entry->node, bounds);
    graph_.add_damage(transaction.commit());
    return {};
}

auto surface_scene::surface_bounds(u64 surface_key) const noexcept -> std::optional<base::recti> {
    const auto iterator =
        std::ranges::find_if(surfaces_, [surface_key](const std::unique_ptr<surface_entry>& entry) {
            return entry->surface == surface_key;
        });
    if (iterator == surfaces_.end()) {
        return std::nullopt;
    }
    return (*iterator)->node.bounds();
}

auto surface_scene::hit_test(f64 x, f64 y) const noexcept -> std::optional<u64> {
    for (auto iterator = surfaces_.rbegin(); iterator != surfaces_.rend(); ++iterator) {
        const auto& entry = **iterator;
        if (!entry.node.visible() || entry.texture == nullptr) {
            continue;
        }
        const base::recti bounds = entry.node.bounds();
        if (x >= static_cast<f64>(bounds.x) && x < static_cast<f64>(bounds.right()) &&
            y >= static_cast<f64>(bounds.y) && y < static_cast<f64>(bounds.bottom())) {
            return entry.surface;
        }
    }
    return std::nullopt;
}

auto surface_scene::set_cursor(const surface_commit_event& event, i32 hotspot_x, i32 hotspot_y)
    -> result<void> {
    if (event.buffer == 0) {
        hide_cursor();
        return {};
    }
    if (event.width <= 0 || event.height <= 0 || event.is_dmabuf) {
        return std::unexpected(make_error(error_code::unsupported, "cursor buffer is unsupported"));
    }
    if (event.format != shm_argb8888 && event.format != shm_xrgb8888) {
        return std::unexpected(make_error(error_code::unsupported, "cursor format is unsupported"));
    }
    const bool opaque = event.format == shm_xrgb8888;
    std::vector<std::byte> converted;
    std::span<const std::byte> pixels = event.pixels;
    if (opaque) {
        converted.assign(event.pixels.begin(), event.pixels.end());
        for (usize index = 3; index < converted.size(); index += 4) {
            converted[index] = std::byte{0xFF};
        }
        pixels = converted;
    }
    const vulkanpp::texture_data data{
        .pixels = pixels,
        .stride_bytes = static_cast<u32>(event.stride),
        .format = vulkanpp::texture_format::bgra8,
    };
    if (cursor_texture_ == nullptr ||
        cursor_texture_->width_px() != static_cast<u32>(event.width) ||
        cursor_texture_->height_px() != static_cast<u32>(event.height)) {
        auto created = vulkanpp::create_texture(*device_, static_cast<u32>(event.width),
                                                static_cast<u32>(event.height), data);
        if (!created) {
            return std::unexpected(created.error());
        }
        cursor_texture_ = std::make_unique<vulkanpp::texture>(std::move(*created));
    } else if (auto updated = cursor_texture_->update(data); !updated) {
        return std::unexpected(updated.error());
    }
    cursor_hotspot_x_ = hotspot_x;
    cursor_hotspot_y_ = hotspot_y;
    cursor_node_.set_visible(true);
    graph_.root().remove_child(cursor_node_);
    graph_.root().add_child(cursor_node_);
    move_cursor(cursor_x_, cursor_y_);
    rebuild_bindings();
    return {};
}

auto surface_scene::move_cursor(f64 x, f64 y) noexcept -> void {
    cursor_x_ = x;
    cursor_y_ = y;
    if (cursor_texture_ == nullptr) {
        return;
    }
    const base::recti bounds{static_cast<i32>(x) - cursor_hotspot_x_,
                             static_cast<i32>(y) - cursor_hotspot_y_,
                             static_cast<i32>(cursor_texture_->width_px()),
                             static_cast<i32>(cursor_texture_->height_px())};
    const base::recti old_bounds = cursor_node_.bounds();
    auto transaction = graph_.begin();
    transaction.move(cursor_node_, bounds);
    graph_.add_damage(transaction.commit());
    graph_.add_damage(old_bounds);
}

auto surface_scene::hide_surface(u64 surface_key) noexcept -> void {
    surface_entry* entry = find_surface(surface_key);
    if (entry == nullptr || !entry->node.visible()) {
        return;
    }
    const base::recti old_bounds = entry->node.bounds();
    entry->node.set_visible(false);
    graph_.add_damage(old_bounds);
}

auto surface_scene::show_surface(u64 surface_key) noexcept -> void {
    surface_entry* entry = find_surface(surface_key);
    if (entry == nullptr || entry->node.visible()) {
        return;
    }
    entry->node.set_visible(true);
    graph_.add_damage(entry->node.bounds());
}

auto surface_scene::place_surface(u64 surface_key, u64 sibling_key, bool above) noexcept -> void {
    surface_entry* moving = find_surface(surface_key);
    surface_entry* reference = find_surface(sibling_key);
    if (moving == nullptr || reference == nullptr || moving == reference) {
        return;
    }
    std::vector<surface_entry*> order;
    order.reserve(surfaces_.size());
    for (scene::node* child : graph_.root().children()) {
        for (const auto& entry : surfaces_) {
            if (&entry->node == child) {
                order.push_back(entry.get());
                break;
            }
        }
    }
    std::erase(order, moving);
    auto position = std::find(order.begin(), order.end(), reference);
    if (position == order.end()) {
        return;
    }
    if (above) {
        ++position;
    }
    order.insert(position, moving);
    for (const auto& entry : surfaces_) {
        static_cast<void>(graph_.root().remove_child(entry->node));
    }
    for (surface_entry* entry : order) {
        static_cast<void>(graph_.root().add_child(entry->node));
    }
    static_cast<void>(graph_.root().remove_child(cursor_node_));
    static_cast<void>(graph_.root().add_child(cursor_node_));
    graph_.add_damage(moving->bounds);
    graph_.add_damage(reference->bounds);
}

auto surface_scene::surface_keys() const -> std::vector<u64> {
    std::vector<u64> keys;
    keys.reserve(surfaces_.size());
    for (const auto& entry : surfaces_) {
        keys.push_back(entry->surface);
    }
    return keys;
}

auto surface_scene::hide_cursor() noexcept -> void {
    if (!cursor_node_.visible()) {
        return;
    }
    const base::recti old_bounds = cursor_node_.bounds();
    cursor_node_.set_visible(false);
    graph_.add_damage(old_bounds);
}

auto surface_scene::scene_graph() noexcept -> scene::scene& {
    return graph_;
}

auto surface_scene::textures() const noexcept -> std::span<const render::texture_binding> {
    return bindings_;
}

auto surface_scene::rebuild_bindings() -> void {
    bindings_.clear();
    for (const auto& entry : surfaces_) {
        if (entry->texture != nullptr && entry->texture->valid()) {
            bindings_.push_back({.id = entry->texture_id, .texture = entry->texture.get()});
        }
    }
    if (cursor_texture_ != nullptr && cursor_texture_->valid()) {
        bindings_.push_back({.id = cursor_texture_id_, .texture = cursor_texture_.get()});
    }
}

}
