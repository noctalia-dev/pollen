_settings_name = 'keyboard-shortcuts-inhibit-unstable-v1'
_settings_xml = wayland_protocols_dir / 'unstable/keyboard-shortcuts-inhibit' / (_settings_name + '.xml')
settings_protocol_headers = [custom_target(_settings_name + '-client-header',
  input: _settings_xml,
  output: _settings_name + '-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)]
_settings_protocol_sources = custom_target(_settings_name + '-client-source',
  input: _settings_xml,
  output: _settings_name + '-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  depends: settings_protocol_headers,
)

_settings_dependencies = [
  toolkit_dep,
  dependency('gio-unix-2.0', include_type: 'system'),
  dependency('libxcrypt', version: '>=4.4.0'),
  dependency('xcursor', include_type: 'system'),
  dependency('glib-2.0', version: '>=2.76', include_type: 'system'),
  umbriel_ipc_dep,
  pollen_desktop_ipc_dep,
]
_settings_model = static_library('settings-model',
  'src/catalog/catalog.cpp', 'src/catalog/navigation.cpp', 'src/catalog/widget_catalog.cpp',
  'src/catalog/compositor.cpp', 'src/catalog/desktop.cpp',
  'src/model/model.cpp', 'src/model/settings_state.cpp', 'src/model/collections.cpp',
  'src/model/outputs.cpp', 'src/model/surfaces.cpp', 'src/model/scratchpads.cpp', 'src/model/setting_options.cpp',
  'src/features/keybinds/keybinds.cpp', 'src/features/keybinds/shortcut_groups.cpp',
  'src/features/cursors/themes.cpp',
  'src/features/apps/associations.cpp',
  'src/features/apps/startup.cpp',
  'src/features/time/timedate.cpp',
  'src/features/users/accounts.cpp',
  'src/catalog/value_codec.cpp', 'src/backends/config_document.cpp',
  'src/backends/desktop/notification_filters.cpp', 'src/features/notifications/rules.cpp',
  'src/backends/desktop/store.cpp', 'src/backends/desktop/bars.cpp', 'src/backends/desktop/bar_value.cpp',
  'src/backends/desktop/schema.cpp',
  'src/backends/umbriel/store.cpp', 'src/backends/umbriel/document.cpp',
  'src/backends/umbriel/keybind_codec.cpp', 'src/backends/umbriel/collection_codec.cpp',
  'src/backends/umbriel/output_codec.cpp', 'src/backends/umbriel/display_preview.cpp',
  'src/backends/umbriel/display_feedback.cpp',
  'src/backends/umbriel/rule_targets.cpp',
  'src/backends/umbriel/schema.cpp',
  include_directories: include_directories('src'),
  dependencies: _settings_dependencies,
  cpp_args: pollen_cpp_args,
)

_settings_controls = files('src/dialogs/dialog.cpp', 'src/dialogs/dialogs.cpp',
  'src/ui/slider_control.cpp', 'src/ui/font_control.cpp', 'src/ui/display_map.cpp',
  'src/features/notifications/view.cpp', 'src/features/notifications/editor.cpp',
  'src/ui/reorder_chip.cpp', 'src/features/apps/startup_view.cpp', 'src/features/environment/view.cpp',
  'src/app/navigation.cpp')

pollen_settings_exe = executable('pollen-settings',
  login_client,
  'src/main.cpp',
  'src/welcome/window.cpp', 'src/welcome/pages.cpp', 'src/welcome/appearance.cpp', 'src/welcome/layouts.cpp',
  'src/platform/shortcut_inhibit.cpp', 'src/platform/keybind_capture.cpp',
  'src/platform/single_instance.cpp',
  'src/app/window.cpp', 'src/app/settings_window.cpp', 'src/app/config_sync.cpp',
  'src/app/toast.cpp', 'src/app/tooltip.cpp',
  'src/app/header.cpp', 'src/app/problem_panel.cpp',
  'src/dialogs/picker_dialog.cpp',
  'src/ui/setting_controls.cpp', 'src/ui/picker_field.cpp',
  'src/features/cursors/picker.cpp',
  'src/features/apps/app_dialogs.cpp', 'src/features/apps/app_icon.cpp', 'src/features/apps/app_picker.cpp',
  'src/features/palettes/palette_picker.cpp',
  'src/features/panels/panel_placer.cpp',
  'src/features/templates/template_picker.cpp',
  'src/features/plugins/plugins_page.cpp',
  'src/features/plugins/plugin_sources.cpp',
  'src/features/scratchpads/scratchpad_controls.cpp',
  'src/features/sound/sound_page.cpp', 'src/features/sound/audio_test.cpp',
  'src/features/pages/pages.cpp', 'src/features/pages/preview.cpp', 'src/features/pages/banner.cpp',
  'src/features/pages/home_layout.cpp', 'src/features/pages/layout_picker.cpp', 'src/features/pages/collections.cpp',
  'src/features/calendar/accounts.cpp',
  'src/features/bluetooth/bluetooth_page.cpp',
  'src/features/network/network_page.cpp',
  'src/features/time/time_section.cpp',
  'src/features/login/login_page.cpp', 'src/features/login/display_sync.cpp',
  'src/features/users/users_page.cpp',
  'src/features/displays/displays.cpp', 'src/features/displays/monitors.cpp', 'src/features/widgets/widgets.cpp',
  'src/features/widgets/widgets_actions.cpp',
  'src/features/keybinds/keybinds_view.cpp', 'src/features/keybinds/desktop_shortcuts.cpp',
  'src/features/rules/rules.cpp',
  _settings_controls,
  settings_protocol_headers, _settings_protocol_sources,
  link_with: _settings_model,
  include_directories: include_directories('src'),
  dependencies: _settings_dependencies + [dependency('libpipewire-0.3', include_type: 'system')],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-settings',
)

_settings_assets = get_option('datadir') / 'pollen-settings/assets'
foreach _settings_dir : ['banners', 'translations']
  install_subdir('assets' / _settings_dir,
    install_dir: _settings_assets,
    install_tag: 'pollen-settings',
  )
endforeach
# The source bundle links to brand/. Install the originals so the package is self-contained.
install_data('../brand/colors/pollen.json', '../brand/logo/pollen-mark.svg',
  install_dir: _settings_assets,
  install_tag: 'pollen-settings',
)
install_data('data/dev.noctalia.Pollen.Settings.desktop',
  install_dir: get_option('datadir') / 'applications',
  install_tag: 'pollen-settings',
)
install_symlink('dev.noctalia.Pollen.Settings.svg',
  pointing_to: '../../../../pollen-settings/assets/pollen-mark.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps',
  install_tag: 'pollen-settings',
)

# Direct launches look for the application bundle beside the executable.
run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)
_settings_env = {'POLLEN_SETTINGS_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'}
meson.add_devenv(_settings_env)

if build_tests
  _settings_test_args = pollen_cpp_args + [
    '-DPOLLEN_UMBRIEL_SCHEMA="' + meson.current_source_dir() / 'tests/umbriel_schema.json' + '"',
  ]
  if build_desktop
    _settings_schema_client = executable('settings-desktop-schema-test', 'tests/desktop_schema_test.cpp',
      include_directories: include_directories('src', '../toolkit/tests'),
      link_with: _settings_model,
      dependencies: _settings_dependencies,
      cpp_args: _settings_test_args,
      build_by_default: false,
    )
  endif
  # A Settings-only build can still test against UMBRIEL or a local installation.
  foreach name, file : {'associations': 'associations', 'cursors': 'cursors', 'desktop': 'desktop_store', 'shortcuts': 'shortcuts', 'umbriel': 'umbriel_settings', 'umbriel-defaults': 'umbriel_defaults', 'umbriel-schema': 'umbriel_schema'}
    _settings_use_umbriel = name == 'umbriel-schema' and build_umbriel
    _settings_test_env = toolkit_env + _settings_env
    if _settings_use_umbriel
      _settings_test_env += {'UMBRIEL': umbriel_exe.full_path()}
    endif
    test('settings-' + name,
      executable('settings-' + name + '-test', 'tests/' + file + '_test.cpp',
        include_directories: include_directories('src', '../toolkit/tests'),
        link_with: _settings_model,
        dependencies: _settings_dependencies,
        cpp_args: _settings_test_args,
        build_by_default: false,
      ),
      suite: 'settings',
      depends: _settings_use_umbriel ? [umbriel_exe] : [],
      env: _settings_test_env,
    )
  endforeach
  _timedate_test = executable('settings-timedate-test', 'tests/timedate_test.cpp',
    include_directories: include_directories('src', '../toolkit/tests'),
    link_with: _settings_model,
    dependencies: _settings_dependencies,
    cpp_args: _settings_test_args,
    build_by_default: false,
  )
  test('settings-timedate', _timedate_test, suite: 'settings', env: toolkit_env + _settings_env)
  if find_program('dbus-daemon', required: false).found()
    test('settings-users-service',
      executable('settings-users-test', 'tests/users_test.cpp',
        include_directories: include_directories('src', '../toolkit/tests'),
        link_with: _settings_model,
        dependencies: _settings_dependencies,
        cpp_args: _settings_test_args,
        build_by_default: false,
      ),
      suite: 'settings', env: toolkit_env + _settings_env,
    )
    test('settings-timedate-service', _timedate_test, args: ['--private-bus'],
      suite: 'settings', env: toolkit_env + _settings_env)
  endif
  test('settings-config-sync',
    executable('settings-config-sync-test', login_client, 'src/features/login/display_sync.cpp', 'tests/config_sync_test.cpp', 'src/app/config_sync.cpp', 'src/app/navigation.cpp',
      include_directories: include_directories('src', '../toolkit/tests'),
      link_with: _settings_model,
      dependencies: _settings_dependencies,
      cpp_args: _settings_test_args,
      build_by_default: false,
    ),
    suite: 'settings',
    env: toolkit_env + _settings_env,
  )
  test('settings-controls',
    executable('settings-controls-test', 'tests/controls_test.cpp', _settings_controls,
      include_directories: include_directories('src', '../toolkit/tests'),
      link_with: _settings_model,
      dependencies: [toolkit_dep, pollen_desktop_ipc_dep],
      cpp_args: _settings_test_args,
      build_by_default: false,
    ),
    suite: 'settings',
    env: toolkit_env + _settings_env,
  )
  test('settings-model',
    executable('settings-model-test', 'tests/model_test.cpp',
      include_directories: include_directories('src', '../toolkit/tests'),
      link_with: _settings_model,
      dependencies: [toolkit_dep, pollen_desktop_ipc_dep],
      cpp_args: _settings_test_args,
      build_by_default: false,
    ),
    suite: 'settings',
    # Exercise build-tree discovery for the catalog, palette and toolkit glyphs.
    env: {'POLLEN_SETTINGS_APP_ASSETS_DIR': '', 'POLLEN_TOOLKIT_ASSETS_DIR': ''},
  )
endif
