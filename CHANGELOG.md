# Changelog

All notable changes to powerwm are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); release versions follow the
pre-1.0 `0.x.y` convention.

## [Unreleased]

### Added

- Phase 0 engineering foundation: roadmap, architecture, coding style, testing strategy,
  CI/CD, and ADRs.
- CMake presets: `dev`, `release`, `asan`.
- GitHub Actions: format, policy, Debug/Release/ASan+UBSan builds, tests, release skeleton.
- Reproducible development container with GCC 16 and Vulkan.
- CTest smoke tests plus event-loop and headless output tests.
- `.clang-format`, `.clang-tidy`, `.editorconfig`, `.gitignore`.
- `tools/check_policy.sh`: no exceptions, no leeway for libwayland, C API wrapping,
  integer aliases.
- `tools/check_comments.py`: no explanatory comments; English API docs and SPDX only.
- Apache-2.0 `LICENSE` and SPDX headers.
- ADR-0006 through ADR-0013: in-tree protocol stack, Vulkan/vulkanpp, no exceptions,
  C API wrapping, license, namespace/integers, dependent resources, valid-object contract.
- `cmake/PowerWMBuildInfo.cmake`: git commit, branch, dirty state, UTC build time,
  compiler, flags, features.
- `powerwm --build-info` prints build metadata.
- English README; Chinese README moved to `docs/README.zh-CN.md`.
- Phase 1: DRM/KMS page flips, double buffering, libinput, libseat, udev hotplug,
  headless output, event loop, VT pause/resume.
- Phase 2: Vulkan instance/device/queue, command pools, fences, images, readback buffers,
  offscreen clear, DMA-BUF export, KMS framebuffer import, direct KMS presentation,
  render pass, graphics pipeline, shaders, fullscreen-triangle readback, and shader
  triangle presentation through DMA-BUF + KMS.
- Phase 2 foundation: geometry/region damage merging, scene node tree, transactions,
  and unit tests for geometry and scene damage.
- Phase 2 completion: textured scene renderer with rounded corners, shadows, blur,
  rotation/scale transforms, parent clipping, and per-damage scissor redraw.
- Scene style/damage API, surface invalidation, and scene damage collection.
- DMA-BUF format fallback and DRM format modifier negotiation.
- `powerwm_vulkan_compositor`: event-loop compositor with seat/VT handling and
  double-buffered KMS presentation.
- `powerwm_render_benchmark`: 100 animated 256×256 surfaces at 1080p.
- `unit.render`: golden pixels, partial redraw, and steady-state allocation checks.
- Phase 3 foundation: in-tree XML parser, protocol model, vendored `wayland.xml` and
  `xdg-shell.xml`, build-time C++ binding scanner, typed message encode/decode, wire
  header/argument reader/writer, and reflection-based request dispatch.
- `unit.wayland`: XML parsing, wire round-trip, generated descriptors, reflected
  handler dispatch, object-table dispatch, and real socket transport.
- Phase 3 transport: nonblocking Unix sockets, `SCM_RIGHTS` fd passing, incremental
  reads and partial writes, connection framing, and basic `wl_display`/`wl_registry`
  server objects.
- Phase 3 core objects: `wl_compositor`, `wl_region`, `wl_surface`, `wl_shm`,
  `wl_shm_pool`, and `wl_buffer` with damage, commit, and frame callback handling.
- Phase 3 xdg-shell: `xdg_wm_base`, `xdg_positioner`, `xdg_surface`, `xdg_toplevel`,
  and `xdg_popup` state, configure/acknowledge flow, role metadata, and transport test.
- Phase 3 shm: memfd mapping, buffer pixel views, `SCM_RIGHTS` pool transfer, and
  surface commit callback with validated buffer dimensions/stride/format.
- Phase 3 output/seat: `wl_output` geometry/mode/scale/name/description events and
  `wl_seat` pointer/keyboard/touch object creation.
- `powerwm_wayland_server`: event-loop Unix socket server with core globals, registry,
  sync, shm surfaces, xdg-shell, output, and seat objects; verified with a raw wire client.
