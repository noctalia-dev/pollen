# pollen-toolkit: core utilities, rendering, text, Wayland transport, UI controls,
# application icon lookup, image codecs and i18n, shared by Pollen's programs. toolkit/ is the include root.
#
# Outputs:
#   toolkit_dep               what a program links: include root, system dependencies
#                             and generated protocol headers
#   toolkit_install_dir       private directory for libpollen-toolkit.so and the programs' install_rpath
#   toolkit_protocol_headers  generated Wayland client protocol headers
#   toolkit_env               source assets for meson devenv and tests

# ── Dependencies ──────────────────────────────────────────────────────────────
_toolkit_dependencies = [
  dependency('wayland-client'),
  dependency('egl'),
  dependency('glesv2'),
  dependency('wayland-egl'),
  dependency('freetype2'),
  dependency('fontconfig'),
  dependency('cairo'),
  dependency('cairo-ft'),
  dependency('pango', version: '>=1.50'),
  dependency('pangocairo'),
  dependency('pangoft2'),
  dependency('harfbuzz'),
  dependency('xkbcommon'),
  # glib headers use C extensions that Clang flags under -Wpedantic; mark them as system.
  dependency('glib-2.0', include_type: 'system'),
  dependency('gio-2.0', include_type: 'system'),
  dependency('nlohmann_json'),
]

# ── Wayland protocols bound by the toolkit ────────────────────────────────────
_toolkit_protocol_sources = []
toolkit_protocol_headers = []

