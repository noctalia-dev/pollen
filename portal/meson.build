_portal_tag = 'xdg-desktop-portal-umbriel'
_portal_options = ['warning_level=2']
_portal_inc = include_directories('src')
_portal_sdbus = dependency('sdbus-c++', version: '>=2.0')
_portal_pipewire = dependency('libpipewire-0.3')
_portal_wayland_client = dependency('wayland-client')
dependency('wayland-protocols', version: '>=1.39')
_portal_drm = dependency('libdrm')
_portal_gbm = dependency('gbm')
_portal_cairo = dependency('cairo')
_portal_toml = dependency('tomlplusplus')
_portal_json = dependency('nlohmann_json')

_portal_protocols = {
  'ext-image-capture-source-v1': wayland_protocols_dir / 'staging/ext-image-capture-source/ext-image-capture-source-v1.xml',
  'ext-image-copy-capture-v1': wayland_protocols_dir / 'staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml',
  'ext-foreign-toplevel-list-v1': wayland_protocols_dir / 'staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml',
  'linux-dmabuf-v1': wayland_protocols_dir / 'stable/linux-dmabuf/linux-dmabuf-v1.xml',
  'ext-data-control-v1': wayland_protocols_dir / 'staging/ext-data-control/ext-data-control-v1.xml',
  'xdg-output-unstable-v1': wayland_protocols_dir / 'unstable/xdg-output/xdg-output-unstable-v1.xml',
  'umbriel-input-capture-v1': files('../protocols/wayland/umbriel-input-capture-v1.xml'),
  'umbriel-global-shortcuts-v1': files('../protocols/wayland/umbriel-global-shortcuts-v1.xml'),
  'umbriel-output-region-capture-v1': files('../protocols/wayland/umbriel-output-region-capture-v1.xml'),
}