- `powerwm_wayland_kms_compositor`: protocol clients → shm commit → Vulkan texture →
  scene → DMA-BUF → KMS page flip; verified on TTY3 with an in-tree wire client.
- Keyboard keymap, enter, key, and modifier events; libinput keyboard forwarding in the
  KMS compositor.
- Pointer enter/leave/motion/button/axis/frame events, scene hit testing, and libinput
  pointer forwarding.
- Touch down/up/motion/frame events and libinput touch forwarding.
- Surface-scene bridge: shm commits upload strided BGRA/RGBA textures into scene nodes
  and render through the Vulkan scene renderer.
- `wl_subcompositor`/`wl_subsurface` and `wl_data_device_manager`/data source/device/
  offer object skeletons.
- `zxdg_output_manager_v1`/`zxdg_output_v1` with logical position, logical size, name,
  description, and done events.
- `wp_viewporter`, `wp_fractional_scale_manager_v1`,
  `zxdg_decoration_manager_v1`, and `xdg_activation_v1` protocol objects with scale and
  decoration configure events.
- `wp_presentation`/`wp_presentation_feedback` with feedback deferred to the next KMS
  page flip; GTK4 validation passes with the global advertised.
- Cross-client clipboard: `wl_data_source` mime offers, `wl_data_device.set_selection`,
  compositor-brokered `wl_data_offer` creation, accept targets, and `receive` file
  descriptor forwarding between clients.
- Drag-and-drop: `start_drag` tracking, data-device `data_offer`/`enter`/`motion`/`drop`
  events, offer actions, `dnd_drop_performed`, `dnd_finished`, and cancellation.
- `linux-dmabuf-v1`: format and linear-modifier advertisement, single-plane buffer
  params, immediate and deferred buffer creation, and Vulkan DMA-BUF import for surface
  rendering.
- `wlr-layer-shell-unstable-v1`: layer surfaces with anchors, margins, explicit sizes,
  exclusive zones, keyboard interactivity, configure/ack, and scene placement.
- Coroutine `pwm::task<T>` and a per-client KMS compositor session coroutine that resumes
  on readable events.
- Deterministic wire-message and protocol-XML fuzz coverage.
- Frame callbacks deferred to the next KMS page flip and `wl_buffer.release` events when
  a surface switches buffers.
- `zwp_primary_selection_device_manager_v1` with compositor-brokered offers and file
  descriptor forwarding.
- Client object ids are rejected outside the client range, and registry binds validate the
  advertised interface and version.
- Pending/current surface state for buffers, offsets, regions, scale, transform, damage,
  and frame callbacks, applied on commit.
- Viewport destination sizes and buffer scale applied to scene bounds, with buffer-size
  bounds refreshed on every commit.
- Destroyed Wayland objects are reclaimed from their owner vectors, closed client sessions
  are reaped, and DRM atomic requests are released every frame; TTY3 soak runs keep RSS
  constant.
- `xdg_popup` placement computed from positioner size, anchor rect, anchor, gravity, and
  offset, with repositioned handling and scene placement relative to the parent surface.
- DRM output enumeration now matches connector encoders to CRTCs and primary planes,
  enabling dual-output atomic presentation.
- Dual-output GTK4 and Qt6 validation and 50 VT switch cycles.
- Fixed `wl_output.geometry` arguments (subpixel no longer receives a size) and validated
  Alacritty.
- Client-side decoration subsurfaces are positioned relative to their parent and updated
  on `set_position`, fixing Alacritty frame misalignment.
- `POWERWM_OUTPUT_CONNECTOR` selects a single connector so tests can target the external
  display without modifying the internal panel.
- Debug terminal launcher: Super+Enter or F11 spawns `alacritty -e zsh`, Super+M or F12
  exits, and the compositor can run without a frame limit. Shortcuts accept evdev and xkb
  key codes, and SIGUSR1/SIGUSR2 provide input-independent exit/terminal control.
- `POWERWM_TIMEOUT_SECONDS` auto-exits after a fixed duration to prevent lockups during
  testing.
- Input devices are opened through the libseat session (logind TakeDevice), so libinput can
  read keyboards even when `/dev/input` nodes have no user ACL.