foreach _toolkit_p : [
  ['umbriel-shell-material-v1', files('../protocols/wayland/umbriel-shell-material-v1.xml')],
  ['xdg-output-unstable-v1',
    wayland_protocols_dir / 'unstable/xdg-output/xdg-output-unstable-v1.xml'],
  ['xdg-shell',
    wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml'],
  ['xdg-decoration-unstable-v1',
    wayland_protocols_dir / 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml'],
  ['xdg-activation-v1',
    wayland_protocols_dir / 'staging/xdg-activation/xdg-activation-v1.xml'],
  ['fractional-scale-v1',
    wayland_protocols_dir / 'staging/fractional-scale/fractional-scale-v1.xml'],
  ['viewporter',
    wayland_protocols_dir / 'stable/viewporter/viewporter.xml'],
  ['text-input-unstable-v3', files('protocols/text-input-unstable-v3.xml')],
  ['cursor-shape-v1', files('protocols/cursor-shape-v1.xml')],
]
  _toolkit_h = custom_target(_toolkit_p[0] + '-client-header',
    input:   _toolkit_p[1],
    output:  _toolkit_p[0] + '-client-protocol.h',
    command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  _toolkit_c = custom_target(_toolkit_p[0] + '-client-source',
    input:   _toolkit_p[1],
    output:  _toolkit_p[0] + '-client-protocol.c',
    # public-code: programs calling the inline request wrappers resolve the interfaces from the library.
    command: [wayland_scanner, 'public-code', '@INPUT@', '@OUTPUT@'],
    depends: _toolkit_h,  # the .c includes the .h
  )
  _toolkit_protocol_sources += _toolkit_c
  toolkit_protocol_headers += _toolkit_h
endforeach

# wlr-layer-shell: 'namespace' is a C++ keyword; rename it in the generated header only.
_toolkit_wlr_ls_xml = files('../protocols/wayland/wlr-layer-shell-unstable-v1.xml')
_toolkit_wlr_ls_h = custom_target('toolkit-wlr-layer-shell-unstable-v1-client-header',
  input: _toolkit_wlr_ls_xml,
  output: 'wlr-layer-shell-unstable-v1-client-protocol.h',
  command: [
    'sh', '-c',
    '"$1" client-header "$2" "$3" && sed -i s/namespace/name_space/g "$3"',
    '_', wayland_scanner.full_path(), '@INPUT@', '@OUTPUT@',
  ],
)
_toolkit_wlr_ls_c = custom_target('toolkit-wlr-layer-shell-unstable-v1-client-source',
  input: _toolkit_wlr_ls_xml,
  output: 'wlr-layer-shell-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'public-code', '@INPUT@', '@OUTPUT@'],
  depends: _toolkit_wlr_ls_h,
)
_toolkit_protocol_sources += _toolkit_wlr_ls_c
toolkit_protocol_headers += _toolkit_wlr_ls_h

_toolkit_inc = include_directories('.')  # toolkit/ and its build dir, where protocol headers are generated

# `meson devenv -C build-debug` runs programs from the build tree against the source assets.
toolkit_env = {'POLLEN_TOOLKIT_ASSETS_DIR': meson.current_source_dir() / 'assets'}
meson.add_devenv(toolkit_env)

# Only apps that use colors.toml need a TOML reader, including in split builds.
if build_calculator or build_luciole
  _toolkit_palette_file = static_library('pollen-palette-file', 'ui/toml_palette.cpp',
    include_directories: _toolkit_inc,
    dependencies: [dependency('tomlplusplus', version: '>=3.4', include_type: 'system')],
    cpp_args: pollen_cpp_args,
  )
  toolkit_palette_file_dep = declare_dependency(link_with: _toolkit_palette_file)
endif

# A split build still uses this checkout's private headers and protocol definitions.
toolkit_install_dir = get_option('toolkit_libdir')
if toolkit_install_dir != ''
  toolkit_dep = declare_dependency(
    link_args: [toolkit_install_dir / 'libpollen-toolkit.so'],
    dependencies: _toolkit_dependencies,
    include_directories: _toolkit_inc,
    sources: toolkit_protocol_headers,
  )
  subdir_done()
endif

# All executables in the build tree share the toolkit's source fonts.
run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)

foreach _toolkit_header : ['stb/stb_image_resize2.h', 'stb/stb_image_write.h']
  if not cc.has_header(_toolkit_header)
    error('pollen-toolkit: ' + _toolkit_header + ' not found')
  endif
endforeach

# Codec libraries appear only in .cpp files, so programs do not inherit them.
_toolkit_private_dependencies = [
  wuffs_dep,
  dependency('librsvg-2.0'),
  dependency('libwebp'),
  dependency('libwebpdemux'),
  dependency('libjxl', version: '>=0.9'),
  dependency('libjxl_threads'),
  dependency('lcms2'),
]
_toolkit_dl_dep = cpp.find_library('dl', required: false)
if _toolkit_dl_dep.found()
  _toolkit_private_dependencies += _toolkit_dl_dep
endif

_toolkit_cpp_args = [
  '-DPOLLEN_TOOLKIT_INSTALL_PREFIX="' + get_option('prefix') + '"',
  '-DPOLLEN_TOOLKIT_INSTALL_DATADIR="' + get_option('datadir') + '"',
]

# ── Library ───────────────────────────────────────────────────────────────────
_toolkit_sources = files(
  'prompt/loop.cpp',
  'prompt/panel.cpp',
  'core/application_identity.cpp',
  'core/deferred_call.cpp',
  'core/files/file_chooser.cpp',
  'core/files/file_watcher.cpp',
  'core/files/resource_paths.cpp',
  'core/files/xdg_data_dirs.cpp',
  'core/glib_poll_source.cpp',
  'core/inotify/inotify.cpp',
  'core/input/key_chord.cpp',
  'core/input/keybind_matcher.cpp',
  'core/log.cpp',
  'core/process/process_fds.cpp',
  'core/timer_manager.cpp',
  'core/ui_phase.cpp',
  'core/ui_strings.cpp',
  'i18n/i18n.cpp',
  'i18n/i18n_service.cpp',
  'i18n/language_tag.cpp',
  'icons/app_identity.cpp',
  'icons/app_metadata.cpp',
  'icons/desktop_entry.cpp',
  'icons/freedesktop_key_file.cpp',
  'icons/icon_resolver.cpp',
  'icons/icon_source.cpp',
  'icons/icon_theme_cache.cpp',
  'icons/icon_theme_config.cpp',
  'icons/icon_theme_path_index.cpp',
  'icons/icon_theme_poll_source.cpp',
  'icons/status_icon.cpp',
  'render/animation/animation.cpp',
  'render/animation/animation_manager.cpp',
  'render/animation/motion_service.cpp',
  'render/backend/gles_framebuffer.cpp',
  'render/backend/gles_render_backend.cpp',
  'render/backend/gles_texture_manager.cpp',
  'render/backend/render_backend.cpp',
  'render/codecs/color_profile.cpp',
  'render/codecs/heif_library.cpp',
  'render/codecs/icon_color_scheme.cpp',
  'render/codecs/image_encoder.cpp',
  'render/codecs/image_file_loader.cpp',
  'render/codecs/raster_decoder.cpp',
  'render/codecs/svg_rasterizer.cpp',
  'render/codecs/thumbnail_service.cpp',
  'render/core/async_texture_cache.cpp',
  'render/core/color.cpp',
  'render/core/damage_region.cpp',
  'render/core/image_effects.cpp',
  'render/core/image_orientation.cpp',
  'render/core/image_resize.cpp',
  'render/core/shader_program.cpp',
  'render/core/shared_texture_cache.cpp',
  'render/core/stb_image_resize_impl.cpp',
  'render/gl_shared_context.cpp',
  'render/programs/blur_program.cpp',
  'render/programs/glyph_program.cpp',
  'render/programs/image_program.cpp',
  'render/programs/rect_program.cpp',
  'render/programs/ring_program.cpp',
  'render/programs/spinner_program.cpp',
  'render/render_context.cpp',
  'render/render_target.cpp',
  'render/scene/input_area.cpp',
  'render/scene/input_dispatcher.cpp',
  'render/scene/node.cpp',
  'render/scene/ring_node.cpp',
  'render/text/cairo_glyph_renderer.cpp',
  'render/text/cairo_text_renderer.cpp',
  'render/text/font_family.cpp',
  'render/text/font_registry.cpp',
  'render/text/font_weight_catalog.cpp',
  'render/text/glyph_registry.cpp',
  'render/text/inline_code.cpp',
  'render/text/pango_cursor_stops.cpp',
  'render/text/pango_font.cpp',
  'render/text/text_rasterizer.cpp',
  'ui/action_overlay.cpp',
  'ui/app_icon_colorization.cpp',
  'ui/builders.cpp',
  'ui/controls/box.cpp',
  'ui/controls/button.cpp',
  'ui/controls/checkbox.cpp',
  'ui/controls/collapsible.cpp',
  'ui/controls/color_picker.cpp',
  'ui/controls/color_swatch_preview.cpp',
  'ui/controls/context_menu.cpp',
  'ui/controls/context_menu_popup.cpp',
  'ui/controls/drag_source.cpp',
  'ui/controls/drop_zone.cpp',
  'ui/controls/fill_label.cpp',
  'ui/controls/flex.cpp',
  'ui/controls/glyph.cpp',
  'ui/controls/glyph_picker.cpp',
  'ui/controls/grid_tile.cpp',
  'ui/controls/grid_view.cpp',
  'ui/controls/image.cpp',
  'ui/controls/input.cpp',
  'ui/controls/input/caret_stops.cpp',
  'ui/controls/input/edit_buffer.cpp',
  'ui/controls/input/password_mask.cpp',
  'ui/controls/input/pointer_selection.cpp',
  'ui/controls/input/text_view.cpp',
  'ui/controls/keybind_recorder.cpp',
  'ui/controls/label.cpp',
  'ui/controls/list_drag.cpp',
  'ui/controls/list_editor.cpp',
  'ui/controls/picker_field.cpp',
  'ui/controls/progress_bar.cpp',
  'ui/controls/radio_button.cpp',
  'ui/controls/range_slider.cpp',
  'ui/controls/ring.cpp',
  'ui/controls/roving_list_nav.cpp',
  'ui/controls/scroll_view.cpp',
  'ui/controls/scrollbar.cpp',
  'ui/controls/segmented.cpp',
  'ui/controls/select.cpp',
  'ui/controls/select_dropdown_popup.cpp',
  'ui/controls/selectable_label.cpp',
  'ui/controls/separator.cpp',
  'ui/controls/slider.cpp',
  'ui/controls/slider_field.cpp',
  'ui/controls/spacer.cpp',
  'ui/controls/split_button.cpp',
  'ui/controls/spinner.cpp',
  'ui/controls/stepper.cpp',
  'ui/controls/toggle.cpp',
  'ui/controls/virtual_grid/tile_pool.cpp',
  'ui/controls/virtual_grid_view.cpp',
  'ui/controls/virtual_list_view.cpp',
  'ui/drag_drop_controller.cpp',
  'ui/item_state.cpp',
  'ui/palette.cpp',
  'ui/popup_chrome.cpp',
  'ui/scroll_into_view.cpp',
  'ui/split_pane_focus.cpp',
  'ui/style.cpp',
  'ui/window_controls.cpp',
  'util/clamp.cpp',
  'util/string_utils.cpp',
  'util/uri.cpp',
  'wayland/clipboard.cpp',
  'wayland/popup_surface.cpp',
  'wayland/subsurface.cpp',
  'wayland/layer_shell.cpp',
  'wayland/layer_surface.cpp',
  'wayland/surface.cpp',
  'wayland/surface_idle_profile.cpp',
  'wayland/text_input_service.cpp',
  'wayland/toplevel_surface.cpp',
  'wayland/wayland_connection.cpp',
  'wayland/wayland_outputs.cpp',
  'wayland/wayland_seat.cpp',
)

if sanitize
  _toolkit_sources += files('core/lsan_suppressions.cpp')
endif

toolkit_install_dir = get_option('prefix') / get_option('libdir') / 'pollen'
toolkit_lib = shared_library('pollen-toolkit',
  sources: _toolkit_sources + _toolkit_protocol_sources + toolkit_protocol_headers,
  dependencies: _toolkit_dependencies + _toolkit_private_dependencies,
  include_directories: _toolkit_inc,
  cpp_args: pollen_cpp_args + _toolkit_cpp_args,
  install: true,
  install_dir: toolkit_install_dir,
  install_tag: 'pollen-toolkit',
)

toolkit_dep = declare_dependency(
  link_with: toolkit_lib,
  dependencies: _toolkit_dependencies,
  include_directories: _toolkit_inc,
  sources: toolkit_protocol_headers,
)

executable('umbriel-app-icon', 'icons/app_icon_main.cpp',
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep],
  cpp_args: pollen_cpp_args,
  install: true,
  install_tag: 'pollen-toolkit',
  install_rpath: toolkit_install_dir,
)

install_subdir('assets',
  install_dir: get_option('datadir') / 'pollen-toolkit',
  install_tag: 'pollen-toolkit',
  strip_directory: true,
)

if build_tests
  subdir('tests')
endif
