# pollen-desktop: desktop UI and pollen-theme run-once generator.

_desktop_toml_dep = dependency('tomlplusplus')
_desktop_json_dep = dependency('nlohmann_json')
_desktop_sdbus_dep = dependency('sdbus-c++')

_desktop_include = include_directories('.')

_desktop_theme_sources = files(
  'system/process.cpp',
  'theme/atomic_file.cpp',
  'theme/builtin_palettes.cpp',
  'theme/builtin_templates.cpp',
  'theme/color.cpp',
  'theme/contrast.cpp',
  'theme/custom_palettes.cpp',
  'theme/custom_schemes.cpp',
  'theme/firefox_theme/css.cpp',
  'theme/firefox_theme/firefox_theme.cpp',
  'theme/firefox_theme/manifest.cpp',
  'theme/firefox_theme/native_messaging.cpp',
  'theme/firefox_theme/settings.cpp',
  'theme/fixed_palette.cpp',
  'theme/fixed_palette_json.cpp',
  'theme/hook_runner.cpp',
  'theme/image_loader.cpp',
  'theme/json_output.cpp',
  'theme/kde_color_scheme.cpp',
  'theme/material/color_utils.cpp',
  'theme/material/dynamic_scheme.cpp',
  'theme/material/hct.cpp',
  'theme/material/quantize_wu.cpp',
  'theme/m3_schemes.cpp',
  'theme/palette_generator.cpp',
  'theme/palette_transform.cpp',
  'theme/scheme.cpp',
  'theme/template_engine.cpp',
)

_desktop_theme_lib = static_library('pollen-theme-core',
  _desktop_theme_sources,
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
  cpp_args: pollen_cpp_args,
)

pollen_theme_exe = executable('pollen-theme',
  'theme/main.cpp',
  include_directories: _desktop_include,
  link_with: _desktop_theme_lib,
  dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
  cpp_args: pollen_cpp_args,
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-desktop',
)

install_subdir('assets/templates',
  install_dir: get_option('datadir') / 'pollen-desktop' / 'assets',
  install_tag: 'pollen-desktop',
)
install_subdir('assets/firefox_theme',
  install_dir: get_option('datadir') / 'pollen-desktop' / 'assets',
  install_tag: 'pollen-desktop',
)

run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)
_desktop_env = {'POLLEN_DESKTOP_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'}
meson.add_devenv(_desktop_env)

_desktop_config_lib = static_library('pollen-desktop-config',
  files(
    'config/override_store.cpp',
    'ipc/server.cpp',
    'theme/atomic_file.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

if build_tests
  test('desktop-theme',
    executable('desktop-theme-test', 'tests/theme_test.cpp',
      include_directories: include_directories('.', '../toolkit/tests'),
      link_with: _desktop_theme_lib,
      dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
      cpp_args: pollen_cpp_args,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
    env: toolkit_env + _desktop_env,
  )
  test('desktop-ipc-config',
    executable('desktop-ipc-config-test', 'tests/ipc_config_test.cpp',
      include_directories: _desktop_include,
      link_with: _desktop_config_lib,
      dependencies: [pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep],
      cpp_args: pollen_cpp_args,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
  )
endif