- Keyboard keymaps are compiled with xkbcommon using `XKB_DEFAULT_LAYOUT/VARIANT/OPTIONS`,
  modifier state is delivered to clients on every change, and wl_keyboard carries evdev
  key codes so clients add the xkb offset exactly once (fixes u→a style offsets).
- `POWERWM_SCREENSHOT_PATH` + `SIGWINCH` dump the last scanned-out frame to a PPM for
  visual debugging.
- Scene rendering binds one descriptor set per draw instead of a fixed texture array, and
  allocates up to 512 sets per frame, removing the fixed texture-slot limit and white
  fallback blocks.
- Synchronized subsurfaces defer their committed buffers until the parent surface commits,
  matching the wl_subsurface sync contract and avoiding torn decoration/content frames.
- Reused object IDs replace stale stored objects immediately, and wl_buffer releases are
  deferred until the presenting page flip, preventing decoration buffers from being
  overwritten while still displayed.
- Windows with client-side decorations are shifted so negative subsurface extents fit on
  screen, keeping titlebars visible and aligned instead of clipping them above the output.
- Atomic EBUSY on page flip is retried silently without advancing frames, and terminal
  shortcuts are rate-limited so a stuck modifier cannot spawn repeated windows.
- Repeated Enter bursts keep the CSD titlebar row signature identical across ordered
  captures, with no present errors.
- `POWERWM_FLIP_CAPTURE_DIR` captures every completed page flip (flip index + presented
  buffer) for frame-synchronized visual validation.
- Keyboard repeat: held non-modifier keys repeat after a 500 ms delay at 33 ms intervals
  with compositor-generated key press events.
- Pointer cursors: `wl_pointer.set_cursor` surfaces are uploaded as a dedicated top-most
  scene texture, positioned by hotspot and pointer motion, and hidden on null cursors.
- Layer-shell `get_popup` now assigns the popup parent and recomputes its geometry against
  the layer surface size, applying slide constraint adjustment.
- `wp_viewport.set_source` now crops the surface texture through per-node UV rects in the
  scene renderer, with a compositor callback and render coverage.
- `wl_subsurface.place_above`/`place_below` now reorder sibling scene nodes while keeping
  the background below and the cursor above, and the compositor applies them through a
  subsurface-order callback.
- Placeholder handlers were audited: state is now kept for color mastering metadata,
  workspace output assignment, tablet tool cursors, pointer regions, activation focus,
  toplevel size limits, and positioner reactive/parent-configure. Remaining empty
  handlers are protocol hints or documented semantic gaps (layer popups, viewport
  source cropping, subsurface sibling ordering, preedit styling metadata).
- Capture frames now report `failed` when the source has no real pixels (missing buffer,
  unknown destination, or output without a compositor callback) instead of synthesizing a
  gradient.
- Output capture sources now read back the compositor's last presented dma-buf frame
  through a capture callback and copy it into the client buffer; the gradient remains
  only as a fallback when no output frame or writable buffer is available.
- Image-copy capture now copies real pixels: shm pools map writable when possible,
  frames resolve their capture source to the toplevel's committed buffer, and the
  pixels are scaled into the attached client buffer before `ready`. Output sources
  fall back to a deterministic gradient.
- libinput tablet tool proximity, axis, tip, and button events now map into tablet tool
  events with pressure, tilt, rotation, slider, wheel, and tool type; the compositor
  forwards them to the focused surface with frame batching.
- libinput swipe/pinch/hold events are translated into input events and forwarded to
  pointer-focused clients as `zwp_pointer_gesture_*` begin/update/end events.
- Input-method preedit cursor positions are forwarded to text-input clients; styling
  metadata remains ignored.
- Input-method contexts receive `surrounding_text` and `content_type` across client
  connections when activated and whenever the text-input state changes; the compositor
  bridges activation, text updates, keys, modifiers, and committed text between the
  text-input client and a separate IME client.
- Fixed `zwp_linux_dmabuf_feedback_v1` tranche ordering: `tranche_target_device`,
  `tranche_formats`, and `tranche_flags` now precede `tranche_done`. The malformed
  tranche previously crashed GTK4 clients that mapped the feedback table.
