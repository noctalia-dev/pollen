project('pollen-settings', ['c', 'cpp'],
  version: '0.1.0',
  meson_version: '>=1.1',
  default_options: ['cpp_std=c++23', 'warning_level=3', 'buildtype=debugoptimized'])
noctalia_ui_build_codecs = true
subdir('lib')
settings_inc = include_directories('src')
scanner = find_program('wayland-scanner')
decoration_xml = dependency('wayland-protocols').get_variable('pkgdatadir') / 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml'
decoration_header = custom_target('xdg-decoration-header', input: decoration_xml,
  output: 'xdg-decoration-unstable-v1-client-protocol.h',
  command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
decoration_source = custom_target('xdg-decoration-source', input: decoration_xml,
  output: 'xdg-decoration-unstable-v1-protocol.c', depends: decoration_header,
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
shortcuts_xml = dependency('wayland-protocols').get_variable('pkgdatadir') / 'unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml'
shortcuts_header = custom_target('keyboard-shortcuts-inhibit-header', input: shortcuts_xml,
  output: 'keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h',
  command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
shortcuts_source = custom_target('keyboard-shortcuts-inhibit-source', input: shortcuts_xml,
  output: 'keyboard-shortcuts-inhibit-unstable-v1-protocol.c', depends: shortcuts_header,
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
model = static_library('settings-model',
  'src/catalog.cpp', 'src/model.cpp', 'src/compositor.cpp', 'src/desktop.cpp',
  'src/collections.cpp', 'src/bindings.cpp',
  include_directories: settings_inc, dependencies: noctalia_ui_dep)
executable('pollen-settings',
  'src/main.cpp', 'src/profile.cpp', 'src/settings_window.cpp',
  'src/settings_window_pages.cpp', 'src/settings_window_controls.cpp',
  'src/settings_window_picker.cpp', 'src/settings_window_widgets.cpp', 'src/settings_window_bindings.cpp',
  'src/preview.cpp', 'src/banner.cpp', 'src/decoration.cpp', 'src/shortcut_inhibit.cpp',
  decoration_header, decoration_source, shortcuts_header, shortcuts_source,
  link_with: model,
  include_directories: settings_inc,
  dependencies: noctalia_ui_codecs_dep,
  cpp_args: [
    '-DPOLLEN_SOURCE_ASSETS="' + meson.current_source_dir() / 'assets' + '"',
    '-DPOLLEN_LIBRARY_ASSETS="' + noctalia_ui_assets_dir + '"',
    '-DPOLLEN_INSTALL_ASSETS="' + get_option('prefix') / get_option('datadir') / 'pollen-settings/assets' + '"',
  ],
  install: true)
install_subdir('assets', install_dir: get_option('datadir') / 'pollen-settings')
install_subdir('lib/assets/fonts', install_dir: get_option('datadir') / 'pollen-settings/assets')
install_data('data/dev.noctalia.Pollen.Settings.desktop', install_dir: get_option('datadir') / 'applications')
install_data('data/dev.noctalia.Pollen.Settings.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps')
model_test = executable('settings-model-test', 'tests/model_test.cpp',
  link_with: model, include_directories: settings_inc, dependencies: noctalia_ui_dep)
test('settings-model', model_test)
