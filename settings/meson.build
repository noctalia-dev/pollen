# The toolkit provides xdg-shell. Settings binds these additional globals.
settings_protocol_headers = []
_settings_protocol_sources = []
foreach _settings_protocol : ['xdg-decoration', 'keyboard-shortcuts-inhibit']
  _settings_name = _settings_protocol + '-unstable-v1'
  _settings_xml = wayland_protocols_dir / 'unstable' / _settings_protocol / (_settings_name + '.xml')
  _settings_header = custom_target(_settings_name + '-client-header',
    input: _settings_xml,
    output: _settings_name + '-client-protocol.h',
    command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  settings_protocol_headers += _settings_header
  _settings_protocol_sources += custom_target(_settings_name + '-client-source',
    input: _settings_xml,
    output: _settings_name + '-client-protocol.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
    depends: _settings_header,
  )
endforeach

_settings_dependencies = [
  toolkit_dep,
  dependency('glib-2.0', version: '>=2.76', include_type: 'system'),
  dependency('tomlplusplus', version: '>=3.4', include_type: 'system'),
]
_settings_model = static_library('settings-model',
  'src/catalog.cpp', 'src/model.cpp', 'src/compositor.cpp', 'src/desktop.cpp',
  'src/collections.cpp', 'src/bindings.cpp', 'src/registry.cpp',
  'src/umbriel_settings.cpp',
  dependencies: _settings_dependencies,
  cpp_args: pollen_cpp_args,
)

_settings_controls = files('src/slider_control.cpp', 'src/font_control.cpp')

executable('pollen-settings',
  'src/main.cpp', 'src/profile.cpp', 'src/settings_window.cpp',
  'src/settings_window_pages.cpp', 'src/settings_window_controls.cpp',
  'src/settings_window_picker.cpp', 'src/settings_window_widgets.cpp', 'src/settings_window_bindings.cpp',
  _settings_controls,
  'src/preview.cpp', 'src/banner.cpp', 'src/decoration.cpp', 'src/shortcut_inhibit.cpp',
  settings_protocol_headers, _settings_protocol_sources,
  link_with: _settings_model,
  dependencies: toolkit_dep,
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
install_data('../brand/colors/shell/Pollen.json', '../brand/logo/pollen-mark.svg',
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

_settings_env = {'POLLEN_SETTINGS_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'}
meson.add_devenv(_settings_env)

if build_tests
  test('settings-umbriel',
    executable('settings-umbriel-test', 'tests/umbriel_settings_test.cpp',
      include_directories: include_directories('src'),
      link_with: _settings_model,
      dependencies: _settings_dependencies,
      cpp_args: pollen_cpp_args,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
    env: toolkit_env + _settings_env,
  )
  test('settings-controls',
    executable('settings-controls-test', 'tests/controls_test.cpp', _settings_controls,
      include_directories: include_directories('src'),
      link_with: _settings_model,
      dependencies: toolkit_dep,
      cpp_args: pollen_cpp_args,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
    env: toolkit_env + _settings_env,
  )
  test('settings-model',
    executable('settings-model-test', 'tests/model_test.cpp',
      include_directories: include_directories('src'),
      link_with: _settings_model,
      dependencies: toolkit_dep,
      cpp_args: pollen_cpp_args,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
    env: toolkit_env + _settings_env,
  )
endif