- Fixed shm buffer lifetime: buffers keep their pool mapping alive after
  `wl_shm_pool.destroy`, matching protocol semantics and unblocking real clients such
  as Alacritty and GTK4.
- Validated end-to-end IME composition with fcitx5: after `zwp_input_panel_surface_v1`
  support (including `set_overlay_panel`) and a keyboard enter using the IME's own panel
  surface, Ctrl+Space activates pinyin and `preedit_string`/`commit_string` reach the
  text-input client.
- Validated `zwp_input_method_v1`/`zwp_input_panel_v1` with a real fcitx5 client: the
  IME binds both globals, receives `activate`, grabs a keyboard, and its forwarded keys
  reach the focused client. Cross-client text-input activation, commit/preedit/delete
  forwarding, and key/modifier routing are bridged by the compositor. Preedit/commit
  composition still depends on the IME entering a composing state.
- XDG toplevel configure now advertises the activated state, and the headless server
  releases shm buffers after commits so real clients keep rendering.
- Live tablet tool events (proximity, down/up, motion, pressure, button, frame) and
  swipe/pinch/hold gesture event delivery, plus idle-notify timing driven by compositor
  input activity.
- Added `wp_color_manager_v1` with output/surface/feedback objects, ICC and parametric
  image description creators, image descriptions and information events.
- Build speed: protocol requests dispatch through generated switch statements instead of
  reflection, `-freflection` is scoped to DRM sources/tools, and a `dev-fast` preset omits
  debug info. Rebuilding after a `core.hpp` change dropped from over 13 minutes to about
  three minutes.
- Added image capture sources, copy-capture sessions/frames/cursor sessions with buffer
  and done events, and linux-explicit-synchronization acquire fences and buffer releases.
- Added `ext_data_control_manager_v1` clipboard sources/devices/offers feeding the
  existing selection broker, `zwp_fullscreen_shell_v1` presentation and mode feedback,
  `zwp_xwayland_keyboard_grab_manager_v1` grabs, and `wp_linux_drm_syncobj_manager_v1`
  timeline and surface points.
- Added `wp_security_context_manager_v1` sandbox contexts with listener fd ownership,
  and `wp_drm_lease_device_v1` lease devices, requests, and leases with fd transfer.
- Added `wp_color_representation_manager_v1` surface alpha/coefficient settings,
  `xdg_toplevel_tag_manager_v1` tags and descriptions, `xwayland_shell_v1` serialized
  Xwayland surfaces, and `zwp_input_timestamps_manager_v1` timestamp events.
- Added `ext_background_effect_manager_v1` blur regions, `wp_pointer_warp_v1` pointer
  warps routed to the compositor cursor, `xdg_system_bell_v1` ring notifications, and
  `ext_transient_seat_manager_v1` seats that advertise a temporary `wl_seat` global.
- Added `wp_alpha_modifier_v1` surface multipliers, `wp_fifo_manager_v1` barrier state,
  and `xdg_toplevel_icon_manager_v1` icons with names, scaled buffers, and toplevel
  assignments.
- Added `xdg_toplevel_drag_v1` attachments, `wp_content_type_v1` per-surface content
  types, and `ext_workspace_manager_v1` workspace groups/workspaces with
  id/name/coordinates/state/capabilities events.
- Added `xdg_wm_dialog_v1` modal dialogs, `ext_foreign_toplevel_list_v1` handles with
  title/app_id/identifier/closed events tracking xdg toplevel lifecycle, and
  `xdg_session_manager_v1` sessions with created/restored/replaced bookkeeping.
- Added `wp_cursor_shape_manager_v1` devices with shape state,
  `wp_single_pixel_buffer_manager_v1` server-side RGBA buffers, `wp_commit_timing_manager_v1`
  timers, and `wp_tearing_control_manager_v1` presentation hints.
- Added `zwp_pointer_gestures_v1` swipe/pinch/hold objects, `ext_idle_notifier_v1`
  idle/input-idle notifications, and `ext_session_lock_manager_v1` lock/lock-surface
  lifecycle with locked/finished/configure events.
- Interactive xdg_toplevel move and resize: requests route to the compositor, pointer
  motion updates scene bounds by the requested edges, and button release ends the
  interaction.
