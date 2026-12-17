# Unit tests of the toolkit. Executables build only for `meson test`.
_toolkit_test_env = environment()
_toolkit_test_env.set('NOCTALIA_LIBRARY_ASSETS_DIR', meson.current_source_dir() / '..' / 'assets')

_toolkit_test_dep = declare_dependency(
  dependencies: toolkit_dep,
  link_whole: static_library('toolkit_test_identity', 'test_identity.cpp',
    dependencies: toolkit_dep,
    build_by_default: false,
  ),
)

foreach _toolkit_test : [
  'cairo_text_renderer', 'context_menu_control', 'grid_item_cursor', 'i18n_language_tag', 'ico_decoder',
  'image_file_loader_data_uri', 'image_resize', 'image_source_log', 'inotify', 'input_area', 'input_bidi',
  'input_composition', 'input_dispatcher', 'input_password_mode', 'input_paste', 'input_readline_shortcuts',
  'jxl_decoder', 'log', 'selectable_label', 'stepper_input', 'string_utils', 'virtual_grid_view_contract',
  'virtual_grid_view_gesture', 'wayland_output_scale', 'webp_decoder',
]
  test(_toolkit_test,
    executable(_toolkit_test + '_test', _toolkit_test + '_test.cpp',
      dependencies: _toolkit_test_dep,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
    env: _toolkit_test_env,
  )
endforeach

# A fake compositor drives the text-input protocol through a socket pair.
_toolkit_text_input_server_h = custom_target('text-input-test-server-header',
  input: '../protocols/text-input-unstable-v3.xml',
  output: 'text-input-test-server-protocol.h',
  command: [_toolkit_wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
test('text_input_service',
  executable('text_input_service_test', 'text_input_service_test.cpp', _toolkit_text_input_server_h,
    dependencies: [_toolkit_test_dep, dependency('wayland-server')],
    override_options: ['b_ndebug=false'],
    build_by_default: false,
  ),
  env: _toolkit_test_env,
)