portal_protocol_headers = []
_portal_protocol_code = []
foreach _portal_name, _portal_xml : _portal_protocols
  portal_protocol_headers += custom_target('portal-' + _portal_name + '-client-header',
    input: _portal_xml,
    output: _portal_name + '-client-protocol.h',
    command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  _portal_code = custom_target('portal-' + _portal_name + '-client-source',
    input: _portal_xml,
    output: _portal_name + '-protocol.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )
  # The toolkit exports xdg-output for the picker. The daemon and its tests provide their own.
  if _portal_name == 'xdg-output-unstable-v1'
    _portal_xdg_output = _portal_code
  else
    _portal_protocol_code += _portal_code
  endif
endforeach

_portal_wayland = static_library('portal-wayland',
  'src/wayland/wayland.cpp', 'src/loop/loop.cpp', portal_protocol_headers, _portal_protocol_code,
  include_directories: _portal_inc,
  dependencies: [_portal_wayland_client, _portal_drm, _portal_json],
  override_options: _portal_options,
)
_portal_wayland_dep = declare_dependency(
  link_with: _portal_wayland,
  sources: portal_protocol_headers,
  dependencies: [_portal_wayland_client, _portal_drm, _portal_json],
)

_portal_conf = configuration_data()
_portal_conf.set('libexecdir', get_option('prefix') / get_option('libexecdir'))
_portal_conf.set('shortcuteditor', build_portal_picker ? get_option('prefix') / get_option('bindir') / 'umbriel-global-shortcuts-editor' : '')
_portal_defaults = configure_file(
  input: 'src/config/defaults.h.in',
  output: 'defaults.h',
  configuration: _portal_conf,
)

_portal_daemon = executable('xdg-desktop-portal-umbriel',
  'src/main.cpp',
  'src/config/config.cpp',
  'src/dbus/dbus.cpp',
  'src/dbus/clipboard.cpp',
  'src/dbus/input_capture.cpp',
  'src/dbus/inhibit.cpp',
  'src/dbus/global_shortcuts.cpp',
  'src/dbus/global_shortcuts_credentials.cpp',
  'src/dbus/screenshot.cpp',
  'src/dbus/screencast.cpp',
  'src/dbus/request.cpp',
  'src/dbus/session.cpp',
  'src/wayland/data_control.cpp',
  'src/wayland/global_shortcuts.cpp',
  'src/pipewire/pipewire.cpp',
  'src/umbriel/ipc.cpp',
  _portal_xdg_output,
  _portal_defaults,
  include_directories: _portal_inc,
  dependencies: [
    _portal_sdbus, _portal_pipewire, _portal_wayland_dep, _portal_gbm, _portal_cairo, _portal_toml, umbriel_ipc_dep,
  ],
  override_options: _portal_options,
  install: true,
  install_dir: get_option('libexecdir'),
  install_tag: _portal_tag,
)

if build_portal_picker
  _portal_ui_deps = [toolkit_dep, umbriel_ipc_dep]
  _portal_ui_args = {
    'include_directories': _portal_inc,
    'override_options': _portal_options,
    'cpp_args': ['-Wno-missing-field-initializers'],
    'install': true,
    'install_tag': _portal_tag,
    'install_rpath': toolkit_install_dir,
  }
  _portal_ui_sources = files('src/picker/main_loop.cpp', 'src/picker/theme.cpp')
  executable('umbriel-share-picker',
    'src/picker/main.cpp',
    'src/picker/picker_window.cpp',
    'src/picker/previews.cpp',
    'src/picker/region_selector.cpp',
    'src/picker/request.cpp',
    _portal_ui_sources,
    dependencies: _portal_ui_deps + [_portal_wayland_dep, dependency('threads')],
    install_dir: get_option('libexecdir'),
    kwargs: _portal_ui_args,
  )
  executable('umbriel-global-shortcuts-editor',
    'src/shortcuts/main.cpp', _portal_ui_sources,
    dependencies: _portal_ui_deps,
    install_dir: get_option('bindir'),
    kwargs: _portal_ui_args,
  )
endif

if build_tests
  _portal_test_args = {
    'build_by_default': false,
    'include_directories': _portal_inc,
    'override_options': _portal_options,
  }
  _portal_dbus_run = find_program('dbus-run-session')
  _portal_dbus_config = meson.current_source_dir() / 'tests/dbus-session.conf'
  _portal_dbus_args = ['--config-file=' + _portal_dbus_config, '--']
  _portal_wayland_server = dependency('wayland-server')

  _portal_capture_transform = executable('capture-transform-test', 'tests/capture_transform.cpp',
    kwargs: _portal_test_args,
  )
  test('capture-transform', _portal_capture_transform, suite: 'portal')

  _portal_output_selection = executable('output-selection-test', 'tests/output_selection.cpp',
    dependencies: _portal_json,
    kwargs: _portal_test_args,
  )
  test('output-selection', _portal_output_selection, suite: 'portal')

  _portal_inhibit = executable('inhibit-portal-test',
    'tests/inhibit_portal.cpp', 'src/dbus/inhibit.cpp', 'src/dbus/request.cpp', 'src/loop/loop.cpp',
    dependencies: _portal_sdbus,
    kwargs: _portal_test_args,
  )
  test('inhibit-portal', _portal_dbus_run, args: _portal_dbus_args + [_portal_inhibit], suite: 'portal')

  _portal_shortcuts_header = custom_target('portal-global-shortcuts-server-header',
    input: _portal_protocols['umbriel-global-shortcuts-v1'],
    output: 'global-shortcuts-server-protocol.h',
    command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  )
  portal_protocol_headers += _portal_shortcuts_header
  _portal_shortcuts_client = executable('global-shortcuts-client-test',
    'tests/global_shortcuts_client.cpp', 'src/wayland/global_shortcuts.cpp', _portal_shortcuts_header, _portal_xdg_output,
    dependencies: [_portal_wayland_dep, _portal_wayland_server],
    kwargs: _portal_test_args,
  )
  test('global-shortcuts-client', _portal_shortcuts_client, suite: 'portal')

  _portal_shortcuts_credentials = executable('global-shortcuts-credentials-test',
    'tests/global_shortcuts_credentials.cpp', 'src/dbus/global_shortcuts_credentials.cpp',
    dependencies: _portal_json,
    link_args: ['-Wl,--wrap=write', '-Wl,--wrap=fsync', '-Wl,--wrap=renameat'],
    kwargs: _portal_test_args,
  )
  test('global-shortcuts-credentials', _portal_shortcuts_credentials, suite: 'portal')

  _portal_shortcuts_portal = executable('global-shortcuts-portal-test',
    'tests/global_shortcuts_portal.cpp',
    'src/dbus/global_shortcuts.cpp',
    'src/dbus/request.cpp',
    'src/dbus/screenshot.cpp',
    'src/dbus/global_shortcuts_credentials.cpp',
    'src/wayland/global_shortcuts.cpp',
    _portal_shortcuts_header, _portal_xdg_output, _portal_defaults,
    dependencies: [_portal_sdbus, _portal_wayland_dep, _portal_wayland_server, _portal_cairo],
    link_args: ['-Wl,--wrap=renameat'],
    kwargs: _portal_test_args,
  )
  test('global-shortcuts-portal', _portal_dbus_run,
    args: _portal_dbus_args + [_portal_shortcuts_portal], env: ['UMBRIEL_SHORTCUTS_EDITOR='], suite: 'portal',
  )

  _portal_shutdown = executable('daemon-shutdown-test',
    'tests/daemon_shutdown.cpp', 'src/dbus/global_shortcuts_credentials.cpp', _portal_shortcuts_header, _portal_xdg_output,
    dependencies: [_portal_sdbus, _portal_wayland_dep, _portal_wayland_server],
    kwargs: _portal_test_args,
  )
  test('daemon-shutdown', _portal_dbus_run, args: _portal_dbus_args + [_portal_shutdown, _portal_daemon], suite: 'portal')

  # These clients use the public interfaces. Adding src/ would shadow <pipewire/pipewire.h>.
  _portal_client_args = {'build_by_default': false, 'override_options': _portal_options}
  executable('screencast-test-client', 'tests/screencast_test_client.cpp',
    dependencies: [_portal_sdbus, _portal_pipewire],
    kwargs: _portal_client_args,
  )
  executable('global-shortcuts-test-client', 'tests/global_shortcuts_portal_client.cpp',
    dependencies: [_portal_sdbus, _portal_json],
    kwargs: _portal_client_args,
  )
  executable('input-capture-test-client', 'tests/input_capture_client.cpp',
    dependencies: [_portal_sdbus, dependency('libei-1.0', version: '>=1.3')],
    kwargs: _portal_client_args,
  )

  _portal_buffer_params = executable('pipewire-buffer-params-test', 'tests/pipewire_buffer_params.cpp',
    dependencies: [_portal_pipewire, _portal_wayland_client, _portal_drm, _portal_gbm],
    # The test includes pipewire.cpp, so GCC treats its anonymous-namespace types as header types.
    cpp_args: ['-ffunction-sections', '-fdata-sections'] + cpp.get_supported_arguments('-Wno-subobject-linkage'),
    link_args: [
      '-Wl,--gc-sections',
      '-Wl,--wrap=gbm_device_get_format_modifier_plane_count',
      '-Wl,--wrap=gbm_bo_create_with_modifiers2',
      '-Wl,--wrap=gbm_bo_create_with_modifiers',
      '-Wl,--wrap=gbm_bo_create',
      '-Wl,--wrap=gbm_bo_get_modifier',
      '-Wl,--wrap=gbm_bo_get_plane_count',
      '-Wl,--wrap=gbm_bo_destroy',
      '-Wl,--wrap=gbm_device_destroy',
      '-Wl,--wrap=pw_stream_update_params',
    ],
    kwargs: _portal_test_args,
  )
  test('pipewire-buffer-params', _portal_buffer_params, suite: 'portal')

  _portal_default_monitor = executable('screencast-default-monitor-test',
    'tests/screencast_default_monitor.cpp', 'src/config/config.cpp', _portal_xdg_output, _portal_defaults,
    dependencies: [_portal_wayland_dep, _portal_toml],
    kwargs: _portal_test_args,
  )
  test('screencast-default-monitor', _portal_default_monitor, suite: 'portal')

  if build_portal_picker
    _portal_picker_theme = executable('picker-theme-test', 'tests/picker_theme.cpp', 'src/picker/theme.cpp',
      dependencies: _portal_ui_deps,
      kwargs: _portal_test_args,
    )
    test('picker-theme', _portal_picker_theme, env: toolkit_env, suite: 'portal')

    _portal_picker_request = executable('picker-request-test', 'tests/picker_request.cpp', 'src/picker/request.cpp',
      dependencies: _portal_json,
      kwargs: _portal_test_args,
    )
    test('picker-request', _portal_picker_request, env: toolkit_env, suite: 'portal')
  endif
endif

install_data('data/umbriel.portal',
  install_dir: get_option('datadir') / 'xdg-desktop-portal' / 'portals',
  install_tag: _portal_tag,
)
install_data('data/umbriel-portals.conf',
  install_dir: get_option('datadir') / 'xdg-desktop-portal',
  install_tag: _portal_tag,
)
configure_file(
  input: 'data/org.freedesktop.impl.portal.desktop.umbriel.service.in',
  output: 'org.freedesktop.impl.portal.desktop.umbriel.service',
  configuration: _portal_conf,
  install_dir: get_option('datadir') / 'dbus-1' / 'services',
  install_tag: _portal_tag,
)
configure_file(
  input: 'data/xdg-desktop-portal-umbriel.service.in',
  output: 'xdg-desktop-portal-umbriel.service',
  configuration: _portal_conf,
  install_dir: get_option('prefix') / 'lib' / 'systemd' / 'user',
  install_tag: _portal_tag,
)