- Added tablet device objects: `zwp_tablet_v2`, `zwp_tablet_tool_v2`, and
  `zwp_tablet_pad_v2`, created on tablet-seat request with tablet_added/tool_added/
  pad_added and basic tablet/tool/pad events.
- Added `zwp_input_method_v1`, `zwp_input_method_context_v1`, and
  `zwp_input_panel_v1` with text-input handoff: activation contexts, commit/preedit text,
  and delete-surrounding-text forwarding.
- Added `zwp_tablet_manager_v2`/tablet seats and `zwp_text_input_v3` with manager,
  enable/disable, surrounding text, content type, cursor rectangle, commit/done, and
  keyboard-focus enter/leave events.
- Implemented `zwp_linux_dmabuf_feedback_v1` objects with format tables, main/target
  device, tranche formats, and done events. Queued file descriptors are duplicated by the
  connection and closed after send, fixing EBADF delivery failures; linux-dmabuf v4 is
  advertised and Alacritty now commits dmabuf surfaces.
- Added `zxdg_exporter_v1` / `zxdg_importer_v1` with cross-client handle lookup,
  exported handle events, parent assignment, and destroyed notification when the source
  exported surface is destroyed.
- `xdg_toplevel` maximize, fullscreen, and minimize requests now emit configure
  state arrays and resize/hide the scene surface accordingly.
- Added `zwp_idle_inhibit_manager_v1`, `zwp_keyboard_shortcuts_inhibit_manager_v1`,
  `zwp_relative_pointer_manager_v1`, and `zwp_pointer_constraints_v1` protocol objects,
  including relative motion events, shortcut active/inactive, locked/confined events, and
  compositor-side pointer lock/confinement.
  A built-in default arrow is always visible before/without a client cursor, and stale
  cursor surfaces are hidden from the window scene.
- `wl_surface.enter` and `wl_surface.leave` events when a surface maps or unmaps on the
  bound `wl_output` objects.
- `xdg_popup.grab` tracking with `popup_done` delivered when a click lands outside the
  grabbed popup.
- DRM output enumeration with per-output `wl_output` and `zxdg_output_v1` descriptors,
  including layout position, mode, scale, name, and description.
- Per-output DRM runtime state, property blobs, Vulkan DMA-BUF image rings,
  framebuffers, and page-flip tracking, with independent presentation to every output.
- Per-output scene viewport offsets; each output renders its own region of the desktop.
- Timer-based connector re-enumeration rebuilds output runtimes, Vulkan images,
  framebuffers, and property blobs, announces new wl_output globals, and removes stale
  globals with `global_remove` when outputs disappear.
- Real GTK4 Wayland client validation: GTK connects, creates surfaces, and commits a
  shm window through the KMS compositor.
- Diagnostics: `powerwm_probe`, `powerwm_vulkan_probe`, `powerwm_vulkan_dmabuf_probe`,
  `powerwm_input_probe`, `powerwm_seat_probe`, `powerwm_vulkan_pipeline_probe`.

### Changed

- C++ sources formatted with the repository `.clang-format`.
- Root namespace migrated from `bc` to `pwm`; `LIBDRMPP_*` macros to `PWM_*`.
- Fixed-width aliases (`pwm::i32`, `u32`, `usize`, ...) are project-wide.
- `-fno-exceptions` enabled; errors use `pwm::result<T>` and error codes.
- Renderer direction: Vulkan + `vulkanpp`; protocol direction: in-tree wire protocol +
  coroutines; no libwayland.
- C API wrappers no longer validate object legality; callers guarantee valid objects.
- Named functions use trailing return types (`auto foo() -> T`).
- Root README simplified to features, goals, and status.
- Documentation translated to English except `docs/README.zh-CN.md`.

### Known limitations

- Not usable as a daily desktop yet.
- Wayland protocol stack, scene graph, tiling policy, and shell are not implemented.
- Output selection uses the first connected connector and first plane; compatibility
  matching is incomplete.
- Hotplug restarts the output runtime rather than preserving client state.
- HDR, VRR, multi-GPU, and full color management are future work.
