# Unit tests of the toolkit. Executables build only for `meson test`.
_toolkit_test_dep = declare_dependency(
  dependencies: toolkit_dep,
  link_whole: static_library('toolkit_test_identity', 'test_identity.cpp',
    dependencies: toolkit_dep,
    build_by_default: false,
  ),
)

foreach _toolkit_test : [
  'action_overlay', 'animation', 'app_icon', 'cairo_text_renderer', 'collapsible', 'context_menu_control', 'damage_region',
  'flex', 'glib_poll_source', 'glyph_picker', 'grid_item_cursor', 'i18n_language_tag', 'ico_decoder',
  'image_file_loader_data_uri', 'image_resize', 'image_source_log', 'inotify', 'input_area', 'input_bidi',
  'input_composition', 'input_dispatcher', 'input_edit_buffer', 'input_password_mode', 'input_paste', 'input_readline_shortcuts',
  'item_state', 'jxl_decoder', 'log', 'packed_string_map', 'render_math', 'selectable_label', 'stepper_input', 'string_utils',
  'virtual_grid_view_contract', 'virtual_grid_view_gesture', 'wayland_input_rect', 'wayland_output_scale', 'webp_decoder',
]
  test(_toolkit_test,
    executable(_toolkit_test + '_test', _toolkit_test + '_test.cpp',
      dependencies: _toolkit_test_dep,
      build_by_default: false,
    ),
    suite: 'toolkit',
    env: toolkit_env,
  )
endforeach

test('image_codecs',
  executable('image_codecs_test', 'image_codecs_test.cpp',
    dependencies: [_toolkit_test_dep, dependency('lcms2')],
    build_by_default: false,
  ),
  suite: 'toolkit',
  env: toolkit_env,
)

# A fake compositor drives the text-input protocol through a socket pair.
_toolkit_text_input_server_h = custom_target('text-input-test-server-header',
  input: '../../protocols/wayland/text-input-unstable-v3.xml',
  output: 'text-input-test-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
generated_headers += _toolkit_text_input_server_h
test('text_input_service',
  executable('text_input_service_test', 'text_input_service_test.cpp', _toolkit_text_input_server_h,
    dependencies: [_toolkit_test_dep, dependency('wayland-server')],
    build_by_default: false,
  ),
  suite: 'toolkit',
  env: toolkit_env,
)
